// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
#[derive(Clone, Copy, PartialEq)]
pub(super) enum Op {
    Show(usize),
    Next(usize, isize),
    Select(Choice),
    Close,
}
#[derive(Clone, Copy, PartialEq, Debug)]
pub(super) struct Choice {
    mode: usize,
    src: usize,
}
const BANK: [usize; 15] = [0, 1, 2, 3, 4, 5, 6, 7, 20, 21, 15, 16, 17, 18, 19];
impl Choice {
    fn label(self) -> String {
        if self.mode <= 6 {
            return [
                "None", "Sync", "Formant", "Quantize", "Bend", "Squeeze", "Pulse",
            ][self.mode]
                .to_owned();
        }
        format!(
            "{} <- {}",
            if self.mode >= 10 { "RM" } else { "FM" },
            module_name(BANK[self.src])
        )
    }
}
fn items(osc: usize, mask: u32) -> Vec<Choice> {
    let mut list: Vec<_> = (0..=6).map(|mode| Choice { mode, src: 0 }).collect();
    for base in [7, 10] {
        for (src, module) in BANK.iter().copied().enumerate() {
            if module != osc && mask & (1 << module) != 0 {
                list.push(Choice {
                    mode: if src < 5 { base } else { base + 2 },
                    src,
                });
            }
        }
    }
    list
}
impl Panel {
    fn warp_choice(&mut self, i: usize) -> Choice {
        let [kind, osc, sf, extra] = [
            "distortion_type",
            "mod_source",
            "mod_soundfont",
            "mod_source_extra",
        ]
        .map(|n| self.get(&format!("{}_{n}", MODULES[i])) as i32);
        let src = match kind {
            7 | 10 if (0..5).contains(&osc) && osc != i as i32 => osc as usize,
            7 | 10 => usize::from(i == 0),
            8 | 11 => {
                if i < 2 {
                    2
                } else {
                    1
                }
            }
            9 | 12 if extra > 5 => 4 + extra as usize,
            9 | 12 if sf > 0 => 10,
            9 | 12 if extra > 0 => 4 + extra as usize,
            9 | 12 => osc.clamp(5, 9) as usize,
            _ => 0,
        };
        let mode = match kind {
            8 => 7,
            11 => 10,
            n => n as usize,
        };
        Choice { mode, src }
    }
    pub(super) fn warp_selector(&mut self, i: usize, y: f32) {
        let current = self.warp_choice(i);
        let label = if current.mode == 0 {
            "---".to_owned()
        } else {
            current.label().to_uppercase().replace("SOUNDFONT", "SF")
        };
        self.paint.selector(729., y, 121., &label);
        self.bind(729., y, 121., 18., Action::Warp(Op::Show(i)));
        for (x, d) in [(729., -1), (829., 1)] {
            self.bind(x, y, 21., 18., Action::Warp(Op::Next(i, d)));
        }
    }
    pub(super) fn change_warp(&mut self, op: Op, edits: &mut Vec<Edit>) {
        let (i, choice) = match op {
            Op::Show(i) => {
                self.warp_popup = Some((i, self.mouse.1));
                return;
            }
            Op::Close => {
                self.warp_popup = None;
                return;
            }
            Op::Select(c) => {
                let Some((i, _)) = self.warp_popup.take() else {
                    return;
                };
                if !items(i, self.mask()).contains(&c) {
                    return;
                }
                (i, c)
            }
            Op::Next(i, d) => {
                let list = items(i, self.mask());
                let current = self.warp_choice(i);
                let n = list
                    .iter()
                    .position(|c| *c == current)
                    .map(|n| (n as isize + d).rem_euclid(list.len() as isize) as usize)
                    .unwrap_or(if d < 0 { list.len() - 1 } else { 0 });
                (i, list[n])
            }
        };
        if choice.mode >= 7 {
            let source = if choice.src < 8 {
                choice.src as f64
            } else {
                -1.
            };
            let extra = choice.src.saturating_sub(4);
            for (name, value) in [
                ("mod_source", source),
                ("mod_soundfont", if choice.src >= 10 { 1. } else { 0. }),
                ("mod_source_extra", extra as f64),
            ] {
                self.set(&format!("{}_{name}", MODULES[i]), value, edits);
            }
        }
        self.set(
            &format!("{}_distortion_type", MODULES[i]),
            choice.mode as f64,
            edits,
        );
    }
    pub(super) fn show_warp(&mut self) {
        let Some((i, top)) = self.warp_popup else {
            return;
        };
        let list = items(i, self.mask());
        let current = self.warp_choice(i);
        self.hits.clear();
        self.bind(0., 0., W as f32, H as f32, Action::Warp(Op::Close));
        let columns = if list.len() > 24 { 2 } else { 1 };
        let rows = list.len().div_ceil(columns);
        let top = top.min(772. - rows as f32 * 25.);
        let width = columns as f32 * 182.;
        self.paint.round(
            726.,
            top - 3.,
            width + 6.,
            rows as f32 * 25. + 6.,
            5.,
            MUTED,
        );
        self.paint.round(
            727.,
            top - 2.,
            width + 4.,
            rows as f32 * 25. + 4.,
            5.,
            GRAPH,
        );
        for (index, c) in list.into_iter().enumerate() {
            let x = 729. + (index / rows) as f32 * 182.;
            let y = top + (index % rows) as f32 * 25.;
            let hot = self.mouse.0 >= x
                && self.mouse.0 < x + 182.
                && self.mouse.1 >= y
                && self.mouse.1 < y + 25.;
            if hot || c == current {
                self.paint
                    .round(x, y, 182., 25., 3., if hot { BODY } else { PAD });
            }
            self.paint.text(
                &c.label(),
                x,
                y + 17.,
                182.,
                12,
                if c == current { GREEN } else { TEXT },
            );
            self.bind(x, y, 182., 25., Action::Warp(Op::Select(c)));
        }
    }
}
#[test]
fn arrows_and_popup_share_source_limits() {
    let mut p = Panel::new(Arc::default(), Arc::default());
    let mut e = vec![];
    for i in 1..22 {
        p.toggle(i, false, &mut e);
    }
    p.toggle(0, true, &mut e);
    p.change_warp(Op::Next(0, -1), &mut e);
    assert_eq!(p.warp_choice(0), Choice { mode: 6, src: 0 });
    p.toggle(19, true, &mut e);
    p.change_warp(Op::Next(0, 1), &mut e);
    assert_eq!(p.warp_choice(0), Choice { mode: 9, src: 14 });
    p.toggle(19, false, &mut e);
    p.change_warp(Op::Next(0, 1), &mut e);
    assert_eq!(p.warp_choice(0).mode, 0);
}
