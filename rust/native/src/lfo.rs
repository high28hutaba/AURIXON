// SPDX-License-Identifier: GPL-3.0-or-later
use crate::legacy::cycles;
use crate::params::{key, Values};
use serde_json::Value;
pub struct Lfo {
    ids: [usize; 9],
    points: Vec<[f32; 3]>,
    smooth: bool,
}
#[derive(Clone, Copy)]
pub struct Reader<'a> {
    shape: &'a Lfo,
    rate: f64,
    phase: f64,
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
            ]
            .map(|s| key(&format!("lfo_{}_{s}", i + 1))),
            points,
            smooth: shape["smooth"].as_bool().unwrap_or(false),
        }
    }
    pub fn reader(&self, v: &Values, bps: f32, rate: f32) -> Reader<'_> {
        let [f, s, t, p, d, a, m, smooth, duration] = self.ids.map(|i| v.get(i));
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
    pub fn tick(self, time: f64, age: f64, previous: &mut f32) -> f32 {
        let x = self.value(time, age);
        if let Some(mix) = self.smooth_mix {
            *previous += (x - *previous) * mix;
            *previous
        } else {
            x
        }
    }
    pub fn value(self, time: f64, age: f64) -> f32 {
        if age < self.delay {
            return 0.;
        }
        let t = if self.mode == 1 {
            time
        } else {
            age - self.delay
        };
        let x = t * self.rate + self.phase;
        let phase = if self.mode == 2 {
            x.min(1.)
        } else {
            x.rem_euclid(1.)
        };
        let gain = if self.fade > 0. {
            ((age - self.delay) / self.fade).min(1.)
        } else {
            1.
        };
        let x = self.shape.at(phase as f32);
        if self.smooth_mix.is_none() && gain < 1. {
            let initial = self.shape.at(self.phase as f32);
            initial + (x - initial) * gain as f32
        } else {
            x
        }
    }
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
