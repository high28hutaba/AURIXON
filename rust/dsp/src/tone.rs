// SPDX-License-Identifier: GPL-3.0-or-later
// Fast gain and waveshaping math ported from futils.h (Copyright 2013-2019 Matt Tytel).

use std::{
    f32::consts::{PI, SQRT_2, TAU},
    slice,
    sync::OnceLock,
};

const DELAY: usize = 64;
const HISTORY: usize = DELAY * 2;

fn gain(db: f32) -> f32 {
    let exponent = db * (1.0 / 6.02059991329);
    let integer = (exponent + 0.5).floor();
    let t = exponent - integer;
    let cubic =
        t * (t * (t * (32.0 / 24483.0) + (80.0 / 8161.0)) + (1360.0 / 24483.0)) + (1960.0 / 8161.0);
    let fractional = t * (t * cubic + (16970.0 / 24483.0)) + 1.0;
    let integer_power = f32::from_bits((((integer as i32).clamp(-126, 127) + 127) as u32) << 23);
    integer_power * fractional
}

fn fast_sin(phase: f32) -> f32 {
    let parabola = phase * (8.0 - 16.0 * phase.abs());
    parabola * (0.776 + 0.224 * parabola.abs())
}

fn pan_gain(pan: f32, lane: usize) -> f32 {
    let direction = if lane % 2 == 0 { 1.0 } else { -1.0 };
    let phase = 0.125 - direction * pan.clamp(-1.0, 1.0) * 0.125;
    fast_sin(0.5 - phase) * SQRT_2
}

fn saturate(input: f32) -> f32 {
    let magnitude = input.abs();
    let square = input * input;
    let numerator = square * (magnitude * 0.821226666969744 + 0.893229853513558) + 2.45550750702956;
    let denominator = (magnitude * 0.814642734961073 * input + input).abs();
    input * (magnitude * 2.45550750702956 + numerator)
        / (denominator * (square + 2.44506634652299) + 2.44506634652299)
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_wave_drive_shape(mode: i32, input: f32) -> f32 {
    let magnitude = input.abs();
    match mode {
        1 => input / (1.0 + magnitude),
        2 => saturate(magnitude),
        3 => input.clamp(-1.0, 1.0),
        4 => {
            let phase = input * 0.25 + 0.25;
            1.0 - (phase - phase.floor() - 0.5).abs() * 4.0
        }
        5 => ((magnitude - 0.14) * 7.0).clamp(0.0, 1.0) * (input * 8.0).clamp(-1.0, 1.0),
        6 => {
            let phase = input * 0.36;
            let folded = fast_sin(phase - (phase + 0.5).floor());
            (folded * 2.5 + input * 0.1).clamp(-1.0, 1.0)
        }
        _ => saturate(input + 0.36) - saturate(0.36),
    }
}

pub struct FrequencyShifter {
    history: [[f32; 8]; HISTORY],
    phase: f32,
    write: usize,
    taps: &'static [f32; DELAY / 2],
}

impl FrequencyShifter {
    pub fn new() -> Self {
        static TAPS: OnceLock<[f32; DELAY / 2]> = OnceLock::new();
        let taps = TAPS.get_or_init(|| {
            std::array::from_fn(|tap| {
                let distance = (2 * tap + 1) as f32;
                let angle = PI * distance / DELAY as f32;
                2.0 * (0.42 + 0.5 * angle.cos() + 0.08 * (2.0 * angle).cos()) / (PI * distance)
            })
        });
        Self {
            history: [[0.0; 8]; HISTORY],
            phase: 0.0,
            write: 0,
            taps,
        }
    }

    fn shift<const LANES: usize>(
        &mut self,
        input: [f32; LANES],
        shift: f32,
        phase_scale: f32,
    ) -> [f32; LANES] {
        self.history[self.write][..LANES].copy_from_slice(&input);
        let center = self.write + HISTORY - DELAY;
        let mut quadrature = [0.0; LANES];
        for (tap, coefficient) in self.taps.iter().enumerate() {
            let distance = 2 * tap + 1;
            let left = &self.history[(center - distance) % HISTORY];
            let right = &self.history[(center + distance) % HISTORY];
            for lane in 0..LANES {
                quadrature[lane] += (left[lane] - right[lane]) * coefficient;
            }
        }
        self.phase += shift.clamp(-2000.0, 2000.0) * phase_scale;
        self.phase -= self.phase.floor();
        let (sine, cosine) = (TAU * self.phase).sin_cos();
        self.write = (self.write + 1) % HISTORY;
        std::array::from_fn(|lane| {
            self.history[center % HISTORY][lane] * cosine - quadrature[lane] * sine
        })
    }
}

enum Process<'a> {
    GainPan,
    WaveDrive {
        mode: i32,
        dc: &'a mut [f32],
        dc_rate: f32,
    },
    FrequencyShift {
        state: &'a mut FrequencyShifter,
        phase_scale: f32,
    },
}

// The distinct output, input, and control buffers have the same packed shape.
unsafe fn render<const LANES: usize>(
    output: *mut f32,
    input: *const f32,
    first: *const f32,
    second: *const f32,
    frames: usize,
    process: Process<'_>,
) {
    let input = if input == output.cast_const() {
        None
    } else {
        Some(unsafe { slice::from_raw_parts::<[f32; LANES]>(input.cast(), frames) })
    };
    let output = unsafe { slice::from_raw_parts_mut::<[f32; LANES]>(output.cast(), frames) };
    let first = unsafe { slice::from_raw_parts::<[f32; LANES]>(first.cast(), frames) };
    let second = unsafe { slice::from_raw_parts::<[f32; LANES]>(second.cast(), frames) };

    match process {
        Process::GainPan => {
            for (i, frame) in output.iter_mut().enumerate() {
                let dry = input.map_or(*frame, |input| input[i]);
                for lane in 0..LANES {
                    frame[lane] = dry[lane]
                        * gain(first[i][lane].clamp(-60.0, 18.0))
                        * pan_gain(second[i][lane], lane);
                }
            }
        }
        Process::WaveDrive { mode, dc, dc_rate } => {
            let dc = &mut dc[..LANES];
            for (i, frame) in output.iter_mut().enumerate() {
                let dry = input.map_or(*frame, |input| input[i]);
                for lane in 0..LANES {
                    let wet = aurixon_dsp_wave_drive_shape(mode, dry[lane] * gain(first[i][lane]));
                    dc[lane] += (wet - dc[lane]) * dc_rate;
                    frame[lane] = interpolate(dry[lane], wet - dc[lane], second[i][lane]);
                }
            }
        }
        Process::FrequencyShift { state, phase_scale } => {
            for (i, frame) in output.iter_mut().enumerate() {
                let dry = input.map_or(*frame, |input| input[i]);
                let wet = state.shift(dry, first[i][0], phase_scale);
                for lane in 0..LANES {
                    frame[lane] = interpolate(dry[lane], wet[lane], second[i][lane]);
                }
            }
        }
    }
}

fn interpolate(input: f32, wet: f32, mix: f32) -> f32 {
    input + (wet - input) * mix.clamp(0.0, 1.0)
}

unsafe fn render_packed(
    output: *mut f32,
    input: *const f32,
    first: *const f32,
    second: *const f32,
    frames: usize,
    lanes: usize,
    process: Process<'_>,
) {
    if frames == 0 {
        return;
    }
    match lanes {
        4 => unsafe { render::<4>(output, input, first, second, frames, process) },
        8 => unsafe { render::<8>(output, input, first, second, frames, process) },
        _ => unreachable!("rack effects require four or eight packed audio lanes"),
    }
}

/// # Safety
/// Buffers must hold `frames * lanes` floats. Only input and output may alias,
/// and then they must be the same buffer. Lanes must be four or eight.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_gain_pan(
    input: *const f32,
    output: *mut f32,
    volume: *const f32,
    pan: *const f32,
    frames: usize,
    lanes: usize,
) {
    unsafe { render_packed(output, input, volume, pan, frames, lanes, Process::GainPan) }
}

/// # Safety
/// Buffers follow the layout and aliasing rules of `aurixon_dsp_gain_pan`.
/// `dc` must be a separate, writable buffer of `lanes` floats.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_wave_drive(
    input: *const f32,
    output: *mut f32,
    drive: *const f32,
    mix: *const f32,
    frames: usize,
    lanes: usize,
    mode: i32,
    rate: f32,
    dc: *mut f32,
) {
    let dc_rate = -(-TAU * 12.0 / rate).exp_m1();
    let dc = unsafe { slice::from_raw_parts_mut(dc, lanes) };
    unsafe {
        render_packed(
            output,
            input,
            drive,
            mix,
            frames,
            lanes,
            Process::WaveDrive { mode, dc, dc_rate },
        )
    }
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_frequency_shift_create() -> *mut FrequencyShifter {
    Box::into_raw(Box::new(FrequencyShifter::new()))
}

/// # Safety
/// Caller must own a live handle from `aurixon_dsp_frequency_shift_create`.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_frequency_shift_destroy(state: *mut FrequencyShifter) {
    drop(unsafe { Box::from_raw(state) });
}

/// # Safety
/// The state must be live and exclusively accessible.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_frequency_shift_reset(state: *mut FrequencyShifter) {
    let state = unsafe { &mut *state };
    state.history.fill([0.0; 8]);
    state.phase = 0.0;
    state.write = 0;
}

/// # Safety
/// Buffers follow the layout and aliasing rules of `aurixon_dsp_gain_pan`.
/// State must be live, exclusively accessible and disjoint from all buffers.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_frequency_shift(
    state: *mut FrequencyShifter,
    input: *const f32,
    output: *mut f32,
    shift: *const f32,
    mix: *const f32,
    frames: usize,
    lanes: usize,
    rate: f32,
) {
    let process = Process::FrequencyShift {
        state: unsafe { &mut *state },
        phase_scale: 1.0 / rate,
    };
    unsafe { render_packed(output, input, shift, mix, frames, lanes, process) }
}
