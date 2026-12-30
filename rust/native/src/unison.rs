// SPDX-License-Identifier: GPL-3.0-or-later
// Stack ratios and pair weighting follow SynthOscillator in the desktop engine.
use crate::{
    params::{key, Values},
    sources::Table,
};
const FIFTH: f32 = 1.4983071;
fn ratio(style: usize, i: usize) -> f32 {
    match style {
        1 if i == 0 => 0.5,
        2 if i == 0 => 0.25,
        3 => [1., 2.][i % 2],
        4 => [1., 2., 3.][i % 3],
        5 => [1., FIFTH, 2.][i % 3],
        6 => [1., FIFTH, 2., 2. * FIFTH, 4.][i % 5],
        7 => [1., 1.2599211, FIFTH, 2.][i % 4],
        8 => [1., 1.1892071, FIFTH, 2.][i % 4],
        9 => (i + 1) as f32,
        10 => (2 * i + 1) as f32,
        _ => 1.,
    }
}
pub struct Parameters([usize; 10]);
impl Parameters {
    pub fn new(prefix: &str) -> Self {
        Self(
            [
                "unison_voices",
                "unison_detune",
                "detune_range",
                "detune_power",
                "stack_style",
                "unison_blend",
                "stereo_spread",
                "spectral_unison",
                "frame_spread",
                "distortion_spread",
            ]
            .map(|n| key(&format!("{prefix}_{n}"))),
        )
    }
    // Prepare a single curve per stereo pair, outside the per-note sample loop.
    // An odd stack has a center voice plus at most seven pairs.
    pub fn warps(&self, v: &Values, kind: i32, amount: f32, phase: f32) -> [aurixon_dsp::Warp; 8] {
        let mut result = [aurixon_dsp::Warp::new(kind, amount, phase); 8];
        let spread = v.get(self.0[9]);
        if kind != 0 && spread != 0. {
            let pairs = (v.get(self.0[0]) as usize).clamp(1, 16).div_ceil(2);
            for (i, warp) in result[..pairs].iter_mut().enumerate().skip(1) {
                let offset = 2. * spread * i as f32 / (pairs - 1) as f32;
                *warp = aurixon_dsp::Warp::new(kind, amount + offset, phase);
            }
        }
        result
    }
    pub fn prepare(&self, v: &Values, frame: f32) -> Stack {
        let [count, detune, range, power, style, blend, width, spectral, spread, _] =
            self.0.map(|i| v.get(i));
        let count = (count as usize).clamp(1, 16);
        let pairs = count.div_ceil(2);
        let center = 1. - 0.6 * blend;
        let side = 0.6 * (1. - (1. - blend).powi(2));
        let norm = (center * center + side * side * (pairs - 1) as f32).sqrt();
        let mut stack = Stack {
            count,
            parts: [Part::default(); 16],
            width: ((1. + width) * std::f32::consts::FRAC_PI_4).sin_cos(),
        };
        for i in 0..count {
            let pair = (i + count % 2) / 2;
            let t = ((2 * pair + 1 - count % 2) as f32) / (count - 1).max(1) as f32;
            let t = if power.abs() < 0.005 {
                t
            } else {
                (power * t).exp_m1() / power.exp_m1()
            };
            let dir = if (i + count % 2 + pair) % 2 == 0 {
                -1.
            } else {
                1.
            };
            let cents = dir * range * detune.powi(2) * t;
            let frame_shift = if spectral > 0.5 {
                spread * pair as f32 / (pairs - 1).max(1) as f32
            } else {
                0.
            };
            stack.parts[i] = Part {
                multiplier: ratio(style as usize, pair) * (cents / 1200.).exp2(),
                frame: (frame + frame_shift).clamp(0., 256.),
                amp: if pair == 0 {
                    center / norm
                } else {
                    side / norm
                },
                ..Default::default()
            };
        }
        stack
    }
}
#[derive(Copy, Clone, Default)]
struct Part {
    multiplier: f32,
    step: f32,
    level: usize,
    frame: f32,
    amp: f32,
}
#[derive(Copy, Clone)]
pub struct Stack {
    count: usize,
    parts: [Part; 16],
    width: (f32, f32),
}
impl Stack {
    pub fn tune(&mut self, step: f32) {
        for p in &mut self.parts[..self.count] {
            p.step = step * p.multiplier;
            p.level = ((p.step * 2048.).log2().ceil().clamp(0., 9.)) as usize;
        }
    }
    pub fn next(
        &self,
        w: &mut Table,
        phases: &mut [f32; 16],
        offset: f32,
        shift: [f32; 2],
        warps: &[aurixon_dsp::Warp; 8],
        signal: [f32; 2],
    ) -> [f32; 2] {
        let mut out = [0.; 2];
        for (i, p) in self.parts[..self.count].iter().enumerate() {
            if p.step < 0.5 {
                let channel = (i + self.count % 2) % 2;
                let warp = warps[(i + self.count % 2) / 2];
                let mut read = |lane: usize| {
                    // Only the read phase is shifted. Adding this to the accumulator
                    // would turn a constant phase offset into a pitch change.
                    let at = phases[i] + shift[lane];
                    let (phase, gain) = warp.apply(at - at.floor(), signal[lane]);
                    w.sample((p.frame + offset).clamp(0., 256.), phase, p.level) * p.amp * gain
                };
                if i == 0 && self.count % 2 == 1 {
                    let x = read(0);
                    out = [
                        x,
                        if signal[1] == signal[0] && shift[1] == shift[0] {
                            x
                        } else {
                            read(1)
                        },
                    ]
                } else {
                    out[channel] += read(channel);
                }
            }
            phases[i] = (phases[i] + p.step).fract();
        }
        if self.count == 1 {
            return out;
        }
        let (a, b) = self.width;
        [out[0] * a + out[1] * b, out[1] * a + out[0] * b]
    }
}
pub fn snap(base: f32, transpose: f32, mask: u32) -> f32 {
    if mask & 4095 == 0 {
        return base + transpose;
    }
    let (fixed, relative) = if mask & 4096 != 0 {
        (0., base + transpose)
    } else {
        (base, transpose)
    };
    let nearest = (relative + 0.5).floor() as i32;
    for d in 0..=6 {
        for n in [nearest - d, nearest + d] {
            if mask & (1 << n.rem_euclid(12)) != 0 {
                return fixed + n as f32;
            }
        }
    }
    base + transpose
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn spread_uses_one_curve_per_pair() {
        let v = Values::default();
        let settings = Parameters::new("osc_1");
        for count in 1..=16 {
            v.set(settings.0[0], (count - 1) as f64 / 15.);
            for spread in [0., 0.5, 1.] {
                v.set(settings.0[9], spread);
                let curves = settings.warps(&v, 4, 0.5, 0.5);
                for i in 0..count {
                    let index = (i + count % 2) / 2;
                    let amount = if count <= 2 {
                        0.5
                    } else {
                        0.5 + (spread as f32 - 0.5) * 2. * index as f32
                            / (((count + 1) / 2 - 1) as f32)
                    };
                    assert_eq!(
                        curves[index].apply(0.3, 0.),
                        aurixon_dsp::Warp::new(4, amount, 0.5).apply(0.3, 0.)
                    );
                }
            }
        }
    }
    #[test]
    fn global_and_local_snap() {
        assert_eq!(snap(61., -1., 1), 61.);
        assert_eq!(snap(61., -1., 4097), 60.);
        assert_eq!(snap(61., -6., 1), 49.);
        assert_eq!(snap(61., 0.25, 4096), 61.25);
    }
    #[test]
    fn every_pair_has_balanced_energy() {
        let v = Values::default();
        let settings = Parameters::new("osc_1");
        for n in 1..=16 {
            v.set(settings.0[0], (n - 1) as f64 / 15.);
            let s = settings.prepare(&v, 0.);
            assert_eq!(s.count, n);
            let mut sum = [0.; 2];
            for (i, p) in s.parts[..n].iter().enumerate() {
                let square = p.amp.powi(2);
                if i == 0 && n % 2 == 1 {
                    sum = [square, square]
                } else {
                    sum[(i + n % 2) % 2] += square
                }
            }
            assert!(sum.iter().all(|v| (*v - 1.).abs() < 1e-5));
        }
    }
}
