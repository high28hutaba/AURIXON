// SPDX-License-Identifier: GPL-3.0-or-later

use realfft::{num_complex::Complex32, ComplexToReal, RealFftPlanner, RealToComplex};
use std::{
    slice,
    sync::{Arc, OnceLock},
};

pub(crate) const WAVE_SIZE: usize = 2048;
pub(crate) const WAVE_BINS: usize = WAVE_SIZE / 2 + 1;
const WAVE_SCRATCH: usize = WAVE_SIZE / 2;

fn wave_forward_plan() -> &'static dyn RealToComplex<f32> {
    static PLAN: OnceLock<Arc<dyn RealToComplex<f32>>> = OnceLock::new();
    PLAN.get_or_init(|| {
        let plan = RealFftPlanner::new().plan_fft_forward(WAVE_SIZE);
        assert!(plan.get_scratch_len() <= WAVE_SCRATCH);
        plan
    })
    .as_ref()
}

pub(crate) fn wave_inverse_plan() -> &'static dyn ComplexToReal<f32> {
    static PLAN: OnceLock<Arc<dyn ComplexToReal<f32>>> = OnceLock::new();
    PLAN.get_or_init(|| {
        let plan = RealFftPlanner::new().plan_fft_inverse(WAVE_SIZE);
        assert!(plan.get_scratch_len() <= WAVE_SCRATCH);
        plan
    })
    .as_ref()
}

pub(crate) fn inverse_wave_bins(
    bins: &mut [Complex32],
    waveform: &mut [f32],
    plan: &dyn ComplexToReal<f32>,
) {
    bins[0].im = 0.0;
    bins[WAVE_BINS - 1].im = 0.0;
    let mut scratch = [Complex32::default(); WAVE_SCRATCH];
    plan.process_with_scratch(bins, waveform, &mut scratch)
        .expect("wavetable inverse FFT buffers");
    for sample in waveform {
        *sample *= 1.0 / WAVE_SIZE as f32;
    }
}

fn forward_wave_bins(time: &[f32], spectrum: &mut [Complex32]) {
    let mut work = [0.0; WAVE_SIZE];
    work.copy_from_slice(time);
    let mut scratch = [Complex32::default(); WAVE_SCRATCH];
    wave_forward_plan()
        .process_with_scratch(&mut work, &mut spectrum[..WAVE_BINS], &mut scratch)
        .expect("wavetable forward FFT buffers");
    // A WaveFrame exposes complex bins in both halves, including to the editor.
    let (positive, negative) = spectrum.split_at_mut(WAVE_BINS);
    for (destination, source) in negative
        .iter_mut()
        .zip(positive[1..WAVE_BINS - 1].iter().rev())
    {
        *destination = source.conj();
    }
}

/// # Safety
/// Source contains 2048 readable samples. Destination is disjoint and can hold
/// 2048 complex bins in interleaved real/imaginary layout.
#[no_mangle]
unsafe extern "C" fn aurixon_wave_frame_forward(samples: *const f32, spectrum: *mut f32) {
    let samples = unsafe { slice::from_raw_parts(samples, WAVE_SIZE) };
    let spectrum = unsafe { slice::from_raw_parts_mut(spectrum.cast::<Complex32>(), WAVE_SIZE) };
    forward_wave_bins(samples, spectrum);
}

/// # Safety
/// Source holds at least 1025 interleaved complex bins. Destination is disjoint
/// and contains room for 4096 floats, of which the first 2048 are waveform samples.
#[no_mangle]
unsafe extern "C" fn aurixon_wave_frame_inverse(spectrum: *const f32, samples: *mut f32) {
    let mut bins = [Complex32::default(); WAVE_BINS];
    bins.copy_from_slice(unsafe { slice::from_raw_parts(spectrum.cast::<Complex32>(), WAVE_BINS) });
    let samples = unsafe { slice::from_raw_parts_mut(samples, 2 * WAVE_SIZE) };
    inverse_wave_bins(&mut bins, &mut samples[..WAVE_SIZE], wave_inverse_plan());
    samples[WAVE_SIZE..].fill(0.0);
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn wave_frame_fft_retains_level_phase_and_the_full_complex_layout() {
        let waveform: [f32; WAVE_SIZE] = std::array::from_fn(|index| {
            let phase = std::f32::consts::TAU * index as f32 / WAVE_SIZE as f32;
            0.125 + (8.0 * phase).sin() * 0.5 + (27.0 * phase).cos() * 0.25
        });
        let mut spectrum = [Complex32::default(); WAVE_SIZE];
        forward_wave_bins(&waveform, &mut spectrum);
        assert!((spectrum[0].re - 256.0).abs() < 0.001);
        assert!((spectrum[8].im + 512.0).abs() < 0.001);
        assert!((spectrum[27].re - 256.0).abs() < 0.001);
        assert_eq!(spectrum[WAVE_SIZE - 8], spectrum[8].conj());
        let original = spectrum;
        let mut output = [5.0; 2 * WAVE_SIZE];
        unsafe { aurixon_wave_frame_inverse(spectrum.as_ptr().cast(), output.as_mut_ptr()) };
        assert_eq!(spectrum, original);
        for (&before, &after) in waveform.iter().zip(&output) {
            assert!((before - after).abs() < 1.0e-6);
        }
        assert!(output[WAVE_SIZE..].iter().all(|&sample| sample == 0.0));
    }
}
