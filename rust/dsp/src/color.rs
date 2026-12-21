// SPDX-License-Identifier: GPL-3.0-or-later

use std::slice;

#[repr(C)]
pub struct ColorPartial {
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
    active: u8,
    assigned: u8,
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
            partial.active = 0;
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
    if partials.iter().all(|partial| partial.active == 0) {
        if let Some(input) = input {
            output.copy_from_slice(input);
        }
        return;
    }
    const BLOCK: usize = 64;
    for (block, (output, amount)) in output.chunks_mut(BLOCK).zip(amount.chunks(BLOCK)).enumerate() {
        let mut correction = [[0.0; LANES]; BLOCK];
        let mut tuned = [[0.0; LANES]; BLOCK];
        let frames = output.len();
        let input = input.map(|input| &input[block * BLOCK..][..frames]);
        let boosting = amount.iter().any(|mix| mix[0] > 1.0 || mix[1] > 1.0);
        // Keep a partial's filter state in registers across frames, while summing
        // partials in the same order as the original sample-by-sample renderer.
        for partial in partials.iter_mut().filter(|partial| partial.active != 0) {
            let samples = input.unwrap_or(output);
            if boosting {
                render_partial::<LANES, true>(
                    partial, samples, &mut correction[..frames], &mut tuned[..frames], fade,
                );
            } else {
                render_partial::<LANES, false>(
                    partial, samples, &mut correction[..frames], &mut tuned[..frames], fade,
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
                let tuned_signal = if boost_this_frame { tuned[index][lane] } else { 0.0 };
                output[index][lane] = sample[lane] + correction[index][lane] * blend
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
        assert_eq!(std::mem::size_of::<ColorPartial>(), 180);
        assert_eq!(std::mem::offset_of!(ColorPartial, active), 176);
        let state = || ColorPartial {
            source_phase: [1.0, 0.0],
            target_phase: [1.0, 0.0],
            source_step: [0.8, 0.6],
            target_step: [0.6, 0.8],
            i1: [0.0; 8],
            q1: [0.0; 8],
            i2: [0.0; 8],
            q2: [0.0; 8],
            coefficient: 0.3,
            level: 0.004,
            goal: 0.0,
            frequency: 400.0,
            active: 1,
            assigned: 0,
        };
        let input = [[0.2, 0.7, -0.3, -0.1, 0.4, 0.6, -0.2, 0.5]; 94];
        let mut amount = [[0.5; 8]; 94];
        amount[16..72].fill([10.0; 8]);
        let mut output = [[0.0; 8]; 94];
        let mut in_place = input;
        let mut reference_state = state();
        let mut in_place_state = state();
        render_span(Some(&input), &mut output, &amount, slice::from_mut(&mut reference_state), 0.01);
        for (audio, amount) in in_place.chunks_mut(29).zip(amount.chunks(29)) {
            let audio_ptr = audio.as_mut_ptr().cast::<f32>();
            unsafe {
                aurixon_dsp_render_color(audio_ptr, audio_ptr, amount.as_ptr().cast(),
                    audio.len(), 8, &mut in_place_state, 1, 0.01);
            }
        }
        assert_eq!(output, in_place);
        assert_ne!(output[24], input[24]);
        assert_eq!(output[93], input[93]);
        assert_eq!(reference_state.active, 0);
        assert_eq!(in_place_state.active, 0);
    }
}

unsafe fn render_packed<const LANES: usize>(
    input: *const f32,
    output: *mut f32,
    amount: *const f32,
    frames: usize,
    partials: &mut [ColorPartial],
    fade: f32,
) {
    let input = if input == output.cast_const() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts(input.cast(), frames) })
    };
    let output = unsafe { slice::from_raw_parts_mut(output.cast(), frames) };
    let amount = unsafe { slice::from_raw_parts(amount.cast(), frames) };
    render_span::<LANES>(input, output, amount, partials, fade);
}

/// Renders a span with no analysis or bypass transition.
///
/// # Safety
/// Buffers must be valid for `frames * lanes` floats. Audio input and output
/// may be the same buffer. Otherwise all audio, amount, and partial buffers
/// must be disjoint. `partials` must be valid for `partial_count` entries.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_render_color(
    input: *const f32,
    output: *mut f32,
    amount: *const f32,
    frames: usize,
    lanes: usize,
    partials: *mut ColorPartial,
    partial_count: usize,
    fade: f32,
) {
    if frames == 0 {
        return;
    }
    let partials = unsafe { slice::from_raw_parts_mut(partials, partial_count) };
    match lanes {
        4 => unsafe { render_packed::<4>(input, output, amount, frames, partials, fade) },
        8 => unsafe { render_packed::<8>(input, output, amount, frames, partials, fade) },
        _ => unreachable!("COLOR requires four or eight packed audio lanes"),
    }
}
