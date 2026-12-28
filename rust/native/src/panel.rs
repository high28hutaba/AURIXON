// SPDX-License-Identifier: GPL-3.0-or-later
//! Editor and hit testing share the same logical coordinate system.
use crate::{
    editor::Edit,
    params::{key, schema, Values},
};
use std::{
    collections::HashMap,
    sync::{Arc, OnceLock},
};
use tiny_skia::*;
pub const W: u32 = 1080;
pub const H: u32 = 652;
const BG: u32 = 0x10141c;
const SURFACE: u32 = 0x191f2a;
const LINE: u32 = 0x303848;
const DIM: u32 = 0x9ca9be;
const INK: u32 = 0xe9eef9;
const ICE: u32 = 0x60e0cc;
const LILAC: u32 = 0xb49aff;
const GOLD: u32 = 0xfaba75;
const SKY: u32 = 0x72baff;
const TABS: [(&str, u32); 4] = [
    ("Voice", ICE),
    ("Effects", GOLD),
    ("Motion", LILAC),
    ("Global", SKY),
];
fn color(x: u32) -> Color {
    Color::from_rgba8((x >> 16) as u8, (x >> 8) as u8, x as u8, 255)
}
struct PaintBox {
    pix: Pixmap,
    glyphs: HashMap<(char, u8), (fontdue::Metrics, Vec<u8>)>,
}
impl PaintBox {
    fn rect(&mut self, x: f32, y: f32, w: f32, h: f32, c: u32) {
        let mut p = Paint::default();
        p.set_color(color(c));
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
        paint.set_color(color(c));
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
        static FONT: OnceLock<fontdue::Font> = OnceLock::new();
        let f = FONT.get_or_init(|| {
            fontdue::Font::from_bytes(
                include_bytes!("../../../fonts/Lato-Regular.ttf").as_slice(),
                Default::default(),
            )
            .unwrap()
        });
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
    fn dial(&mut self, i: usize, n: f64, x: f32, y: f32, w: f32, c: u32, title: &str) {
        let p = &schema()[i];
        let mid = x + w / 2.;
        let val = p.text(n);
        let display = if let Some((a, b)) = val.split_once('.') {
            if b.len() >= 5 && b.as_bytes()[..5].iter().all(u8::is_ascii_digit) {
                format!("{}.{}{}", a, &b[..2], &b[5..])
            } else {
                val
            }
        } else {
            val
        };
        let arc = |u: f32| {
            let t = (0.75 + 1.50 * u) * std::f32::consts::PI;
            (mid + 22. * t.cos(), y + 36. + 22. * t.sin())
        };
        self.stroke((0..=60).map(|s| arc(s as f32 / 60.)), 3., LINE);
        if n > 0. {
            self.stroke((0..=60).map(|s| arc(n as f32 * s as f32 / 60.)), 3., c);
        }
        let (xp, yp) = arc(n as f32);
        self.stroke(
            [
                (mid + (xp - mid) * 0.4, y + 36. + (yp - y - 36.) * 0.4),
                (mid + (xp - mid) * 0.72, y + 36. + (yp - y - 36.) * 0.72),
            ],
            2.,
            INK,
        );
        self.label(title, x + 3., y + 76., w - 6., 12, INK, true);
        self.label(&display, x + 3., y + 94., w - 6., 12, c, true);
    }
}
#[derive(Clone, Copy, PartialEq)]
enum Action {
    Tab(usize),
    Group(usize),
    Param(usize),
    Page(i32),
}
#[derive(Default)]
struct Group {
    title: String,
    params: Vec<usize>,
}
fn classify(name: &str) -> (usize, String) {
    let mut words = name.split('_');
    let first = words.next().unwrap_or_default();
    let next = words.next().unwrap_or_default();
    let num = next.parse::<usize>().unwrap_or(1);
    let (tab, prefix) = match first {
        "osc" => (0, "Oscillator"),
        "sample" => (0, "Sampler"),
        "soundfont" => (0, "SoundFont"),
        "filter" if next != "fx" => (0, "Filter"),
        "env" => (2, "Envelope"),
        "lfo" => (2, "LFO"),
        "random" => (2, "Random"),
        "modulation" => return (2, format!("Matrix {:02}", num)),
        "chord" | "scale" | "arp" => return (0, first.to_uppercase()),
        "effect" | "filter" | "chorus" | "compressor" | "delay" | "distortion" | "eq"
        | "flanger" | "phaser" | "reverb" => return (1, first.to_uppercase()),
        t if t.ends_with("fx") => {
            return (
                1,
                format!("{} {:02}", t.trim_end_matches("fx").to_uppercase(), num),
            )
        }
        _ => {
            return (
                3,
                match first {
                    "macro" => "Macros",
                    "voice" => "Voice",
                    "portamento" => "Glide",
                    _ => "Engine",
                }
                .into(),
            )
        }
    };
    (tab, format!("{prefix} {num}"))
}
pub struct Panel {
    vals: Arc<Values>,
    paint: PaintBox,
    tabs: [Vec<Group>; 4],
    tab: usize,
    group: usize,
    first: usize,
    page: usize,
    hits: Vec<(f32, f32, f32, f32, Action)>,
    watch: Vec<(usize, f64)>,
    dirty: bool,
    mouse: (f32, f32),
    drag: Option<(usize, f32, f64)>,
}
impl Panel {
    pub fn new(vals: Arc<Values>) -> Self {
        let mut tabs: [Vec<Group>; 4] = Default::default();
        for (i, p) in schema().iter().enumerate() {
            if p.name.is_empty() || p.id >= crate::params::MIDI || p.flags & 2 != 0 {
                continue;
            }
            let (tab, title) = classify(p.name);
            let groups = &mut tabs[tab];
            let j = groups
                .iter()
                .position(|g| g.title == title)
                .unwrap_or_else(|| {
                    groups.push(Group {
                        title,
                        params: Vec::new(),
                    });
                    groups.len() - 1
                });
            groups[j].params.push(i);
        }
        for groups in &mut tabs {
            groups.sort_by_key(
                |g| match g.title.split_whitespace().next().unwrap_or_default() {
                    "Oscillator" | "Envelope" | "EFFECT" | "Engine" => 0,
                    "SoundFont" | "LFO" => 1,
                    "Sampler" | "Random" => 2,
                    "Filter" => 3,
                    _ => 4,
                },
            );
            for g in groups {
                g.params.sort_by_key(|&i| {
                    let n = schema()[i].name;
                    [
                        "_on",
                        "_level",
                        "_pan",
                        "_transpose",
                        "_tune",
                        "_wave_frame",
                        "_position",
                        "_program",
                        "_cutoff",
                        "_resonance",
                        "_mix",
                        "_unison_voices",
                        "_unison_detune",
                    ]
                    .iter()
                    .position(|s| n.ends_with(s))
                    .unwrap_or(90)
                })
            }
        }
        Self {
            vals,
            paint: PaintBox {
                pix: Pixmap::new(W, H).unwrap(),
                glyphs: HashMap::new(),
            },
            tabs,
            tab: 0,
            group: 0,
            first: 0,
            page: 0,
            hits: vec![],
            watch: vec![],
            dirty: true,
            mouse: (0., 0.),
            drag: None,
        }
    }
    pub fn changed(&self) -> bool {
        self.dirty
            || self
                .watch
                .iter()
                .any(|&(i, v)| v != self.vals.normalized(i))
    }
    fn hit(&self) -> Option<Action> {
        let (x, y) = self.mouse;
        self.hits
            .iter()
            .rev()
            .find(|&&(a, b, w, h, _)| x >= a && x < a + w && y >= b && y < b + h)
            .map(|r| r.4)
    }
    pub fn scroll(&mut self, y: f32) {
        let step = if y > 0. {
            -1
        } else if y < 0. {
            1
        } else {
            return;
        };
        if self.mouse.0 < 204. {
            self.first = self
                .first
                .saturating_add_signed(step)
                .min(self.tabs[self.tab].len().saturating_sub(14))
        } else {
            self.change_page(step)
        }
        self.dirty = true;
    }
    fn change_page(&mut self, step: isize) {
        self.page = self
            .page
            .saturating_add_signed(step)
            .min((self.tabs[self.tab][self.group].params.len() - 1) / 20);
    }
    pub fn release(&mut self) -> Option<Edit> {
        self.drag.take().map(|(i, _, _)| Edit::End(i))
    }
    pub fn motion(&mut self, x: f32, y: f32) -> Vec<Edit> {
        let old = self.hit();
        self.mouse = (x, y);
        self.dirty |= old != self.hit();
        if let Some((i, start, n)) = self.drag {
            let p = &schema()[i];
            let factor = if p.steps > 0 {
                (p.steps as f64 * 7.).max(60.)
            } else {
                155.
            };
            let next = (n + (start - y) as f64 / factor).clamp(0., 1.);
            let v = if p.steps > 0 {
                p.norm(p.plain(next))
            } else {
                next
            };
            if self.vals.normalized(i) != v {
                self.vals.set(i, v);
                return vec![Edit::Set(i, v)];
            }
        }
        vec![]
    }
    pub fn press(&mut self, reset: bool) -> Vec<Edit> {
        let mut edits: Vec<_> = self.release().into_iter().collect();
        self.dirty = true;
        match self.hit() {
            Some(Action::Tab(t)) => {
                self.tab = t;
                self.first = 0;
                self.page = 0;
                self.group = 0;
            }
            Some(Action::Group(g)) => {
                self.group = g;
                self.page = 0;
            }
            Some(Action::Page(d)) => self.change_page(d as isize),
            Some(Action::Param(i)) => {
                let p = &schema()[i];
                let n = self.vals.normalized(i);
                edits.push(Edit::Begin(i));
                if reset || p.steps == 1 {
                    let v = if reset {
                        p.default
                    } else {
                        if n < 0.5 {
                            1.
                        } else {
                            0.
                        }
                    };
                    self.vals.set(i, v);
                    edits.extend([Edit::Set(i, v), Edit::End(i)]);
                } else {
                    self.drag = Some((i, self.mouse.1, n))
                }
            }
            None => {}
        }
        edits
    }
    pub fn draw(&mut self) -> &Pixmap {
        if !self.changed() {
            return &self.paint.pix;
        }
        let hover = self.hit();
        self.hits.clear();
        self.watch.clear();
        self.dirty = false;
        let c = TABS[self.tab].1;
        let b = &mut self.paint;
        b.pix.fill(color(BG));
        b.rect(0., 0., 1080., 60., SURFACE);
        b.stroke([(22., 40.), (35., 18.), (48., 40.), (36., 34.)], 3., c);
        b.label("A U R I X O N", 62., 36., 145., 16, INK, false);
        for (i, (title, tint)) in TABS.iter().enumerate() {
            let x = 222. + 110. * i as f32;
            let a = Action::Tab(i);
            if i == self.tab {
                b.rect(x + 14., 57., 82., 3., *tint);
            }
            b.label(
                title,
                x,
                36.,
                110.,
                15,
                if i == self.tab {
                    *tint
                } else if hover == Some(a) {
                    INK
                } else {
                    DIM
                },
                true,
            );
            self.hits.push((x, 0., 110., 60., a));
        }
        b.label("M A S T E R", 815., 35., 90., 11, DIM, false);
        let vol = key("volume");
        let n = self.vals.normalized(vol);
        self.watch.push((vol, n));
        b.rect(905., 29., 144., 4., LINE);
        b.rect(905., 29., 144. * n as f32, 4., c);
        b.rect(903. + 144. * n as f32, 23., 4., 16., INK);
        self.hits.push((900., 10., 160., 40., Action::Param(vol)));
        let groups = &self.tabs[self.tab];
        let group = &groups[self.group];
        b.rect(14., 76., 188., 528., SURFACE);
        b.label("MODULES", 30., 104., 110., 12, DIM, false);
        b.label(
            &format!("{:02}", groups.len()),
            163.,
            104.,
            30.,
            12,
            c,
            false,
        );
        for (j, g) in groups.iter().enumerate().skip(self.first).take(14) {
            let y = 120. + (j - self.first) as f32 * 34.;
            let a = Action::Group(j);
            if self.group == j || hover == Some(a) {
                b.rect(21., y, 174., 32., LINE);
            }
            if self.group == j {
                b.rect(21., y, 3., 32., c);
            }
            b.label(
                &g.title,
                35.,
                y + 21.,
                140.,
                14,
                if self.group == j { INK } else { DIM },
                false,
            );
            if let Some(&i) = g
                .params
                .iter()
                .find(|&&i| schema()[i].name.ends_with("_on"))
            {
                let n = self.vals.normalized(i);
                self.watch.push((i, n));
                b.rect(177., y + 13., 6., 6., if n >= 0.5 { c } else { BG });
            }
            self.hits.push((20., y, 176., 32., a));
        }
        if groups.len() > 14 {
            let step = 476. / groups.len() as f32;
            b.rect(199., 120. + self.first as f32 * step, 2., 14. * step, c);
        }
        b.rect(216., 76., 578., 528., SURFACE);
        b.label(&group.title, 238., 115., 375., 23, INK, false);
        let pages = group.params.len().div_ceil(20);
        if pages > 1 {
            b.label(
                &format!("{}   /   {}", self.page + 1, pages),
                670.,
                111.,
                62.,
                13,
                DIM,
                true,
            );
            for (x, d) in [(640., -1), (737., 1)] {
                let a = Action::Page(d);
                let s = d as f32;
                b.rect(x, 87., 32., 34., if hover == Some(a) { LINE } else { BG });
                b.stroke(
                    [
                        (x + 16. - s * 3., 98.),
                        (x + 16. + s * 3., 104.),
                        (x + 16. - s * 3., 110.),
                    ],
                    1.6,
                    c,
                );
                self.hits.push((x, 87., 32., 34., a));
            }
        }
        b.rect(236., 136., 538., 1., LINE);
        for (j, &i) in group
            .params
            .iter()
            .skip(self.page * 20)
            .take(20)
            .enumerate()
        {
            let x = 225. + 112. * (j % 5) as f32;
            let y = 147. + 112. * (j / 5) as f32;
            let a = Action::Param(i);
            let p = &schema()[i];
            let n = self.vals.normalized(i);
            self.watch.push((i, n));
            if hover == Some(a) {
                b.rect(x + 2., y, 108., 107., LINE);
            }
            let label = p.label.strip_prefix(&group.title).unwrap_or(p.label).trim();
            b.dial(i, n, x, y, 112., c, label);
            self.hits.push((x, y, 112., 108., a));
        }
        b.rect(808., 76., 258., 528., SURFACE);
        b.label("AMP ENVELOPE", 827., 104., 170., 12, LILAC, false);
        b.rect(822., 119., 230., 112., BG);
        for j in 1..8 {
            b.rect(822. + 28.75 * j as f32, 119., 1., 112., SURFACE);
        }
        let [at, de, su, re] = ["attack", "decay", "sustain", "release"].map(|suffix| {
            let i = key(&format!("env_1_{suffix}"));
            let n = self.vals.normalized(i);
            self.watch.push((i, n));
            n as f32
        });
        let total = at + de + re + 0.45;
        let scale = 208. / total;
        b.stroke(
            [
                (832., 220.),
                (832. + at * scale, 129.),
                (832. + (at + de) * scale, 220. - 91. * su),
                (1040. - re * scale, 220. - 91. * su),
                (1040., 220.),
            ],
            2.,
            LILAC,
        );
        for (j, suffix) in ["attack", "decay", "sustain", "release"].iter().enumerate() {
            let i = key(&format!("env_1_{suffix}"));
            let x = 822. + 115. * (j % 2) as f32;
            let y = 237. + 104. * (j / 2) as f32;
            b.dial(i, self.vals.normalized(i), x, y, 115., LILAC, suffix);
            self.hits.push((x, y, 115., 102., Action::Param(i)));
        }
        b.rect(826., 454., 222., 1., LINE);
        for j in 0..4 {
            let i = key(&format!("macro_control_{}", j + 1));
            let y = 478. + 33. * j as f32;
            let n = self.vals.normalized(i);
            self.watch.push((i, n));
            b.label(
                &format!("Macro {}", j + 1),
                828.,
                y + 5.,
                76.,
                13,
                DIM,
                false,
            );
            b.rect(906., y, 137., 3., LINE);
            b.rect(906., y, 137. * n as f32, 3., SKY);
            b.rect(905. + 137. * n as f32, y - 4., 3., 11., SKY);
            self.hits.push((824., y - 12., 230., 26., Action::Param(i)));
        }
        let info = if let Some(Action::Param(i)) = hover {
            format!(
                "{}     /     {}",
                schema()[i].label,
                schema()[i].text(self.vals.normalized(i))
            )
        } else {
            "Scroll modules or control pages".to_string()
        };
        b.label(&info, 22., 633., 620., 13, INK, false);
        b.label(
            "Drag vertically to adjust     /     Right-click to reset",
            752.,
            633.,
            320.,
            12,
            DIM,
            false,
        );
        &b.pix
    }
}
#[test]
fn pages_and_automatable_drags() {
    let v = Arc::new(Values::default());
    let mut p = Panel::new(v.clone());
    let img = p.draw();
    if let Ok(dest) = std::env::var("AURIXON_PANEL_IMAGE") {
        img.save_png(dest).unwrap();
    }
    assert!(p.tabs.iter().all(|t| !t.is_empty()));
    assert!(!p.changed());
    p.motion(280., 180.);
    let edits = p.press(false);
    assert!(matches!(
        edits.as_slice(),
        [Edit::Begin(_), Edit::Set(_, _), Edit::End(_)]
    ));
    p.motion(932., 478.);
    p.press(false);
    p.motion(932., 400.);
    assert!(matches!(p.release(), Some(Edit::End(_))));
    assert!(v.normalized(key("macro_control_1")) > 0.4);
    for tab in 0..4 {
        p.draw();
        p.motion(245. + 110. * tab as f32, 30.);
        p.press(false);
        p.draw();
        assert_eq!(p.tab, tab);
    }
}
