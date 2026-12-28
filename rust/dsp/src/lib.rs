// SPDX-License-Identifier: GPL-3.0-or-later

use std::slice;

pub mod allpass;
pub mod color;
mod fft;
mod host_process;
pub mod host_value;
mod midi;
pub mod notes;
mod oscillator;
pub use oscillator::{waveform_noise, SpectralWork, Warp};
pub mod rack;
mod sampler;
pub use sampler::{PlayParams, Playback, StereoSample};
mod spectrum_display;
pub mod starin;
pub mod tone;
mod ui_layout;

// Match the engine's four-coefficient interpolation and accumulation order.
#[inline]
fn cubic_weights(t: f32) -> [f32; 4] {
    let half_t = t * 0.5;
    let half_t2 = t * half_t;
    let half_t3 = half_t2 * t;
    let three_half_t3 = half_t3 * 3.0;
    [
        half_t2 * 2.0 - half_t3 - half_t,
        three_half_t3 - half_t2 * 5.0 + 1.0,
        half_t + half_t2 * 4.0 - three_half_t3,
        half_t3 - half_t2,
    ]
}

#[inline]
pub fn interpolate_four(samples: [f32; 4], t: f32) -> f32 {
    cubic_sum(cubic_weights(t), samples)
}

#[inline]
fn cubic_sum(weights: [f32; 4], samples: [f32; 4]) -> f32 {
    ((weights[0] * samples[0] + weights[1] * samples[1]) + weights[2] * samples[2])
        + weights[3] * samples[3]
}

#[cfg(target_arch = "x86")]
use std::arch::x86 as simd_x86;
#[cfg(target_arch = "x86_64")]
use std::arch::x86_64 as simd_x86;

#[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
fn add_voice(destination: &mut [f32], source: &[f32]) {
    use simd_x86::{_mm_add_ps, _mm_loadu_ps, _mm_storeu_ps};

    let output = destination.as_mut_ptr();
    let input = source.as_ptr();
    let end = destination.len() & !3;
    for i in (0..end).step_by(4) {
        unsafe {
            let result = _mm_add_ps(_mm_loadu_ps(output.add(i)), _mm_loadu_ps(input.add(i)));
            _mm_storeu_ps(output.add(i), result);
        }
    }
    for (output, input) in destination[end..].iter_mut().zip(&source[end..]) {
        *output += *input;
    }
}

#[cfg(not(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")))]
fn add_voice(destination: &mut [f32], source: &[f32]) {
    for (output, input) in destination.iter_mut().zip(source) {
        *output += *input;
    }
}

#[cfg(all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2"))]
fn fold_voices(samples: &mut [f32]) {
    use simd_x86::{_mm_add_ps, _mm_loadu_ps, _mm_shuffle_ps, _mm_storeu_ps};

    for pair in samples.chunks_exact_mut(4) {
        let buffer = pair.as_mut_ptr();
        unsafe {
            let voices = _mm_loadu_ps(buffer);
            _mm_storeu_ps(buffer, _mm_add_ps(voices, _mm_shuffle_ps::<0x4e>(voices, voices)));
        }
    }
}

#[cfg(target_arch = "aarch64")]
fn fold_voices(samples: &mut [f32]) {
    use std::arch::aarch64::{vaddq_f32, vextq_f32, vld1q_f32, vst1q_f32};

    for pair in samples.chunks_exact_mut(4) {
        let buffer = pair.as_mut_ptr();
        unsafe {
            let voices = vld1q_f32(buffer);
            vst1q_f32(buffer, vaddq_f32(voices, vextq_f32::<2>(voices, voices)));
        }
    }
}

#[cfg(not(any(
    target_arch = "aarch64",
    all(any(target_arch = "x86", target_arch = "x86_64"), target_feature = "sse2")
)))]
fn fold_voices(samples: &mut [f32]) {
    for pair in samples.chunks_exact_mut(4) {
        let left = pair[0] + pair[2];
        let right = pair[1] + pair[3];
        pair.copy_from_slice(&[left, right, left, right]);
    }
}

/// Adds a voice block, or assigns it when it is the first voice in the bus.
///
/// # Safety
/// The buffers must be disjoint and valid for `length` floats.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_accumulate_voice(
    destination: *mut f32,
    source: *const f32,
    length: usize,
    first: bool,
) {
    if length == 0 {
        return;
    }
    let source = unsafe { slice::from_raw_parts(source, length) };
    let destination = unsafe { slice::from_raw_parts_mut(destination, length) };
    if first {
        destination.copy_from_slice(source);
    } else {
        add_voice(destination, source);
    }
}

/// Folds each packed pair of stereo voices into two identical stereo pairs.
///
/// # Safety
/// The buffer must be writable for `length` floats, in groups of [L1, R1, L2, R2].
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_fold_voices(buffer: *mut f32, length: usize) {
    if length == 0 {
        return;
    }
    let samples = unsafe { slice::from_raw_parts_mut(buffer, length) };
    fold_voices(samples);
}

/// Processes interleaved audio using a shared peak envelope and no lookahead.
///
/// # Safety
/// Input and output must be valid for `frames * lanes` floats and may be the
/// same buffer. Gain state must be disjoint from them. Lanes must be nonzero.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_limit(
    input: *const f32,
    output: *mut f32,
    frames: usize,
    lanes: usize,
    drive: f32,
    ceiling: f32,
    release: f32,
    gain_state: *mut f32,
) {
    if frames == 0 {
        return;
    }
    let input = if input == output.cast_const() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(input, frames * lanes) })
    };
    let output = unsafe { slice::from_raw_parts_mut(output, frames * lanes) };
    let gain_state = unsafe { &mut *gain_state };
    let mut gain = *gain_state;
    let threshold = ceiling / drive;
    for (index, output_frame) in output.chunks_exact_mut(lanes).enumerate() {
        let input_frame = input.map(|input| &input[index * lanes..][..lanes]);
        let peak = input_frame.unwrap_or(output_frame).iter()
            .fold(0.0_f32, |peak, sample| peak.max(sample.abs()));
        let target = if peak > threshold { threshold / peak } else { 1.0 };
        gain = (gain + (1.0 - gain) * release).min(target);
        let applied = drive * gain;
        for (lane, destination) in output_frame.iter_mut().enumerate() {
            let sample = input_frame.map_or(*destination, |input| input[lane]);
            *destination = (sample * applied).max(-ceiling).min(ceiling);
        }
    }
    *gain_state = gain;
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn mixes_and_folds_both_halves_of_an_eight_lane_block() {
        let a = [1.0, 2.0, 3.0, 4.0, 5.0, 6.0, 7.0, 8.0];
        let b = [6.0, 5.0, 4.0, 3.0, 2.0, 1.0, 0.0, -1.0];
        let mut output = [42.0; 8];
        unsafe {
            aurixon_dsp_accumulate_voice(output.as_mut_ptr(), a.as_ptr(), a.len(), true);
            assert_eq!(output, a);
            aurixon_dsp_accumulate_voice(output.as_mut_ptr(), b.as_ptr(), b.len(), false);
            aurixon_dsp_fold_voices(output.as_mut_ptr(), output.len());
            assert_eq!(output, [14.0; 8]);
        }
    }

    #[test]
    fn limits_linked_stereo_and_holds_release_between_blocks() {
        let input = [2.0, 0.5, 0.25, 0.125, 0.25, 0.125];
        let mut output = [0.0; 6];
        let mut gain = 1.0;
        unsafe {
            aurixon_dsp_limit(input.as_ptr(), output.as_mut_ptr(), 1, 2, 1.0, 0.8, 0.1, &mut gain);
            aurixon_dsp_limit(
                input.as_ptr().add(2),
                output.as_mut_ptr().add(2),
                2,
                2,
                1.0,
                0.8,
                0.1,
                &mut gain,
            );
        }
        assert_eq!(&output[..2], &[0.8, 0.2]);
        assert!(output[4] > output[2] && output[4] < input[4]);
        assert_eq!(output[4], 2.0 * output[5]);

        let mut in_place = input;
        let buffer = in_place.as_mut_ptr();
        let mut in_place_gain = 1.0;
        unsafe { aurixon_dsp_limit(buffer, buffer, 3, 2, 1.0, 0.8, 0.1, &mut in_place_gain) };
        assert_eq!(output, in_place);
        assert_eq!(gain, in_place_gain);
    }
}
