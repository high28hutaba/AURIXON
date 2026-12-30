// SPDX-License-Identifier: GPL-3.0-or-later
//! Editor and hit testing share the same logical coordinate system.
use crate::{
    bridge::Monitor,
    sources::{Sample, Table},
};
use crate::{
    editor::Edit,
    params::{key, named as id, schema, Values},
};
use serde_json::Value;
#[path = "advanced.rs"]
mod advanced;
#[path = "browser.rs"]
mod browser;
#[path = "curve_editor.rs"]
mod curve_editor;
#[path = "fx_editor.rs"]
mod fx_editor;
#[path = "matrix_editor.rs"]
mod matrix_editor;
#[path = "warp_menu.rs"]
mod warp_menu;
use crate::library::Kind;
use browser::{Browser, Pick};
use std::sync::{
    atomic::{AtomicU64, Ordering::*},
    Mutex,
};
use std::{
    collections::HashMap,
    sync::{Arc, OnceLock},
};
use tiny_skia::*;
pub const W: u32 = 1404;
pub const H: u32 = 826;
const BG: u32 = 0x25292b;
const BODY: u32 = 0x4c4f51;
const SIDE: u32 = 0x3d4043;
const PAD: u32 = 0x2c3033;
const GRAPH: u32 = 0x1e2124;
const TEXT: u32 = 0xe2e3e4;
const MUTED: u32 = 0x959799;
const PURPLE: u32 = 0xaa8aff;
const GREEN: u32 = 0x4effdc;
const YELLOW: u32 = 0xffce79;
#[derive(Default)]
pub struct Model {
    pub monitor: Mutex<Arc<Monitor>>,
    revision: AtomicU64,
    doc: Mutex<Arc<Value>>,
}
impl Model {
    pub fn connect(&self, monitor: Arc<Monitor>) {
        *self.monitor.lock().unwrap() = monitor;
        self.revision.fetch_add(1, Release);
    }
    pub fn restore(&self, d: Value) {
        *self.doc.lock().unwrap() = Arc::new(d);
        self.revision.fetch_add(1, Release);
    }
}
const MODULES: [&str; 22] = [
    "osc_1",
    "osc_2",
    "osc_3",
    "osc_4",
    "osc_5",
    "sample",
    "sample_2",
    "sample_3",
    "filter_1",
    "filter_2",
    "filter_3",
    "filter_4",
    "arp_1",
    "chord_1",
    "scale_1",
    "soundfont",
    "soundfont_2",
    "soundfont_3",
    "soundfont_4",
    "soundfont_5",
    "sample_4",
    "sample_5",
];
const ORDER: [usize; 22] = [
    0, 1, 2, 3, 4, 15, 16, 17, 18, 19, 5, 6, 7, 20, 21, 8, 9, 10, 11, 12, 13, 14,
];
fn module_name(i: usize) -> String {
    match i {
        0..=4 => format!("OSC {}", i + 1),
        5..=7 => format!("SMP {}", i - 4),
        20..=21 => format!("SMP {}", i - 16),
        8..=11 => format!("FILTER {}", i - 7),
        15..=19 => format!("SoundFont {}", i - 14),
        _ => MODULES[i].split('_').next().unwrap().to_uppercase(),
    }
}
fn shorten(s: &str, n: usize) -> String {
    if s.chars().count() <= n {
        s.to_string()
    } else {
        format!("{}…", s.chars().take(n - 1).collect::<String>())
    }
}
const SKY: u32 = 0x72baff;
fn color(x: u32) -> Color {
    Color::from_rgba8((x >> 16) as u8, (x >> 8) as u8, x as u8, 255)
}
struct PaintBox {
    colors: HashMap<u32, u32>,
    pix: Pixmap,
    glyphs: HashMap<(char, u8), (fontdue::Metrics, Vec<u8>)>,
}
impl PaintBox {
    fn tint(&self, c: u32) -> u32 {
        self.colors.get(&c).copied().unwrap_or(c)
    }
    fn font(size: u8) -> &'static fontdue::Font {
        static SMALL: OnceLock<fontdue::Font> = OnceLock::new();
        static LARGE: OnceLock<fontdue::Font> = OnceLock::new();
        let (cache, bytes) = if size >= 14 {
            (
                &LARGE,
                include_bytes!("../../../fonts/Lato-Light.ttf").as_slice(),
            )
        } else {
            (
                &SMALL,
                include_bytes!("../../../fonts/Lato-Regular.ttf").as_slice(),
            )
        };
        cache.get_or_init(|| fontdue::Font::from_bytes(bytes, Default::default()).unwrap())
    }
    fn rect(&mut self, x: f32, y: f32, w: f32, h: f32, c: u32) {
        let mut p = Paint::default();
        p.set_color(color(self.tint(c)));
        if let Some(r) = Rect::from_xywh(x, y, w, h) {
            self.pix.fill_rect(r, &p, Transform::identity(), None);
        }
    }
    fn stroke(&mut self, points: impl IntoIterator<Item = (f32, f32)>, width: f32, c: u32) {
        let mut path = PathBuilder::new();
        for (i, (x, y)) in points.into_iter().enumerate() {
            if i == 0 {
                path.move_to(x, y)
            } else {
                path.line_to(x, y)
            }
        }
        let mut paint = Paint::default();
        paint.set_color(color(self.tint(c)));
        if let Some(line) = path.finish() {
            self.pix.stroke_path(
                &line,
                &paint,
                &Stroke {
                    width,
                    line_cap: LineCap::Round,
                    line_join: LineJoin::Round,
                    ..Default::default()
                },
                Transform::identity(),
                None,
            )
        }
    }
    fn label(&mut self, text: &str, x: f32, y: f32, max: f32, size: u8, c: u32, center: bool) {
        let f = Self::font(size);
        let c = self.tint(c);
        let mut width = 0.;
        let mut chars = Vec::new();
        for ch in text.chars() {
            let (m, _) = self
                .glyphs
                .entry((ch, size))
                .or_insert_with(|| f.rasterize(ch, size as f32));
            let advance = m.advance_width.round();
            if width + advance > max {
                break;
            }
            width += advance;
            chars.push(ch);
        }
        let mut left = (x + if center { (max - width) * 0.5 } else { 0. }).round() as i32;
        for ch in chars {
            let (m, mask) = &self.glyphs[&(ch, size)];
            let top = y as i32 - m.ymin - m.height as i32;
            for (i, &a) in mask.iter().enumerate() {
                if a == 0 {
                    continue;
                }
                let dx = left + m.xmin + (i % m.width) as i32;
                let dy = top + (i / m.width) as i32;
                if dx < 0 || dy < 0 || dx >= W as i32 || dy >= H as i32 {
                    continue;
                }
                let off = 4 * (dy as usize * W as usize + dx as usize);
                for k in 0..3 {
                    let dest = &mut self.pix.data_mut()[off + k];
                    *dest = (((*dest as u32) * (255 - a as u32)
                        + ((c >> (16 - 8 * k)) & 255) * a as u32)
                        / 255) as u8;
                }
            }
            left += m.advance_width.round() as i32;
        }
    }
    fn vertical(&mut self, text: &str, mx: usize, my: usize) {
        let (x, y, max, size, c, center) = (0., 11., 94., 11, TEXT, true);
        let f = Self::font(size);
        let c = self.tint(c);
        let mut width = 0.;
        let mut chars = Vec::new();
        for ch in text.chars() {
            let (m, _) = self
                .glyphs
                .entry((ch, size))
                .or_insert_with(|| f.rasterize(ch, size as f32));
            let advance = m.advance_width.round();
            if width + advance > max {
                break;
            }
            width += advance;
            chars.push(ch);
        }
        let mut left = (x + if center { (max - width) * 0.5 } else { 0. }).round() as i32;
        for ch in chars {
            let (m, mask) = &self.glyphs[&(ch, size)];
            let top = y as i32 - m.ymin - m.height as i32;
            for (i, &a) in mask.iter().enumerate() {
                if a == 0 {
                    continue;
                }
                let dx = left + m.xmin + (i % m.width) as i32;
                let dy = top + (i / m.width) as i32;
                let (dx, dy) = (mx as i32 + dy - 7, my as i32 + 47 - dx);
                if dx < 0 || dy < 0 || dx >= W as i32 || dy >= H as i32 {
                    continue;
                }
                let off = 4 * (dy as usize * W as usize + dx as usize);
                for k in 0..3 {
                    let dest = &mut self.pix.data_mut()[off + k];
                    *dest = (((*dest as u32) * (255 - a as u32)
                        + ((c >> (16 - 8 * k)) & 255) * a as u32)
                        / 255) as u8;
                }
            }
            left += m.advance_width.round() as i32;
        }
    }
    fn round(&mut self, x: f32, y: f32, w: f32, h: f32, r: f32, c: u32) {
        let r = r.min(w * 0.5).min(h * 0.5);
        let mut p = PathBuilder::new();
        p.move_to(x + r, y);
        p.line_to(x + w - r, y);
        p.quad_to(x + w, y, x + w, y + r);
        p.line_to(x + w, y + h - r);
        p.quad_to(x + w, y + h, x + w - r, y + h);
        p.line_to(x + r, y + h);
        p.quad_to(x, y + h, x, y + h - r);
        p.line_to(x, y + r);
        p.quad_to(x, y, x + r, y);
        let mut brush = Paint::default();
        brush.set_color(color(self.tint(c)));
        if let Some(p) = p.finish() {
            self.pix
                .fill_path(&p, &brush, FillRule::Winding, Transform::identity(), None);
        }
    }
    fn dot(&mut self, x: f32, y: f32, r: f32, c: u32) {
        if let Some(p) = PathBuilder::from_circle(x, y, r) {
            let mut brush = Paint::default();
            brush.set_color(color(self.tint(c)));
            self.pix
                .fill_path(&p, &brush, FillRule::Winding, Transform::identity(), None)
        }
    }
    fn text(&mut self, s: &str, x: f32, y: f32, w: f32, size: u8, c: u32) {
        self.label(s, x, y, w, size, c, true)
    }
    fn knob(&mut self, x: f32, y: f32, r: f32, n: f32, c: u32, bipolar: bool) {
        self.dot(x, y, r + 2., PAD);
        self.dot(x, y, r, 0x151719);
        self.dot(x, y, r - 2., BG);
        let arc = |u: f32| {
            let t = (0.72 + 1.56 * u) * std::f32::consts::PI;
            (x + (r - 1.) * t.cos(), y + (r - 1.) * t.sin())
        };
        self.stroke((0..=56).map(|j| arc(j as f32 / 56.)), 1., 0x575a5b);
        let start = if bipolar { 0.5 } else { 0. };
        if (n - start).abs() > 0.001 {
            self.stroke(
                (0..=56).map(|j| arc(start + (n - start) * j as f32 / 56.)),
                1.6,
                c,
            )
        }
        let (a, b) = arc(n);
        self.stroke(
            [(x + (a - x) * 0.68, y + (b - y) * 0.68), (a, b)],
            1.4,
            TEXT,
        );
    }
    fn selector(&mut self, x: f32, y: f32, w: f32, s: &str) {
        self.round(x, y, w, 18., 4., PAD);
        for (l, f) in [(x + 7., 1.), (x + w - 7., -1.)] {
            self.stroke(
                [(l + 4. * f, y + 5.), (l, y + 9.), (l + 4. * f, y + 13.)],
                1.6,
                MUTED,
            );
        }
        self.text(s, x + 15., y + 13., w - 30., 11, TEXT);
    }
    fn playback_icon(&mut self, id: usize, x: f32, y: f32, c: u32) {
        let line = |brush: &mut Self, points: &[(f32, f32)]| {
            brush.stroke(points.iter().map(|(a, b)| (x + a, y + b)), 3., c)
        };
        match id {
            0 => {
                for i in 0..4 {
                    self.rect(x - 15. + 8. * i as f32, y - 9., 7., 18., c);
                }
                for i in 0..3 {
                    self.rect(x - 10. + 8. * i as f32, y - 9., 5., 10., PAD);
                }
            }
            1 => {
                for sign in [-1., 1.] {
                    let a = 8. * sign;
                    line(self, &[(-15., a), (-9., a), (6., -a), (14., -a)]);
                    line(self, &[(9., -a - 4.), (14., -a), (9., -a + 4.)]);
                }
            }
            2 => {
                line(
                    self,
                    &[(-13., -2.), (-13., 8.), (13., 8.), (13., -7.), (-3., -7.)],
                );
                line(self, &[(2., -11.), (-3., -7.), (2., -3.)]);
            }
            3 => {
                line(self, &[(-14., 0.), (14., 0.)]);
                for a in [-1., 1.] {
                    line(self, &[(9. * a, -5.), (14. * a, 0.), (9. * a, 5.)]);
                }
            }
            4 => self.stroke(
                (0..=36).map(|i| (x + i as f32 - 18., y - 7. * (i as f32 * 0.31).sin())),
                3.,
                c,
            ),
            _ => {
                self.dot(x, y, 12., c);
                self.dot(x, y, 9., PAD);
                self.dot(x, y, 3., c);
                for a in [-1., 1.] {
                    line(self, &[(15. * a, 0.), (9. * a, 0.)]);
                    line(self, &[(0., 15. * a), (0., 9. * a)]);
                }
            }
        }
    }
    fn graph(&mut self, pts: &[(f32, f32)], bottom: f32, c: u32) {
        if pts.len() < 2 {
            return;
        }
        let mut p = PathBuilder::new();
        p.move_to(pts[0].0, bottom);
        for &(x, y) in pts {
            p.line_to(x, y);
        }
        p.line_to(pts.last().unwrap().0, bottom);
        p.close();
        let mut paint = Paint::default();
        let tint = self.tint(c);
        paint.set_color_rgba8(
            (tint >> 16) as u8,
            (tint >> 8) as u8,
            tint as u8,
            if c == GREEN { 76 } else { 60 },
        );
        if let Some(p) = p.finish() {
            self.pix
                .fill_path(&p, &paint, FillRule::Winding, Transform::identity(), None)
        }
        if c == GREEN {
            for (w, opacity) in [(18., 4), (14., 7), (11., 10), (8., 15), (6., 20), (4., 28)] {
                let mut p = PathBuilder::new();
                p.move_to(pts[0].0, pts[0].1);
                for &(x, y) in &pts[1..] {
                    p.line_to(x, y)
                }
                let mut glow = Paint::default();
                glow.set_color_rgba8((tint >> 16) as u8, (tint >> 8) as u8, tint as u8, opacity);
                if let Some(path) = p.finish() {
                    self.pix.stroke_path(
                        &path,
                        &glow,
                        &Stroke {
                            width: w,
                            ..Default::default()
                        },
                        Transform::identity(),
                        None,
                    )
                }
            }
        }
        self.stroke(pts.iter().copied(), 2.2, c);
    }
}
#[derive(Clone, Copy, PartialEq)]
enum Action {
    Pick(Pick),
    Curve(usize),
    Fx(fx_editor::Operation),
    Map(matrix_editor::Op),
    Warp(warp_menu::Op),
    Tab(usize),
    ParameterList,
    Env(usize),
    Lfo(usize),
    Rand(usize),
    Param(usize),
    Step(usize, i32),
    Program(usize, usize, i32),
    Remove(usize),
    Add,
    Choose(usize),
    Key(i32),
}
pub struct Panel {
    menu: Option<matrix_editor::Menu>,
    warp_popup: Option<(usize, f32)>,
    browser: Browser,
    curve: curve_editor::CurveEditor,
    vals: Arc<Values>,
    model: Arc<Model>,
    monitor: Arc<Monitor>,
    doc: Arc<Value>,
    revision: u64,
    paint: PaintBox,
    watch: Vec<(usize, f64)>,
    hits: Vec<(f32, f32, f32, f32, Action)>,
    mouse: (f32, f32),
    drag: Option<(usize, f32, f64)>,
    dirty: bool,
    tab: usize,
    env: usize,
    lfo: usize,
    random: usize,
    parameter_list: bool,
    first: usize,
    adding: bool,
    pressed: i32,
    wave: HashMap<usize, Table>,
    sample: HashMap<usize, Sample>,
    notes: [u64; 2],
    peaks: [f32; 2],
    scope: [f32; 32],
    random_history: [[[f32; 2]; 80]; 4],
}
impl Panel {
    pub fn accepts(file: &std::path::Path) -> bool {
        Kind::detect(file).is_some()
    }
    pub fn skin(&mut self, data: &[u8]) -> bool {
        let Ok(doc) = crate::skin::read(data) else {
            return false;
        };
        self.paint.colors.clear();
        for (base, name) in [
            (BG, "Background"),
            (BODY, "Body"),
            (SIDE, "Body Heading Background"),
            (PAD, "Text Component Background"),
            (TEXT, "Body Text"),
            (GRAPH, "Widget Background"),
            (MUTED, "Icon Button Off"),
            (PURPLE, "Rotary Arc"),
            (GREEN, "Modulation Meter"),
            (0xe7c2ff, "Power Button On"),
        ] {
            if let Some(rgb) = doc[name]
                .as_str()
                .and_then(|s| u32::from_str_radix(s, 16).ok())
            {
                self.paint.colors.insert(base, rgb & 0xffffff);
            }
        }
        self.dirty = true;
        true
    }
    pub fn new(vals: Arc<Values>, model: Arc<Model>) -> Self {
        let monitor = model.monitor.lock().unwrap().clone();
        Self {
            vals,
            menu: None,
            warp_popup: None,
            browser: Browser::default(),
            curve: Default::default(),
            model,
            monitor,
            doc: Default::default(),
            revision: u64::MAX,
            paint: PaintBox {
                colors: HashMap::new(),
                pix: Pixmap::new(W, H).unwrap(),
                glyphs: HashMap::new(),
            },
            watch: vec![],
            hits: vec![],
            mouse: (0., 0.),
            drag: None,
            dirty: true,
            tab: 0,
            env: 1,
            lfo: 1,
            random: 1,
            parameter_list: false,
            first: 0,
            adding: false,
            pressed: 0,
            wave: HashMap::new(),
            sample: HashMap::new(),
            notes: [0; 2],
            peaks: [0.; 2],
            scope: [0.; 32],
            random_history: [[[0.5; 2]; 80]; 4],
        }
    }
    fn value(&mut self, i: usize) -> f32 {
        let n = self.vals.normalized(i);
        self.watch.push((i, n));
        n as f32
    }
    fn get(&mut self, name: &str) -> f32 {
        id(name).map_or(0., |i| {
            let n = self.value(i);
            schema()[i].plain(n as f64) as f32
        })
    }
    fn bind(&mut self, x: f32, y: f32, w: f32, h: f32, a: Action) {
        self.hits.push((x, y, w, h, a))
    }
    fn hit(&self) -> Option<Action> {
        let (x, y) = self.mouse;
        self.hits
            .iter()
            .rev()
            .find(|&&(a, b, w, h, _)| x >= a && x < a + w && y >= b && y < b + h)
            .map(|r| r.4)
    }
    fn mask(&mut self) -> u32 {
        let mut mask = (self.get("voice_rack_slots") as i32).max(0) as u32;
        if self.vals.get(key("voice_rack_slots")) < 0. {
            mask = 1;
        }
        mask |= (self.get("voice_extra_sampler_slots") as u32) << 20;
        for (i, &s) in MODULES.iter().enumerate() {
            if self.get(&format!("{s}_on")) >= 0.5
                || i >= 15 && i < 20 && self.get(&format!("{s}_present")) >= 0.5
            {
                mask |= 1 << i
            }
        }
        mask
    }
    fn set(&self, name: &str, x: f64, edits: &mut Vec<Edit>) {
        if let Some(i) = id(name) {
            let v = schema()[i].norm(x);
            self.vals.set(i, v);
            edits.extend([Edit::Begin(i), Edit::Set(i, v), Edit::End(i)]);
        }
    }
    fn toggle(&mut self, i: usize, on: bool, edits: &mut Vec<Edit>) {
        let mut bits = self.mask();
        if on {
            bits |= 1 << i
        } else {
            bits &= !(1 << i)
        }
        let s = MODULES[i];
        let x = if on { 1. } else { 0. };
        if i < 15 {
            self.set("voice_rack_slots", (bits & 32767) as f64, edits)
        } else if i < 20 {
            self.set(&format!("{s}_present"), x, edits)
        } else {
            self.set("voice_extra_sampler_slots", (bits >> 20) as f64, edits)
        }
        if on && matches!(i, 12 | 13) {
            self.set(if i == 12 { "chord_1_on" } else { "arp_1_on" }, 0., edits)
        }
        self.set(&format!("{s}_on"), x, edits);
        self.first = if on {
            ORDER
                .iter()
                .filter(|&&j| bits & (1 << j) != 0)
                .position(|j| *j == i)
                .unwrap_or(0)
                .saturating_sub(3)
        } else {
            0
        };
        self.adding = false;
    }
    pub fn changed(&self) -> bool {
        self.dirty
            || self.model.revision.load(Acquire) != self.revision
            || self
                .watch
                .iter()
                .any(|&(i, v)| self.vals.normalized(i) != v)
            || (0..2).any(|i| {
                self.monitor.notes[i].load(Relaxed) != self.notes[i]
                    || self.monitor.peaks[i].load(Relaxed) != 0
                    || self.peaks[i] > 0.
            })
    }
    pub fn scroll(&mut self, y: f32) {
        if self.warp_popup.is_some() || self.menu.is_some() {
            return;
        }
        if self.browser.visible() {
            self.browser.scroll(self.mouse.0, y);
            self.dirty = true;
            return;
        }
        if self.adding {
            return;
        }
        let delta = if y > 0. {
            -1
        } else if y < 0. {
            1
        } else {
            return;
        };
        if self.mouse.0 > 876. {
            if self.mouse.1 < 265. {
                self.env = self.env.saturating_add_signed(delta).clamp(1, 6)
            } else if self.mouse.1 < 552. {
                self.lfo = self.lfo.saturating_add_signed(delta).clamp(1, 8)
            } else if self.mouse.0 < 1116. && self.mouse.1 < 700. {
                self.random = self.random.saturating_add_signed(delta).clamp(1, 4)
            }
        } else {
            self.first = self.first.saturating_add_signed(delta)
        }
        self.dirty = true;
    }
    pub fn release(&mut self) -> Option<Edit> {
        if self.pressed != 0 {
            self.pressed = 0;
            self.monitor.key.store(0, Release);
            self.dirty = true
        }
        self.finish_curve()
            .or_else(|| self.drag.take().map(|(i, _, _)| Edit::End(i)))
    }
    pub fn motion(&mut self, x: f32, y: f32) -> Vec<Edit> {
        let old = self.hit();
        self.mouse = (x, y);
        if self.move_curve() {
            self.dirty = true;
            return vec![];
        }
        if self.warp_popup.is_some() || self.menu.is_some() || self.adding || self.browser.visible()
        {
            self.dirty |= old != self.hit();
        }
        if self.pressed != 0 {
            if let Some(Action::Key(k)) = self.hit() {
                self.pressed = k + 1;
                self.monitor.key.store(k + 1, Release);
                self.dirty = true;
            }
        }
        if let Some((i, start, n)) = self.drag {
            let p = &schema()[i];
            let pos = if p.name == "volume" { -x } else { y };
            let v = (n + (start - pos) as f64 / if p.name == "volume" { 224. } else { 145. })
                .clamp(0., 1.);
            let v = if p.steps > 0 { p.norm(p.plain(v)) } else { v };
            if self.vals.normalized(i) != v {
                self.vals.set(i, v);
                return vec![Edit::Set(i, v)];
            }
        }
        vec![]
    }
    pub fn press(&mut self, right: bool) -> Vec<Edit> {
        let mut edits: Vec<_> = self.release().into_iter().collect();
        self.dirty = true;
        match self.hit() {
            Some(Action::Pick(p)) => self.pick(p),
            Some(Action::Curve(i)) => edits.extend(self.curve_tool(i, right)),
            Some(Action::ParameterList) => {
                self.first = 0;
                self.parameter_list = !self.parameter_list;
            }
            Some(Action::Tab(i)) => {
                self.tab = i;
                self.first = 0
            }
            Some(Action::Env(i)) => self.env = i,
            Some(Action::Lfo(i)) => self.lfo = i,
            Some(Action::Rand(i)) => self.random = i,
            Some(Action::Warp(op)) => self.change_warp(op, &mut edits),
            Some(Action::Map(op)) => self.map_edit(op, &mut edits),
            Some(Action::Fx(op)) => self.edit_fx(op, &mut edits),
            Some(Action::Add) => self.adding = true,
            Some(Action::Choose(i)) => self.toggle(i, true, &mut edits),
            Some(Action::Remove(i)) if right => self.toggle(i, false, &mut edits),
            Some(Action::Key(k)) => {
                self.pressed = k + 1;
                self.monitor.key.store(k + 1, Release);
            }
            Some(Action::Program(slot, i, step)) => {
                let next = self
                    .monitor
                    .instrument
                    .get()
                    .and_then(|p| p.upgrade())
                    .and_then(|inst| {
                        inst.banks.lock().ok()?[slot]
                            .as_ref()?
                            .next(self.vals.get(i) as usize, step)
                    });
                if let Some(n) = next {
                    self.set(schema()[i].name, n as f64, &mut edits);
                }
            }
            Some(Action::Step(i, step)) => {
                let p = &schema()[i];
                let max = p.plain(1.) as i32;
                let min = p.plain(0.) as i32;
                let n =
                    (self.vals.get(i) as i32 + step - min).rem_euclid((max - min + 1).max(1)) + min;
                self.set(p.name, n as f64, &mut edits);
            }
            Some(Action::Param(i)) => {
                let p = &schema()[i];
                let n = self.vals.normalized(i);
                edits.push(Edit::Begin(i));
                if right || p.steps == 1 {
                    let v = if right {
                        p.default
                    } else if n < 0.5 {
                        1.
                    } else {
                        0.
                    };
                    self.vals.set(i, v);
                    edits.extend([Edit::Set(i, v), Edit::End(i)]);
                } else {
                    self.drag = Some((
                        i,
                        if p.name == "volume" {
                            -self.mouse.0
                        } else {
                            self.mouse.1
                        },
                        n,
                    ))
                }
            }
            _ => self.adding = false,
        }
        edits
    }
    fn dial(&mut self, name: &str, x: f32, y: f32, r: f32, label: &str, width: f32, c: u32) {
        let Some(i) = id(name) else { return };
        let v = self.value(i);
        self.paint.knob(x, y, r, v, c, schema()[i].plain(0.) < 0.);
        if !label.is_empty() {
            self.paint
                .round(x - width / 2., y + r + 3., width, 18., 9., SIDE);
            self.paint
                .text(label, x - width / 2., y + r + 16., width, 10, TEXT);
        }
        self.bind(
            x - width / 2.,
            y - r - 3.,
            width,
            r * 2. + 5.,
            Action::Param(i),
        );
    }
    fn selector(&mut self, name: &str, x: f32, y: f32, w: f32) {
        let Some(i) = id(name) else { return };
        let n = self.value(i);
        let s = schema()[i].text(n as f64);
        self.paint.selector(
            x,
            y,
            w,
            &if s == "None" {
                "---".into()
            } else {
                s.to_uppercase()
            },
        );
        self.bind(x, y, w, 18., Action::Param(i));
        for (l, d) in [(x, -1), (x + w - 21., 1)] {
            self.bind(l, y, 21., 18., Action::Step(i, d));
        }
    }
    fn number(&mut self, name: &str, x: f32, y: f32, w: f32, unit: &str) {
        let Some(i) = id(name) else { return };
        let n = self.value(i);
        let v = schema()[i].plain(n as f64);
        let display = if name.ends_with("_unison_detune") {
            format!("{:.0}%", v * v)
        } else if name.ends_with("_phase") && unit.is_empty() {
            format!("{:.0}", v * 360.)
        } else {
            match unit {
                "%" => format!("{:.0}%", v * 100.),
                "choice" => schema()[i].text(n as f64),
                _ => format!("{v:.0}{unit}"),
            }
        };
        self.paint.text(&display, x, y, w, 14, TEXT);
        self.bind(x, y - 20., w, 31., Action::Param(i));
    }
    fn header(&mut self) {
        for (x, w, pick) in [
            (497., 29., Pick::Open(Kind::Preset, -1)),
            (526., 347., Pick::Open(Kind::Preset, 0)),
            (873., 29., Pick::Open(Kind::Preset, 1)),
            (906., 29., Pick::Save),
            (936., 32., Pick::Menu),
        ] {
            self.bind(x, 7., w, 36., Action::Pick(pick));
        }

        let b = &mut self.paint;
        let mut tab_hits = vec![];
        for (i, (title, x, w)) in [
            ("VOICE", 12., 103.),
            ("EFFECTS", 115., 103.),
            ("MATRIX", 218., 103.),
            ("ADVANCE", 321., 110.),
        ]
        .iter()
        .copied()
        .enumerate()
        {
            if self.tab == i {
                b.rect(x, 3., w, 3., PURPLE);
            }
            b.text(
                title,
                x,
                34.,
                w,
                19,
                if self.tab == i { PURPLE } else { TEXT },
            );
            tab_hits.push((x, 2., w, 47., Action::Tab(i)));
        }
        self.hits.extend(tab_hits);
        b.text("LEGACY", 432., 31., 56., 11, TEXT);
        b.round(497., 12., 405., 30., 13., PAD);
        b.text(
            self.doc["preset_name"].as_str().unwrap_or("Init Preset"),
            522.,
            34.,
            355.,
            19,
            TEXT,
        );
        for (x, s) in [(507., 1.), (891., -1.)] {
            b.stroke([(x + s * 8., 22.), (x, 27.), (x + s * 8., 32.)], 1.5, MUTED);
        }
        b.stroke(
            [(915., 28.), (915., 34.), (931., 34.), (931., 28.)],
            1.,
            MUTED,
        );
        b.stroke([(923., 20.), (923., 30.)], 1., MUTED);
        b.stroke([(919., 26.), (923., 30.), (927., 26.)], 1., MUTED);
        for y in [22., 27., 32.] {
            b.rect(941., y, 16., 1., MUTED);
        }
        for i in 0..2 {
            let y = 15. + i as f32 * 6.;
            b.rect(988., y, 224., 5., 0x17191a);
            let a = self.peaks[i]
                .max(f32::from_bits(self.monitor.peaks[i].swap(0, Relaxed)))
                .clamp(0., 2.);
            if a > 0.001 {
                b.rect(
                    988.,
                    y,
                    224. * (1. + a.log10() / 3.).clamp(0., 1.),
                    5.,
                    GREEN,
                );
            }
            self.peaks[i] = if a < 0.002 { 0. } else { a * 0.84 };
        }
        for j in 0..9 {
            b.rect(988. + j as f32 * 28., 31., 1., 3., MUTED);
        }
        b.round(1225., 7., 165., 40., 9., 0x171819);
        self.scope = std::array::from_fn(|i| {
            f32::from_bits(self.monitor.trace[i].load(Relaxed)).clamp(-1., 1.)
        });
        b.stroke(
            self.scope
                .iter()
                .enumerate()
                .map(|(i, v)| (1225. + i as f32 * 5.3, 27. - 18. * v)),
            1.2,
            0x8467a7,
        );
        let i = key("volume");
        let x = 988. + 224. * self.value(i);
        self.paint
            .stroke([(x - 3., 38.), (x, 35.), (x + 3., 38.)], 1.6, TEXT);
        self.bind(982., 10., 235., 32., Action::Param(i));
    }
    fn macros(&mut self) {
        for j in 0..9 {
            let y = 51. + 72. * j as f32;
            self.paint.round(12., y + 1., 79., 69., 4., GRAPH);
            self.paint.round(12., y, 79., 68., 4., BODY);
            self.paint.round(98., y, 55., 68., 4., PAD);
            if j > 0 {
                self.paint
                    .stroke([(142., y + 62.), (148., y + 56.)], 4., 0x505456)
            }
            let title = if j == 0 {
                "ALL".to_string()
            } else {
                format!("MACRO {j}")
            };
            self.paint.text(&title, 12., y + 59., 79., 10, TEXT);
            let n = if j == 0 {
                "macro_all".to_string()
            } else {
                format!("macro_control_{j}")
            };
            self.dial(&n, 51., y + 26., 14., "", 63., PURPLE);
        }
        self.paint.round(12., 749., 141., 70., 4., BODY);
        for (x, name, title) in [(47., "pitch_wheel", "PITCH"), (118., "mod_wheel", "MOD")] {
            self.paint.round(x - 24., 700., 48., 47., 3., 0x202427);
            self.paint.text(title, x - 24., 711., 48., 10, TEXT);
            let i = key(name);
            let n = self.value(i);
            self.paint.round(x - 12., 753., 24., 61., 5., PAD);
            for j in 0..7 {
                self.paint.round(
                    x - 10.,
                    755. + 8. * j as f32,
                    20.,
                    9.,
                    3.,
                    if j % 2 == 0 { MUTED } else { 0x7b7c7e },
                );
            }
            self.paint
                .round(x - 10., 805. - 50. * n, 20., 8., 3., 0xd8c7ff);
            self.bind(x - 28., 748., 56., 69., Action::Param(i));
        }
    }
    fn channel(&mut self, i: usize, y: f32) {
        let pre = MODULES[i];
        let p = |s: &str| format!("{pre}_{s}");
        let osc = i < 5;
        let sf = (15..20).contains(&i);
        let on = id(&p("on")).unwrap();
        let active = self.value(on) > 0.5;
        self.paint.round(163., y + 1., 692., 138., 4., 0x151719);
        self.paint
            .round(163., y, 692., 137., 4., if active { BODY } else { SIDE });
        self.paint.round(163., y, 32., 137., 4., SIDE);
        if active {
            let mut brush = Paint::default();
            let center = Point::from_xy(179., y + 16.);
            let c = self.paint.tint(PURPLE);
            let shade = |a| Color::from_rgba8((c >> 16) as u8, (c >> 8) as u8, c as u8, a);
            if let Some(shader) = RadialGradient::new(
                center,
                center,
                16.,
                vec![
                    GradientStop::new(0., shade(240)),
                    GradientStop::new(0.43, shade(155)),
                    GradientStop::new(0.68, shade(46)),
                    GradientStop::new(1., shade(0)),
                ],
                SpreadMode::Pad,
                Transform::identity(),
            ) {
                brush.shader = shader;
                self.paint.pix.fill_rect(
                    Rect::from_xywh(163., y, 32., 32.).unwrap(),
                    &brush,
                    Transform::identity(),
                    None,
                );
            }
        }
        self.paint
            .dot(179., y + 16., 7., if active { 0xe7c2ff } else { BODY });
        self.bind(163., y, 32., 33., Action::Param(on));
        let title = module_name(i);
        self.paint.vertical(&title, 179, y as usize + 78);
        self.bind(163., y + 33., 32., 104., Action::Remove(i));
        self.paint
            .round(200., y + 4., 121., if osc { 39. } else { 107. }, 4., PAD);
        self.paint.round(238., y + 4., 44., 19., 5., SIDE);
        self.paint.text("PITCH", 238., y + 17., 44., 10, TEXT);
        let py = y + if osc { 29. } else { 65. };
        self.number(&p("transpose"), 201., py, 37., "");
        self.number(&p("tune"), 282., py, 37., "");
        for j in 0..12 {
            let black = matches!(j, 1 | 3 | 6 | 8 | 10);
            let a = [0, 0, 1, 1, 2, 3, 3, 4, 4, 5, 5, 6][j] as f32;
            self.paint.dot(
                243. + a * 5.5 + if black { 2.75 } else { 0. },
                py + if black { 2. } else { 7. },
                2.3,
                0x494d50,
            );
        }
        self.selector(&p("destination"), 200., y + 114., 121.);
        let index = if i >= 20 {
            i - 17
        } else if sf {
            i - 15
        } else {
            i.saturating_sub(5)
        };
        let s = &self.doc["settings"];
        let d = if osc {
            &s["wavetables"][i]
        } else if sf {
            if index == 0 {
                &s["soundfont"]
            } else {
                &s["additional_soundfonts"][index - 1]
            }
        } else if index == 0 {
            &s["sample"]
        } else {
            &s["additional_samples"][index - 1]
        };
        let mut title = d["name"]
            .as_str()
            .or_else(|| {
                d["path"]
                    .as_str()
                    .and_then(|s| s.rsplit(['/', '\\']).next())
            })
            .unwrap_or(if osc {
                "Init"
            } else if sf {
                "SoundFont"
            } else {
                "Sample"
            })
            .to_owned();
        let mut points = vec![];
        if osc {
            let t = self
                .wave
                .entry(i)
                .or_insert_with(|| Table::load(d, &mut realfft::RealFftPlanner::new()));
            let pos = self.vals.get(key(&p("wave_frame")));
            t.morph(
                self.vals.get(key(&p("spectral_morph_type"))) as i32,
                self.vals.get(key(&p("spectral_morph_amount"))),
                self.vals.get(key(&p("random_amplitude_pattern"))) as u32,
            );
            for j in 0..267 {
                points.push((
                    326. + j as f32,
                    y + 70.
                        - t.sample(pos, (j as f32 / 266. + 0.5).fract(), 0)
                            .clamp(-1., 1.)
                            * 29.,
                ));
            }
        } else if sf {
            let preview = self
                .monitor
                .instrument
                .get()
                .and_then(|a| a.upgrade())
                .and_then(|inst| inst.banks.lock().ok()?[index].clone());
            if let Some(preview) = preview {
                let program = key(&p("program"));
                self.value(program);
                let fixed = self.vals.get(key(&p("fixed_key"))) as i32;
                let region = (self.monitor.head_count[5 + index].load(Acquire) > 0)
                    .then(|| self.monitor.regions[index].load(Relaxed) as usize);
                if let Some(name) = preview.shape(
                    self.vals.get(program) as usize,
                    region,
                    if fixed >= 0 { fixed } else { 60 },
                    &mut points,
                    y,
                ) {
                    title = name
                }
            }
        } else {
            let sample = self.sample.entry(i).or_insert_with(|| Sample::load(d));
            for j in 0..267 {
                let s = sample.preview(j as f32 / 266.);
                points.push((326. + j as f32, y + 70. - s.clamp(-1., 1.) * 33.));
            }
        }
        self.paint.round(326., y + 4., 266., 128., 7., GRAPH);
        self.paint
            .text(&shorten(&title, 31), 343., y + 22., 232., 14, TEXT);
        for (x, z) in [(334., 1.), (584., -1.)] {
            self.paint.stroke(
                [(x + z * 6., y + 12.), (x, y + 16.), (x + z * 6., y + 20.)],
                1.2,
                MUTED,
            );
        }
        let kind = if sf {
            Kind::Font(index)
        } else if osc {
            Kind::Table(index)
        } else {
            Kind::Sample(index)
        };
        self.bind(350., y + 4., 216., 25., Action::Pick(Pick::Open(kind, 0)));
        if !sf {
            self.bind(326., y + 4., 24., 25., Action::Pick(Pick::Open(kind, -1)));
            self.bind(567., y + 4., 24., 25., Action::Pick(Pick::Open(kind, 1)));
        }
        if sf {
            if let Some(k) = id(&p("program")) {
                self.bind(326., y + 4., 24., 24., Action::Program(index, k, -1));
                self.bind(567., y + 4., 24., 24., Action::Program(index, k, 1));
            }
        }
        if !points.is_empty() {
            self.paint.graph(&points, y + 70., PURPLE);
        }
        if !osc && active {
            let source = index + if sf { 5 } else { 0 };
            let count = self.monitor.head_count[source].load(Acquire) as usize;
            for marker in self.monitor.heads[source].iter().take(count) {
                let x = 326. + 265. * f32::from_bits(marker.load(Relaxed));
                self.paint.rect(x, y + 31., 1.4, 78., TEXT);
            }
        }
        if osc {
            self.paint.text("2D", 329., y + 122., 27., 14, TEXT);
            self.paint.text("CAP", 373., y + 122., 40., 13, TEXT);
            self.paint
                .stroke([(571., y + 123.), (582., y + 112.)], 4., MUTED);
            self.dial(&p("level"), 229., y + 69., 18., "LEVEL", 58., PURPLE);
            self.dial(&p("pan"), 292., y + 69., 18., "PAN", 58., PURPLE);
            let z = key(&p("wave_frame"));
            let n = self.value(z);
            self.paint.rect(596., y + 5., 3., 126., PAD);
            self.paint.rect(596., y + 120. - 112. * n, 3., 12., TEXT);
            self.bind(587., y + 3., 19., 130., Action::Param(z));
            for (x, title) in [(603., "UNISON"), (729., "PHASE")] {
                self.paint.round(x, y + 4., 121., 39., 4., PAD);
                self.paint.round(x + 37., y + 4., 47., 19., 4., SIDE);
                self.paint.text(title, x + 37., y + 17., 47., 10, TEXT);
            }
            self.number(&p("unison_voices"), 605., y + 29., 36., "v");
            self.number(&p("unison_detune"), 679., y + 29., 45., "%");
            self.number(&p("phase"), 729., y + 29., 42., "");
            self.number(&p("random_phase"), 802., y + 29., 48., "%");
            self.dial(
                &p("spectral_morph_amount"),
                663.,
                y + 81.,
                28.,
                "",
                105.,
                PURPLE,
            );
            self.dial(
                &p("distortion_amount"),
                789.,
                y + 81.,
                28.,
                "",
                105.,
                PURPLE,
            );
            self.selector(&p("spectral_morph_type"), 603., y + 114., 121.);
            self.warp_selector(i, y + 114.);
        } else {
            self.paint.text("POSITION", 326., y + 125., 55., 10, TEXT);
            if let Some(k) = id(&p("position")) {
                let n = self.value(k);
                self.paint.rect(385., y + 119., 198., 4., BODY);
                self.paint.rect(385. + 190. * n, y + 117., 9., 8., TEXT);
                self.bind(380., y + 108., 210., 27., Action::Param(k));
            }
            self.dial(&p("level"), 624., y + 61., 18., "LEVEL", 54., PURPLE);
            self.dial(&p("pan"), 683., y + 61., 18., "PAN", 54., PURPLE);
            self.paint.round(721., y + 4., 128., 128., 5., PAD);
            let fixed = sf && self.vals.get(key(&p("fixed_key"))) >= 0.;
            for (j, k) in [
                "keytrack",
                "random_phase",
                "loop",
                "bounce",
                "formant",
                if sf { "fixed_key" } else { "auto_root" },
            ]
            .into_iter()
            .enumerate()
            {
                if let Some(q) = id(&p(k)) {
                    let n = self.value(q);
                    let x = 724. + (j % 2) as f32 * 62.;
                    let row = y + 7. + (j / 2) as f32 * 41.;
                    let blocked = sf && !fixed && (j == 0 || j == 4);
                    let active = if sf && j == 5 { fixed } else { n > 0.5 };
                    self.paint.playback_icon(
                        j,
                        x + 29.,
                        row + 20.,
                        if blocked {
                            0xbd5058
                        } else if active {
                            PURPLE
                        } else {
                            MUTED
                        },
                    );
                    if !blocked {
                        self.bind(x, row, 58., 39., Action::Param(q));
                    }
                }
            }
        }
    }
    fn modulation(&mut self) {
        for (x, w, step) in [(1123., 26., -1), (1149., 210., 0), (1359., 28., 1)] {
            self.bind(
                x,
                273.,
                w,
                22.,
                Action::Pick(Pick::Open(Kind::Lfo(self.lfo - 1), step)),
            );
        }

        for (y, h, count, sel, label) in [
            (51., 213., 3, self.env, "ENV"),
            (268., 284., 4, self.lfo, "LFO"),
            (556., 143., 2, self.random, "RAND"),
        ] {
            let w = if label == "RAND" { 239. } else { 515. };
            self.paint.round(877., y, w, h, 4., BODY);
            let start = (sel - 1) / count * count;
            for i in 0..count {
                let row = y + 71. * i as f32;
                let index = start + i + 1;
                if sel != index {
                    self.paint.round(877., row, 68., 70., 4., PAD);
                }
                self.paint.rect(879., row, 3., 70., GRAPH);
                self.paint
                    .text(&format!("{label} {index}"), 880., row + 14., 66., 11, TEXT);
                self.bind(
                    877.,
                    row,
                    68.,
                    70.,
                    match label {
                        "ENV" => Action::Env(index),
                        "LFO" => Action::Lfo(index),
                        _ => Action::Rand(index),
                    },
                );
            }
        }
        self.paint.round(950., 56., 437., 137., 8., GRAPH);
        for j in 1..8 {
            self.paint.rect(950. + 54.6 * j as f32, 56., 1., 137., PAD);
        }
        let names = ["delay", "attack", "hold", "decay", "sustain", "release"];
        let [delay, a, h, d, s, r] = names.map(|n| self.get(&format!("env_{}_{n}", self.env)));
        let t = [delay, a, h, d, r].map(|v| v.powi(4));
        let scale = 424. / (t.iter().sum::<f32>() + 1.).max(4.);
        let x = 954. + t[0] * scale;
        let u = x + t[1] * scale;
        let z = u + t[2] * scale;
        let sustain = 190. - 130. * s;
        let q = z + t[3] * scale;
        let end = q + t[4] * scale;
        let pts = [
            (954., 190.),
            (x, 190.),
            (u, 60.),
            (z, 60.),
            (q, sustain),
            (end, 190.),
        ];
        self.paint.graph(&pts, 190., GREEN);
        for &(x, y) in &pts[1..6] {
            self.paint.dot(x, y, 4., GREEN);
            self.paint.dot(x, y, 2., GRAPH);
        }
        for (j, k) in names.iter().enumerate() {
            self.dial(
                &format!("env_{}_{k}", self.env),
                984. + 72.8 * j as f32,
                219.,
                18.,
                &k.to_uppercase(),
                69.,
                GREEN,
            );
        }
        self.plot_curve();
        self.paint.rect(950., 479., 437., 3., GRAPH);
        for (i, k) in ["smooth_time", "delay_time", "stereo"].iter().enumerate() {
            self.dial(
                &format!("lfo_{}_{k}", self.lfo),
                1159. + 94.5 * i as f32,
                506.,
                17.,
                ["SMOOTH", "DELAY", "STEREO"][i],
                88.,
                GREEN,
            );
        }
        for (y, prefix, num, k1, k2) in [
            (486., "lfo", self.lfo, "sync_type", "MODE"),
            (633., "random", self.random, "style", "STYLE"),
        ] {
            for x in [950., 1033.] {
                self.paint.round(x, y, 78., 61., 5., SIDE);
                self.paint.round(x, y, 78., 43., 5., PAD);
            }
            self.number(
                &format!("{prefix}_{num}_{k1}"),
                950.,
                y + 27.,
                78.,
                "choice",
            );
            self.paint.text(k2, 950., y + 56., 78., 10, TEXT);
            let sync = key(&format!("{prefix}_{num}_sync"));
            let mode = schema()[sync].plain(self.value(sync) as f64) as usize;
            let field = match mode {
                0 => "frequency",
                4 => "keytrack_transpose",
                _ => "tempo",
            };
            self.number(
                &format!("{prefix}_{num}_{field}"),
                1033.,
                y + 27.,
                78.,
                "choice",
            );
            let title = ["SECONDS", "TEMPO", "DOTTED", "TRIPLET", "KEYTRACK"][mode.min(4)];
            self.paint.text(title, 1033., y + 56., 78., 10, TEXT);
            self.bind(1033., y + 43., 78., 18., Action::Step(sync, 1));
        }
        for (j, label) in ["SYNC", "STEREO"].iter().enumerate() {
            let x = 950. + 83. * j as f32;
            let i = key(&format!(
                "random_{}_{}",
                self.random,
                if j == 0 { "sync_type" } else { "stereo" }
            ));
            let n = self.value(i);
            self.paint.round(x, 561., 78., 19., 3., PAD);
            self.paint.text(
                label,
                x,
                575.,
                78.,
                11,
                if n >= 0.5 { GREEN } else { MUTED },
            );
            self.bind(x, 561., 78., 19., Action::Param(i));
        }
        self.paint.round(950., 586., 161., 42., 7., GRAPH);
        self.paint.rect(950., 607., 161., 1., BODY);
        for (series, latest) in self.random_history.iter_mut().zip(&self.monitor.random) {
            series.rotate_left(1);
            series[79] = std::array::from_fn(|ch| {
                let n = latest[ch].load(Relaxed);
                if n == 0 {
                    0.5
                } else {
                    f32::from_bits(n) - 1.
                }
            });
        }
        let series = &self.random_history[self.random - 1];
        for ch in (0..2).rev() {
            self.paint.stroke(
                series
                    .iter()
                    .enumerate()
                    .map(|(i, v)| (952. + i as f32 * 1.98, 625. - v[ch] * 36.)),
                1.25,
                if ch == 0 { GREEN } else { PURPLE },
            );
        }
        for (j, title) in [
            "NOTE", "VELOCITY", "LIFT", "OCT NOTE", "PRESSURE", "SLIDE", "STEREO", "RAND",
        ]
        .iter()
        .enumerate()
        {
            let x = 1121. + 68. * (j % 4) as f32;
            let y = 556. + 72. * (j / 4) as f32;
            self.paint.round(x, y, 67., 71., 3., PAD);
            self.paint.text(title, x, y + 14., 67., 11, TEXT);
        }
        self.paint.round(877., 703., 239., 71., 4., BODY);
        self.paint.round(1121., 703., 271., 71., 4., BODY);
        for (x, name, label) in [
            (882., "polyphony", "VOICES"),
            (950., "pitch_bend_range", "BEND"),
        ] {
            self.paint.round(x, 708., 63., 61., 5., SIDE);
            self.paint.round(x, 708., 63., 43., 4., PAD);
            self.number(name, x, 735., 63., "");
            self.paint.text(label, x, 764., 63., 10, TEXT);
        }
        for (x, name, label) in [
            (1039., "velocity_track", "VEL TRK"),
            (1087., "stereo_routing", "SPREAD"),
            (1153., "portamento_time", "GLIDE"),
            (1211., "portamento_slope", "SLOPE"),
        ] {
            self.dial(name, x, 729., 17., label, 47., PURPLE);
        }
        for (j, (k, label)) in [
            ("portamento_force", "ALWAYS GLIDE"),
            ("portamento_scale", "OCTAVE SCALE"),
            ("legato", "LEGATO"),
        ]
        .iter()
        .enumerate()
        {
            let y = 708. + 21. * j as f32;
            let i = key(k);
            let n = self.value(i);
            self.paint.round(1244., y, 143., 19., 3., PAD);
            self.paint.text(
                label,
                1244.,
                y + 14.,
                143.,
                11,
                if n > 0.5 { PURPLE } else { MUTED },
            );
            self.bind(1244., y, 143., 19., Action::Param(i));
        }
    }
    fn keyboard(&mut self) {
        self.paint.round(153., 783., 1239., 36., 5., BODY);
        self.notes = std::array::from_fn(|i| self.monitor.notes[i].load(Relaxed));
        for black in [false, true] {
            let mut white = 0;
            for i in 0..128 {
                let is_black = matches!(i % 12, 1 | 3 | 6 | 8 | 10);
                let x = 153. + white as f32 * 16.52;
                if !is_black {
                    white += 1;
                }
                if is_black != black {
                    continue;
                }
                let (x, w, h) = if black {
                    (x - 5., 10., 24.)
                } else {
                    (x, 16.52, 36.)
                };
                let c = if self.pressed == i + 1 {
                    SKY
                } else if self.notes[i as usize / 64] & (1 << (i % 64)) != 0 {
                    GREEN
                } else if black {
                    BG
                } else {
                    BODY
                };
                self.paint
                    .round(x, 784., w - 0.6, h - 1., if black { 2. } else { 0.5 }, c);
                if !black {
                    self.paint.rect(x, 784., 0.8, 35., PAD);
                }
                self.bind(x, 784., w, h, Action::Key(i));
            }
        }
    }
    fn card(&mut self, prefix: &str, title: &str, y: f32, x: f32, w: f32, c: u32) {
        self.paint.round(x, y, w, 136., 5., BODY);
        self.paint.round(x, y, 32., 136., 5., SIDE);
        self.paint.vertical(title, x as usize + 16, y as usize + 77);
        if let Some(i) = id(&format!("{prefix}_on")) {
            let n = self.value(i);
            self.paint
                .dot(x + 16., y + 16., 7., if n > 0.5 { c } else { PAD });
            self.bind(x, y, 32., 33., Action::Param(i));
        }
        let prefix = format!("{prefix}_");
        let ids: Vec<_> = schema()
            .iter()
            .enumerate()
            .filter(|(_, p)| {
                p.name.strip_prefix(&prefix).is_some_and(|n| {
                    n != "on" && !n.chars().next().is_some_and(|c| c.is_ascii_digit())
                })
            })
            .map(|(i, _)| i)
            .take(12)
            .collect();
        let column = (w - 39.) / 6.;
        for (k, i) in ids.into_iter().enumerate() {
            let name = schema()[i].name;
            let label = shorten(&name[prefix.len()..].replace('_', " ").to_uppercase(), 13);
            self.dial(
                name,
                x + 36. + column * ((k % 6) as f32 + 0.5),
                y + 28. + 66. * (k / 6) as f32,
                17.,
                &label,
                column - 4.,
                c,
            );
        }
    }
    fn voice(&mut self) {
        let mask = self.mask();
        self.paint.round(163., 51., 692., 68., 3., PURPLE);
        self.paint
            .text("+ ADD MODULE", 163., 96., 692., 30, 0x0e1011);
        self.bind(163., 51., 692., 68., Action::Add);
        let count = mask.count_ones() as usize;
        self.first = self.first.min(count.saturating_sub(4));
        for (j, i) in ORDER
            .into_iter()
            .filter(|i| mask & (1 << i) != 0)
            .skip(self.first)
            .take(4)
            .enumerate()
        {
            let y = 123. + 141. * j as f32;
            if (8..15).contains(&i) {
                self.card(MODULES[i], &module_name(i), y, 163., 692., YELLOW);
                self.bind(163., y + 33., 32., 103., Action::Remove(i));
            } else {
                self.channel(i, y);
            }
        }
        if count > 4 {
            let s = 650. / count as f32;
            self.paint
                .round(861., 123. + self.first as f32 * s, 4., s * 4., 2., MUTED);
        }
        if self.adding {
            self.hits.clear();
            let b = &mut self.paint;
            b.round(214., 154., 590., 302., 12., GRAPH);
            b.text("Add module", 230., 188., 555., 20, TEXT);
            for (j, (label, indices)) in [
                ("OSCILLATOR", &ORDER[0..5]),
                ("SOUNDFONT", &ORDER[5..10]),
                ("SAMPLER", &ORDER[10..15]),
                ("FILTER", &ORDER[15..19]),
                ("ARP", &ORDER[19..20]),
                ("CHORD", &ORDER[20..21]),
                ("SCALE", &ORDER[21..22]),
            ]
            .iter()
            .enumerate()
            {
                let x = 232. + 186. * (j % 3) as f32;
                let y = 204. + 81. * (j / 3) as f32;
                let next = indices.iter().find(|&&i| mask & (1 << i) == 0);
                b.round(x, y, 180., 75., 6., if next.is_some() { PAD } else { BG });
                b.text(
                    label,
                    x,
                    y + 42.,
                    180.,
                    14,
                    if next.is_some() { PURPLE } else { MUTED },
                );
                if let Some(&i) = next {
                    self.hits.push((x, y, 180., 75., Action::Choose(i)));
                }
            }
        }
    }
    fn matrix(&mut self) {
        self.paint.round(163., 51., 692., 722., 4., GRAPH);
        self.paint.rect(163., 51., 692., 33., PAD);
        for (x, w, s) in [
            (164., 39., "#"),
            (205., 167., "SOURCE"),
            (375., 76., "BIPOLAR"),
            (454., 189., "AMOUNT"),
            (644., 207., "DESTINATION"),
        ] {
            self.paint.text(s, x, 72., w, 13, TEXT);
        }
        self.first = self.first.min(45);
        for row in 0..19 {
            let i = self.first + row;
            let y = 85. + row as f32 * 36.;

            if row % 2 == 0 {
                self.paint.rect(163., y, 692., 35., BG);
            }
            self.paint
                .text(&(i + 1).to_string(), 165., y + 22., 37., 12, MUTED);
            for (dest, x, w, field) in [
                (false, 204., 165., "source"),
                (true, 644., 207., "destination"),
            ] {
                let label = matrix_editor::label(
                    self.doc["settings"]["modulations"][i][field]
                        .as_str()
                        .unwrap_or_default(),
                );
                self.paint.round(x, y + 3., w, 29., 7., PAD);
                self.paint.text(&label, x, y + 22., w, 12, TEXT);
                self.bind(
                    x,
                    y + 2.,
                    w,
                    32.,
                    Action::Map(matrix_editor::Op::Open(i, dest)),
                );
            }
            if let Some(k) = id(&format!("modulation_{}_bipolar", i + 1)) {
                let n = self.value(k);
                self.paint.text(
                    "↔",
                    375.,
                    y + 23.,
                    76.,
                    16,
                    if n > 0.5 { PURPLE } else { MUTED },
                );
                self.bind(375., y, 76., 34., Action::Param(k))
            }
            if let Some(k) = id(&format!("modulation_{}_amount", i + 1)) {
                let n = self.value(k);
                self.paint.rect(465., y + 16., 167., 3., BODY);
                self.paint.dot(465. + 167. * n, y + 17., 5., GREEN);
                self.bind(454., y, 189., 34., Action::Param(k))
            }
        }
    }
    fn all_parameters(&mut self) {
        let rows = schema()
            .iter()
            .enumerate()
            .filter(|(_, p)| !p.name.is_empty() && p.id < crate::params::MIDI && p.flags & 2 == 0)
            .collect::<Vec<_>>();
        self.first = self.first.min(rows.len().saturating_sub(19));
        for (j, (i, p)) in rows.into_iter().skip(self.first).take(19).enumerate() {
            let y = 82. + 36. * j as f32;
            self.paint.round(163., y, 692., 34., 4., PAD);
            self.paint
                .label(p.label, 178., y + 22., 372., 13, TEXT, false);
            let n = self.value(i);
            self.paint.rect(560., y + 16., 140., 3., BODY);
            self.paint.dot(560. + 140. * n, y + 17., 4., PURPLE);
            self.paint
                .text(&p.text(n as f64), 709., y + 22., 140., 12, TEXT);
            self.bind(163., y, 692., 34., Action::Param(i));
        }
    }
    pub fn draw(&mut self) -> &Pixmap {
        if !self.changed() {
            return &self.paint.pix;
        }
        let rev = self.model.revision.load(Acquire);
        if rev != self.revision {
            self.revision = rev;
            self.menu = None;
            self.warp_popup = None;
            self.curve = Default::default();
            self.doc = self.model.doc.lock().unwrap().clone();
            self.monitor = self.model.monitor.lock().unwrap().clone();
            self.wave.clear();
            self.sample.clear();
            self.first = 0;
            self.adding = false;
        }
        self.paint.pix.fill(color(self.paint.tint(BG)));
        self.watch.clear();
        self.hits.clear();
        self.dirty = false;
        self.header();
        self.modulation();
        self.keyboard();
        if self.tab != 1 {
            self.macros();
        }
        match self.tab {
            0 => self.voice(),
            1 => self.effects(),
            2 => self.matrix(),
            _ => self.advanced(),
        }
        if let Some((i, _, _)) = self.drag {
            let x = self.mouse.0.clamp(4., W as f32 - 163.);
            let y = (self.mouse.1 - 39.).clamp(3., H as f32 - 32.);
            self.paint.round(x, y, 158., 28., 5., 0x111315);
            self.paint.text(
                &schema()[i].text(self.vals.normalized(i)),
                x,
                y + 19.,
                158.,
                13,
                TEXT,
            );
        }
        self.overlay();
        self.map_overlay();
        self.show_warp();
        &self.paint.pix
    }
}
#[test]
fn desktop_controls() {
    let v = Arc::new(Values::default());
    let m = Arc::new(Model::default());
    let mut p = Panel::new(v.clone(), m.clone());
    let img = p.draw();
    if let Ok(dest) = std::env::var("AURIXON_PANEL_IMAGE") {
        img.save_png(dest).unwrap();
    }
    assert!(!p.changed());
    assert!(p.skin(include_bytes!(
        "../../../factory/skins/Graphite.aurixonskin"
    )));
    assert_eq!(p.paint.tint(BG), 0x1c2023);
    assert!(!p.skin(b"invalid"));
    p.draw();
    p.motion(179., 139.);
    let e = p.press(false);
    assert!(matches!(
        e.as_slice(),
        [Edit::Begin(_), Edit::Set(_, _), Edit::End(_)]
    ));
    p.motion(51., 149.);
    p.press(false);
    p.motion(51., 80.);
    p.release();
    assert!(v.normalized(key("macro_control_1")) > 0.4);
    p.motion(630., 798.);
    p.press(false);
    assert!(p.monitor.key.load(Relaxed) > 0);
    p.release();
    assert_eq!(p.monitor.key.load(Relaxed), 0);
    p.motion(465., 77.);
    p.press(false);
    p.draw();
    p.motion(490., 230.);
    p.press(false);
    p.draw();
    assert_eq!(v.get(key("soundfont_present")), 1.);
    for i in 0..4 {
        p.motion(48. + 103. * i as f32, 26.);
        p.press(false);
        p.draw();
        assert_eq!(p.tab, i)
    }
    m.restore(serde_json::json!({"settings":{"voice_rack_slots":32767}}));
    p.tab = 0;
    p.draw();
    for _ in 0..20 {
        p.scroll(-1.);
        p.draw();
    }
}
