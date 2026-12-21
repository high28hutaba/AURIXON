// SPDX-License-Identifier: GPL-3.0-or-later
// SIMD arithmetic follows the oscillator's original four-voice layout.

use super::{OscBlock, OscMix, FRACTION_BITS, FRACTION_MASK, WIDTH};
use std::arch::x86_64::*;
use std::slice;

#[inline]
unsafe fn interpolate<const FADE: bool>(
    from: &[*const f32; WIDTH],
    to: &[*const f32; WIDTH],
    phase: __m128i,
    fade: __m128,
) -> __m128 {
    unsafe {
        let mut indices = [0_i32; WIDTH];
        _mm_storeu_si128(indices.as_mut_ptr().cast(), _mm_srli_epi32::<21>(phase));
        let mut fades = [0.0; WIDTH];
        if FADE {
            _mm_storeu_ps(fades.as_mut_ptr(), fade);
        }
        let rows: [__m128; WIDTH] = std::array::from_fn(|lane| {
            let index = indices[lane] as usize;
            let first = _mm_loadu_ps(from[lane].add(index));
            if FADE {
                let second = _mm_loadu_ps(to[lane].add(index));
                _mm_add_ps(
                    first,
                    _mm_mul_ps(_mm_sub_ps(second, first), _mm_set1_ps(fades[lane])),
                )
            } else {
                first
            }
        });
        let lo_a = _mm_unpacklo_ps(rows[0], rows[1]);
        let hi_a = _mm_unpackhi_ps(rows[0], rows[1]);
        let lo_b = _mm_unpacklo_ps(rows[2], rows[3]);
        let hi_b = _mm_unpackhi_ps(rows[2], rows[3]);
        let a = _mm_movelh_ps(lo_a, lo_b);
        let b = _mm_movehl_ps(lo_b, lo_a);
        let c = _mm_movelh_ps(hi_a, hi_b);
        let d = _mm_movehl_ps(hi_b, hi_a);

        let fraction = _mm_cvtepi32_ps(_mm_and_si128(phase, _mm_set1_epi32(FRACTION_MASK as i32)));
        let t = _mm_mul_ps(fraction, _mm_set1_ps(1.0 / (1 << FRACTION_BITS) as f32));
        let half = _mm_mul_ps(t, _mm_set1_ps(0.5));
        let half_square = _mm_mul_ps(t, half);
        let half_cube = _mm_mul_ps(half_square, t);
        let triple_cube = _mm_mul_ps(half_cube, _mm_set1_ps(3.0));
        let w0 = _mm_sub_ps(
            _mm_sub_ps(_mm_mul_ps(half_square, _mm_set1_ps(2.0)), half_cube),
            half,
        );
        let w1 = _mm_add_ps(
            _mm_sub_ps(triple_cube, _mm_mul_ps(half_square, _mm_set1_ps(5.0))),
            _mm_set1_ps(1.0),
        );
        let w2 = _mm_sub_ps(
            _mm_add_ps(half, _mm_mul_ps(half_square, _mm_set1_ps(4.0))),
            triple_cube,
        );
        let w3 = _mm_sub_ps(half_cube, half_square);
        let sum = _mm_add_ps(_mm_mul_ps(w0, a), _mm_mul_ps(w1, b));
        let sum = _mm_add_ps(sum, _mm_mul_ps(w2, c));
        _mm_add_ps(sum, _mm_mul_ps(w3, d))
    }
}

pub(super) unsafe fn render<const CENTER: bool, const FADE: bool>(
    block: &OscBlock,
    mix: *const OscMix,
    output: &mut [[f32; WIDTH]],
) {
    unsafe {
        let load_int = |buffer: *const i32| _mm_loadu_si128(buffer.cast());
        let load = |buffer: *const f32| _mm_loadu_ps(buffer);
        let from = &*block.from.cast::<[*const f32; WIDTH]>();
        let to = if FADE {
            &*block.to.cast::<[*const f32; WIDTH]>()
        } else {
            from
        };
        let sample_delta = _mm_set1_ps(1.0 / block.total as f32);
        let start = _mm_set1_ps(block.start as f32);
        let from_multiplier = load(block.from_multiplier);
        let multiplier_delta = _mm_mul_ps(
            _mm_sub_ps(load(block.to_multiplier), from_multiplier),
            sample_delta,
        );
        let mut multiplier = _mm_add_ps(from_multiplier, _mm_mul_ps(multiplier_delta, start));
        let mut distortion_phase = load_int(block.from_distortion_phase);
        let phase_difference = _mm_sub_epi32(load_int(block.to_distortion_phase), distortion_phase);
        let distortion_delta =
            _mm_cvtps_epi32(_mm_mul_ps(_mm_cvtepi32_ps(phase_difference), sample_delta));
        // The start index can be inside a spectral crossfade. Keep integer phase wrapping.
        let mut shifted = [0_i32; WIDTH];
        _mm_storeu_si128(shifted.as_mut_ptr().cast(), distortion_delta);
        shifted
            .iter_mut()
            .for_each(|delta| *delta = delta.wrapping_mul(block.start));
        distortion_phase = _mm_add_epi32(distortion_phase, load_int(shifted.as_ptr()));
        let mut phase = load_int(block.phase);
        let fade_delta = _mm_set1_ps(1.0 / block.fade_samples as f32);
        let mut fade = _mm_mul_ps(
            _mm_cvtepi32_ps(_mm_add_epi32(
                load_int(block.fade_position),
                _mm_set1_epi32(1),
            )),
            fade_delta,
        );
        let increments =
            slice::from_raw_parts::<[f32; WIDTH]>(block.increments.cast(), output.len());
        let offsets = slice::from_raw_parts::<[i32; WIDTH]>(block.offsets.cast(), output.len());
        let (mut center, center_delta, mut detuned, detuned_delta) = if CENTER {
            let mix = &*mix;
            (
                load(mix.center),
                load(mix.center_delta),
                load(mix.detuned),
                load(mix.detuned_delta),
            )
        } else {
            (
                _mm_setzero_ps(),
                _mm_setzero_ps(),
                _mm_setzero_ps(),
                _mm_setzero_ps(),
            )
        };
        for ((out, increments), offsets) in output.iter_mut().zip(increments).zip(offsets) {
            multiplier = _mm_add_ps(multiplier, multiplier_delta);
            phase = _mm_add_epi32(
                phase,
                _mm_cvtps_epi32(_mm_mul_ps(load(increments.as_ptr()), multiplier)),
            );
            distortion_phase = _mm_add_epi32(distortion_phase, distortion_delta);
            let phase_lookup = _mm_add_epi32(
                _mm_add_epi32(phase, load_int(offsets.as_ptr())),
                distortion_phase,
            );
            let read = interpolate::<FADE>(from, to, phase_lookup, fade);
            let last = load(out.as_ptr());
            let value = if CENTER {
                center = _mm_add_ps(center, center_delta);
                detuned = _mm_add_ps(detuned, detuned_delta);
                _mm_add_ps(_mm_mul_ps(center, read), _mm_mul_ps(detuned, last))
            } else {
                _mm_add_ps(last, read)
            };
            _mm_storeu_ps(out.as_mut_ptr(), value);
            fade = _mm_add_ps(fade, fade_delta);
        }
        _mm_storeu_si128(block.phase.cast(), phase);
    }
}
