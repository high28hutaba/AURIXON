// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use serde_json::json;

#[derive(Default)]
pub(super) struct CurveEditor {
    // Points use the same inverted y coordinate as 3.x preset documents.
    points: Vec<[f32; 3]>,
    mode: usize,
    grid: usize,
    drag: Option<Drag>,
    shape: Value,
}
enum Drag {
    Point(usize),
    Curve(usize, f32, f32),
    Paint(usize),
}
const GRID: [usize; 7] = [8, 12, 16, 24, 32, 4, 6];
const TOOLS: [&str; 5] = ["OFF", "LINE", "UP", "DOWN", "STEP"];
impl CurveEditor {
    fn xy(mouse: (f32, f32)) -> (f32, f32) {
        (
            ((mouse.0 - 952.) / 432.).clamp(0., 1.),
            ((mouse.1 - 305.) / 165.).clamp(0., 1.),
        )
    }
    fn paint(&mut self, x: f32, y: f32) -> usize {
        let n = GRID[self.grid] as f32;
        let cell = (x * n).floor().min(n - 1.);
        let a = cell / n;
        let b = (cell + 1.) / n;
        let points = &mut self.points;
        let idx = points.partition_point(|q| q[0] < a);
        let end = points.partition_point(|q| q[0] <= b);
        let mut insert = Vec::new();
        if a > 0. && idx < end && points[idx][0] == a {
            insert.push(points[idx]);
        }
        let (start, finish) = match self.mode {
            2 => (1., y),
            3 => (y, 1.),
            _ => (y, y),
        };
        insert.extend([[a, start, 0.], [b, finish, 0.]]);
        if b < 1. && end > idx && points[end - 1][0] == b {
            insert.push(points[end - 1]);
        }
        if points.len() - (end - idx) + insert.len() <= 1024 {
            points.splice(idx..end, insert);
        }
        cell as usize
    }
    fn write(&mut self) {
        self.shape["name"] = json!("Custom");
        self.shape["num_points"] = json!(self.points.len());
        self.shape["points"] = json!(self
            .points
            .iter()
            .flat_map(|p| [p[0], p[1]])
            .collect::<Vec<_>>());
        self.shape["powers"] = json!(self.points.iter().map(|p| p[2]).collect::<Vec<_>>());
    }
    fn start(&mut self, doc: &Value, mouse: (f32, f32), right: bool) -> bool {
        self.shape = if doc.is_object() {
            doc.clone()
        } else {
            json!({"smooth":false})
        };
        self.points = crate::lfo::points(doc);
        let (x, y) = Self::xy(mouse);
        if self.mode > 1 && !right {
            let i = self.paint(x, y);
            self.drag = Some(Drag::Paint(i));
        } else {
            let close = |p: f32, q: f32| ((p - x) * 432.).hypot((q - y) * 165.) < 8.;
            if let Some(i) = self.points.iter().position(|p| close(p[0], p[1])) {
                if right {
                    if i == 0 || i + 1 == self.points.len() {
                        return false;
                    }
                    self.points.remove(i);
                } else {
                    self.drag = Some(Drag::Point(i));
                }
            } else if let Some(i) = self.points.windows(2).position(|w| {
                let t = crate::lfo::bend(0.5, w[0][2]);
                close((w[0][0] + w[1][0]) * 0.5, w[0][1] + (w[1][1] - w[0][1]) * t)
            }) {
                if right {
                    self.points[i][2] = 0.;
                } else {
                    self.drag = Some(Drag::Curve(i, y, self.points[i][2]));
                }
            } else if !right && self.points.len() < 1024 {
                let i = self
                    .points
                    .partition_point(|p| p[0] <= x)
                    .clamp(1, self.points.len() - 1);
                self.points.insert(i, [x, y, 0.]);
                self.drag = Some(Drag::Point(i));
                self.motion(mouse);
            } else {
                return false;
            }
        }
        self.write();
        true
    }
    fn motion(&mut self, mouse: (f32, f32)) -> bool {
        let (mut x, y) = Self::xy(mouse);
        match self.drag {
            None => return false,
            Some(Drag::Paint(old)) => {
                let n = GRID[self.grid] as f32;
                let cell = (x * n).floor().min(n - 1.) as usize;
                for i in old.min(cell)..=cell.max(old) {
                    self.paint((i as f32 + 0.5) / n, y);
                }
                self.drag = Some(Drag::Paint(cell));
            }
            Some(Drag::Point(i)) => {
                if self.mode == 1 {
                    let n = GRID[self.grid] as f32;
                    x = (x * n).round() / n;
                }
                if i > 0 && i + 1 < self.points.len() {
                    self.points[i][0] = x.clamp(self.points[i - 1][0], self.points[i + 1][0]);
                }
                self.points[i][1] = y;
            }
            Some(Drag::Curve(i, start, p)) => {
                let sign = (self.points[i][1] - self.points[i + 1][1]).signum();
                self.points[i][2] = (p + sign * (y - start) * 24.).clamp(-20., 20.);
            }
        }
        self.write();
        true
    }
}
impl Panel {
    pub(super) fn curve_tool(&mut self, action: usize, right: bool) -> Option<Edit> {
        match action {
            0 => {
                self.curve.mode = if right {
                    0
                } else {
                    (self.curve.mode + 1) % TOOLS.len()
                }
            }
            1 => {
                self.curve.grid = if right {
                    0
                } else {
                    (self.curve.grid + 1) % GRID.len()
                }
            }
            _ => {
                let d = &self.doc["settings"]["lfos"][self.lfo - 1];
                if action == 2 {
                    self.curve.points = crate::lfo::points(d);
                    self.curve.shape = if d.is_object() { d.clone() } else { json!({}) };
                    self.curve.shape["smooth"] = json!(!d["smooth"].as_bool().unwrap_or(false));
                    self.curve.write();
                } else if !self.curve.start(d, self.mouse, right) {
                    return None;
                }
                if self.curve.drag.is_none() {
                    return self.commit_curve();
                }
            }
        }
        None
    }
    pub(super) fn commit_curve(&mut self) -> Option<Edit> {
        self.curve.drag = None;
        self.dirty = true;
        if self.model.revision.load(Acquire) != self.revision {
            return None;
        }
        let slot = self.lfo - 1;
        let mut doc = if self.doc["settings"].is_object() {
            (*self.doc).clone()
        } else {
            crate::state::Patch::default().document
        };
        crate::library::write_item(&mut doc["settings"], "lfos", slot, self.curve.shape.clone())
            .ok()?;
        let inst = self.monitor.instrument.get()?.upgrade()?;
        if !inst.edit_curve(slot, &doc["settings"]) {
            return None;
        }
        self.doc = Arc::new(doc);
        *self.model.doc.lock().ok()? = self.doc.clone();
        Some(Edit::State)
    }
    pub(super) fn finish_curve(&mut self) -> Option<Edit> {
        self.curve.drag.as_ref()?;
        self.commit_curve()
    }
    pub(super) fn move_curve(&mut self) -> bool {
        self.curve.motion(self.mouse)
    }
    pub(super) fn plot_curve(&mut self) {
        let lfo = if self.curve.drag.is_some() {
            &self.curve.shape
        } else {
            &self.doc["settings"]["lfos"][self.lfo - 1]
        };
        let smooth = lfo["smooth"].as_bool().unwrap_or(false);
        let n = GRID[self.curve.grid];
        self.paint.round(950., 273., 58., 22., 10., PAD);
        self.paint
            .text(TOOLS[self.curve.mode], 968., 288., 39., 10, TEXT);
        self.paint.stroke(
            [(956., 289.), (966., 279.)],
            4.,
            if self.curve.mode == 0 { MUTED } else { GREEN },
        );
        self.paint.round(1012., 273., 68., 22., 9., PAD);
        self.paint
            .text(&format!("{n}    -    1"), 1012., 289., 68., 14, TEXT);
        self.paint.stroke(
            [(1093., 289.), (1100., 289.), (1108., 279.), (1115., 279.)],
            2.,
            if smooth { GREEN } else { MUTED },
        );
        self.paint.round(1123., 273., 264., 22., 9., PAD);
        self.paint.text(
            &shorten(lfo["name"].as_str().unwrap_or("Triangle"), 28),
            1144.,
            289.,
            222.,
            15,
            TEXT,
        );
        for (x, k) in [(1133., 1.), (1377., -1.)] {
            self.paint.stroke(
                [(x + 6. * k, 279.), (x, 284.), (x + 6. * k, 289.)],
                1.,
                MUTED,
            );
        }
        self.paint.round(950., 300., 437., 175., 8., GRAPH);
        for j in 1..n {
            self.paint
                .rect(952. + 432. * j as f32 / n as f32, 300., 1., 175., PAD);
        }
        self.paint.rect(950., 387., 437., 1., PAD);
        let points = crate::lfo::points(lfo);
        let mut path = Vec::new();
        let mut dots = Vec::new();
        for pair in points.windows(2) {
            let [[x, y, p], [u, v, _]] = [pair[0], pair[1]];
            let at = |t: f32| {
                let a = if smooth {
                    0.5 - 0.5 * (t * std::f32::consts::PI).cos()
                } else {
                    t
                };
                (
                    952. + 432. * (x + (u - x) * t),
                    305. + 165. * (y + (v - y) * crate::lfo::bend(a, p)),
                )
            };
            let steps = if smooth || p.abs() > 0.01 {
                ((u - x) * 432.).ceil().max(1.) as usize
            } else {
                1
            };
            for j in 0..steps {
                path.push(at(j as f32 / steps as f32));
            }
            if u - x > 0.035 {
                dots.push(at(0.5));
            }
        }
        let q = points.last().unwrap();
        path.push((952. + 432. * q[0], 305. + 165. * q[1]));
        self.paint.graph(&path, 474., GREEN);
        for (x, y) in dots {
            self.paint.dot(x, y, 2.6, GREEN);
        }
        for [x, y, _] in points {
            let (x, y) = (952. + 432. * x, 305. + 165. * y);
            self.paint.dot(x, y, 4., GREEN);
            self.paint.dot(x, y, 2., GRAPH);
        }
        for (i, (x, w)) in [(950., 58.), (1012., 68.), (1085., 35.)]
            .into_iter()
            .enumerate()
        {
            self.bind(x, 273., w, 22., Action::Curve(i));
        }
        self.bind(950., 300., 437., 175., Action::Curve(3));
    }
}

#[test]
fn paint_edit_and_restore() {
    let model = Arc::new(Model::default());
    let inst = Arc::new(crate::process::Instrument::default());
    model
        .monitor
        .lock()
        .unwrap()
        .instrument
        .set(Arc::downgrade(&inst))
        .ok();
    let mut p = Panel::new(inst.values.clone(), model);
    p.draw();
    p.motion(1168., 305.);
    p.press(false);
    p.motion(1168., 400.);
    assert!(matches!(p.release(), Some(Edit::State)));
    let doc = &p.doc["settings"]["lfos"][0];
    assert_eq!(doc["num_points"], 3);
    assert!((doc["points"][3].as_f64().unwrap() - 95. / 165.).abs() < 0.001);
    p.draw();
    p.motion(956., 281.);
    p.press(false);
    p.press(false);
    p.motion(990., 345.);
    p.press(false);
    p.motion(1160., 355.);
    p.release();
    let points = crate::lfo::points(&p.doc["settings"]["lfos"][0]);
    assert!(points.len() >= 8);
    assert!(points.windows(2).all(|p| p[1][0] >= p[0][0]));
}
