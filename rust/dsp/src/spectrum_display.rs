// SPDX-License-Identifier: GPL-3.0-or-later
// Display analysis ported from oscilloscope.cpp (Copyright 2013-2019 Matt Tytel).

use realfft::{num_complex::Complex32, RealFftPlanner, RealToComplex};
use std::{
    slice,
    sync::{Arc, OnceLock},
};

const SIZE: usize = 16_384;
const BITS: f32 = 14.0;
const MIN_AMPLITUDE: f32 = 0.000001;

fn window() -> &'static [f64; SIZE] {
    static WINDOW: OnceLock<Box<[f64; SIZE]>> = OnceLock::new();
    WINDOW.get_or_init(|| {
        let step = f64::from(std::f32::consts::PI) / (SIZE - 1) as f64;
        let (unit_imaginary, unit_real) = step.sin_cos();
        let (mut real, mut imaginary) = (-1.0, 0.0);
        let mut window = vec![0.0; SIZE];
        for multiplier in &mut window {
            *multiplier = 0.5 * (real + 1.0);
            (real, imaginary) = (
                real * unit_real - imaginary * unit_imaginary,
                imaginary * unit_real + real * unit_imaginary,
            );
        }
        window.into_boxed_slice().try_into().unwrap()
    })
}

struct SpectrumDisplay {
    plan: Arc<dyn RealToComplex<f32>>,
    window: &'static [f64; SIZE],
    time: Vec<f32>,
    bins: Vec<Complex32>,
    scratch: Vec<Complex32>,
}

impl SpectrumDisplay {
    fn new() -> Self {
        static PLAN: OnceLock<Arc<dyn RealToComplex<f32>>> = OnceLock::new();
        let plan = PLAN
            .get_or_init(|| RealFftPlanner::new().plan_fft_forward(SIZE))
            .clone();
        Self {
            time: plan.make_input_vec(),
            bins: plan.make_output_vec(),
            scratch: plan.make_scratch_vec(),
            window: window(),
            plan,
        }
    }

    fn measure(&mut self, samples: &[f32], amplitudes: &mut [f32], rate: f32, low: f32, high: f32) {
        if amplitudes.len() < 2 || rate <= 0.0 || low <= 0.0 || high <= low {
            return;
        }
        for ((windowed, sample), weight) in
            self.time.iter_mut().zip(samples).zip(self.window.iter())
        {
            *windowed = (f64::from(*sample) * weight) as f32;
        }
        self.plan
            .process_with_scratch(&mut self.time, &mut self.bins, &mut self.scratch)
            .expect("spectrum display FFT buffers");
        let resolution = rate / SIZE as f32;
        let first_octave = (low / resolution).log2();
        let last_octave = (BITS - first_octave + 1.0).min((high / resolution).log2());
        let octaves = last_octave - first_octave;
        let steps = (amplitudes.len() - 1) as f32;
        let bin_magnitude = |index: usize| {
            if index < SIZE {
                self.bins[index.min(SIZE - index)].norm()
            } else {
                0.0
            }
        };
        let mut previous = 2.0_f32.powf(first_octave);
        for (index, displayed) in amplitudes.iter_mut().enumerate() {
            let octave = octaves * (index as f32 / steps) + first_octave;
            let bin = 2.0_f32.powf(octave);
            let previous_bin = previous as usize;
            let underneath = bin_magnitude(previous_bin);
            let above = bin_magnitude(previous_bin + 1);
            let mut amplitude =
                underneath + (above - underneath) * (previous - previous_bin as f32);
            if bin - previous > 1.0 {
                for j in (previous + 1.0) as usize..(bin.ceil() as usize).min(SIZE) {
                    amplitude = amplitude.max(bin_magnitude(j));
                }
            }
            previous = bin;
            amplitude = (2.0 * amplitude / SIZE as f32).max(MIN_AMPLITUDE);
            let db = 20.0 * (amplitude.max(*displayed) / 0.001).log10() + octave * 3.0;
            let decay = (0.008 * db).clamp(0.06, 1.0);
            *displayed = (*displayed + (amplitude - *displayed) * decay).max(MIN_AMPLITUDE);
        }
    }
}

#[no_mangle]
extern "C" fn aurixon_spectrum_display_create() -> *mut SpectrumDisplay {
    Box::into_raw(Box::new(SpectrumDisplay::new()))
}

/// # Safety
/// `display` must be a live, exclusively owned analyzer handle.
#[no_mangle]
unsafe extern "C" fn aurixon_spectrum_display_destroy(display: *mut SpectrumDisplay) {
    drop(unsafe { Box::from_raw(display) });
}

/// # Safety
/// State is exclusively accessible. `samples` holds 16384 readable floats and
/// `amplitudes` is writable for `length` floats. The buffers must be disjoint.
#[no_mangle]
unsafe extern "C" fn aurixon_spectrum_display_update(
    display: *mut SpectrumDisplay,
    samples: *const f32,
    amplitudes: *mut f32,
    length: usize,
    rate: f32,
    low: f32,
    high: f32,
) {
    if length < 2 {
        return;
    }
    unsafe { &mut *display }.measure(
        unsafe { slice::from_raw_parts(samples, SIZE) },
        unsafe { slice::from_raw_parts_mut(amplitudes, length) },
        rate,
        low,
        high,
    );
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn display_resolves_a_tone_and_decays_on_silence() {
        let mut analyzer = SpectrumDisplay::new();
        let wave: Vec<_> = (0..SIZE)
            .map(|sample| (std::f32::consts::TAU * sample as f32 * 440.0 / 48_000.0).sin())
            .collect();
        let mut amplitudes = [MIN_AMPLITUDE; 300];
        analyzer.measure(&wave, &mut amplitudes, 48_000.0, 20.0, 20_000.0);
        let (peak, value) = amplitudes
            .iter()
            .enumerate()
            .max_by(|a, b| a.1.total_cmp(b.1))
            .unwrap();
        let first_octave = (20.0_f32 / (48_000.0 / SIZE as f32)).log2();
        let end_octave =
            (BITS - first_octave + 1.0).min((20_000.0_f32 / (48_000.0 / SIZE as f32)).log2());
        let expected = ((440.0_f32 / 20.0).log2() / (end_octave - first_octave) * 299.0) as usize;
        assert!(peak.abs_diff(expected) <= 2);
        let value = *value;
        analyzer.measure(&vec![0.0; SIZE], &mut amplitudes, 48_000.0, 20.0, 20_000.0);
        assert!(amplitudes[peak] < value && amplitudes[peak] >= MIN_AMPLITUDE);
    }
}
