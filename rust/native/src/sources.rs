// SPDX-License-Identifier: GPL-3.0-or-later
use aurixon_dsp::interpolate_four;
use base64::{engine::general_purpose::STANDARD, Engine as _};
use realfft::RealFftPlanner;
use serde_json::Value;

const N: usize = 2048;
struct Frame {
    position: f32,
    levels: Vec<Vec<f32>>,
}
impl Frame {
    fn new(
        position: f32,
        mut wave: Vec<f32>,
        remove_dc: bool,
        planner: &mut RealFftPlanner<f32>,
    ) -> Self {
        let fft = planner.plan_fft_forward(N);
        let inverse = planner.plan_fft_inverse(N);
        let mut spectrum = fft.make_output_vec();
        fft.process(&mut wave, &mut spectrum).unwrap();
        if remove_dc {
            spectrum[0] = Default::default();
        }
        let mut levels = Vec::new();
        for i in 0..10 {
            let mut bins = spectrum.clone();
            bins[(N / 2 >> i)..].fill(Default::default());
            let mut data = vec![0.; N];
            inverse.process(&mut bins, &mut data).unwrap();
            for s in &mut data {
                *s /= N as f32;
            }
            levels.push(data);
        }
        Self { position, levels }
    }
    fn sample(&self, phase: f32, level: usize) -> f32 {
        let p = phase * N as f32;
        let i = p as usize;
        let w = &self.levels[level];
        interpolate_four(
            [
                w[i.wrapping_sub(1) & (N - 1)],
                w[i & (N - 1)],
                w[(i + 1) & (N - 1)],
                w[(i + 2) & (N - 1)],
            ],
            p.fract(),
        )
    }
}
pub struct Table {
    frames: Vec<Frame>,
    stepped: bool,
}
impl Table {
    pub fn load(doc: &Value, planner: &mut RealFftPlanner<f32>) -> Self {
        let mut frames = vec![];
        let component = &doc["groups"][0]["components"][0];
        let stepped = component["interpolation_style"].as_i64() == Some(0);
        let remove_dc = doc["remove_all_dc"].as_bool().unwrap_or(true);
        let mut span = 0f32;
        if let Some(keys) = doc["groups"][0]["components"][0]["keyframes"].as_array() {
            for frame in keys.iter().take(256) {
                let Some(encoded) = frame["wave_data"].as_str() else {
                    continue;
                };
                if encoded.len() > 11000 {
                    continue;
                }
                let Ok(data) = STANDARD.decode(encoded) else {
                    continue;
                };
                if data.len() != N * 4 {
                    continue;
                }
                let samples: Vec<_> = data
                    .chunks_exact(4)
                    .map(|x| f32::from_le_bytes(x.try_into().unwrap()))
                    .collect();
                if samples.iter().any(|v| !v.is_finite() || v.abs() > 4096.) {
                    continue;
                }
                let pos = frame["position"].as_u64().unwrap_or(0).min(256) as f32;
                let min = samples.iter().copied().fold(f32::INFINITY, f32::min);
                let max = samples.iter().copied().fold(f32::NEG_INFINITY, f32::max);
                span = span.max(max - min);
                frames.push(Frame::new(pos, samples, remove_dc, planner))
            }
        }
        if frames.is_empty() {
            frames.push(Frame::new(
                0.,
                (0..N).map(|i| 1. - 2. * i as f32 / N as f32).collect(),
                true,
                planner,
            ));
        }
        frames.sort_by(|a, b| a.position.total_cmp(&b.position));
        if doc["full_normalize"].as_bool() == Some(true) && span > 1e-12 && span != 2.0 {
            for frame in &mut frames {
                for sample in frame.levels.iter_mut().flatten() {
                    *sample *= 2.0 / span;
                }
            }
        }
        Self { frames, stepped }
    }
    pub fn sample(&self, pos: f32, phase: f32, level: usize) -> f32 {
        let b = self.frames.partition_point(|f| f.position <= pos);
        let a = b.saturating_sub(1);
        let x = self.frames[a].sample(phase, level);
        if self.stepped || b >= self.frames.len() || a == b {
            return x;
        }
        x + (self.frames[b].sample(phase, level) - x) * (pos - self.frames[a].position)
            / (self.frames[b].position - self.frames[a].position)
    }
}

#[derive(Default)]
pub struct Sample {
    data: Vec<[f32; 2]>,
    pub rate: f32,
}
impl Sample {
    pub fn load(doc: &Value) -> Self {
        fn channel(value: &Value) -> Vec<f32> {
            let Some(data) = value.as_str() else {
                return vec![];
            };
            let Ok(raw) = STANDARD.decode(data) else {
                return vec![];
            };
            raw.chunks_exact(2)
                .map(|x| i16::from_le_bytes([x[0], x[1]]) as f32 / 32768.)
                .collect()
        }
        let left = channel(&doc["samples"]);
        let right = channel(&doc["samples_stereo"]);
        let data = left
            .into_iter()
            .enumerate()
            .map(|(i, x)| [x, *right.get(i).unwrap_or(&x)])
            .collect();
        Self {
            data,
            rate: doc["sample_rate"]
                .as_u64()
                .unwrap_or(44100)
                .clamp(1, 1536000) as f32,
        }
    }
    pub fn length(&self) -> f64 {
        self.data.len() as f64
    }
    pub fn next(&self, pos: &mut f64, step: f64, repeat: bool, bounce: bool) -> [f32; 2] {
        let len = self.length();
        if len == 0. {
            return [0.; 2];
        }
        let period = if bounce { 2. * len } else { len };
        if *pos >= period {
            if !repeat {
                return [0.; 2];
            }
            *pos %= period;
        }
        let x = if *pos < len {
            *pos
        } else {
            (period - 1. - *pos).max(0.)
        };
        let i = x as usize;
        let last = self.data.len() - 1;
        let points = [i.saturating_sub(1), i, (i + 1).min(last), (i + 2).min(last)];
        *pos += step;
        std::array::from_fn(|ch| {
            interpolate_four(points.map(|j| self.data[j][ch]), x.fract() as f32)
        })
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    #[test]
    fn stepped_wave_source_and_normalization() {
        let frame = |position: i32, polarity: f32| {
            let wave: Vec<u8> = (0..N)
                .flat_map(|i| {
                    let phase = i as f32 * std::f32::consts::TAU / N as f32;
                    (0.5 * polarity * phase.sin() + 0.125).to_le_bytes()
                })
                .collect();
            json!({"position":position,"wave_data":STANDARD.encode(wave)})
        };
        let mut doc = json!({"remove_all_dc":true,"full_normalize":true,"groups":[
            {"components":[{"type":"Wave Source","interpolation_style":0,
                "keyframes":[frame(0,1.),frame(32,-1.)]}]}
        ]});
        let mut planner = RealFftPlanner::new();
        let table = Table::load(&doc, &mut planner);
        assert!((table.sample(31., 0.25, 0) - 1.).abs() < 1e-5);
        assert!((table.sample(32., 0.25, 0) + 1.).abs() < 1e-5);
        doc["groups"][0]["components"][0]["interpolation_style"] = json!(1);
        doc["remove_all_dc"] = json!(false);
        doc["full_normalize"] = json!(false);
        let table = Table::load(&doc, &mut planner);
        assert!((table.sample(16., 0.25, 0) - 0.125).abs() < 1e-5);
    }
}
