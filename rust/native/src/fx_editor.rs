// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use aurixon_dsp::rack::aurixon_effect_for_slot as spec;
const PREFIX: [&str; 17] = [
    "chorus",
    "compressor",
    "delay",
    "distortion",
    "eq",
    "filter_fx",
    "flanger",
    "phaser",
    "reverb",
    "shiftfx",
    "colorfx",
    "gainfx",
    "drivefx",
    "limitfx",
    "grainfx",
    "reversefx",
    "allpassfx",
];
const TITLE: [&str; 17] = [
    "Chorus",
    "Compressor",
    "Delay",
    "Distortion",
    "EQ",
    "Filter",
    "Flanger",
    "Phaser",
    "Reverb",
    "Frequency Shifter",
    "Color",
    "Gain / Pan",
    "WaveDrive",
    "Limiter",
    "Granular",
    "Reverse Reverb",
    "Allpass Phase",
];
#[derive(Clone, Copy, PartialEq)]
pub(super) enum Operation {
    Add(usize),
    Move(usize, i32),
    Remove(usize),
}
fn ids(doc: &Value) -> Vec<i32> {
    let mut result = vec![];
    for i in 0..136 {
        let Some(x) = doc["settings"][format!("effect_slot_{i}")].as_f64() else {
            continue;
        };
        if x.fract() == 0. && (1. ..=136.).contains(&x) && !result.contains(&(x as i32)) {
            result.push(x as i32);
        }
    }
    result
}
fn available(rack: &[i32], kind: usize) -> Option<i32> {
    (1..=136).find(|&id| spec(id).kind == kind as i32 && !rack.contains(&id))
}
fn prefix(id: i32) -> String {
    let f = spec(id);
    let name = PREFIX[f.kind as usize];
    if f.instance == 0 {
        name.into()
    } else {
        format!("{name}_{}", f.instance + 1)
    }
}
impl Panel {
    pub(super) fn edit_fx(&mut self, op: Operation, edits: &mut Vec<Edit>) {
        if self.revision != self.model.revision.load(Acquire) {
            return;
        }
        let Some(inst) = self.monitor.instrument.get().and_then(|m| m.upgrade()) else {
            return;
        };
        let before = ids(&self.doc);
        let mut order = before.clone();
        let mut switch = None;
        match op {
            Operation::Add(kind) => {
                let Some(id) = available(&before, kind) else {
                    return;
                };
                order.push(id);
                switch = Some((id, 1.));
            }
            Operation::Remove(i) if i < order.len() => switch = Some((order.remove(i), 0.)),
            Operation::Move(i, d) if i < order.len() => {
                let j = i.saturating_add_signed(d as isize).min(order.len() - 1);
                if i == j {
                    return;
                }
                order.swap(i, j);
            }
            _ => return,
        }
        let mut doc = self.snapshot();
        for i in 0..136 {
            doc["settings"][format!("effect_slot_{i}")] = Value::from(*order.get(i).unwrap_or(&0));
        }
        if !inst.edit_rack(&before, &order, &doc["settings"]) {
            return;
        }
        if let Some((id, n)) = switch {
            let k = format!("{}_on", prefix(id));
            self.set(&k, n, edits);
            doc["settings"][k] = Value::from(n);
            if n > 0. {
                self.first = order.len().saturating_sub(5);
            }
        }
        self.doc = Arc::new(doc);
        *self.model.doc.lock().unwrap() = self.doc.clone();
        self.adding = false;
        edits.push(Edit::State);
    }
    pub(super) fn effects(&mut self) {
        let slots = ids(&self.doc);
        self.paint.round(12., 51., 237., 719., 6., GRAPH);
        self.paint.text("EFFECTS", 19., 77., 107., 16, TEXT);
        self.selector("effect_chain_bypass", 126., 62., 112.);
        self.number("effect_chain_mix", 38., 105., 162., "%");
        self.first = self.first.min(slots.len().saturating_sub(5));
        for (i, &slot) in slots.iter().enumerate().skip(self.first).take(5) {
            let j = i - self.first;
            let p = prefix(slot);
            let f = spec(slot);
            let mut label = TITLE[f.kind as usize].to_owned();
            if f.instance > 0 {
                label.push_str(&format!(" {}", f.instance + 1));
            }
            let c = [GREEN, PURPLE, YELLOW, SKY][f.kind as usize % 4];
            let y = 119. + j as f32 * 39.;
            self.paint.round(20., y, 220., 34., 5., PAD);
            let on = key(&format!("{p}_on"));
            let active = self.value(on) > 0.5;
            self.paint
                .dot(32., y + 17., 4.5, if active { c } else { MUTED });
            self.paint.label(
                &label,
                44.,
                y + 22.,
                119.,
                13,
                if active { TEXT } else { MUTED },
                false,
            );
            self.bind(20., y, 143., 34., Action::Param(on));
            for (x, dir) in [(165., -1), (189., 1)] {
                if (dir < 0 && i == 0) || (dir > 0 && i + 1 == slots.len()) {
                    continue;
                }
                let a = dir as f32 * 3.;
                self.paint.stroke(
                    [
                        (x + 4., y + 17. - a),
                        (x + 10., y + 17. + a),
                        (x + 16., y + 17. - a),
                    ],
                    1.6,
                    MUTED,
                );
                self.bind(x, y, 23., 34., Action::Fx(Operation::Move(i, dir)));
            }
            for sign in [-1., 1.] {
                self.paint.stroke(
                    [(221., y + 17. - 5. * sign), (231., y + 17. + 5. * sign)],
                    1.5,
                    MUTED,
                );
            }
            self.bind(214., y, 25., 34., Action::Fx(Operation::Remove(i)));
            self.card(
                &p,
                &label.to_uppercase(),
                51. + 144. * j as f32,
                258.,
                599.,
                c,
            );
        }
        self.paint.round(23., 731., 214., 29., 4., PAD);
        self.paint.text("+ ADD EFFECT", 23., 751., 214., 13, GREEN);
        self.bind(23., 731., 214., 29., Action::Add);
        if !self.adding {
            return;
        }
        let hover = self.hit();
        self.hits.clear();
        self.paint.round(111., 115., 675., 490., 10., GRAPH);
        self.paint
            .label("Add effect", 131., 148., 480., 19, TEXT, false);
        self.paint.text("×", 734., 148., 32., 21, TEXT);
        for (j, label) in TITLE.into_iter().enumerate() {
            let x = 129. + (j % 3) as f32 * 214.;
            let y = 164. + (j / 3) as f32 * 72.;
            let a = Action::Fx(Operation::Add(j));
            let avail = available(&slots, j).is_some();
            let c = if avail {
                [GREEN, PURPLE, YELLOW, SKY][j % 4]
            } else {
                MUTED
            };
            self.paint.round(
                x,
                y,
                207.,
                65.,
                5.,
                if hover == Some(a) { BODY } else { PAD },
            );
            self.paint.text(
                label,
                x,
                y + 54.,
                207.,
                14,
                if avail { TEXT } else { MUTED },
            );
            let pts = (0..=56).map(|i| {
                let t = i as f32 / 28. - 1.;
                let z = match j {
                    0 => (t * 5.).sin() * 0.75 + (t * 9.).cos() * 0.25,
                    1 => t.min(0.) + 0.25 * t,
                    2 => {
                        if i % 13 == 0 {
                            1.2 - 0.5 * t
                        } else {
                            -0.5
                        }
                    }
                    3 => (t * 4.).sin().clamp(-0.6, 0.6),
                    4 => (-t * t * 16.).exp() * 1.5 - 0.5,
                    5 => -(t * 5.).tanh(),
                    6 => (t * 12.).cos() * 0.6,
                    7 => (t * 4.).sin() * t,
                    8 => (t * 25.).sin() * 0.6 * (1. - t),
                    9 => ((t + 1.).powi(2) * 4.).sin(),
                    10 => ((t * 10.).cos() + 0.6 * (t * 20.).sin()) * 0.6,
                    11 => t,
                    12 => (t * 9.).sin().atan(),
                    13 => (t * 2.).clamp(-0.65, 0.65),
                    14 => (t * 22.).sin() * (t * 5.).cos(),
                    15 => (t * 25.).sin() * 0.6 * (1. + t),
                    _ => (t * 4. + (t * 8.).atan()).sin(),
                };
                (x + 75. + i as f32, y + 22. - 10. * z)
            });
            self.paint.stroke(pts, 1.5, c);
            if avail {
                self.bind(x, y, 207., 65., a);
            }
        }
    }
}
#[test]
fn change_chain() {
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
    p.draw();
    let mut edits = vec![];
    for kind in [11, 8, 11] {
        p.edit_fx(Operation::Add(kind), &mut edits);
    }
    let before = ids(&p.doc);
    assert_eq!(before.len(), 3);
    assert_ne!(before[0], before[2]);
    p.edit_fx(Operation::Move(2, -1), &mut edits);
    p.edit_fx(Operation::Remove(0), &mut edits);
    assert_eq!(ids(&p.doc), vec![before[2], before[1]]);
    assert!(inst.values.get(key("gainfx_2_on")) > 0.5);
    assert!(inst.values.get(key("gainfx_on")) < 0.5);
}
