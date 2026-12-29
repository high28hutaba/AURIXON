// SPDX-License-Identifier: GPL-3.0-or-later
// Two stage analogue path derived from the desktop Sallen-Key filter.
use crate::legacy::{db, hz, Coeff, Svf};
use crate::params::{key, Values};
use std::array::from_fn;

#[derive(Default, Copy, Clone)]
pub struct Memory {
    pole: [[f32; 4]; 2],
    digital: [[Svf; 2]; 2],
}
pub struct Ids {
    controls: [usize; 9],
    links: [Option<usize>; 4],
}
impl Ids {
    pub fn new(i: usize) -> Self {
        let id = |s: &str| key(&format!("filter_{}_{s}", i + 1));
        Self {
            controls: [
                "on",
                "cutoff",
                "resonance",
                "drive",
                "blend",
                "style",
                "mix",
                "keytrack",
                "model",
            ]
            .map(id),
            links: from_fn(|j| {
                if j == i {
                    None
                } else if i < 2 && j < 2 {
                    Some(id("filter_input"))
                } else {
                    Some(id(&format!("filter_input_{}", j + 1)))
                }
            }),
        }
    }
}
#[derive(Clone, Copy)]
struct Filter {
    on: bool,
    cut: f32,
    raw: [f32; 3],
    res: f32,
    drive: f32,
    post: f32,
    blend: [f32; 3],
    double: bool,
    mix: f32,
    track: f32,
    model: i32,
    q: f32,
    links: u8,
}
pub struct Modulation<'a> {
    pub cutoff: &'a [[f32; 2]],
    pub mix: &'a [[f32; 2]],
    pub resonance: &'a [[f32; 2]],
    pub drive: &'a [[f32; 2]],
    pub blend: &'a [[f32; 2]],
    pub track: &'a [[f32; 2]],
}
impl Filter {
    fn modulated(mut self, m: &Modulation<'_>, i: usize, c: usize) -> Self {
        self.mix = (self.mix + m.mix[i][c]).clamp(0., 1.);
        self.track = (self.track + 2. * m.track[i][c]).clamp(-1., 1.);
        let [r, d, b] = self.raw;
        if m.resonance[i][c] != 0. || m.drive[i][c] != 0. {
            let r = (r + m.resonance[i][c]).clamp(0., 1.);
            let d = (d + 20. * m.drive[i][c]).clamp(0., 20.);
            let gain = db(d);
            self.res = 2.15 * r.sqrt() + d * 0.055 * r;
            self.drive = gain / (1. + 2. * r);
            self.post = 1. / gain.sqrt();
            self.q = 1. / (0.5 + 15.5 * r.powi(3));
        }
        if m.blend[i][c] != 0. {
            let blend = (b + 2. * m.blend[i][c] - 1.).clamp(-1., 1.);
            self.blend = [(-blend).max(0.), (1. - blend * blend).sqrt(), blend.max(0.)];
        }
        self
    }
}
pub struct Routing {
    filters: [Filter; 4],
    order: [usize; 4],
    count: usize,
    outputs: u8,
    enabled: u8,
}
impl Routing {
    pub fn new(ids: &[Ids; 4], v: &Values) -> Self {
        let mut filters = ids.each_ref().map(|s| {
            let [on, cut, r, d, b, style, mix, track, model] = s.controls.map(|i| v.get(i));
            let blend = b - 1.;
            let scale = 1. + 2. * r;
            let links = s.links.iter().enumerate().fold(0, |mask, (j, id)| {
                mask | if id.is_some_and(|i| v.get(i) > 0.5) {
                    1 << j
                } else {
                    0
                }
            });
            Filter {
                on: on > 0.5,
                cut,
                raw: [r, d, b],
                res: 2.15 * r.sqrt() + d * 0.055 * r,
                drive: db(d) / scale,
                post: 1. / db(d).sqrt(),
                blend: [(-blend).max(0.), (1. - blend * blend).sqrt(), blend.max(0.)],
                double: style == 1.,
                mix,
                track,
                model: model as i32,
                q: 1. / (0.5 + 15.5 * r.powi(3)),
                links,
            }
        });
        let enabled = filters
            .iter()
            .enumerate()
            .fold(0u8, |m, (i, f)| m | ((f.on as u8) << i));
        let mut remaining = enabled;
        let mut outputs = enabled;
        let mut order = [0usize; 4];
        let mut count = 0;
        while remaining != 0 {
            let mut i = remaining.trailing_zeros() as usize;
            for (j, f) in filters.iter().enumerate() {
                if remaining & (1 << j) != 0 && f.links & remaining == 0 {
                    i = j;
                    break;
                }
            }
            // Ignore feedback edges in malformed or cyclic preset graphs.
            filters[i].links &= enabled & !remaining;
            outputs &= !filters[i].links;
            remaining &= !(1 << i);
            order[count] = i;
            count += 1;
        }
        Self {
            filters,
            order,
            count,
            outputs,
            enabled,
        }
    }
    pub fn bus(&self, d: f32) -> usize {
        let mask = match d as i32 {
            0 => 1,
            1 => 2,
            2 => 3,
            14 => 4,
            15 => 8,
            4 => return 1,
            _ => 0,
        } & self.enabled;
        match mask {
            1 => 2,
            2 => 3,
            4 => 4,
            8 => 5,
            3 => 6,
            _ => 0,
        }
    }
    pub fn run(
        &self,
        bus: &mut [[f32; 2]; 7],
        memory: &mut [Memory; 4],
        modulation: Modulation<'_>,
        note: f32,
        rate: f32,
    ) {
        for &i in &self.order[..self.count] {
            for c in 0..2 {
                let f = self.filters[i].modulated(&modulation, i, c);
                let mut x = bus[2 + i][c];
                if i < 2 {
                    x += bus[6][c];
                }
                let mut bits = f.links;
                while bits != 0 {
                    x += bus[2 + bits.trailing_zeros() as usize][c];
                    bits &= bits - 1;
                }
                let freq = hz(
                    (f.cut + modulation.cutoff[i][c] * 128. + (note - 60.) * f.track)
                        .clamp(8., 136.),
                );
                let [lo, mid, hi] = f.blend;
                let mut y = x;
                if f.model == 0 {
                    let t = (std::f32::consts::PI * (freq / rate).min(0.45)).tan();
                    let g = t / (1. + t);
                    let r = f.res / (0.97 + 0.18 * g).max(1.);
                    for j in (if f.double { 0 } else { 1 })..2 {
                        let poles = &mut memory[i].pole[c][2 * j..2 * j + 2];
                        let resonance = if j == 0 { 1. } else { r };
                        let fb = (1. - g) * (poles[1] - (1. - g) * poles[0]);
                        let a = if j == 0 { y } else { f.drive * y };
                        let a = (a - resonance * fb) / (1. + resonance * g * (g - 1.));
                        let a = if j == 0 { a } else { a.tanh() };
                        let p = poles[0] + g * (a - poles[0]);
                        poles[0] = 2. * p - poles[0];
                        let q = poles[1] + g * (p - poles[1]);
                        poles[1] = 2. * q - poles[1];
                        y = q * lo + (p - q) * mid + (a - 2. * p + q) * hi;
                    }
                } else {
                    let coef = Coeff::new(freq, f.q, rate);
                    y = (y * f.drive).tanh();
                    for s in &mut memory[i].digital[c][..if f.double { 2 } else { 1 }] {
                        let [l, b, h] = s.split(y, coef);
                        y = l * lo + b * mid + h * hi;
                    }
                }
                let out = x + f.mix * (y * f.post - x);
                bus[2 + i][c] = out;
                if self.outputs & (1 << i) != 0 {
                    bus[0][c] += out;
                }
            }
        }
    }
}

#[test]
fn filter_modulation_is_per_channel_and_matches_static_controls() {
    let ids = from_fn(Ids::new);
    let v = Values::default();
    v.restore(&serde_json::json!({"filter_4_resonance":0.25,"filter_4_drive":0,"filter_4_mix":0,"filter_4_keytrack":0,"filter_4_blend":0}));
    let original = Routing::new(&ids, &v).filters[3];
    let delta = [[0., 0.5]; 4];
    let m = Modulation {
        cutoff: &delta,
        mix: &delta,
        resonance: &delta,
        drive: &delta,
        blend: &delta,
        track: &delta,
    };
    let l = original.modulated(&m, 3, 0);
    let r = original.modulated(&m, 3, 1);
    assert_eq!(
        (l.drive, l.res, l.blend),
        (original.drive, original.res, original.blend)
    );
    v.restore(&serde_json::json!({"filter_4_resonance":0.75,"filter_4_drive":10,"filter_4_mix":0.5,"filter_4_keytrack":1,"filter_4_blend":1}));
    let expected = Routing::new(&ids, &v).filters[3];
    assert_eq!(
        (r.drive, r.res, r.blend, r.track, r.mix, r.q),
        (
            expected.drive,
            expected.res,
            expected.blend,
            expected.track,
            expected.mix,
            expected.q
        )
    );
}
