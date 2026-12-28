// SPDX-License-Identifier: GPL-3.0-or-later
use aurixon_dsp::interpolate_four;
use base64::{engine::general_purpose::STANDARD, Engine as _};
use realfft::RealFftPlanner;
use serde_json::Value;

#[path = "file_wave.rs"]
mod file_wave;
const N: usize = 2048;
#[derive(Clone, Copy, PartialEq, Default)]
struct Morph(i32, f32, u32);
struct Frame {
    spectrum: Vec<realfft::num_complex::Complex32>,

    position: f32,
}
impl Frame {
    fn new(
        position: f32,
        mut wave: Vec<f32>,
        remove_dc: bool,
        planner: &mut RealFftPlanner<f32>,
    ) -> Self {
        let fft = planner.plan_fft_forward(N);

        let mut spectrum = fft.make_output_vec();
        fft.process(&mut wave, &mut spectrum).unwrap();
        if remove_dc {
            spectrum[0] = Default::default();
        }
        Self { position, spectrum }
    }
}
// Reuse preallocated band-limited waves so importing a 257-frame bank
// does not allocate ten full PCM buffers for every individual frame.
struct Cache {
    cached: [Option<(usize, Morph)>; 10],
    levels: Vec<Vec<f32>>,
}
impl Cache {
    fn sample(
        &mut self,
        frame: &Frame,
        index: usize,
        phase: f32,
        level: usize,
        morph: Morph,
        work: &mut aurixon_dsp::SpectralWork,
    ) -> f32 {
        if self.cached[level] != Some((index, morph)) {
            work.render(
                &frame.spectrum,
                morph.0,
                morph.1,
                morph.2,
                N / 2 >> level,
                &mut self.levels[level],
            );
            self.cached[level] = Some((index, morph));
        }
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
    cache: Vec<Cache>,
    slots: Vec<usize>,
    next: usize,
    morph: Morph,
    work: aurixon_dsp::SpectralWork,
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
        if component["type"] == "Audio File Source" {
            if let Some((waves, range)) = file_wave::read(component, planner, remove_dc) {
                frames = waves;
                span = range;
            }
        } else if let Some(keys) = component["keyframes"].as_array() {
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
                for sample in &mut frame.spectrum {
                    *sample *= 2.0 / span;
                }
            }
        }
        Self {
            slots: vec![usize::MAX; frames.len()],
            next: 0,
            cache: (0..frames.len().min(16))
                .map(|_| Cache {
                    cached: [None; 10],
                    levels: vec![vec![0.; N]; 10],
                })
                .collect(),
            frames,
            stepped,
            morph: Morph::default(),
            work: Default::default(),
        }
    }
    pub fn morph(&mut self, kind: i32, amount: f32, pattern: u32) {
        self.morph = if kind == 0 {
            Morph::default()
        } else {
            Morph(kind, amount, if kind == 6 { pattern } else { 0 })
        };
    }
    fn slot(&mut self, index: usize) -> usize {
        let old = self.slots[index];
        if old != usize::MAX && self.next.wrapping_sub(old) <= self.cache.len() {
            return old % self.cache.len();
        }
        self.slots[index] = self.next;
        let slot = self.next % self.cache.len();
        self.next = self.next.wrapping_add(1);
        slot
    }
    pub fn sample(&mut self, pos: f32, phase: f32, level: usize) -> f32 {
        let b = self.frames.partition_point(|f| f.position <= pos);
        let a = b.saturating_sub(1);
        let first = self.slot(a);
        let x =
            self.cache[first].sample(&self.frames[a], a, phase, level, self.morph, &mut self.work);
        if self.stepped || b >= self.frames.len() || a == b || pos == self.frames[a].position {
            return x;
        }
        let other = self.slot(b);
        x + (self.cache[other].sample(&self.frames[b], b, phase, level, self.morph, &mut self.work)
            - x)
            * (pos - self.frames[a].position)
            / (self.frames[b].position - self.frames[a].position)
    }
}

pub struct Sample(aurixon_dsp::StereoSample);
impl std::ops::Deref for Sample {
    type Target = aurixon_dsp::StereoSample;
    fn deref(&self) -> &Self::Target {
        &self.0
    }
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
        let rate = doc["sample_rate"]
            .as_u64()
            .unwrap_or(44100)
            .clamp(1, 1536000) as u32;
        Self(aurixon_dsp::StereoSample::new(left, right, rate))
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    #[test]
    fn sampler_scan_uses_position_in_both_directions() {
        let sample = aurixon_dsp::StereoSample::new(
            (0..48000).map(|x| x as f32 / 48000.).collect(),
            vec![],
            48000,
        );
        let mut state = sample.start(0.);
        let params = aurixon_dsp::PlayParams {
            step: 1.,
            output_rate: 48000.,
            bounce: false,
            repeat: false,
            formant: false,
        };
        for pos in [0.25, 0.85, 0.12] {
            let mut frame = [0.; 2];
            for _ in 0..2000 {
                frame = sample.next_frame(&mut state, params, Some(pos))
            }
            assert!((frame[0] - pos).abs() < 0.04 && frame[0] == frame[1]);
        }
    }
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
        let mut table = Table::load(&doc, &mut planner);
        assert!((table.sample(31., 0.25, 0) - 1.).abs() < 1e-5);
        assert!((table.sample(32., 0.25, 0) + 1.).abs() < 1e-5);
        doc["groups"][0]["components"][0]["interpolation_style"] = json!(1);
        doc["remove_all_dc"] = json!(false);
        doc["full_normalize"] = json!(false);
        let mut table = Table::load(&doc, &mut planner);
        assert!((table.sample(16., 0.25, 0) - 0.125).abs() < 1e-5);
    }
}
