// SPDX-License-Identifier: GPL-3.0-or-later
use crate::legacy::cycles;
use crate::params::{key, Values};
use serde_json::Value;
pub struct Lfo {
    ids: [usize; 12],
    points: Vec<[f32; 3]>,
    smooth: bool,
}
#[derive(Clone, Copy)]
pub struct Reader<'a> {
    shape: &'a Lfo,
    rate: f64,
    phase: f64,
    stereo: f64,
    keytrack: Option<f32>,
    delay: f64,
    fade: f64,
    mode: i32,
    smooth_mix: Option<f32>,
}
impl Lfo {
    pub fn new(i: usize, doc: &Value) -> Self {
        let shape = &doc["lfos"][i];
        let mut points = points(shape);
        for p in &mut points {
            p[1] = 1. - p[1];
        }
        Self {
            ids: [
                "frequency",
                "sync",
                "tempo",
                "phase",
                "delay_time",
                "fade_time",
                "sync_type",
                "smooth_mode",
                "smooth_time",
                "stereo",
                "keytrack_transpose",
                "keytrack_tune",
            ]
            .map(|s| key(&format!("lfo_{}_{s}", i + 1))),
            points,
            smooth: shape["smooth"].as_bool().unwrap_or(false),
        }
    }
    pub fn reader(&self, v: &Values, bps: f32, rate: f32) -> Reader<'_> {
        let [f, s, t, p, d, a, m, smooth, duration, stereo, transpose, tune] =
            self.ids.map(|i| v.get(i));
        let half_life = 0.2 * duration.exp2();
        Reader {
            smooth_mix: (smooth != 0.).then(|| {
                if half_life > 0.0002 {
                    1. - (-1. / (rate * half_life)).exp2()
                } else {
                    1.
                }
            }),
            shape: self,
            rate: cycles(f, s, t, bps) as f64,
            phase: p as f64,
            stereo: stereo as f64 * 0.5,
            keytrack: (s == 4.).then_some(transpose + tune),
            delay: d as f64,
            fade: a as f64,
            mode: m as i32,
        }
    }
    fn at(&self, x: f32) -> f32 {
        let i = self.points.partition_point(|p| p[0] <= x);
        if i == 0 {
            return self.points[0][1];
        }
        let [x0, y0, p] = self.points[i - 1];
        if i == self.points.len() {
            return y0;
        }
        let [x1, y1, _] = self.points[i];
        let mut t = (x - x0) / (x1 - x0);
        if self.smooth {
            t = 0.5 - 0.5 * (std::f32::consts::PI * t).cos();
        }
        t = bend(t, p);
        y0 + (y1 - y0) * t
    }
}
impl Reader<'_> {
    pub fn synced(self) -> bool {
        self.mode == 1
    }
    pub fn for_note(mut self, note: f32) -> Self {
        if let Some(t) = self.keytrack {
            self.rate = crate::legacy::hz(note + t) as f64;
        }
        self
    }
    pub fn tick(
        self,
        time: f64,
        age: f64,
        release: Option<f64>,
        previous: &mut [f32; 2],
    ) -> [f32; 2] {
        let mut value = self.value(time, age, release);
        if let Some(mix) = self.smooth_mix {
            for ch in 0..2 {
                previous[ch] += (value[ch] - previous[ch]) * mix;
                value[ch] = previous[ch];
            }
        }
        value
    }
    pub fn value(self, time: f64, age: f64, release: Option<f64>) -> [f32; 2] {
        if age < self.delay {
            return [0.; 2];
        }
        let elapsed = age - self.delay;
        let cycles = elapsed * self.rate;
        let held = release.map_or(cycles, |r| (r - self.delay).clamp(0., elapsed) * self.rate);
        let fade = if self.fade > 0. {
            (elapsed / self.fade).min(1.) as f32
        } else {
            1.
        };
        let sample = |offset: f64| {
            let point = offset.clamp(0., 1.);
            let x = match self.mode {
                1 => (time * self.rate + offset).rem_euclid(1.),
                2 => (cycles + offset).clamp(0., 1.),
                3 => (held.min(point) + (cycles - held)).min(1.),
                4 if cycles < 1. => cycles,
                4 if point >= 1. => 1.,
                4 => point + (cycles - 1.).rem_euclid(1. - point),
                5 => {
                    let end = if point > 0. {
                        held.rem_euclid(point)
                    } else {
                        0.
                    };
                    (end + (cycles - held)).min(1.)
                }
                _ => (cycles + offset).rem_euclid(1.),
            };
            let y = self.shape.at(x as f32);
            if self.smooth_mix.is_none() && fade < 1. {
                let start = self
                    .shape
                    .at(if self.mode >= 3 { 0. } else { point as f32 });
                start + (y - start) * fade
            } else {
                y
            }
        };
        let l = sample(self.phase + self.stereo);
        [
            l,
            if self.stereo == 0. {
                l
            } else {
                sample(self.phase - self.stereo)
            },
        ]
    }
}
#[test]
fn held_modes_continue_from_the_release_position() {
    let lfo = Lfo {
        ids: [0; 12],
        points: vec![[0., 0., 0.], [1., 1., 0.]],
        smooth: false,
    };
    let mut r = Reader {
        shape: &lfo,
        rate: 1.,
        phase: 0.25,
        stereo: 0.,
        keytrack: None,
        delay: 0.,
        fade: 0.,
        mode: 3,
        smooth_mix: None,
    };
    assert_eq!(r.value(1., 1., None), [0.25; 2]);
    assert_eq!(r.value(1.5, 1.5, Some(1.)), [0.75; 2]);
    r.mode = 4;
    assert_eq!(r.value(1., 1., None), [0.25; 2]);
    assert_eq!(r.value(1.75, 1.75, None), [0.25; 2]);
    r.mode = 5;
    assert_eq!(r.value(0.625, 0.625, None), [0.125; 2]);
    assert_eq!(r.value(0.875, 0.875, Some(0.625)), [0.375; 2]);
    r.phase = 0.;
    assert_eq!(r.value(2., 2., None), [0.; 2]);
    r.mode = 1;
    r.stereo = 0.125;
    assert_eq!(r.value(0.5, 0., None), [0.625, 0.375]);
    r.keytrack = Some(-12.);
    assert!((r.for_note(81.).rate - 440.).abs() < 0.01);
}
pub fn points(shape: &Value) -> Vec<[f32; 3]> {
    let mut points = Vec::new();
    if let Some(xy) = shape["points"].as_array() {
        for (j, p) in xy.chunks_exact(2).take(1024).enumerate() {
            let pair = [
                p[0].as_f64().unwrap_or(0.).clamp(0., 1.) as f32,
                p[1].as_f64().unwrap_or(0.).clamp(0., 1.) as f32,
                shape["powers"][j].as_f64().unwrap_or(0.).clamp(-20., 20.) as f32,
            ];
            points.push(pair);
        }
    }
    points.sort_by(|a, b| a[0].total_cmp(&b[0]));
    if points.len() < 2 {
        points = vec![[0., 1., 0.], [0.5, 0., 0.], [1., 1., 0.]];
    }
    points
}
pub fn bend(t: f32, p: f32) -> f32 {
    if p.abs() > 0.01 {
        (t * p).exp_m1() / p.exp_m1()
    } else {
        t
    }
}
