// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
#[derive(Clone, Copy, PartialEq)]
pub(super) enum Op {
    Open(usize, bool),
    Group(usize),
    Choose(usize),
    Clear,
    Close,
}
#[derive(Clone, Copy)]
pub(super) struct Menu {
    row: usize,
    dest: bool,
    group: usize,
}

pub(super) fn label(name: &str) -> String {
    if name.is_empty() {
        return "-".to_owned();
    }
    name.replace("macro_control_", "Macro ")
        .replace("sample_", "SMP ")
        .replace("soundfont_", "SF ")
        .replace("modulation_", "Mod ")
        .replace('_', " ")
        .to_uppercase()
}
fn choices(m: Menu) -> Vec<String> {
    if !m.dest {
        return [("env", 6), ("lfo", 8), ("macro_control", 8), ("random", 4)]
            .into_iter()
            .flat_map(|(name, n)| (1..=n).map(move |i| format!("{name}_{i}")))
            .chain(crate::engine::EXPRESSIONS.into_iter().map(str::to_owned))
            .collect();
    }
    if m.group == 5 {
        return (1..=64)
            .filter(|i| *i != m.row + 1)
            .map(|i| format!("modulation_{i}_amount"))
            .collect();
    }
    let prefix = ["voice_", "osc_", "sample_", "soundfont_", "filter_"][m.group];
    crate::engine::TARGETS
        .iter()
        .filter(|s| s.starts_with(prefix) || (m.group == 0 && **s == "volume"))
        .map(|s| s.to_string())
        .collect()
}
impl Panel {
    pub(super) fn map_edit(&mut self, op: Op, edits: &mut Vec<Edit>) {
        match op {
            Op::Close => self.menu = None,
            Op::Open(row, dest) if row < 64 => {
                let key = self.doc["settings"]["modulations"][row]["destination"]
                    .as_str()
                    .unwrap_or("");
                let group = [
                    "voice_",
                    "osc_",
                    "sample_",
                    "soundfont_",
                    "filter_",
                    "modulation_",
                ]
                .iter()
                .position(|p| key.starts_with(p))
                .unwrap_or(0);
                self.menu = Some(Menu { row, dest, group });
            }
            Op::Group(g) if g < 6 => {
                if let Some(m) = &mut self.menu {
                    m.group = g;
                }
            }
            Op::Choose(_) | Op::Clear => {
                let Some(m) = self.menu.take() else { return };
                if self.revision != self.model.revision.load(Acquire) {
                    return;
                }
                let Some(inst) = self.monitor.instrument.get().and_then(|p| p.upgrade()) else {
                    return;
                };
                let mut doc = self.snapshot();
                let before = &self.doc["settings"]["modulations"];
                let mut item = before[m.row].clone();
                if !item.is_object() {
                    item = serde_json::json!({"source":"","destination":""});
                }
                if let Op::Choose(j) = op {
                    let list = choices(m);
                    let Some(name) = list.get(j) else { return };
                    item[if m.dest { "destination" } else { "source" }] = Value::from(name.clone());
                } else {
                    item["source"] = Value::from("");
                    item["destination"] = Value::from("");
                }
                let rows = &mut doc["settings"]["modulations"];
                if rows.is_null() {
                    *rows = serde_json::json!([]);
                }
                let Some(rows) = rows.as_array_mut() else {
                    return;
                };
                if rows.len() <= m.row {
                    rows.resize(m.row + 1, serde_json::json!({"source":"","destination":""}));
                }
                rows[m.row] = item;
                if inst.edit_matrix(before, &doc["settings"]) {
                    self.doc = Arc::new(doc);
                    *self.model.doc.lock().unwrap() = self.doc.clone();
                    edits.push(Edit::State);
                }
            }
            _ => {}
        }
    }
    pub(super) fn map_overlay(&mut self) {
        let Some(m) = self.menu else { return };
        self.hits.clear();
        self.bind(0., 0., W as f32, H as f32, Action::Map(Op::Close));
        let list = choices(m);
        let cols = list.len().div_ceil(22);
        let rows = list.len().min(22).max(if m.dest { 7 } else { 1 });
        let x = if m.dest { 644. } else { 204. };
        let y = (85. + 36. * m.row.saturating_sub(self.first) as f32)
            .min(766. - (rows + 1) as f32 * 27.);
        let offset = if m.dest { 142. } else { 0. };
        self.paint.round(
            x - 3.,
            y - 3.,
            offset + cols as f32 * 181. + 6.,
            (rows + 1) as f32 * 27. + 6.,
            5.,
            MUTED,
        );
        self.paint.round(
            x - 2.,
            y - 2.,
            offset + cols as f32 * 181. + 4.,
            (rows + 1) as f32 * 27. + 4.,
            5.,
            GRAPH,
        );
        let button = |p: &mut Self, op: Op, x: f32, y: f32, w: f32, name: &str, active: bool| {
            let hot = p.mouse.0 >= x && p.mouse.0 < x + w && p.mouse.1 >= y && p.mouse.1 < y + 27.;
            if active || hot {
                p.paint.round(
                    x + 1.,
                    y + 1.,
                    w - 2.,
                    25.,
                    3.,
                    if hot { BODY } else { PAD },
                );
            }
            p.paint
                .text(name, x, y + 18., w, 12, if active { GREEN } else { TEXT });
            p.bind(x, y, w, 27., Action::Map(op));
        };
        button(
            self,
            Op::Clear,
            x,
            y,
            if m.dest { offset } else { 181. },
            "Clear route",
            false,
        );
        if m.dest {
            for (i, name) in [
                "Global",
                "Oscillator",
                "Sampler",
                "SoundFont",
                "Filter",
                "Mod Matrix",
            ]
            .iter()
            .enumerate()
            {
                button(
                    self,
                    Op::Group(i),
                    x,
                    y + 27. * (i + 1) as f32,
                    offset,
                    name,
                    i == m.group,
                );
            }
            self.paint
                .rect(x + offset - 1., y, 1., (rows + 1) as f32 * 27., BODY);
        }
        let field = if m.dest { "destination" } else { "source" };
        for (i, name) in list.iter().enumerate() {
            let selected =
                self.doc["settings"]["modulations"][m.row][field].as_str() == Some(name.as_str());
            button(
                self,
                Op::Choose(i),
                x + offset + (i / 22) as f32 * 181.,
                y + (i % 22 + 1) as f32 * 27.,
                181.,
                &label(name),
                selected,
            );
        }
    }
}
#[test]
fn change_matrix_in_place() {
    let inst = Arc::new(crate::process::Instrument::default());
    let model = Arc::new(Model::default());
    model
        .monitor
        .lock()
        .unwrap()
        .instrument
        .set(Arc::downgrade(&inst))
        .ok();
    let mut p = Panel::new(inst.values.clone(), model);
    p.tab = 2;
    p.draw();
    let mut edits = vec![];
    for op in [
        Op::Open(63, false),
        Op::Choose(6),
        Op::Open(63, true),
        Op::Group(3),
        Op::Choose(9),
    ] {
        p.map_edit(op, &mut edits);
    }
    let row = &p.doc["settings"]["modulations"][63];
    assert_eq!(row["source"], "lfo_1");
    assert_eq!(row["destination"], "soundfont_5_position");
    assert_eq!(edits.len(), 2);
    p.map_edit(Op::Open(63, true), &mut edits);
    p.map_edit(Op::Group(5), &mut edits);
    assert_eq!(choices(p.menu.unwrap()).len(), 63);
    p.map_edit(Op::Clear, &mut edits);
    assert_eq!(p.doc["settings"]["modulations"][63]["source"], "");
}
