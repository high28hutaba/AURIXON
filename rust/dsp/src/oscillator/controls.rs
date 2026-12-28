// SPDX-License-Identifier: GPL-3.0-or-later
// OSC control transforms and pitch processing ported from synth_oscillator.cpp
// (Copyright 2013-2019 Matt Tytel).

use super::spectral::{fast_exp2, fast_log2};
use super::{phase_fraction, phase_integer, warp_phase, warp_window, FRACTION_BITS, PHASE_RANGE};
use std::slice;

#[inline]
fn fraction(value: f32) -> f32 {
    value - value.floor()
}

pub(super) fn scale_track(
    values: &mut [f32],
    lanes: usize,
    kind: i32,
    spectral: bool,
    spread: bool,
) {
    let exponent = if spectral {
        match kind {
            1 => Some(-1.0),
            2 => Some(-2.0),
            3 => Some(4.0),
            4 => Some(12.0),
            _ => None,
        }
    } else if kind == 1 || kind == 2 {
        Some(4.0)
    } else {
        None
    };
    if let Some(exponent) = exponent {
        let post = if spectral { 1.0 } else { 1.0 / 16.0 };
        apply_curve(values, lanes, spread, |value| {
            fast_exp2(fast_log2(2.0) * ((value - 0.5) * 2.0 * exponent)) * post
        });
    } else if spectral {
        for value in values {
            *value = match kind {
                5 => {
                    let inverted = 1.0 - *value;
                    1.0 - inverted * inverted * inverted
                }
                6 => *value * 15.0,
                9 => -(*value * 2.0 - 1.0) * 0.05,
                10 => 1.0 - *value,
                11 => *value * *value * 16.0,
                _ => *value,
            };
        }
    } else {
        match kind {
            3 => apply_curve(values, lanes, spread, |value| {
                let mut inverted = 1.0 - value;
                inverted *= inverted * inverted;
                fast_exp2(fast_log2(2.0) * (inverted * 0.85 * 32.0 + 1.0))
            }),
            5 => values
                .iter_mut()
                .for_each(|value| *value = *value * 2.0 * 0.95 + (1.0 - 0.95)),
            6 => apply_curve(values, lanes, spread, |value| {
                1.0 / (1.0 - value).max(1.0 / u32::MAX as f32)
            }),
            7..=9 => values.iter_mut().for_each(|value| *value *= *value),
            _ => (),
        }
    }
}

fn apply_curve(values: &mut [f32], lanes: usize, spread: bool, curve: impl Fn(f32) -> f32) {
    if spread {
        values.iter_mut().for_each(|value| *value = curve(*value));
    } else {
        let (first, later) = values.split_at_mut(lanes);
        first.iter_mut().for_each(|value| *value = curve(*value));
        for group in later.chunks_exact_mut(lanes) {
            group.copy_from_slice(first);
        }
    }
}

/// # Safety
/// `values` has `groups * lanes` writable samples and is exclusively owned for the call.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_scale_control(
    values: *mut f32,
    groups: usize,
    lanes: usize,
    kind: i32,
    spectral: bool,
    spread: bool,
) {
    if groups == 0 {
        return;
    }
    scale_track(
        unsafe { slice::from_raw_parts_mut(values, groups * lanes) },
        lanes,
        kind,
        spectral,
        spread,
    );
}

/// # Safety
/// Both tracks are disjoint, writable, and sized for `groups * lanes`. Amount
/// and spread hold `lanes` samples each and do not alias either track.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_prepare_control_track(
    current: *mut f32,
    previous: *mut f32,
    amount: *const f32,
    spread: *const f32,
    groups: usize,
    lanes: usize,
    phase_updates: usize,
    kind: i32,
    spectral: bool,
    ratio: f32,
) {
    if groups == 0 {
        return;
    }
    let current = unsafe { slice::from_raw_parts_mut(current, groups * lanes) };
    let previous = unsafe { slice::from_raw_parts_mut(previous, groups * lanes) };
    let amount = unsafe { slice::from_raw_parts(amount, lanes) };
    let spread = unsafe { slice::from_raw_parts(spread, lanes) };
    previous.copy_from_slice(current);
    if !spectral && kind == 3 {
        previous
            .iter_mut()
            .for_each(|value| *value = value.max(1.5));
    }
    for (group, controls) in current.chunks_exact_mut(lanes).enumerate() {
        let position = group as f32 / (phase_updates.max(2) as f32 - 1.0) * 2.0;
        for lane in 0..lanes {
            let value = amount[lane] + position * spread[lane];
            controls[lane] = if spectral && kind == 10 {
                fraction(value * 0.99) * (1.0 / 0.99)
            } else {
                value.clamp(0.0, 1.0)
            };
        }
    }
    scale_track(
        current,
        lanes,
        kind,
        spectral,
        spread.iter().any(|&value| value != 0.0),
    );
    if spectral && kind == 1 {
        current.iter_mut().for_each(|value| *value *= ratio);
    }
}

#[repr(C)]
struct OscPitchBlock {
    current: *const f32,
    delta: *const f32,
    base_pitch: *const f32,
    base_frequency: *const f32,
    transpose: *const f32,
    tune: *const f32,
    phase: *const f32,
    active: *const i32,
    reset: *const i32,
    trigger: *const i32,
    snap_table: *const f32,
    frames: usize,
    lanes: usize,
    rate_scale: f32,
    snap_mode: i32,
}

#[inline]
#[cfg(any(test, not(target_arch = "x86_64")))]
fn transpose<const MODE: i32>(midi: f32, transpose: f32, snap: &[f32]) -> f32 {
    if MODE == 0 {
        return midi + transpose;
    }
    let total = if MODE == 2 {
        midi + transpose
    } else {
        transpose
    };
    let note = fraction(total * (1.0 / 12.0)) * 12.0;
    let octave = total - note;
    let selected = snap[((note + 0.5).floor() as usize).min(12)];
    if MODE == 2 {
        octave + selected
    } else {
        midi + octave + selected
    }
}

#[cfg(any(test, not(target_arch = "x86_64")))]
unsafe fn render_pitch<const LANES: usize, const MODE: i32>(
    block: &OscPitchBlock,
    frequency: *mut f32,
    phase: *mut i32,
) {
    let mut midi = unsafe { block.current.cast::<[f32; LANES]>().read() };
    let delta = unsafe { &*block.delta.cast::<[f32; LANES]>() };
    let base_pitch = unsafe { &*block.base_pitch.cast::<[f32; LANES]>() };
    let base_frequency = unsafe { &*block.base_frequency.cast::<[f32; LANES]>() };
    let transpose_values =
        unsafe { slice::from_raw_parts::<[f32; LANES]>(block.transpose.cast(), block.frames) };
    let tune = unsafe { slice::from_raw_parts::<[f32; LANES]>(block.tune.cast(), block.frames) };
    let phases = unsafe { slice::from_raw_parts::<[f32; LANES]>(block.phase.cast(), block.frames) };
    let frequency =
        unsafe { slice::from_raw_parts_mut::<[f32; LANES]>(frequency.cast(), block.frames) };
    let phase = unsafe { slice::from_raw_parts_mut::<[i32; LANES]>(phase.cast(), block.frames) };
    let active = unsafe { &*block.active.cast::<[i32; LANES]>() };
    let reset = unsafe { &*block.reset.cast::<[i32; LANES]>() };
    let trigger = unsafe { &*block.trigger.cast::<[i32; LANES]>() };
    let snap = if MODE == 0 {
        &[]
    } else {
        unsafe { slice::from_raw_parts(block.snap_table, 13) }
    };

    for index in 0..block.frames {
        let mut step = [0.0; LANES];
        let mut offset = [0; LANES];
        for lane in 0..LANES {
            midi[lane] += delta[lane];
            let tuned = transpose::<MODE>(midi[lane], transpose_values[index][lane], snap)
                + tune[index][lane];
            let ratio = fast_exp2((tuned - base_pitch[lane]) * (1.0 / 12.0));
            let value = base_frequency[lane] * ratio * block.rate_scale;
            if reset[lane] == 0 || index as i32 >= trigger[lane] {
                step[lane] = value;
            }
        }
        for group in (0..LANES).step_by(4) {
            let raw = phase_integer(std::array::from_fn(|lane| {
                (fraction(phases[index][group + lane]) - 0.5) * PHASE_RANGE
            }));
            offset[group..group + 4].copy_from_slice(&raw);
        }
        for lane in 0..LANES {
            let source = if active[lane] != 0 { lane } else { lane ^ 2 };
            phase[index][lane] = offset[source];
            frequency[index][lane] = step[source];
        }
    }
}

#[cfg(target_arch = "x86_64")]
mod x86 {
    use super::{OscPitchBlock, PHASE_RANGE};
    use std::arch::x86_64::*;

    #[inline]
    unsafe fn floor(value: __m128) -> __m128 {
        let integer = _mm_cvtepi32_ps(_mm_cvttps_epi32(value));
        _mm_sub_ps(
            integer,
            _mm_and_ps(_mm_cmpgt_ps(integer, value), _mm_set1_ps(1.0)),
        )
    }

    #[inline]
    unsafe fn exp2(value: __m128) -> __m128 {
        let integer = floor(_mm_add_ps(value, _mm_set1_ps(0.5)));
        let t = _mm_sub_ps(value, integer);
        let exponent = _mm_add_epi32(_mm_cvttps_epi32(integer), _mm_set1_epi32(127));
        let integral = _mm_castsi128_ps(_mm_slli_epi32::<23>(exponent));
        let cubic = _mm_add_ps(
            _mm_mul_ps(t, _mm_set1_ps(32.0 / 24483.0)),
            _mm_set1_ps(80.0 / 8161.0),
        );
        let cubic = _mm_add_ps(_mm_mul_ps(t, cubic), _mm_set1_ps(1360.0 / 24483.0));
        let cubic = _mm_add_ps(_mm_mul_ps(t, cubic), _mm_set1_ps(1960.0 / 8161.0));
        let interpolate = _mm_add_ps(_mm_mul_ps(t, cubic), _mm_set1_ps(16970.0 / 24483.0));
        _mm_mul_ps(
            integral,
            _mm_add_ps(_mm_mul_ps(t, interpolate), _mm_set1_ps(1.0)),
        )
    }

    #[inline]
    unsafe fn snap<const MODE: i32>(midi: __m128, transpose: __m128, table: &[f32]) -> __m128 {
        let total = if MODE == 2 {
            _mm_add_ps(midi, transpose)
        } else {
            transpose
        };
        let octave_fraction = _mm_mul_ps(total, _mm_set1_ps(1.0 / 12.0));
        let note = _mm_mul_ps(
            _mm_sub_ps(octave_fraction, floor(octave_fraction)),
            _mm_set1_ps(12.0),
        );
        let octave = _mm_sub_ps(total, note);
        let indices = _mm_cvttps_epi32(_mm_add_ps(note, _mm_set1_ps(0.5)));
        let mut keys = [0i32; 4];
        _mm_storeu_si128(keys.as_mut_ptr().cast(), indices);
        let tuned = keys.map(|key| table[(key as usize).min(12)]);
        let base = if MODE == 2 {
            octave
        } else {
            _mm_add_ps(midi, octave)
        };
        _mm_add_ps(base, _mm_loadu_ps(tuned.as_ptr()))
    }

    #[inline]
    unsafe fn mirror_inactive(value: __m128, active: __m128) -> __m128 {
        let other = _mm_shuffle_ps::<0x4e>(value, value);
        _mm_or_ps(_mm_and_ps(active, value), _mm_andnot_ps(active, other))
    }

    pub(super) unsafe fn render<const LANES: usize, const MODE: i32>(
        block: &OscPitchBlock,
        frequency: *mut f32,
        phase: *mut i32,
    ) {
        let snap_table = if MODE == 0 {
            &[]
        } else {
            std::slice::from_raw_parts(block.snap_table, 13)
        };
        let scale = _mm_set1_ps(block.rate_scale);
        let range = _mm_set1_ps(PHASE_RANGE);
        let half = _mm_set1_ps(0.5);
        let semitones = _mm_set1_ps(1.0 / 12.0);
        for group in (0..LANES).step_by(4) {
            let mut midi = _mm_loadu_ps(block.current.add(group));
            let delta = _mm_loadu_ps(block.delta.add(group));
            let base_pitch = _mm_loadu_ps(block.base_pitch.add(group));
            let base_frequency = _mm_loadu_ps(block.base_frequency.add(group));
            let active = _mm_castsi128_ps(_mm_loadu_si128(block.active.add(group).cast()));
            let reset = _mm_loadu_si128(block.reset.add(group).cast());
            let trigger = _mm_loadu_si128(block.trigger.add(group).cast());

            for index in 0..block.frames {
                let offset = index * LANES + group;
                let transpose = _mm_loadu_ps(block.transpose.add(offset));
                let tune = _mm_loadu_ps(block.tune.add(offset));
                let phases = _mm_loadu_ps(block.phase.add(offset));
                let shifts = _mm_sub_ps(_mm_sub_ps(phases, floor(phases)), half);
                let phase_values = _mm_cvtps_epi32(_mm_mul_ps(shifts, range));
                let phase_values = mirror_inactive(_mm_castsi128_ps(phase_values), active);
                _mm_storeu_si128(phase.add(offset).cast(), _mm_castps_si128(phase_values));

                midi = _mm_add_ps(midi, delta);
                let tuned = if MODE == 0 {
                    _mm_add_ps(midi, transpose)
                } else {
                    snap::<MODE>(midi, transpose, snap_table)
                };
                let exponent =
                    _mm_mul_ps(_mm_sub_ps(_mm_add_ps(tuned, tune), base_pitch), semitones);
                let increment = _mm_mul_ps(_mm_mul_ps(base_frequency, exp2(exponent)), scale);
                let before_note = _mm_cmpgt_epi32(trigger, _mm_set1_epi32(index as i32));
                let gate = _mm_castsi128_ps(_mm_and_si128(before_note, reset));
                let increment = mirror_inactive(_mm_andnot_ps(gate, increment), active);
                _mm_storeu_ps(frequency.add(offset), increment);
            }
        }
    }
}

/// # Safety
/// All pointers follow the packed frame shape documented by `OscPitchBlock`.
/// Both output buffers are disjoint and have room for `frames * lanes` elements.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_pitch_buffer(
    block: *const OscPitchBlock,
    frequency: *mut f32,
    phase: *mut i32,
) {
    let block = unsafe { &*block };
    if block.frames == 0 {
        return;
    }
    #[cfg(target_arch = "x86_64")]
    use x86::render as render_pitch;
    macro_rules! render {
        ($lanes:literal) => {
            match block.snap_mode {
                0 => render_pitch::<$lanes, 0>(block, frequency, phase),
                1 => render_pitch::<$lanes, 1>(block, frequency, phase),
                _ => render_pitch::<$lanes, 2>(block, frequency, phase),
            }
        };
    }
    match block.lanes {
        4 => unsafe { render!(4) },
        8 => unsafe { render!(8) },
        _ => unreachable!("oscillator pitch requires four or eight packed lanes"),
    }
}

/// # Safety
/// `wave` holds a 2048-sample period plus an interpolation guard sample.
/// `offset` holds four or eight elements. `out` is disjoint, with `frames` elements.
#[no_mangle]
unsafe extern "C" fn aurixon_osc_preview_warp(
    wave: *const f32,
    offset: *const i32,
    out: *mut f32,
    frames: usize,
    lanes: usize,
    kind: i32,
    depth: f32,
) {
    if frames == 0 {
        return;
    }
    let wave = unsafe { slice::from_raw_parts(wave, 2049) };
    let offset = unsafe { slice::from_raw_parts(offset, lanes) };
    let out = unsafe { slice::from_raw_parts_mut(out, frames) };
    let delta = 1.0 / frames as f32;
    let kind = if kind > 6 { 0 } else { kind };
    for (index, sample) in out.iter_mut().enumerate() {
        let position = (index + 1) as f32 * delta;
        let original = phase_integer([position * u32::MAX as f32 - i32::MAX as f32, 0.0, 0.0, 0.0])
            [0]
        .wrapping_add(i32::MAX);
        let shift = offset[index % lanes];
        let phase = warp_phase(kind, original, shift, depth, 0.0);
        let window = warp_window(kind, original, phase, depth, 0.0);
        let phase = phase.wrapping_add(shift) as u32;
        let bin = (phase >> FRACTION_BITS) as usize;
        let blend = phase_fraction(phase);
        *sample = window * ((1.0 - blend) * wave[bin] + blend * wave[bin + 1]);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn note_start_and_inactive_voice_swap_follow_the_packed_pitch_layout() {
        let initial = [60.0, 60.0, 64.0, 64.0];
        let zeros = [0.0; 4];
        let base = [261.0, 261.0, 329.0, 329.0];
        let no_transpose = [[0.0_f32; 4]; 3];
        let phase = [[0.5_f32, 0.5, 0.25, 0.25]; 3];
        let active = [0_i32, 0, -1, -1];
        let reset = [0_i32, 0, -1, -1];
        let trigger = [0_i32, 0, 1, 1];
        let block = OscPitchBlock {
            current: initial.as_ptr(),
            delta: zeros.as_ptr(),
            base_pitch: initial.as_ptr(),
            base_frequency: base.as_ptr(),
            transpose: no_transpose.as_ptr().cast(),
            tune: no_transpose.as_ptr().cast(),
            phase: phase.as_ptr().cast(),
            active: active.as_ptr(),
            reset: reset.as_ptr(),
            trigger: trigger.as_ptr(),
            snap_table: std::ptr::null(),
            frames: 3,
            lanes: 4,
            rate_scale: 1.0,
            snap_mode: 0,
        };
        let mut increments = [[0.0_f32; 4]; 3];
        let mut offsets = [[0_i32; 4]; 3];
        unsafe {
            aurixon_osc_pitch_buffer(
                &block,
                increments.as_mut_ptr().cast(),
                offsets.as_mut_ptr().cast(),
            )
        };
        assert_eq!(increments, [[0.0; 4], [329.0; 4], [329.0; 4]]);
        assert_eq!(offsets, [[-1_073_741_824; 4]; 3]);
    }

    #[cfg(target_arch = "x86_64")]
    #[test]
    fn packed_pitch_matches_the_scalar_path_for_two_groups() {
        let initial = [60.0, 60.0, 73.0, 73.0, 33.0, 33.0, 49.0, 49.0];
        let delta = [0.07, 0.07, -0.12, -0.12, 0.16, 0.16, -0.08, -0.08];
        let base_hz = [261.6, 261.6, 554.4, 554.4, 55.0, 55.0, 138.59, 138.59];
        let transposes = [[0.5_f32, -0.25, -12.4, 11.6, -0.5, 0.25, 12.4, -11.6]; 4];
        let fine = [[0.02_f32, -0.12, 0.15, 0.2, 0.12, 0.38, -0.1, -0.16]; 4];
        let phases = [[0.0_f32, 0.6, -0.25, 1.7, 0.777, 0.25, 0.5, 0.25]; 4];
        let active = [-1_i32, -1, 0, 0, -1, -1, -1, -1];
        let reset = [-1_i32, -1, 0, 0, -1, -1, 0, 0];
        let trigger = [0_i32, 1, 0, 0, 2, 2, 0, 0];
        let table = [
            0.0, 0.0, 2.0, 2.0, 4.0, 4.0, 7.0, 7.0, 7.0, 9.0, 9.0, 12.0, 12.0,
        ];
        for mode in 0..=2 {
            let block = OscPitchBlock {
                current: initial.as_ptr(),
                delta: delta.as_ptr(),
                base_pitch: initial.as_ptr(),
                base_frequency: base_hz.as_ptr(),
                transpose: transposes.as_ptr().cast(),
                tune: fine.as_ptr().cast(),
                phase: phases.as_ptr().cast(),
                active: active.as_ptr(),
                reset: reset.as_ptr(),
                trigger: trigger.as_ptr(),
                snap_table: table.as_ptr(),
                frames: 4,
                lanes: 8,
                rate_scale: PHASE_RANGE / 48000.0,
                snap_mode: mode,
            };
            let mut expected = [0.0; 32];
            let mut expected_phase = [0; 32];
            let mut actual = [0.0; 32];
            let mut actual_phase = [0; 32];
            unsafe {
                match mode {
                    0 => render_pitch::<8, 0>(
                        &block,
                        expected.as_mut_ptr(),
                        expected_phase.as_mut_ptr(),
                    ),
                    1 => render_pitch::<8, 1>(
                        &block,
                        expected.as_mut_ptr(),
                        expected_phase.as_mut_ptr(),
                    ),
                    _ => render_pitch::<8, 2>(
                        &block,
                        expected.as_mut_ptr(),
                        expected_phase.as_mut_ptr(),
                    ),
                }
                aurixon_osc_pitch_buffer(&block, actual.as_mut_ptr(), actual_phase.as_mut_ptr());
            }
            assert_eq!(actual, expected);
            assert_eq!(actual_phase, expected_phase);
        }
    }

    #[test]
    fn control_spread_keeps_wave_drive_and_shepard_mappings() {
        let amount = [0.2, 0.4, 0.6, 0.8];
        let spread = [0.0; 4];
        let mut current = [0.25; 8];
        let mut previous = [0.0; 8];
        unsafe {
            aurixon_osc_prepare_control_track(
                current.as_mut_ptr(),
                previous.as_mut_ptr(),
                amount.as_ptr(),
                spread.as_ptr(),
                2,
                4,
                2,
                7,
                false,
                1.0,
            )
        };
        assert_eq!(previous, [0.25; 8]);
        assert_eq!(&current[..4], &amount.map(|value| value * value));
        assert_eq!(current[..4], current[4..]);

        let mut values = [0.0, 0.25, 0.75, 1.0];
        scale_track(&mut values, 4, 10, true, false);
        assert_eq!(values, [1.0, 0.75, 0.25, 0.0]);
    }
}
