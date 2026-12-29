// SPDX-License-Identifier: GPL-3.0-or-later
//! Random modulators have their own seed stream, independent of oscillator phase.
use crate::{
    legacy::{cycles, hz},
    params::{key, Values},
};

pub struct Ids([usize; 8]);
impl Ids {
    pub fn new(i: usize) -> Self {
        Self(
            [
                "style",
                "frequency",
                "sync",
                "tempo",
                "sync_type",
                "stereo",
                "keytrack_transpose",
                "keytrack_tune",
            ]
            .map(|k| key(&format!("random_{}_{k}", i + 1))),
        )
    }
    pub fn read(&self, v: &Values, bps: f32) -> Params {
        let [style, f, s, t, sync, stereo, transpose, tune] = self.0.map(|id| v.get(id));
        Params {
            style: style as u8,
            frequency: cycles(f, s, t, bps),
            shared: sync > 0.5,
            stereo: stereo > 0.5,
            track: (s == 4.).then_some(transpose + tune),
        }
    }
}
#[derive(Clone, Copy)]
pub struct Params {
    style: u8,
    frequency: f32,
    pub shared: bool,
    stereo: bool,
    track: Option<f32>,
}
impl Params {
    pub fn for_note(mut self, note: f32) -> Self {
        if let Some(shift) = self.track {
            self.frequency = hz(note + shift);
        }
        self
    }
}
fn number(seed: u32, step: i64) -> f32 {
    let mut x = seed ^ (step as u32).wrapping_mul(0x9e3779b9);
    x = (x ^ (x >> 16)).wrapping_mul(0x7feb352d);
    x = (x ^ (x >> 15)).wrapping_mul(0x846ca68b);
    ((x ^ (x >> 16)) >> 8) as f32 / 8388608. - 1.
}
#[derive(Default, Clone, Copy)]
pub struct State {
    phase: f64,
    lorenz: [[f32; 3]; 2],
    initialized: bool,
}
impl State {
    pub fn tick(&mut self, p: Params, time: f64, rate: f32, seed: u32) -> [f32; 2] {
        let phase = if p.shared {
            time * p.frequency as f64
        } else {
            self.phase
        };
        if !p.shared {
            self.phase += p.frequency as f64 / rate as f64;
        }
        let step = phase.floor() as i64;
        let f = (phase - phase.floor()) as f32;
        let mut samples = [0.; 2];
        for ch in 0..if p.stereo { 2 } else { 1 } {
            let seed = seed.wrapping_add(ch as u32 * 0x91cfa261);
            let value = if p.style == 3 {
                if !self.initialized {
                    self.lorenz[ch] = [number(seed, 11), number(seed, 12), 37.6 + number(seed, 13)];
                }
                let [x, y, z] = self.lorenz[ch];
                let dt = (0.5 * p.frequency / rate).min(0.01);
                self.lorenz[ch] = [
                    x + 10. * (y - x) * dt,
                    y + (x * (28. - z) - y) * dt,
                    z + (x * y - z * 8. / 3.) * dt,
                ];
                self.lorenz[ch][0] / 40. + 0.5
            } else {
                let a = number(seed, step);
                let b = number(seed, step.wrapping_add(1));
                match p.style {
                    1 => 0.5 + 0.5 * a,
                    2 => 0.5 + 0.5 * (a + (b - a) * (0.5 - 0.5 * (std::f32::consts::PI * f).cos())),
                    _ => {
                        let blend = f * f * (3. - 2. * f);
                        0.5 + a * f * (1. - blend) + b * (f - 1.) * blend
                    }
                }
            };
            samples[ch] = value.clamp(0., 1.);
        }
        if !p.stereo {
            samples[1] = samples[0];
            self.lorenz[1] = self.lorenz[0];
        }
        self.initialized = p.style == 3;
        samples
    }
}
#[test]
fn held_random_is_stable_across_transport_and_instance_reset() {
    let mut s = State::default();
    let mut p = Params {
        style: 1,
        frequency: 2.,
        shared: true,
        stereo: true,
        track: None,
    };
    let x = s.tick(p, 0., 48000., 123);
    assert_ne!(x[0], x[1]);
    assert_eq!(x, s.tick(p, 0.49, 48000., 123));
    assert_ne!(x, s.tick(p, 0.5, 48000., 123));
    assert_eq!(x, s.tick(p, 0., 48000., 123));
    p.shared = false;
    p.stereo = false;
    for style in 0..4 {
        p.style = style;
        let mut s = State::default();
        let mut last = 0.0;
        let mut changed = false;
        for i in 0..48000 {
            let y = s.tick(p, 0., 48000., 123);
            assert_eq!(y[0], y[1]);
            assert!((0.0..=1.0).contains(&y[0]));
            changed |= i > 0 && last != y[0];
            last = y[0];
        }
        assert!(changed);
    }
}
