// SPDX-License-Identifier: GPL-3.0-or-later

use realfft::{num_complex::Complex32, RealFftPlanner, RealToComplex};
use std::{
    f32::consts::TAU,
    slice,
    sync::{Arc, OnceLock},
};

const FFT_SIZE: usize = 4096;
const BINS: usize = FFT_SIZE / 2;
const HOP: usize = FFT_SIZE / 8;
const PARTIALS: usize = 24;

fn window() -> &'static [f32; FFT_SIZE] {
    static WINDOW: OnceLock<[f32; FFT_SIZE]> = OnceLock::new();
    WINDOW.get_or_init(|| {
        std::array::from_fn(|i| 0.5 - 0.5 * (TAU * i as f32 / FFT_SIZE as f32).cos())
    })
}

#[derive(Clone, Copy)]
struct ColorPartial {
    source_phase: [f32; 2],
    target_phase: [f32; 2],
    source_step: [f32; 2],
    target_step: [f32; 2],
    i1: [f32; 8],
    q1: [f32; 8],
    i2: [f32; 8],
    q2: [f32; 8],
    coefficient: f32,
    level: f32,
    goal: f32,
    frequency: f32,
    active: bool,
    assigned: bool,
}

impl Default for ColorPartial {
    fn default() -> Self {
        Self {
            source_phase: [1.0, 0.0],
            target_phase: [1.0, 0.0],
            source_step: [1.0, 0.0],
            target_step: [1.0, 0.0],
            i1: [0.0; 8],
            q1: [0.0; 8],
            i2: [0.0; 8],
            q2: [0.0; 8],
            coefficient: 0.0,
            level: 0.0,
            goal: 0.0,
            frequency: 0.0,
            active: false,
            assigned: false,
        }
    }
}

#[derive(Clone, Copy, Default)]
struct Peak {
    frequency: f32,
    power: f32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct ColorSettings {
    pub rate: f32,
    pub low: f32,
    pub high: f32,
    pub fine: f32,
    pub mask: i32,
}

pub struct ColorRetuner {
    fft: Arc<dyn RealToComplex<f32>>,
    window: &'static [f32; FFT_SIZE],
    time: Vec<f32>,
    scratch: Vec<Complex32>,
    left: Vec<f32>,
    right: Vec<f32>,
    spectrum_left: Vec<Complex32>,
    spectrum_right: Vec<Complex32>,
    previous_spectrum: Vec<Complex32>,
    previous_power: Vec<f32>,
    partials: [ColorPartial; PARTIALS],
    write: usize,
    frames: usize,
    decimation: usize,
    stride: usize,
    silent_frames: usize,
    stereo_frames: usize,
    phase_valid: bool,
    running: bool,
    rate: f32,
    fade: f32,
    accumulated: [f32; 2],
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_color_pitch_classes(root: i32, scale: i32, custom: i32) -> i32 {
    const MASKS: [i32; 17] = [
        0xab5, 0x5ad, 0x9ad, 0x295, 0x4a9, 0x5ab, 0x555, 0x081, 0x001, 0x2b5, 0x4ad, 0xaad, 0x4e9,
        0x091, 0x089, 0x6ad, 0xfff,
    ];
    const ALL: i32 = 0xfff;
    if scale == MASKS.len() as i32 {
        return match custom & ALL {
            0 => ALL,
            selected => selected,
        };
    }
    let mask = MASKS[scale.clamp(0, MASKS.len() as i32 - 1) as usize];
    let root = root.clamp(0, 11);
    ((mask << root) | (mask >> (12 - root))) & ALL
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_color_target_frequency(frequency: f32, mask: i32, fine: f32) -> f32 {
    if frequency <= 0.0 || !frequency.is_finite() || !fine.is_finite() || mask & 0xfff == 0 {
        return frequency;
    }
    let adjustment = fine * 0.01;
    let note = 69.0 + 12.0 * (frequency / 440.0).log2() - adjustment;
    let mut below = note.floor() as i32;
    let mut above = below + 1;
    let selected = |key: i32| mask & (1 << key.rem_euclid(12)) != 0;
    while !selected(below) {
        below -= 1;
    }
    while !selected(above) {
        above += 1;
    }
    let nearest = if note - below as f32 <= above as f32 - note {
        below
    } else {
        above
    };
    440.0 * ((nearest as f32 - 69.0 + adjustment) / 12.0).exp2()
}

impl ColorRetuner {
    pub fn new() -> Self {
        static PLAN: OnceLock<Arc<dyn RealToComplex<f32>>> = OnceLock::new();
        let fft = PLAN
            .get_or_init(|| RealFftPlanner::new().plan_fft_forward(FFT_SIZE))
            .clone();
        Self {
            window: window(),
            time: fft.make_input_vec(),
            scratch: fft.make_scratch_vec(),
            left: vec![0.0; FFT_SIZE],
            right: vec![0.0; FFT_SIZE],
            spectrum_left: fft.make_output_vec(),
            spectrum_right: fft.make_output_vec(),
            previous_spectrum: vec![Complex32::default(); BINS],
            previous_power: vec![0.0; BINS],
            fft,
            partials: [ColorPartial::default(); PARTIALS],
            write: 0,
            frames: 0,
            decimation: 0,
            stride: 1,
            silent_frames: FFT_SIZE,
            stereo_frames: 0,
            phase_valid: false,
            running: false,
            rate: 0.0,
            fade: 0.0,
            accumulated: [0.0; 2],
        }
    }

    fn clear_history(&mut self) {
        self.left.fill(0.0);
        self.right.fill(0.0);
        self.partials.fill(ColorPartial::default());
        self.write = 0;
        self.frames = 0;
        self.decimation = 0;
        self.stereo_frames = 0;
        self.silent_frames = FFT_SIZE;
        self.accumulated = [0.0; 2];
        self.phase_valid = false;
        self.running = false;
    }

    fn capture(&mut self, left: f32, right: f32) -> bool {
        self.accumulated[0] += left;
        self.accumulated[1] += right;
        self.decimation += 1;
        if self.decimation != self.stride {
            return false;
        }
        let index = self.write;
        self.stereo_frames -= usize::from(self.left[index] != self.right[index]);
        self.left[index] = self.accumulated[0] / self.stride as f32;
        self.right[index] = self.accumulated[1] / self.stride as f32;
        self.stereo_frames += usize::from(self.left[index] != self.right[index]);
        let peak = self.left[index].abs().max(self.right[index].abs());
        self.silent_frames = if peak > 0.00001 {
            0
        } else {
            (self.silent_frames + 1).min(FFT_SIZE)
        };
        self.write = (index + 1) % FFT_SIZE;
        self.accumulated = [0.0; 2];
        self.decimation = 0;
        self.frames += 1;
        self.frames == HOP
    }

    fn process<const LANES: usize>(
        &mut self,
        input: Option<&[[f32; LANES]]>,
        output: &mut [[f32; LANES]],
        amount: &[[f32; LANES]],
        settings: ColorSettings,
    ) {
        if self.rate != settings.rate {
            self.clear_history();
            self.rate = settings.rate;
            self.stride = ((self.rate / 48000.0).round() as usize).max(1);
            self.fade = -(-1.0 / (self.rate * 0.018)).exp_m1();
        }
        let mut start = 0;
        for (index, mix) in amount.iter().enumerate() {
            let sample = input.unwrap_or(output)[index];
            if mix[0] <= 0.0 && mix[1] <= 0.0 {
                self.render(input, output, amount, start..index);
                output[index] = sample;
                start = index + 1;
                if self.running {
                    self.clear_history();
                }
                continue;
            }
            self.running = true;
            if self.capture(sample[0], sample[1]) {
                // The frame that closes the analysis window uses the new coefficients.
                self.render(input, output, amount, start..index);
                start = index;
                self.frames = 0;
                if self.silent_frames < FFT_SIZE {
                    self.analyse(settings, mix[0] > 1.0 || mix[1] > 1.0);
                } else {
                    self.phase_valid = false;
                    for partial in &mut self.partials {
                        partial.goal = 0.0;
                    }
                }
            }
        }
        self.render(input, output, amount, start..amount.len());
    }

    fn render<const LANES: usize>(
        &mut self,
        input: Option<&[[f32; LANES]]>,
        output: &mut [[f32; LANES]],
        amount: &[[f32; LANES]],
        span: std::ops::Range<usize>,
    ) {
        if !span.is_empty() {
            render_span(
                input.map(|audio| &audio[span.clone()]),
                &mut output[span.clone()],
                &amount[span],
                &mut self.partials,
                self.fade,
            );
        }
    }

    fn analyse(&mut self, settings: ColorSettings, include_in_tune: bool) {
        fn transform(
            plan: &dyn RealToComplex<f32>,
            write: usize,
            window: &[f32],
            signal: &[f32],
            time: &mut [f32],
            spectrum: &mut [Complex32],
            scratch: &mut [Complex32],
        ) {
            for (i, (sample, weight)) in time.iter_mut().zip(window).enumerate() {
                *sample = signal[(write + i) % FFT_SIZE] * weight;
            }
            // All buffers use this plan's required lengths and are allocated at construction.
            plan.process_with_scratch(time, spectrum, scratch)
                .expect("COLOR FFT buffer sizes");
        }

        transform(
            self.fft.as_ref(),
            self.write,
            self.window,
            &self.left,
            &mut self.time,
            &mut self.spectrum_left,
            &mut self.scratch,
        );
        let stereo = self.stereo_frames != 0;
        if stereo {
            transform(
                self.fft.as_ref(),
                self.write,
                self.window,
                &self.right,
                &mut self.time,
                &mut self.spectrum_right,
                &mut self.scratch,
            );
        }
        let right = if stereo {
            &self.spectrum_right
        } else {
            &self.spectrum_left
        };
        let mut power = [0.0; BINS];
        let mut strongest = [false; BINS];
        for bin in 0..BINS {
            let left = self.spectrum_left[bin].norm_sqr();
            let other = right[bin];
            power[bin] = left + other.re * other.re + other.im * other.im;
            strongest[bin] = left < 0.5 * power[bin];
        }
        let resolution = self.rate / (self.stride * FFT_SIZE) as f32;
        let threshold = (power.iter().copied().fold(0.0_f32, f32::max) * 0.00016).max(1.0e-7);
        let mut peaks = [Peak::default(); PARTIALS];
        let mut quietest = 0;
        for bin in 1..BINS - 1 {
            let value = if strongest[bin] {
                right[bin]
            } else {
                self.spectrum_left[bin]
            };
            let center = power[bin];
            let bin_frequency = bin as f32;
            if center > peaks[quietest].power
                && center >= threshold
                && center > power[bin - 1]
                && center >= power[bin + 1]
                && (bin_frequency + 0.95) * resolution >= settings.low
                && (bin_frequency - 0.95) * resolution <= settings.high
            {
                let a = power[bin - 1].max(1.0e-12).ln();
                let b = center.ln();
                let c = power[bin + 1].max(1.0e-12).ln();
                let mut offset = (0.5 * (a - c) / (a - 2.0 * b + c).min(-1.0e-6)).clamp(-0.5, 0.5);
                if self.phase_valid && self.previous_power[bin] >= threshold {
                    const STEP: f32 = TAU * HOP as f32 / FFT_SIZE as f32;
                    let delta =
                        value.arg() - self.previous_spectrum[bin].arg() - STEP * bin_frequency;
                    let measured = (-TAU).mul_add((delta / TAU).round_ties_even(), delta) / STEP;
                    if (measured - offset).abs() < 0.45 {
                        offset = measured;
                    }
                }
                let frequency = (bin_frequency + offset) * resolution;
                if frequency >= settings.low && frequency <= settings.high {
                    peaks[quietest] = Peak {
                        frequency,
                        power: center,
                    };
                    quietest = 0;
                    for index in 1..PARTIALS {
                        if peaks[index].power < peaks[quietest].power {
                            quietest = index;
                        }
                    }
                }
            }
            self.previous_spectrum[bin] = value;
        }
        self.previous_power.copy_from_slice(&power);
        self.phase_valid = true;
        self.assign_partials(&mut peaks, settings, include_in_tune);
    }

    fn assign_partials(
        &mut self,
        peaks: &mut [Peak],
        settings: ColorSettings,
        include_in_tune: bool,
    ) {
        peaks.sort_unstable_by(|a, b| b.power.total_cmp(&a.power));
        for partial in &mut self.partials {
            partial.goal = 0.0;
            partial.assigned = false;
        }
        for peak in peaks.iter().take_while(|peak| peak.power != 0.0) {
            let frequency = peak.frequency;
            let target =
                aurixon_dsp_color_target_frequency(frequency, settings.mask, settings.fine);
            let in_tune = (target - frequency).abs() < frequency * 0.0006;
            if target >= 0.46 * self.rate || (in_tune && !include_in_tune) {
                continue;
            }
            let mut best = None;
            let mut available = None;
            let mut distance = (frequency * 0.028).max(2.0);
            for (index, partial) in self.partials.iter().enumerate() {
                let difference = (partial.frequency - frequency).abs();
                if !partial.active {
                    available = Some(index);
                } else if !partial.assigned && difference < distance {
                    distance = difference;
                    best = Some(index);
                }
            }
            let Some(index) = best.or(available) else {
                continue;
            };
            let partial = &mut self.partials[index];
            if !partial.active {
                *partial = ColorPartial {
                    active: true,
                    ..ColorPartial::default()
                };
            }
            let bandwidth = (frequency * 0.019).clamp(3.0, 180.0);
            partial.coefficient = -(-TAU * bandwidth / self.rate).exp_m1();
            fn oscillator_step(phase: f32) -> [f32; 2] {
                let (sine, cosine) = phase.sin_cos();
                [cosine, sine]
            }
            fn normalize([real, imag]: [f32; 2]) -> [f32; 2] {
                let length = real.hypot(imag);
                [real / length, imag / length]
            }
            partial.source_step = oscillator_step(TAU * frequency / self.rate);
            partial.source_phase = normalize(partial.source_phase);
            if in_tune {
                partial.target_step = partial.source_step;
                partial.target_phase = partial.source_phase;
            } else {
                partial.target_step = oscillator_step(TAU * target / self.rate);
                partial.target_phase = normalize(partial.target_phase);
            }
            partial.frequency = frequency;
            partial.goal = 1.0;
            partial.assigned = true;
        }
    }
}

#[inline]
fn rotate([real, imaginary]: [f32; 2], [cosine, sine]: [f32; 2]) -> [f32; 2] {
    [
        real * cosine - imaginary * sine,
        real * sine + imaginary * cosine,
    ]
}

#[inline]
fn render_partial<const LANES: usize, const BOOST: bool>(
    partial: &mut ColorPartial,
    input: &[[f32; LANES]],
    correction: &mut [[f32; LANES]],
    tuned: &mut [[f32; LANES]],
    fade: f32,
) {
    let mut i1: [f32; LANES] = std::array::from_fn(|lane| partial.i1[lane]);
    let mut q1: [f32; LANES] = std::array::from_fn(|lane| partial.q1[lane]);
    let mut i2: [f32; LANES] = std::array::from_fn(|lane| partial.i2[lane]);
    let mut q2: [f32; LANES] = std::array::from_fn(|lane| partial.q2[lane]);
    let mut source = partial.source_phase;
    let mut target = partial.target_phase;
    let mut level = partial.level;
    let coefficient = partial.coefficient;
    let goal = partial.goal;

    for ((sample, correction), tuned) in input.iter().zip(correction).zip(tuned) {
        level += (goal - level) * fade;
        let gain = 2.0 * level;
        let real_difference = target[0] - source[0];
        let imag_difference = target[1] - source[1];
        for lane in 0..LANES {
            i1[lane] += (sample[lane] * source[0] - i1[lane]) * coefficient;
            q1[lane] += (sample[lane] * -source[1] - q1[lane]) * coefficient;
            i2[lane] += (i1[lane] - i2[lane]) * coefficient;
            q2[lane] += (q1[lane] - q2[lane]) * coefficient;
            correction[lane] += (i2[lane] * real_difference - q2[lane] * imag_difference) * gain;
            if BOOST {
                tuned[lane] += (i2[lane] * target[0] - q2[lane] * target[1]) * gain;
            }
        }
        source = rotate(source, partial.source_step);
        target = rotate(target, partial.target_step);
        if goal == 0.0 && level < 0.002 {
            partial.active = false;
            break;
        }
    }

    partial.i1[..LANES].copy_from_slice(&i1);
    partial.q1[..LANES].copy_from_slice(&q1);
    partial.i2[..LANES].copy_from_slice(&i2);
    partial.q2[..LANES].copy_from_slice(&q2);
    partial.source_phase = source;
    partial.target_phase = target;
    partial.level = level;
}

fn render_span<const LANES: usize>(
    input: Option<&[[f32; LANES]]>,
    output: &mut [[f32; LANES]],
    amount: &[[f32; LANES]],
    partials: &mut [ColorPartial],
    fade: f32,
) {
    if partials.iter().all(|partial| !partial.active) {
        if let Some(input) = input {
            output.copy_from_slice(input);
        }
        return;
    }
    const BLOCK: usize = 64;
    for (block, (output, amount)) in output
        .chunks_mut(BLOCK)
        .zip(amount.chunks(BLOCK))
        .enumerate()
    {
        let mut correction = [[0.0; LANES]; BLOCK];
        let mut tuned = [[0.0; LANES]; BLOCK];
        let frames = output.len();
        let input = input.map(|input| &input[block * BLOCK..][..frames]);
        let boosting = amount.iter().any(|mix| mix[0] > 1.0 || mix[1] > 1.0);
        // Keep a partial's filter state in registers across frames, while summing
        // partials in the same order as the original sample-by-sample renderer.
        for partial in partials.iter_mut().filter(|partial| partial.active) {
            let samples = input.unwrap_or(output);
            if boosting {
                render_partial::<LANES, true>(
                    partial,
                    samples,
                    &mut correction[..frames],
                    &mut tuned[..frames],
                    fade,
                );
            } else {
                render_partial::<LANES, false>(
                    partial,
                    samples,
                    &mut correction[..frames],
                    &mut tuned[..frames],
                    fade,
                );
            }
        }
        for index in 0..frames {
            let sample = input.unwrap_or(output)[index];
            let mix = amount[index];
            let boost_this_frame = mix[0] > 1.0 || mix[1] > 1.0;
            for lane in 0..LANES {
                let strength = mix[lane].min(10.0).max(0.0);
                let blend = strength.min(1.0);
                let tuned_signal = if boost_this_frame {
                    tuned[index][lane]
                } else {
                    0.0
                };
                output[index][lane] = sample[lane]
                    + correction[index][lane] * blend
                    + tuned_signal * (strength - blend);
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn renders_the_same_in_place_with_any_block_boundary() {
        let state = || ColorPartial {
            source_step: [0.8, 0.6],
            target_step: [0.6, 0.8],
            coefficient: 0.3,
            level: 0.004,
            active: true,
            ..ColorPartial::default()
        };
        let input = [[0.2, 0.7, -0.3, -0.1, 0.4, 0.6, -0.2, 0.5]; 94];
        let mut amount = [[0.5; 8]; 94];
        amount[16..72].fill([10.0; 8]);
        let mut output = [[0.0; 8]; 94];
        let mut in_place = input;
        let mut reference_state = state();
        let mut in_place_state = state();
        render_span(
            Some(&input),
            &mut output,
            &amount,
            slice::from_mut(&mut reference_state),
            0.01,
        );
        for (audio, amount) in in_place.chunks_mut(29).zip(amount.chunks(29)) {
            render_span(
                None,
                audio,
                amount,
                slice::from_mut(&mut in_place_state),
                0.01,
            );
        }
        assert_eq!(output, in_place);
        assert_ne!(output[24], input[24]);
        assert_eq!(output[93], input[93]);
        assert!(!reference_state.active);
        assert!(!in_place_state.active);
    }

    #[test]
    fn retunes_a_stereo_stream_across_hops_and_resets_on_bypass() {
        let mut effect = ColorRetuner::new();
        let mut settings = ColorSettings {
            rate: 48000.0,
            low: 20.0,
            high: 20000.0,
            fine: 0.0,
            mask: 0x5ad,
        };
        for rate in [48000.0, 96000.0] {
            settings.rate = rate;
            let input: Vec<[f32; 4]> = (0..(rate * 0.4) as usize)
                .map(|i| {
                    let phase = TAU * i as f32 / rate;
                    let left = (278.0 * phase).sin() * 0.08;
                    let right = (446.0 * phase).sin() * 0.08;
                    [left, right, left, right]
                })
                .collect();
            let mut output = input.clone();
            for audio in output.chunks_mut(97) {
                let amount = [[10.0; 4]; 97];
                effect.process(None, audio, &amount[..audio.len()], settings);
            }
            let steady = &output[output.len() / 2..];
            for (lane, (target, source)) in [(293.66, 278.0), (466.16, 446.0)].iter().enumerate() {
                let magnitude = |frequency| {
                    steady
                        .iter()
                        .enumerate()
                        .map(|(i, frame)| {
                            Complex32::from_polar(frame[lane], TAU * frequency * i as f32 / rate)
                        })
                        .sum::<Complex32>()
                        .norm()
                };
                assert!(magnitude(target) > 7.0 * magnitude(source));
            }
            let tail = &input[input.len() - 8..];
            let mut bypass = [[0.0; 4]; 8];
            effect.process(Some(tail), &mut bypass, &[[0.0; 4]; 8], settings);
            assert_eq!(tail, &bypass);
            assert!(!effect.running && !effect.phase_valid);
            assert!(effect.partials.iter().all(|partial| !partial.active));
        }
    }
}

unsafe fn render_packed<const LANES: usize>(
    input: *const f32,
    output: *mut f32,
    amount: *const f32,
    frames: usize,
    effect: &mut ColorRetuner,
    settings: ColorSettings,
) {
    let input = if input == output.cast_const() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(input.cast(), frames) })
    };
    let output = unsafe { slice::from_raw_parts_mut(output.cast(), frames) };
    let amount = unsafe { slice::from_raw_parts(amount.cast(), frames) };
    effect.process::<LANES>(input, output, amount, settings);
}

/// Creates an independent effect, sharing its transform plan and Hann window.
#[no_mangle]
pub extern "C" fn aurixon_dsp_color_create() -> *mut ColorRetuner {
    Box::into_raw(Box::new(ColorRetuner::new()))
}

/// # Safety
/// `effect` must be owned by the caller and returned by `aurixon_dsp_color_create`.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_color_destroy(effect: *mut ColorRetuner) {
    drop(unsafe { Box::from_raw(effect) });
}

/// # Safety
/// `effect` must be live and exclusively accessible.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_color_reset(effect: *mut ColorRetuner) {
    unsafe { &mut *effect }.clear_history();
}

/// Renders COLOR, including spectrum capture, targeting, and retuning.
///
/// # Safety
/// Buffers must be valid for `frames * lanes` floats. Audio input and output
/// may be the same buffer. The distinct audio and amount buffers and effect
/// state must be disjoint, and `effect` must be live and exclusively accessible.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_color_process(
    effect: *mut ColorRetuner,
    input: *const f32,
    output: *mut f32,
    amount: *const f32,
    frames: usize,
    lanes: usize,
    settings: ColorSettings,
) {
    if frames == 0 {
        return;
    }
    let effect = unsafe { &mut *effect };
    match lanes {
        4 => unsafe { render_packed::<4>(input, output, amount, frames, effect, settings) },
        8 => unsafe { render_packed::<8>(input, output, amount, frames, effect, settings) },
        _ => unreachable!("COLOR requires four or eight packed audio lanes"),
    }
}
