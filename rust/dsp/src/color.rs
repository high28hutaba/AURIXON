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
    [real * cosine - imaginary * sine, real * sine + imaginary * cosine]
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
    input: &[[f32; LANES]],
    output: &mut [[f32; LANES]],
    amount: &[[f32; LANES]],
    partials: &mut [ColorPartial],
    fade: f32,
) {
    if partials.iter().all(|partial| partial.active == 0) {
        output.copy_from_slice(input);
        return;
    }
    const BLOCK: usize = 64;
    for ((input, output), amount) in input.chunks(BLOCK).zip(output.chunks_mut(BLOCK)).zip(amount.chunks(BLOCK)) {
        let mut correction = [[0.0; LANES]; BLOCK];
        let mut tuned = [[0.0; LANES]; BLOCK];
        let frames = input.len();
        let boosting = amount.iter().any(|mix| mix[0] > 1.0 || mix[1] > 1.0);
        // Keep a partial's filter state in registers across frames, while summing
        // partials in the same order as the original sample-by-sample renderer.
        for partial in partials.iter_mut().filter(|partial| partial.active != 0) {
            if boosting {
                render_partial::<LANES, true>(partial, input, &mut correction[..frames], &mut tuned[..frames], fade);
            } else {
                render_partial::<LANES, false>(partial, input, &mut correction[..frames], &mut tuned[..frames], fade);
            }
        }
        for index in 0..frames {
            let mix = amount[index];
            let boost_this_frame = mix[0] > 1.0 || mix[1] > 1.0;
            for lane in 0..LANES {
                let strength = mix[lane].max(0.0).min(10.0);
                let blend = strength.min(1.0);
                let tuned_signal = if boost_this_frame { tuned[index][lane] } else { 0.0 };
                output[index][lane] = input[index][lane] + correction[index][lane] * blend
                    + tuned_signal * (strength - blend);
            }
        }
    }
}

/// Renders a span with no analysis or bypass transition.
///
/// # Safety
/// The audio and amount buffers must be valid for `frames * lanes` floats. The
/// output and partial state must be mutually disjoint and disjoint from both
/// input buffers. `partials` must be valid for `partial_count` entries.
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
        4 => unsafe {
            render_span::<4>(slice::from_raw_parts(input.cast(), frames),
                slice::from_raw_parts_mut(output.cast(), frames),
                slice::from_raw_parts(amount.cast(), frames), partials, fade);
        },
        8 => unsafe {
            render_span::<8>(slice::from_raw_parts(input.cast(), frames),
                slice::from_raw_parts_mut(output.cast(), frames),
                slice::from_raw_parts(amount.cast(), frames), partials, fade);
        },
        _ => unreachable!("COLOR requires four or eight packed audio lanes"),
    }
}
