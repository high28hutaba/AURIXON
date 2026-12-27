// SPDX-License-Identifier: GPL-3.0-or-later
// Allpass Phase algorithm and control behavior by enummusic (2020).
// https://github.com/enummusic/allpassphase

use std::slice;

const MAX_STAGES: usize = 50;

#[repr(C)]
#[derive(Clone, Copy)]
pub struct AllpassSettings {
    pub frequency: f32,
    pub quality: f32,
    pub stages: f32,
    pub mix: f32,
    pub sample_rate: f32,
}

#[derive(Clone, Copy, Default)]
struct Coefficients {
    first: f64,
    second: f64,
}

impl Coefficients {
    fn new(settings: AllpassSettings) -> Self {
        let sample_rate = f64::from(settings.sample_rate.max(1000.0));
        let theta = std::f64::consts::TAU / sample_rate
            * f64::from(settings.frequency.clamp(20.0, (sample_rate * 0.48) as f32));
        let damping = 2.0 * f64::from(settings.quality.clamp(0.005, 1.414214));
        let denom = 1.0 + theta.sin() * damping;
        Self {
            first: -2.0 * theta.cos() / denom,
            second: 2.0 / denom - 1.0,
        }
    }
}

#[derive(Clone, Copy, Default)]
struct Stage {
    delay1: [f64; 8],
    delay2: [f64; 8],
}

impl Stage {
    #[inline]
    fn tick<const LANES: usize>(&mut self, values: &mut [f64; LANES], coeff: Coefficients) {
        for (lane, signal) in values.iter_mut().enumerate() {
            let out = coeff.second * *signal + self.delay1[lane];
            self.delay1[lane] = coeff.first * (*signal - out) + self.delay2[lane];
            let second = *signal - coeff.second * out;
            self.delay2[lane] = if second.abs() < 1e-30 { 0.0 } else { second };
            *signal = out;
        }
    }
}

pub struct AllpassPhase {
    filters: [Stage; MAX_STAGES],
    coeff: Coefficients,
    strength: f64,
    mix: f64,
    primed: bool,
    running_stages: usize,
}

impl AllpassPhase {
    pub fn new() -> Self {
        Self {
            filters: [Stage::default(); MAX_STAGES],
            coeff: Coefficients::default(),
            strength: 0.0,
            mix: 0.0,
            primed: false,
            running_stages: 0,
        }
    }

    fn render<const LANES: usize>(
        &mut self,
        input: &[[f32; LANES]],
        output: &mut [[f32; LANES]],
        settings: AllpassSettings,
    ) {
        let target = Coefficients::new(settings);
        let strength = f64::from(settings.stages.clamp(0.0, MAX_STAGES as f32));
        let mix = f64::from(settings.mix.clamp(0.0, 1.0));
        let glide = (1.0 / (0.004 * f64::from(settings.sample_rate.max(1000.0)))).min(1.0);
        if !self.primed {
            self.coeff = target;
            self.strength = strength;
            self.mix = mix;
            self.primed = true;
        }
        for (input, output) in input.iter().zip(output) {
            self.coeff.first = approach(self.coeff.first, target.first, glide);
            self.coeff.second = approach(self.coeff.second, target.second, glide);
            self.strength = approach(self.strength, strength, glide);
            self.mix = approach(self.mix, mix, glide);
            let whole = self.strength as usize;
            let fraction = self.strength - whole as f64;
            let stages = whole + usize::from(fraction > 0.0);
            if self.running_stages < stages {
                self.filters[self.running_stages..stages].fill(Stage::default());
            }
            self.running_stages = stages;

            if stages == 0 {
                *output = *input;
                continue;
            }
            let mut wet = input.map(f64::from);
            for filter in &mut self.filters[..whole] {
                filter.tick(&mut wet, self.coeff);
            }
            if stages > whole {
                let before = wet;
                self.filters[whole].tick(&mut wet, self.coeff);
                for (value, before) in wet.iter_mut().zip(before) {
                    *value = before + fraction * (*value - before);
                }
            }
            for ((out, dry), wet) in output.iter_mut().zip(input).zip(wet) {
                let dry = f64::from(*dry);
                *out = (dry + self.mix * (wet - dry)) as f32;
            }
        }
    }
}

#[inline]
fn approach(current: f64, target: f64, glide: f64) -> f64 {
    let distance = target - current;
    if distance.abs() < 1e-7 {
        target
    } else {
        current + distance * glide
    }
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_allpass_create() -> *mut AllpassPhase {
    Box::into_raw(Box::new(AllpassPhase::new()))
}

#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_allpass_destroy(effect: *mut AllpassPhase) {
    if !effect.is_null() {
        drop(unsafe { Box::from_raw(effect) });
    }
}

#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_allpass_reset(effect: *mut AllpassPhase) {
    *unsafe { &mut *effect } = AllpassPhase::new();
}

// The rack supplies distinct input and output buffers with four or eight lanes.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_allpass_process(
    effect: *mut AllpassPhase,
    audio: *const f32,
    output: *mut f32,
    frames: usize,
    lanes: usize,
    settings: AllpassSettings,
) {
    let state = unsafe { &mut *effect };
    macro_rules! render {
        ($lanes:literal) => {{
            let input = unsafe { slice::from_raw_parts::<[f32; $lanes]>(audio.cast(), frames) };
            let output =
                unsafe { slice::from_raw_parts_mut::<[f32; $lanes]>(output.cast(), frames) };
            state.render(input, output, settings);
        }};
    }
    match lanes {
        4 => render!(4),
        8 => render!(8),
        _ => unreachable!("Allpass Phase requires four or eight packed lanes"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn cascade_disperses_an_impulse_without_changing_total_energy() {
        let settings = AllpassSettings {
            frequency: 700.0,
            quality: std::f32::consts::FRAC_1_SQRT_2,
            stages: 25.0,
            mix: 1.0,
            sample_rate: 48000.0,
        };
        let mut dry = vec![[0.0; 4]; 32000];
        dry[0] = [0.75, 0.5, 0.75, 0.5];
        let mut wet = vec![[0.0; 4]; dry.len()];
        AllpassPhase::new().render(&dry, &mut wet, settings);
        for channel in 0..2 {
            let energy: f32 = wet.iter().map(|sample| sample[channel].powi(2)).sum();
            assert!((energy - dry[0][channel].powi(2)).abs() < 1e-5);
        }
        assert_ne!(dry[0], wet[0]);
        assert!(wet[20..1024].iter().any(|frame| frame[0].abs() > 0.001));
        AllpassPhase::new().render(
            &dry,
            &mut wet,
            AllpassSettings {
                stages: 0.0,
                ..settings
            },
        );
        assert_eq!(dry, wet);
    }
}
