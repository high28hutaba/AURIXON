// SPDX-License-Identifier: GPL-3.0-or-later
// Audio File Source windowing and spectral transitions follow the 3.x
// FileSource and WaveSourceKeyframe implementations (Matt Tytel).
use super::*;
use realfft::num_complex::Complex32;

fn crossfade(a: &mut [f32], b: &mut [f32], t: f32, planner: &mut RealFftPlanner<f32>) {
    let fft = planner.plan_fft_forward(N);
    let mut x = fft.make_output_vec();
    let mut y = fft.make_output_vec();
    fft.process(a, &mut x).unwrap();
    fft.process(b, &mut y).unwrap();
    for (i, (u, v)) in x.iter_mut().zip(y).enumerate() {
        if i == 0 || i == N / 2 {
            *u = Complex32::new(u.re + (v.re - u.re) * t, 0.);
        } else {
            let mag = u.norm().sqrt() * (1. - t) + v.norm().sqrt() * t;
            let angle = if u.norm_sqr() == 0. {
                v.arg()
            } else {
                u.arg() + (u.conj() * v).arg() * t
            };
            *u = Complex32::from_polar(mag * mag, angle);
        }
    }
    planner.plan_fft_inverse(N).process(&mut x, a).unwrap();
    for v in a {
        *v /= N as f32;
    }
}
pub(super) fn read(
    c: &Value,
    planner: &mut RealFftPlanner<f32>,
    remove_dc: bool,
) -> Option<(Vec<Frame>, f32)> {
    let encoded = c["audio_file"].as_str()?;
    if encoded.len() > 48 * 1024 * 1024 {
        return None;
    }
    let bytes = STANDARD.decode(encoded).ok()?;
    if bytes.len() < 2 || bytes.len() % 2 != 0 {
        return None;
    }
    let data: Vec<_> = bytes
        .chunks_exact(2)
        .map(|b| i16::from_le_bytes([b[0], b[1]]) as f32 / 32768.)
        .collect();
    let mut keys: Vec<_> = c["keyframes"]
        .as_array()?
        .iter()
        .take(257)
        .filter_map(|k| {
            let index = k["position"].as_u64()?.min(256) as usize;
            let start = k["start_position"].as_f64()?.clamp(0., data.len() as f64);
            let fade = k["window_fade"].as_f64().unwrap_or(1.).clamp(0., 1.);
            Some((index, start, fade))
        })
        .collect();
    keys.sort_by_key(|k| k.0);
    let end = keys.last()?.0;
    let size = c["window_size"].as_f64().unwrap_or(N as f64);
    if !(1.0..=16_777_216.).contains(&size) {
        return None;
    }
    let ratio = size / N as f64;
    let mode = c["fade_style"].as_u64().unwrap_or(0);
    let normalize = c["normalize_mult"].as_bool().unwrap_or(true);
    let gain = c["normalize_gain"].as_bool() == Some(true);
    let sample = |pos: f64| {
        let pos = pos.clamp(0., (data.len() - 1) as f64);
        let i = pos as usize;
        let get = |i: usize| data[i.min(data.len() - 1)];
        interpolate_four(
            [get(i.saturating_sub(1)), get(i), get(i + 1), get(i + 2)],
            pos.fract() as f32,
        )
    };
    let mut frames = Vec::with_capacity(end + 1);
    let style = c["phase_style"].as_u64().unwrap_or(0);
    let mut phase = vec![0f32; N / 2 + 1];
    if style == 1 {
        for (i, a) in phase.iter_mut().enumerate() {
            *a = if i % 2 == 0 { -0.5 } else { 0.5 };
        }
    } else if style == 2 {
        aurixon_dsp::waveform_noise(c["random_seed"].as_i64().unwrap_or(0) as u32, &mut phase);
    }
    let mut span = 0f32;
    let mut wave = vec![0.; N];
    let mut next = vec![0.; N];
    for i in 0..=end {
        let right = keys.partition_point(|k| k.0 <= i);
        let (p, start, fade) = keys[right.saturating_sub(1)];
        let (q, to, fade_to) = keys[right.min(keys.len() - 1)];
        let mix = if p == q || c["interpolation_style"].as_i64() == Some(0) {
            0.
        } else {
            (i - p) as f64 / (q - p) as f64
        };
        let start = start + (to - start) * mix;
        let cycle = start / size;
        let base = cycle.floor() * size;
        let frac = cycle.fract() as f32;
        if mode == 0 {
            let offset = (start / ratio + size * 0.5 + N as f64 * 0.5) as usize % N;
            for j in 0..N {
                wave[(j + offset) % N] = sample(start + j as f64 * ratio);
            }
            let count = ((fade + (fade_to - fade) * mix) * N as f64) as usize;
            for j in 0..count {
                let t = j as f64 / (count - 1).max(1) as f64;
                let a = &mut wave[(j + offset) % N];
                let weight = (0.5 + 0.5 * (std::f64::consts::PI * t).cos()) as f32;
                *a += (sample(start + size + t * count as f64 * ratio) - *a) * weight;
            }
        } else {
            for j in 0..N {
                let pos = base + j as f64 * ratio;
                wave[j] = sample(pos);
                if mode >= 2 && frac > 0. {
                    next[j] = sample(pos + size);
                    if mode == 2 {
                        wave[j] += (next[j] - wave[j]) * frac;
                    }
                }
            }
            if mode == 3 && frac > 0. {
                crossfade(&mut wave, &mut next, frac, planner);
            }
        }
        if style == 1 || style == 2 {
            let fft = planner.plan_fft_forward(N);
            let mut bins = fft.make_output_vec();
            fft.process(&mut wave, &mut bins).unwrap();
            for (i, z) in bins.iter_mut().enumerate() {
                *z = Complex32::from_polar(z.norm(), phase[i] * std::f32::consts::PI);
            }
            bins[0].im = 0.;
            bins[N / 2].im = 0.;
            planner
                .plan_fft_inverse(N)
                .process(&mut bins, &mut wave)
                .unwrap();
            for value in &mut wave {
                *value /= N as f32;
            }
        }
        if normalize {
            let peak = wave.iter().fold(0f32, |a, x| a.max(x.abs()));
            if peak > 0. && (gain || peak > 1.) {
                for v in &mut wave {
                    *v /= peak;
                }
            }
        }
        let min = wave.iter().copied().fold(f32::INFINITY, f32::min);
        let max = wave.iter().copied().fold(f32::NEG_INFINITY, f32::max);
        span = span.max(max - min);
        frames.push(Frame::new(i as f32, wave.clone(), remove_dc, planner));
    }
    Some((frames, span))
}
#[test]
fn embedded_pcm_is_not_a_saw_and_can_scan() {
    let pcm: Vec<_> = (0..N * 2)
        .flat_map(|i| {
            let k = if i < N { 1. } else { 2. };
            ((i as f32 * std::f32::consts::TAU * k / N as f32)
                .sin()
                .mul_add(15000., 0.) as i16)
                .to_le_bytes()
        })
        .collect();
    let mut c = serde_json::json!({"type":"Audio File Source","window_size":N,"audio_file":STANDARD.encode(pcm),
    "keyframes":[{"position":0,"start_position":0},{"position":2,"start_position":N}]});
    for mode in 0..=3 {
        c["fade_style"] = Value::from(mode);
        let mut table = Table::load(
            &serde_json::json!({"groups":[{"components":[c]}],"full_normalize":true}),
            &mut RealFftPlanner::new(),
        );
        assert_eq!(table.frames.len(), 3);
        if mode > 0 {
            assert!((table.sample(0., 0.25, 0) - 1.).abs() < 0.001);
            assert!((table.sample(2., 0.125, 0) - 1.).abs() < 0.001);
        }
        assert!(table.sample(1., 0.125, 0).is_finite());
    }
}
