// SPDX-License-Identifier: GPL-3.0-or-later
// Scalar port of the 3.x feedback delay network in synthesis/effects/reverb.cpp.
// Copyright 2013-2019 Matt Tytel
use super::{db, hz, FRAC_PI_2, PI, TAU};
use std::array::from_fn;
const LINE: [f32; 16] = [
    6753.2, 9278.4, 7704.5, 11328.5, 9701.12, 5512.5, 8480.45, 5638.65, 3120.73, 3429.5, 3626.37,
    7713.52, 4521.54, 6518.97, 5265.56, 5630.25,
];
const DIFFUSE: [usize; 16] = [
    1001, 799, 933, 876, 895, 807, 907, 853, 957, 1019, 711, 567, 833, 779, 663, 997,
];
// Per-line capacities cover maximum room size plus modulation up to 192 kHz.
const LEN: usize = 131072;
const AP: usize = 8192;
const PRE: usize = 65536;
pub struct Room {
    lines: Vec<f32>,
    allpass: Vec<f32>,
    predelay: Vec<[f32; 2]>,
    pre: [[f32; 2]; 2],
    lo: [f32; 16],
    hi: [f32; 16],
    cursor: usize,
    phase: f32,
}
impl Room {
    pub fn new() -> Self {
        Self {
            lines: vec![0.; LEN * 16],
            allpass: vec![0.; AP * 16],
            predelay: vec![[0.; 2]; PRE],
            pre: Default::default(),
            lo: [0.; 16],
            hi: [0.; 16],
            cursor: 0,
            phase: 0.,
        }
    }
    pub fn reset(&mut self) {
        self.lines.fill(0.);
        self.allpass.fill(0.);
        self.predelay.fill([0.; 2]);
        self.pre = [[0.; 2]; 2];
        self.lo = [0.; 16];
        self.hi = [0.; 16];
        self.cursor = 0;
        self.phase = 0.;
    }
    pub fn process<'a>(
        &mut self,
        g: impl Fn(usize) -> f32,
        frames: impl Iterator<Item = (&'a [f32; 4], &'a mut [f32; 4])>,
        rate: f32,
    ) {
        let (wet, dry) = (g(0) * FRAC_PI_2).sin_cos();
        let ratio = rate / 44100.;
        let scale = (ratio.ceil() as usize).clamp(1, 8).next_power_of_two();
        let size = (4. * g(2) - 3.).exp2();
        let delay = LINE.map(|x| x * ratio * size);
        let gain = LINE.map(|x| 0.001f32.powf(x * size / (44100. * g(1).exp2().clamp(0.1, 100.))));
        let drift = (g(7).powi(2) * 2500. * ratio).min((3120.73 * size * ratio - 32.).max(0.));
        let inc = g(6).exp2().min(16.) / rate;
        let (sin, cos) = (TAU * inc).sin_cos();
        let mut quadrature: [(f32, f32); 4] =
            from_fn(|i| ((self.phase + i as f32 / 16.) * TAU).sin_cos());
        let shelf_high = db(g(9).clamp(-24., 0.));
        let shelf_low = 1. - db(g(11).clamp(-24., 0.));
        let [a, b, h, l] = [3, 4, 8, 10].map(|i| {
            let t = PI * hz(g(i).clamp(0., 130.)) / rate;
            (t / (1. + t)).tan().min(0.999)
        });
        let offset = (g(5) * rate).clamp(3., (PRE - 2) as f32);
        let pole = |mem: &mut f32, x: f32, k: f32| {
            let delta = k * (x - *mem);
            *mem += 2. * delta;
            *mem - delta
        };
        for (x, y) in frames {
            let w = self.cursor;
            let mut input = [0.; 2];
            for c in 0..2 {
                input[c] = (pole(&mut self.pre[0][c], x[c], a)
                    - pole(&mut self.pre[1][c], x[c], b))
                    * 0.25;
            }
            let mut v = [0.; 16];
            for (s, c) in &mut quadrature {
                (*s, *c) = (*s * cos + *c * sin, *c * cos - *s * sin);
            }
            self.phase = (self.phase + inc).fract();
            for i in 0..16 {
                let (s, c) = quadrature[i % 4];
                let dist = (delay[i] + [c, -c, s, -s][i / 4] * drift).clamp(3., (LEN - 3) as f32);
                let j = w.wrapping_sub(dist.ceil() as usize);
                let points = from_fn(|n| {
                    self.lines[i * LEN + (j.wrapping_add(n).wrapping_sub(1) & (LEN - 1))]
                });
                let feedback = aurixon_dsp::interpolate_four(points, dist.ceil() - dist);
                let opposite = i ^ 1;
                let old = self.allpass
                    [opposite * AP + (w.wrapping_sub(DIFFUSE[opposite] * scale + 1) & (AP - 1))];
                let feed = feedback - 0.6 * old;
                self.allpass[i * AP + w % AP] = input[i % 2] + feed;
                v[i] = old + 0.6 * feed;
            }
            reflect(&mut v);
            let mut total = [0.; 2];
            for i in 0..16 {
                let high = pole(&mut self.hi[i], v[i], h);
                let value = high + (v[i] - high) * shelf_high;
                let value = value - shelf_low * pole(&mut self.lo[i], value, l);
                total[i % 2] += value;
                v[i] = (value * gain[i]).clamp(-8., 8.);
                self.lines[i * LEN + w % LEN] = v[i];
            }
            reflect(&mut v);
            for i in 0..16 {
                total[i % 2] += v[i] * gain[i] * 0.125;
            }
            self.predelay[w % PRE] = total;
            let j = w.wrapping_sub(offset as usize);
            for c in 0..2 {
                let f = self.predelay[j % PRE][c];
                let z = self.predelay[j.wrapping_sub(1) % PRE][c];
                y[c] = x[c] * dry + wet * (f + (z - f) * offset.fract());
                y[c + 2] = y[c];
            }
            self.cursor = w.wrapping_add(1);
        }
    }
}
// Apply orthogonal column and row Householder reflections.
fn reflect(v: &mut [f32; 16]) {
    for c in 0..4 {
        let half = (v[c] + v[c + 4] + v[c + 8] + v[c + 12]) * 0.5;
        for r in 0..4 {
            v[4 * r + c] -= half;
        }
    }
    for row in v.chunks_exact_mut(4) {
        let half = row.iter().sum::<f32>() * 0.5;
        for val in row {
            *val -= half;
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn orthogonal() {
        let mut x = from_fn(|i| i as f32 / 16. - 0.23);
        let energy = |v: [f32; 16]| v.iter().map(|x| x * x).sum::<f32>();
        let a = energy(x);
        reflect(&mut x);
        assert!((energy(x) - a).abs() < 1e-5);
    }
    #[test]
    fn stereo_tail_and_reset() {
        let mut room = Room::new();
        let g = |i: usize| [1., 1., 0.5, 12., 120., 0., -2., 0.2, 100., -4., 30., -2.][i];
        let mut x = vec![[0.; 4]; 48000];
        x[0] = [1., 0., 1., 0.];
        let mut y = vec![[0.; 4]; x.len()];
        room.process(g, x.iter().zip(&mut y), 48000.);
        for i in 0..2 {
            assert!(y[2400..].iter().any(|f| f[i].abs() > 1e-4));
        }
        room.reset();
        x[0] = [0.; 4];
        room.process(g, x.iter().zip(&mut y), 48000.);
        assert!(y.iter().flatten().all(|x| *x == 0.));
    }
}
