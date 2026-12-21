// SPDX-License-Identifier: GPL-3.0-or-later

use std::slice;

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
        for (output, input) in destination.iter_mut().zip(source) {
            *output += *input;
        }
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
    for pair in samples.chunks_exact_mut(4) {
        let left = pair[0] + pair[2];
        let right = pair[1] + pair[3];
        pair.copy_from_slice(&[left, right, left, right]);
    }
}

/// Processes interleaved audio using a shared peak envelope and no lookahead.
///
/// # Safety
/// Input and output must be disjoint buffers of `frames * lanes` floats. The
/// gain state must be writable and disjoint from both buffers. Lanes must be nonzero.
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
    let input = unsafe { slice::from_raw_parts(input, frames * lanes) };
    let output = unsafe { slice::from_raw_parts_mut(output, frames * lanes) };
    let gain_state = unsafe { &mut *gain_state };
    let mut gain = *gain_state;
    let threshold = ceiling / drive;
    for (input_frame, output_frame) in input.chunks_exact(lanes).zip(output.chunks_exact_mut(lanes)) {
        let peak = input_frame.iter().fold(0.0_f32, |peak, sample| peak.max(sample.abs()));
        let target = if peak > threshold { threshold / peak } else { 1.0 };
        gain = (gain + (1.0 - gain) * release).min(target);
        let applied = drive * gain;
        for (destination, sample) in output_frame.iter_mut().zip(input_frame) {
            *destination = (*sample * applied).max(-ceiling).min(ceiling);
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
    }
}
