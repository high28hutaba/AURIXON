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
        modulation: &[[f32; 2]],
        note: f32,
        rate: f32,
    ) {
        for &i in &self.order[..self.count] {
            let f = self.filters[i];
            for c in 0..2 {
                let mut x = bus[2 + i][c];
                if i < 2 {
                    x += bus[6][c];
                }
                let mut bits = f.links;
                while bits != 0 {
                    x += bus[2 + bits.trailing_zeros() as usize][c];
                    bits &= bits - 1;
                }
                let freq =
                    hz((f.cut + modulation[i][c] * 128. + (note - 60.) * f.track).clamp(8., 136.));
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
