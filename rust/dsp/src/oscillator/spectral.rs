// SPDX-License-Identifier: GPL-3.0-or-later
// Spectral morph algorithms ported from spectral_morph.h (Copyright 2013-2019 Matt Tytel).

use crate::fft::{inverse_wave_bins, wave_inverse_plan, WAVE_BINS as HARMONICS, WAVE_SIZE as SIZE};
use realfft::{num_complex::Complex32, ComplexToReal};
use std::slice;

const RAND_STAGES: usize = 16;
const LAST_FRAME: f32 = 256.0;
const COMPLEX_FLOATS: usize = 2 * HARMONICS;

#[no_mangle]
extern "C" fn aurixon_osc_prepare_spectral_fft() {
    // Build the shared, immutable plan before processing any audio.
    wave_inverse_plan();
}

fn inverse_waveform(work: &mut [f32], plan: &dyn ComplexToReal<f32>) {
    let (interleaved, following) = work.split_at_mut(COMPLEX_FLOATS);
    let waveform = &mut following[..SIZE];
    let bins = unsafe {
        slice::from_raw_parts_mut(interleaved.as_mut_ptr().cast::<Complex32>(), HARMONICS)
    };
    inverse_wave_bins(bins, waveform, plan);
    interleaved[..SIZE].copy_from_slice(waveform);
    interleaved[SIZE..].fill(0.0);
}

// Generate the saved 3.x waveform phase and RAND AMP patterns using the
// same MT19937 sequence. These tables are prepared outside the audio callback.
pub fn waveform_noise(seed: u32, output: &mut [f32]) {
    let mut state = [0u32; 624];
    state[0] = seed;
    for i in 1..624 {
        let x = state[i - 1];
        state[i] = (x ^ (x >> 30))
            .wrapping_mul(1812433253)
            .wrapping_add(i as u32);
    }
    for (i, value) in output.iter_mut().enumerate() {
        let j = i % 624;
        let pair = (state[j] & 0x80000000) | (state[(j + 1) % 624] & 0x7fffffff);
        let mut x =
            state[(j + 397) % 624] ^ (pair >> 1) ^ if pair & 1 != 0 { 0x9908b0df } else { 0 };
        state[j] = x;
        x ^= x >> 11;
        x ^= (x << 7) & 0x9d2c5680;
        x ^= (x << 15) & 0xefc60000;
        x ^= x >> 18;
        *value = x as f32 / 2147483648. - 1.;
    }
}
#[test]
fn reference_seed() {
    let mut values = [0.; 3];
    waveform_noise(5489, &mut values);
    assert_eq!(
        values,
        [3499211612u32, 581869302, 3890346734].map(|n| n as f32 / 2147483648. - 1.)
    );
}
fn patterns() -> &'static [Vec<f32>] {
    static TABLES: std::sync::OnceLock<Vec<Vec<f32>>> = std::sync::OnceLock::new();
    TABLES.get_or_init(|| {
        (0..64)
            .map(|i| {
                let mut v = vec![0.; (RAND_STAGES + 1) * (HARMONICS + 1)];
                waveform_noise(i + 4, &mut v);
                v
            })
            .collect()
    })
}

/// Preallocated scratch shared by the keyframes of a native oscillator.
/// One job addresses one frame, so cross-frame time skew is handled separately.
pub struct SpectralWork {
    amp: Vec<f32>,
    unit: Vec<f32>,
    phase: Vec<f32>,
    random: &'static [Vec<f32>],
    work: Vec<f32>,
}
impl Default for SpectralWork {
    fn default() -> Self {
        wave_inverse_plan();
        Self {
            amp: vec![0.; SIZE + 8],
            unit: vec![0.; SIZE + 8],
            phase: vec![0.; SIZE + 8],
            random: patterns(),
            work: vec![0.; SIZE * 3],
        }
    }
}
impl SpectralWork {
    pub fn render(
        &mut self,
        bins: &[Complex32],
        shape: i32,
        amount: f32,
        pattern: u32,
        limit: usize,
        wave: &mut [f32],
    ) {
        assert_eq!(bins.len(), HARMONICS);
        assert_eq!(wave.len(), SIZE);
        let pattern = pattern.min(63);
        for (i, c) in bins.iter().enumerate() {
            let a = c.norm();
            self.amp[2 * i] = a;
            self.amp[2 * i + 1] = a;
            let inv = if a > 1e-20 { a.recip() } else { 0. };
            self.unit[2 * i] = c.re * inv;
            self.unit[2 * i + 1] = c.im * inv;
            if shape == 10 {
                self.phase[2 * i] = c.arg();
            }
        }
        let mut scaled = [if amount.is_finite() {
            amount.clamp(0., 1.)
        } else {
            0.5
        }];
        super::controls::scale_track(&mut scaled, 1, shape, true, false);
        // All reads here use the supplied slices. The pointer path in
        // fill_spectrum is only used for multi-frame jobs.
        let job = SpectralJob {
            amplitudes: std::ptr::null(),
            normalized: std::ptr::null(),
            phases: std::ptr::null(),
            random: std::ptr::null(),
            frame_count: 1,
            frame_stride: SIZE + 8,
            frame: 0,
            lanes: 4,
            harmonic: HARMONICS - 2,
            shape,
            amount: scaled[0],
        };
        self.work.fill(0.);
        fill_spectrum(
            &job,
            Spectrum {
                amplitudes: &self.amp,
                normalized: &self.unit,
            },
            &self.phase,
            &self.random[pattern as usize],
            &mut self.work,
        );
        self.work[2 * limit.min(HARMONICS - 1)..COMPLEX_FLOATS].fill(0.);
        inverse_waveform(&mut self.work, wave_inverse_plan());
        wave.copy_from_slice(&self.work[..SIZE]);
    }
}
#[test]
fn native_morph_bounds_and_identity() {
    let mut bins = vec![Complex32::default(); HARMONICS];
    bins[1].im = -(SIZE as f32) / 2.;
    let mut out = vec![0.; SIZE];
    let mut work = SpectralWork::default();
    for mode in 1..=10 {
        for amount in [0., 0.25, 0.5, 0.75, 1.] {
            work.render(&bins, mode, amount, 63, SIZE / 2, &mut out);
            assert!(out.iter().all(|v| v.is_finite()));
            if mode == 2 && amount == 0.5 {
                assert!((out[SIZE / 4] - 1.).abs() < 1e-4);
            }
        }
    }
}

#[repr(C)]
struct SpectralJob {
    amplitudes: *const f32,
    normalized: *const f32,
    phases: *const f32,
    random: *const f32,
    frame_count: usize,
    frame_stride: usize,
    frame: usize,
    lanes: usize,
    harmonic: usize,
    shape: i32,
    amount: f32,
}

struct Spectrum<'a> {
    amplitudes: &'a [f32],
    normalized: &'a [f32],
}

impl Spectrum<'_> {
    #[inline]
    fn component(&self, index: usize) -> f32 {
        self.amplitudes[index] * self.normalized[index]
    }
}

#[inline]
fn mix(from: f32, to: f32, amount: f32) -> f32 {
    from + (to - from) * amount
}

#[inline]
fn fraction(value: f32) -> f32 {
    value - value.floor()
}

#[inline]
fn fast_sin(phase: f32) -> f32 {
    let parabola = phase * (8.0 - 16.0 * phase.abs());
    parabola * (0.776 + 0.224 * parabola.abs())
}

#[inline]
pub(super) fn fast_log2(value: f32) -> f32 {
    let bits = value.to_bits();
    let integer = (bits >> 23) as i32 - 127;
    let t = f32::from_bits((bits & 0x7fffff) | (127 << 23));
    let cubic = t * (t * (t * (1.0 / 31.0) - (1.0 / 3.0)) + (10.0 / 7.0)) - (10.0 / 3.0);
    integer as f32 + (t * (t * cubic + 5.0) - (1819.0 / 651.0))
}

#[inline]
pub(super) fn fast_exp2(value: f32) -> f32 {
    let integer = (value + 0.5).floor();
    let t = value - integer;
    let integral = f32::from_bits(((integer as i32 + 127) as u32) << 23);
    let cubic =
        t * (t * (t * (32.0 / 24483.0) + 80.0 / 8161.0) + 1360.0 / 24483.0) + 1960.0 / 8161.0;
    integral * (t * (t * cubic + 16970.0 / 24483.0) + 1.0)
}

fn copy_spectrum(from: &Spectrum<'_>, to: &mut [f32], end: usize, zero_end: usize) {
    for (index, value) in to[..end].iter_mut().enumerate() {
        *value = from.component(index);
    }
    if end < zero_end {
        to[end..zero_end].fill(0.0);
    }
}

fn filter_spectrum(
    from: &Spectrum<'_>,
    to: &mut [f32],
    amount: f32,
    last_group: usize,
    lanes: usize,
    high_pass: bool,
) {
    let cutoff = fast_exp2(fast_log2(2.0) * (10.0 * amount));
    let cutoff = if high_pass {
        cutoff * ((HARMONICS + 1) as f32 / HARMONICS as f32)
    } else {
        cutoff + 1.0
    };
    let position = (last_group as f32 + 1.0).min(2.0 * cutoff / lanes as f32);
    let group = position as usize;
    let partial = (position
        - if high_pass {
            group
        } else {
            group.min(last_group)
        } as f32)
        * lanes as f32
        / 2.0;
    if high_pass {
        to[..group * lanes].fill(0.0);
        for index in group * lanes..(last_group + 1) * lanes {
            to[index] = from.component(index);
        }
        to[(last_group + 1) * lanes..SIZE + lanes].fill(0.0);
    } else {
        copy_spectrum(from, to, (group.min(last_group) + 1) * lanes, SIZE + lanes);
    }
    let boundary = if high_pass {
        group
    } else {
        group.min(last_group)
    };
    for (index, value) in to[boundary * lanes..][..lanes].iter_mut().enumerate() {
        let second = index % 4 >= 2;
        *value *= match (high_pass, partial >= 1.0, second) {
            (true, true, true) => 2.0 - partial,
            (true, true, false) => 0.0,
            (true, false, true) => 1.0,
            (true, false, false) => 1.0 - partial,
            (false, true, true) => partial - 1.0,
            (false, true, false) => 1.0,
            (false, false, true) => 0.0,
            (false, false, false) => partial,
        };
    }
}

fn vocode(from: &Spectrum<'_>, to: &mut [f32], shift: f32, harmonic: usize) {
    let last = harmonic.min((SIZE as f32 / (2.0 * shift)) as usize);
    for (bin, out) in to[..2 * (last + 1)].chunks_exact_mut(2).enumerate().skip(1) {
        let shifted = (bin as f32 * shift).max(1.0);
        let index = shifted as usize;
        let start = index - (bin + index) % 2;
        let weight = (shifted - start as f32) * 0.5;
        for part in 0..2 {
            out[part] = shift
                * mix(
                    from.component(2 * start + part),
                    from.component(2 * start + 4 + part),
                    weight,
                );
        }
    }
    if 2 * (last + 1) < SIZE {
        to[2 * (last + 1)..SIZE].fill(0.0);
    }
}

#[inline]
fn add_harmonic(from: &Spectrum<'_>, to: &mut [f32], bin: usize, destination: f32) {
    let index = destination as usize;
    let blend = destination - index as f32;
    let amplitude = from.amplitudes[2 * bin];
    let low = (1.0 - blend) * amplitude;
    let high = blend * amplitude;
    for part in 0..2 {
        let normalized = from.normalized[2 * bin + part];
        to[2 * index + part] += low * normalized;
        to[2 * index + 2 + part] += high * normalized;
    }
}

fn inharmonic(from: &Spectrum<'_>, to: &mut [f32], amount: f32, harmonic: usize, lanes: usize) {
    let scratch = SIZE + lanes;
    let shape = [0, 2, 1, 3];
    for group in 0..=SIZE / (2 * lanes) {
        for lane in 0..lanes {
            let index = (group * 4 + shape[lane % 4]) as f32;
            let power = fast_log2(index) * 0.1;
            let shift = fast_exp2(fast_log2(amount) * power);
            let index = (shift * (index - 1.0) + 1.0).max(1.0);
            to[scratch + 2 * group * lanes + lane] = index;
            to[scratch + (2 * group + 1) * lanes + (lane ^ 1)] = index;
        }
    }
    to[2..SIZE].fill(0.0);
    for bin in 1..=HARMONICS {
        let destination = to[scratch + 2 * bin];
        if destination as usize > 2 * harmonic {
            break;
        }
        add_harmonic(from, to, bin, destination);
    }
}

fn shepard(
    from: &Spectrum<'_>,
    phases: &[f32],
    to: &mut [f32],
    amount: f32,
    harmonic: usize,
    end: usize,
) {
    for (index, current) in to[..end].iter_mut().enumerate() {
        *current = if index % 4 >= 2 {
            from.component(index) * (1.0 - amount)
        } else {
            0.0
        };
    }
    if end < SIZE {
        to[end..SIZE].fill(0.0);
    }
    for bin in (0..=harmonic).step_by(2) {
        let index = 2 * bin;
        let direct = from.amplitudes[index];
        let lower = from.amplitudes[bin];
        let amplitude = mix(direct, lower, amount);
        let ratio = (direct + 0.001) / (lower + 0.001);
        let (real, imag) = if ratio > 0.5 && ratio < 2.0 {
            let scale = 0.5 / std::f32::consts::PI;
            let fundamental = phases[index] * scale;
            let mut delta = phases[bin] * scale - fundamental;
            delta -= 2.0 * ((delta as i32 + 1) / 2) as f32;
            let phase = fundamental + delta * amount;
            (
                fast_sin(fraction(phase + 0.75) - 0.5),
                fast_sin(fraction(phase + 0.5) - 0.5),
            )
        } else {
            (
                mix(from.normalized[index], from.normalized[bin], amount),
                mix(from.normalized[index + 1], from.normalized[bin + 1], amount),
            )
        };
        to[index] = amplitude * real;
        to[index + 1] = amplitude * imag;
    }
}

fn fill_spectrum(
    job: &SpectralJob,
    input: Spectrum<'_>,
    phases: &[f32],
    random: &[f32],
    to: &mut [f32],
) {
    let lanes = job.lanes;
    let last_group = 2 * job.harmonic / lanes;
    let end = (last_group + 1) * lanes;
    let amount = job.amount;
    to[0] = input.component(0);
    to[1] = input.component(1);
    match job.shape {
        1 | 2 => vocode(&input, to, amount, job.harmonic),
        3 => {
            to[2..2 * SIZE].fill(0.0);
            let bins = HARMONICS.min(((job.harmonic as f32 - 1.0) / amount + 1.0) as usize);
            for bin in 1..=bins {
                add_harmonic(&input, to, bin, ((bin - 1) as f32 * amount + 1.0).max(1.0));
            }
        }
        4 => inharmonic(&input, to, amount, job.harmonic, lanes),
        5 => {
            let mut previous = [0.0; 8];
            for (index, last) in previous[..lanes].iter_mut().enumerate() {
                *last = input.amplitudes[index] * (1.0 - amount);
                to[index] = *last * input.normalized[index];
            }
            for (group, out) in to[..end].chunks_exact_mut(lanes).enumerate().skip(1) {
                for (lane, last) in previous[..lanes].iter_mut().enumerate() {
                    let index = group * lanes + lane;
                    *last = mix(input.amplitudes[index], *last, amount);
                    out[lane] = *last * input.normalized[index];
                    *last *= (group as f32 + 0.25) / group as f32;
                }
            }
            if end < SIZE {
                to[end..SIZE].fill(0.0);
            }
        }
        6 => {
            let stage = (amount as usize).min(RAND_STAGES - 2);
            let stage1 = stage * HARMONICS / lanes * lanes;
            let stage2 = (stage + 1) * HARMONICS / lanes * lanes;
            let blend = amount - stage as f32;
            for (index, out) in to[..end].iter_mut().enumerate() {
                let bin = index & !1;
                let scale = |noise: f32| (1.0 + amount) * (1.0 - amount - amount * noise).max(0.0);
                let amplitude = mix(
                    scale(random[stage1 + bin]),
                    scale(random[stage2 + bin]),
                    blend,
                ) * input.amplitudes[index];
                *out = amplitude.min(1024.0) * input.normalized[index];
            }
            to[end..SIZE + lanes].fill(0.0);
        }
        7 | 8 => filter_spectrum(&input, to, amount, last_group, lanes, job.shape == 8),
        9 => {
            const CENTER: f32 = 24.0;
            let offset = -(CENTER - 1.0) * (CENTER - 1.0) * amount;
            for (bin, pair) in to[..end].chunks_exact_mut(2).enumerate() {
                let index = ((bin * 2 / lanes) * 2 + (bin % 2)) as f32;
                let shift = (index - CENTER) * (index - CENTER) * amount + offset;
                let phase = shift * (0.5 / std::f32::consts::PI);
                let cos = fast_sin(0.5 - fraction(phase + 0.25));
                let sin = fast_sin(0.5 - fraction(phase));
                let real = input.normalized[2 * bin];
                let imag = input.normalized[2 * bin + 1];
                pair[0] = input.amplitudes[2 * bin] * (real * cos - imag * sin);
                pair[1] = input.amplitudes[2 * bin + 1] * (real * sin + imag * cos);
            }
            if end < SIZE {
                to[end..SIZE].fill(0.0);
            }
        }
        10 => shepard(&input, phases, to, amount, job.harmonic, end),
        11 if job.frame_count > 1 => {
            let start = job.frame as f32 / LAST_FRAME;
            for bin in 1..=job.harmonic {
                let scale = fast_log2(bin as f32) / 11.0;
                let base = 1.0 - 2.0 * fraction((start + amount * scale) * 0.5);
                let position = (1.0 - base.abs()) * LAST_FRAME;
                let from = (position as usize).min(job.frame_count - 2);
                let blend = (position - from as f32).min(1.0);
                let index = 2 * bin;
                let previous = from * job.frame_stride + index;
                let next = previous + job.frame_stride;
                let amp = unsafe {
                    mix(
                        *job.amplitudes.add(previous),
                        *job.amplitudes.add(next),
                        blend,
                    )
                };
                for part in 0..2 {
                    to[index + part] = amp
                        * unsafe {
                            mix(
                                *job.normalized.add(previous + part),
                                *job.normalized.add(next + part),
                                blend,
                            )
                        };
                }
            }
            to[2 * (job.harmonic + 1)..2 * SIZE].fill(0.0);
        }
        _ => copy_spectrum(&input, to, end, SIZE),
    }
}

/// # Safety
/// `job` and the waveform input arrays must be live for the call. `to` is the
/// exclusive per-voice FFT work area, starting after the leading interpolation guard.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_spectral_bins(job: *const SpectralJob, to: *mut f32, size: usize) {
    let job = unsafe { &*job };
    let offset = job.frame * job.frame_stride;
    let input = Spectrum {
        amplitudes: unsafe { slice::from_raw_parts(job.amplitudes.add(offset), job.frame_stride) },
        normalized: unsafe { slice::from_raw_parts(job.normalized.add(offset), job.frame_stride) },
    };
    let phases = if job.shape == 10 {
        unsafe { slice::from_raw_parts(job.phases.add(offset), job.frame_stride) }
    } else {
        &[]
    };
    let random = if job.shape == 6 {
        unsafe {
            slice::from_raw_parts(
                job.random,
                (RAND_STAGES + 1) * (HARMONICS + 1) / job.lanes * job.lanes,
            )
        }
    } else {
        &[]
    };
    fill_spectrum(job, input, phases, random, unsafe {
        slice::from_raw_parts_mut(to, size)
    });
}

/// # Safety
/// The buffers follow `aurixon_osc_spectral_bins` and `size` includes inverse-FFT work space.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_render_spectrum(
    job: *const SpectralJob,
    to: *mut f32,
    size: usize,
) {
    unsafe { aurixon_osc_spectral_bins(job, to, size) };
    inverse_waveform(
        unsafe { slice::from_raw_parts_mut(to, size) },
        wave_inverse_plan(),
    );
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn inverse_fft_reconstructs_dc_fundamental_and_nyquist_with_the_original_gain() {
        let mut work = [0.0; 2 * SIZE + 12];
        work[0] = 0.25 * SIZE as f32;
        work[3] = -0.5 * SIZE as f32 * 0.5;
        work[SIZE] = 0.125 * SIZE as f32;
        inverse_waveform(&mut work, wave_inverse_plan());
        for (i, &sample) in work[..SIZE].iter().enumerate() {
            let phase = std::f32::consts::TAU * i as f32 / SIZE as f32;
            let nyquist = if i % 2 == 0 { 0.125 } else { -0.125 };
            assert!((sample - (0.25 + 0.5 * phase.sin() + nyquist)).abs() < 1.0e-6);
        }
    }

    #[test]
    fn harmonic_scaling_moves_bins_and_preserves_their_complex_amplitude() {
        let mut amplitudes = [0.0; SIZE + 8];
        amplitudes[4..6].fill(6.0);
        let mut normalized = [0.0; SIZE + 8];
        normalized[4..6].copy_from_slice(&[0.6, 0.8]);
        let mut bins = [0.0; 2 * SIZE + 12];
        let job = SpectralJob {
            amplitudes: amplitudes.as_ptr(),
            normalized: normalized.as_ptr(),
            phases: std::ptr::null(),
            random: std::ptr::null(),
            frame_count: 1,
            frame_stride: amplitudes.len(),
            frame: 0,
            lanes: 4,
            harmonic: 64,
            shape: 3,
            amount: 2.5,
        };
        unsafe { aurixon_osc_spectral_bins(&job, bins.as_mut_ptr(), bins.len()) };
        assert_eq!(&bins[0..6], &[0.0; 6]);
        assert_eq!(&bins[6..10], &[3.0 * 0.6, 3.0 * 0.8, 3.0 * 0.6, 3.0 * 0.8]);
        assert!(bins[10..].iter().all(|&bin| bin == 0.0));
    }
}
