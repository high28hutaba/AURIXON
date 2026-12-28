// SPDX-License-Identifier: GPL-3.0-or-later
// Wavetable playback ported from synth_oscillator.cpp (Copyright 2013-2019 Matt Tytel).

use crate::{cubic_sum, cubic_weights};
use std::slice;

mod spectral;
pub use spectral::{waveform_noise, SpectralWork};
mod controls;

#[cfg(target_arch = "x86_64")]
mod sse;

const WIDTH: usize = 4;
const TABLE_BITS: u32 = 11;
const TABLE_LEN: usize = (1 << TABLE_BITS) + 3;
const FRACTION_BITS: u32 = 32 - TABLE_BITS;
const FRACTION_MASK: u32 = (1 << FRACTION_BITS) - 1;

#[repr(C)]
pub struct OscBlock {
    from: *const *const f32,
    to: *const *const f32,
    increments: *const f32,
    offsets: *const i32,
    phase: *mut i32,
    to_multiplier: *const f32,
    from_multiplier: *const f32,
    fade_position: *const i32,
    double_mask: *const i32,
    half_mask: *const i32,
    from_distortion_phase: *const i32,
    to_distortion_phase: *const i32,
    from_distortion: *const f32,
    to_distortion: *const f32,
    modulation: *const f32,
    frames: i32,
    start: i32,
    total: i32,
    fade_samples: i32,
    mode: i32,
    warp: i32,
}

#[repr(C)]
pub struct OscMix {
    center: *const f32,
    center_delta: *const f32,
    detuned: *const f32,
    detuned_delta: *const f32,
}

#[cfg(target_arch = "x86_64")]
#[inline]
fn phase_integer(values: [f32; WIDTH]) -> [i32; WIDTH] {
    use std::arch::x86_64::{_mm_cvtps_epi32, _mm_loadu_ps, _mm_storeu_si128};
    let mut integers = [0; WIDTH];
    unsafe {
        _mm_storeu_si128(
            integers.as_mut_ptr().cast(),
            _mm_cvtps_epi32(_mm_loadu_ps(values.as_ptr())),
        )
    };
    integers
}

#[cfg(target_arch = "aarch64")]
#[inline]
fn phase_integer(values: [f32; WIDTH]) -> [i32; WIDTH] {
    use std::arch::aarch64::{vcvtq_s32_f32, vld1q_f32, vst1q_s32};
    let mut integers = [0; WIDTH];
    unsafe {
        vst1q_s32(
            integers.as_mut_ptr(),
            vcvtq_s32_f32(vld1q_f32(values.as_ptr())),
        )
    };
    integers
}

#[cfg(not(any(target_arch = "x86_64", target_arch = "aarch64")))]
fn phase_integer(values: [f32; WIDTH]) -> [i32; WIDTH] {
    values.map(|value| {
        let value = value.round_ties_even();
        if (-2147483648.0..2147483648.0).contains(&value) {
            value as i32
        } else {
            i32::MIN
        }
    })
}

#[inline]
fn wavetable_points(table: &[f32; TABLE_LEN], phase: u32) -> [f32; 4] {
    let index = (phase >> FRACTION_BITS) as usize;
    table[index..][..4].try_into().unwrap()
}

#[inline]
fn phase_fraction(phase: u32) -> f32 {
    (phase & FRACTION_MASK) as f32 * (1.0 / (1 << FRACTION_BITS) as f32)
}

const PHASE_RANGE: f32 = 4_294_967_296.0;
const WARP_RM: i32 = 10;

/// Scalar entry point for the same phase and amplitude transforms as the SIMD reader.
#[derive(Default, Copy, Clone)]
pub struct Warp {
    kind: i32,
    shift: i32,
    depth: f32,
}
impl Warp {
    pub fn new(kind: i32, amount: f32, phase: f32) -> Self {
        let mut depth = [amount.clamp(0., 1.)];
        controls::scale_track(&mut depth, 1, kind, false, false);
        let shift = if (1..=6).contains(&kind) {
            phase_int((phase - 0.5) * PHASE_RANGE)
        } else {
            0
        };
        Self {
            kind,
            shift,
            depth: depth[0],
        }
    }
    #[inline]
    pub fn apply(self, phase: f32, signal: f32) -> (f32, f32) {
        if self.kind == 0 {
            return (phase, 1.);
        }
        let original = (phase * PHASE_RANGE) as u32 as i32;
        let warped = warp_phase(self.kind, original, self.shift, self.depth, signal);
        let gain = warp_window(self.kind, original, warped, self.depth, signal);
        (
            warped.wrapping_add(self.shift) as u32 as f32 / PHASE_RANGE,
            gain,
        )
    }
}
#[test]
fn native_phase_and_ring_inputs() {
    assert_eq!(Warp::new(0, 1., 0.5).apply(0.3, 0.), (0.3, 1.));
    assert_eq!(Warp::new(10, 1., 0.5).apply(0.25, -0.6), (0.25, -0.6));
    assert_ne!(Warp::new(8, 0.5, 0.5).apply(0.25, 0.5).0, 0.25);
    for shape in 1..=12 {
        for amount in [0., 0.5, 1.] {
            let warp = Warp::new(shape, amount, 0.5);
            for i in 0..1024 {
                let (phase, gain) = warp.apply(i as f32 / 1024., -0.5);
                assert!((0.0..=1.0).contains(&phase) && gain.is_finite());
            }
        }
    }
}

#[inline]
fn phase_int(value: f32) -> i32 {
    phase_integer([value, 0.0, 0.0, 0.0])[0]
}

#[inline]
fn warp_phase(kind: i32, phase: i32, shift: i32, depth: f32, modulation: f32) -> i32 {
    match kind {
        1 | 2 => phase_int(phase.wrapping_add(i32::MIN) as f32 * depth)
            .wrapping_mul(16)
            .wrapping_add(i32::MIN),
        3 => {
            let normalized = phase as f32 * depth * (1.0 / PHASE_RANGE);
            let adjustment = shift as f32 * (1.0 / PHASE_RANGE);
            let step = phase_int(normalized + adjustment) as f32 - adjustment;
            phase_int(step / depth * PHASE_RANGE).wrapping_sub(shift)
        }
        4 => {
            let position = phase.wrapping_sub(shift) as f32 * (1.0 / PHASE_RANGE) + 0.5;
            let offset = (depth - depth * depth) * 2.0;
            let square = position * position;
            let cube = position * square;
            let scale = depth * 3.0;
            let middle1 = (scale + offset) * (square - cube);
            let middle2 = (scale - offset) * (position - square * 2.0 + cube);
            phase_int((cube + middle1 + middle2 - 0.5) * PHASE_RANGE)
        }
        5 => {
            let original = phase.wrapping_sub(shift) as f32;
            let position = original.abs();
            let limit = PHASE_RANGE / 2.0;
            let stretched = if position > depth * (PHASE_RANGE / 4.0) {
                limit - (limit - position) / (2.0 - depth)
            } else {
                position / depth
            };
            phase_int(if original > 0.0 {
                stretched
            } else {
                -stretched
            })
        }
        6 => phase_int((phase as f32 * depth).clamp(i32::MIN as f32, i32::MAX as f32)),
        7..=9 => {
            phase.wrapping_add(phase_int(modulation * depth * (PHASE_RANGE / 8.0)).wrapping_mul(48))
        }
        _ => phase,
    }
}

#[inline]
fn warp_window(kind: i32, phase: i32, distorted: i32, depth: f32, modulation: f32) -> f32 {
    match kind {
        2 => {
            let normal = phase.wrapping_add(i32::MAX) as f32 * (1.0 / (2.0 * PHASE_RANGE));
            let position = normal + 0.25;
            let parabola = position * (8.0 - 16.0 * position.abs());
            parabola * (0.776 + 0.224 * parabola.abs())
        }
        6 if distorted == i32::MIN => 0.0,
        WARP_RM..=12 => 1.0 + (modulation - 1.0) * depth,
        _ => 1.0,
    }
}

#[inline]
fn oscillator_sample<const MODE: i32>(
    from: &[f32; TABLE_LEN],
    to: &[f32; TABLE_LEN],
    phase: u32,
    blend: f32,
    doubled: bool,
    halved: bool,
) -> f32 {
    if MODE == 2 {
        let source_phase = if halved {
            phase >> 1
        } else if doubled {
            phase.wrapping_mul(2)
        } else {
            phase
        };
        let a = cubic_sum(
            cubic_weights(phase_fraction(source_phase)),
            wavetable_points(from, source_phase),
        );
        let b = cubic_sum(
            cubic_weights(phase_fraction(phase)),
            wavetable_points(to, phase),
        );
        return a + (b - a) * blend;
    }
    let mut points = wavetable_points(from, phase);
    if MODE == 1 {
        for (a, b) in points.iter_mut().zip(wavetable_points(to, phase)) {
            *a += (b - *a) * blend;
        }
    }
    cubic_sum(cubic_weights(phase_fraction(phase)), points)
}

unsafe fn render<const CENTER: bool, const MODE: i32, const WARPED: bool>(
    block: &OscBlock,
    mix: *const OscMix,
    output: &mut [[f32; WIDTH]],
) {
    let array = |ptr: *const f32| unsafe { ptr.cast::<[f32; WIDTH]>().read() };
    let integers = |ptr: *const i32| unsafe { ptr.cast::<[i32; WIDTH]>().read() };
    let table_set = |pointers: *const *const f32| {
        unsafe { pointers.cast::<[*const f32; WIDTH]>().read() }
            .map(|pointer| unsafe { &*pointer.cast::<[f32; TABLE_LEN]>() })
    };
    let from = table_set(block.from);
    let to = if MODE == 0 { from } else { table_set(block.to) };
    let doubled = if MODE == 2 {
        integers(block.double_mask)
    } else {
        [0; WIDTH]
    };
    let halved = if MODE == 2 {
        integers(block.half_mask)
    } else {
        [0; WIDTH]
    };
    let fade_delta = 1.0 / block.fade_samples as f32;
    let mut fade = integers(block.fade_position).map(|position| (position + 1) as f32 * fade_delta);
    let sample_delta = 1.0 / block.total as f32;
    let from_mult = array(block.from_multiplier);
    let to_mult = array(block.to_multiplier);
    let multiplier_delta: [f32; WIDTH] =
        std::array::from_fn(|lane| (to_mult[lane] - from_mult[lane]) * sample_delta);
    let mut multiplier: [f32; WIDTH] =
        std::array::from_fn(|lane| from_mult[lane] + multiplier_delta[lane] * block.start as f32);
    let (mut distortion_phase, distortion_delta) = if MODE == 2 {
        ([0; WIDTH], [0; WIDTH])
    } else {
        let from = integers(block.from_distortion_phase);
        let to = integers(block.to_distortion_phase);
        let delta = phase_integer(std::array::from_fn(|lane| {
            to[lane].wrapping_sub(from[lane]) as f32 * sample_delta
        }));
        (
            std::array::from_fn(|lane| {
                from[lane].wrapping_add(delta[lane].wrapping_mul(block.start))
            }),
            delta,
        )
    };
    let mut phase = integers(block.phase);
    let mut depth = [0.0; WIDTH];
    let mut depth_delta = [0.0; WIDTH];
    let modulation = if WARPED {
        let from = array(block.from_distortion);
        let to = array(block.to_distortion);
        depth_delta = std::array::from_fn(|lane| (to[lane] - from[lane]) * sample_delta);
        depth = std::array::from_fn(|lane| from[lane] + depth_delta[lane] * block.start as f32);
        if block.warp >= 7 {
            Some(unsafe {
                slice::from_raw_parts::<[f32; WIDTH]>(block.modulation.cast(), output.len())
            })
        } else {
            None
        }
    } else {
        None
    };
    let (mut center, center_delta, mut detuned, detuned_delta) = if CENTER {
        let mix = unsafe { &*mix };
        (
            array(mix.center),
            array(mix.center_delta),
            array(mix.detuned),
            array(mix.detuned_delta),
        )
    } else {
        ([0.0; WIDTH], [0.0; WIDTH], [0.0; WIDTH], [0.0; WIDTH])
    };

    let increments =
        unsafe { slice::from_raw_parts::<[f32; WIDTH]>(block.increments.cast(), output.len()) };
    let offsets =
        unsafe { slice::from_raw_parts::<[i32; WIDTH]>(block.offsets.cast(), output.len()) };
    for (frame, ((out, increments), offsets)) in
        output.iter_mut().zip(increments).zip(offsets).enumerate()
    {
        for lane in 0..WIDTH {
            multiplier[lane] += multiplier_delta[lane];
        }
        let step = phase_integer(std::array::from_fn(|lane| {
            increments[lane] * multiplier[lane]
        }));
        for lane in 0..WIDTH {
            phase[lane] = phase[lane].wrapping_add(step[lane]);
            distortion_phase[lane] = distortion_phase[lane].wrapping_add(distortion_delta[lane]);
            let adjusted = phase[lane].wrapping_add(offsets[lane]);
            let (distorted, window) = if WARPED {
                depth[lane] += depth_delta[lane];
                let mod_lane = match block.warp {
                    8 | 11 => lane % 2,
                    9 | 12 => lane % 2 + 2,
                    _ => lane,
                };
                let modulation = modulation.map_or(0.0, |modulation| modulation[frame][mod_lane]);
                let distorted = warp_phase(
                    block.warp,
                    adjusted,
                    distortion_phase[lane],
                    depth[lane],
                    modulation,
                );
                (
                    distorted,
                    warp_window(block.warp, adjusted, distorted, depth[lane], modulation),
                )
            } else {
                (adjusted, 1.0)
            };
            let look_up = distorted.wrapping_add(distortion_phase[lane]) as u32;
            let voice = oscillator_sample::<MODE>(
                from[lane],
                to[lane],
                look_up,
                fade[lane],
                doubled[lane] != 0,
                halved[lane] != 0,
            );
            if CENTER {
                center[lane] += center_delta[lane];
                detuned[lane] += detuned_delta[lane];
                out[lane] = center[lane] * (window * voice) + detuned[lane] * out[lane];
            } else {
                out[lane] += window * voice;
            }
            fade[lane] += fade_delta;
        }
    }
    unsafe { block.phase.cast::<[i32; WIDTH]>().write(phase) };
}

/// # Safety
/// Fields pointing to per-lane data must be valid for four elements. Wavetables
/// must have three mirrored samples after their 2048-sample period. The phase and
/// output must be writable and disjoint from other inputs. `mix` is either null
/// to add a detuned voice or it points to a valid center mix for four lanes.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_oscillator_render(
    block: *const OscBlock,
    mix: *const OscMix,
    output: *mut f32,
) {
    let block = unsafe { &*block };
    if block.frames <= 0 {
        return;
    }
    let packed = unsafe { slice::from_raw_parts_mut(output.cast(), block.frames as usize) };
    #[cfg(target_arch = "x86_64")]
    if block.warp == 0 && block.mode != 2 {
        return unsafe {
            match (mix.is_null(), block.mode) {
                (true, 0) => sse::render::<false, false>(block, mix, packed),
                (true, _) => sse::render::<false, true>(block, mix, packed),
                (false, 0) => sse::render::<true, false>(block, mix, packed),
                (false, _) => sse::render::<true, true>(block, mix, packed),
            }
        };
    }
    macro_rules! mode {
        ($mode:literal) => {
            if mix.is_null() {
                if $mode != 2 && block.warp != 0 {
                    render::<false, $mode, true>(block, mix, packed)
                } else {
                    render::<false, $mode, false>(block, mix, packed)
                }
            } else {
                if $mode != 2 && block.warp != 0 {
                    render::<true, $mode, true>(block, mix, packed)
                } else {
                    render::<true, $mode, false>(block, mix, packed)
                }
            }
        };
    }
    match block.mode {
        0 => unsafe { mode!(0) },
        1 => unsafe { mode!(1) },
        2 => unsafe { mode!(2) },
        _ => unreachable!("unknown wavetable interpolation mode"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn waveform_phase_wrap_crossfade_and_unison_mix() {
        let table = [0.25; TABLE_LEN];
        let next = [0.75; TABLE_LEN];
        let tables = [table.as_ptr(); WIDTH];
        let next_tables = [next.as_ptr(); WIDTH];
        let increments = [[1_073_741_824.0_f32; WIDTH]; 4];
        let offsets = [[0_i32; WIDTH]; 4];
        let zero = [0_i32; WIDTH];
        let mut phase = [-1_073_741_824_i32; WIDTH];
        let ones = [1.0; WIDTH];
        let none = [0.0; WIDTH];
        let mut output = [[0.1_f32; WIDTH]; 4];
        let block = OscBlock {
            from: tables.as_ptr(),
            to: next_tables.as_ptr(),
            increments: increments.as_ptr().cast(),
            offsets: offsets.as_ptr().cast(),
            phase: phase.as_mut_ptr(),
            to_multiplier: ones.as_ptr(),
            from_multiplier: ones.as_ptr(),
            fade_position: zero.as_ptr(),
            double_mask: zero.as_ptr(),
            half_mask: zero.as_ptr(),
            from_distortion_phase: zero.as_ptr(),
            to_distortion_phase: zero.as_ptr(),
            from_distortion: none.as_ptr(),
            to_distortion: none.as_ptr(),
            modulation: std::ptr::null(),
            frames: 4,
            start: 0,
            total: 4,
            fade_samples: 4,
            mode: 1,
            warp: 0,
        };
        let mix = OscMix {
            center: ones.as_ptr(),
            center_delta: none.as_ptr(),
            detuned: ones.as_ptr(),
            detuned_delta: none.as_ptr(),
        };
        unsafe { aurixon_dsp_oscillator_render(&block, &mix, output.as_mut_ptr().cast()) };
        assert_eq!(
            output.map(|frame| frame[0]),
            [0.375 + 0.1, 0.5 + 0.1, 0.625 + 0.1, 0.75 + 0.1]
        );
        assert_eq!(phase, [-1_073_741_824; WIDTH]);
    }

    #[cfg(target_arch = "x86_64")]
    #[test]
    fn sse_matches_the_reference_with_distinct_phases_and_levels() {
        let table: [f32; TABLE_LEN] = std::array::from_fn(|i| 0.3 * (0.13 * i as f32).sin());
        let next: [f32; TABLE_LEN] = std::array::from_fn(|i| 0.8 * (0.06 * i as f32).cos());
        let tables = [table.as_ptr(), next.as_ptr(), next.as_ptr(), table.as_ptr()];
        let next_tables = [next.as_ptr(), table.as_ptr(), table.as_ptr(), next.as_ptr()];
        let increments = [[7_831_234.0_f32, 140_001.0, -150_091.0, 260_033.0]; 9];
        let offsets = [[-3_612_095_i32, 20_664, 23_990, 7_004_460]; 9];
        let initial = [-1_127_891_i32, 393_004, 2_093_805_981, -1_345_963];
        let mut phase = initial;
        let fade = [1, 5, 3, 0];
        let zero = [0_i32; WIDTH];
        let ones = [1.0; WIDTH];
        let mut simd = [[0.1_f32, -0.2, 0.23, 0.5]; 9];
        let mut reference = simd;
        let block = OscBlock {
            from: tables.as_ptr(),
            to: next_tables.as_ptr(),
            increments: increments.as_ptr().cast(),
            offsets: offsets.as_ptr().cast(),
            phase: phase.as_mut_ptr(),
            to_multiplier: ones.as_ptr(),
            from_multiplier: ones.as_ptr(),
            fade_position: fade.as_ptr(),
            double_mask: zero.as_ptr(),
            half_mask: zero.as_ptr(),
            from_distortion_phase: zero.as_ptr(),
            to_distortion_phase: zero.as_ptr(),
            from_distortion: ones.as_ptr(),
            to_distortion: ones.as_ptr(),
            modulation: std::ptr::null(),
            frames: 9,
            start: 3,
            total: 12,
            fade_samples: 13,
            mode: 1,
            warp: 0,
        };
        unsafe { render::<false, 1, false>(&block, std::ptr::null(), &mut reference) };
        let expected_phase = phase;
        phase.copy_from_slice(&initial);
        unsafe {
            aurixon_dsp_oscillator_render(&block, std::ptr::null(), simd.as_mut_ptr().cast())
        };
        assert_eq!(simd, reference);
        assert_eq!(phase, expected_phase);
    }
}
