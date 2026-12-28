// SPDX-License-Identifier: GPL-3.0-or-later
// Playback and interpolation ported from sample_source.cpp (Copyright 2013-2019 Matt Tytel).

use crate::{cubic_sum, cubic_weights};
use std::slice;

mod buffers;

const SCAN: u32 = 1 << 0;
const FORMANT: u32 = 1 << 1;
const LOOP: u32 = 1 << 2;
const BOUNCE: u32 = 1 << 3;
const WAS_SCANNING: u32 = 1 << 4;
const WAS_FORMANT: u32 = 1 << 5;
const ROOT_KNOWN: u32 = 1 << 6;

fn detect_root(samples: &[f32], sample_rate: u32) -> Option<f32> {
    let stride = (sample_rate / 12000).max(1) as usize;
    let rate = sample_rate as f32 / stride as f32;
    let first_lag = ((rate / 1600.0) as usize).max(2);
    let last_lag = ((rate / 42.0) as usize).min(samples.len() / (3 * stride));
    if last_lag <= first_lag + 2 {
        return None;
    }

    let search_len = (samples.len() / stride).min((rate * 0.65) as usize);
    let window = search_len.checked_sub(last_lag)?.min(3 * last_lag);
    if window == 0 {
        return None;
    }
    let signal: Vec<_> = samples
        .iter()
        .step_by(stride)
        .take(search_len)
        .copied()
        .collect();
    let mut best_start = 0;
    let mut best_energy = 0.0;
    for start in (0..=search_len - window - last_lag).step_by((window / 3).max(1)) {
        let energy = signal[start..start + window]
            .iter()
            .fold(0.0, |total, sample| total + sample * sample);
        if energy > best_energy {
            best_start = start;
            best_energy = energy;
        }
    }
    if best_energy < 1.0e-6 * window as f32 {
        return None;
    }

    let baseline = &signal[best_start..best_start + window];
    let mut difference = vec![1.0; last_lag + 1];
    let mut running_sum = 0.0;
    for (lag, score) in difference.iter_mut().enumerate().skip(1) {
        let shifted = &signal[best_start + lag..][..window];
        let squared_difference = baseline
            .iter()
            .zip(shifted)
            .fold(0.0, |sum, (left, right)| {
                let delta = left - right;
                sum + delta * delta
            });
        running_sum += squared_difference;
        if running_sum > 1.0e-9 {
            *score = squared_difference * lag as f32 / running_sum;
        }
    }
    let mut lag = first_lag;
    while lag < last_lag - 1 && difference[lag] >= 0.16 {
        lag += 1;
    }
    while lag < last_lag - 1 && difference[lag + 1] < difference[lag] {
        lag += 1;
    }
    if difference[lag] >= 0.16 {
        return None;
    }
    let left = difference[lag - 1];
    let middle = difference[lag];
    let right = difference[lag + 1];
    let curvature = left + right - 2.0 * middle;
    let correction = if curvature > 1.0e-7 {
        (0.5 * (left - right) / curvature).clamp(-0.5, 0.5)
    } else {
        0.0
    };
    Some(69.0 + 12.0 * (rate / ((lag as f32 + correction) * 440.0)).log2())
}

/// # Safety
/// For nonzero length, `samples` must point to `length` readable floats.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_sample_detect_root(
    samples: *const f32,
    length: usize,
    rate: u32,
) -> f32 {
    if length == 0 {
        return -1.0;
    }
    detect_root(unsafe { slice::from_raw_parts(samples, length) }, rate).unwrap_or(-1.0)
}

#[repr(C)]
#[derive(Clone, Copy, Default)]
pub struct SampleLaneState {
    index: f32,
    fraction: f32,
    grain_phase: f32,
    grain_old: f32,
    grain_new: f32,
    scan_phase: f32,
    scan_old: f32,
    scan_new: f32,
    scan_old_step: f32,
    scan_new_step: f32,
    scan_direction: f32,
    scan_position: f32,
    bounced: u32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct SampleLane {
    buffer: *const f32,
    len: usize,
    position: f32,
    reduction: f32,
    from_step: f32,
    to_step: f32,
    from_pan: f32,
    to_pan: f32,
    reset_value: f32,
    reset_before: i32,
}

#[repr(C)]
#[derive(Clone, Copy)]
pub struct SampleBlock {
    frames: usize,
    lanes: usize,
    length: f32,
    native_step: f32,
    period: f32,
    rate: f32,
    flags: u32,
}

#[inline]
fn interpolate(buffer: &[f32], start: usize, fraction: f32) -> f32 {
    let start = start.min(buffer.len() - 4);
    let points: [f32; 4] = buffer[start..][..4].try_into().unwrap();
    cubic_sum(cubic_weights(fraction), points)
}

#[inline]
fn blend(a: f32, b: f32, phase: f32) -> f32 {
    let weight = phase * phase * (3.0 - phase * 2.0);
    a + (b - a) * weight
}

#[inline]
fn read_position(buffer: &[f32], position: f32) -> f32 {
    let start = position.floor();
    interpolate(buffer, start as usize, position - start)
}

fn scan<const LANES: usize>(
    state: &mut SampleLaneState,
    lane: SampleLane,
    block: SampleBlock,
    channel: usize,
    buffer: &[f32],
    raw: &mut [[f32; LANES]],
) {
    let end = (block.length - 2.0).max(0.0);
    let formant = block.flags & FORMANT != 0;
    let step = if formant {
        block.native_step
    } else {
        lane.to_step
    };
    let grain_rate = (lane.to_step * (1.0 / block.period)).clamp(0.001, 0.25);
    let rate = if formant {
        grain_rate
    } else {
        80.0 / block.rate
    };
    let scan_rate = rate.max(step * (2.0 / end.max(1.0))).clamp(0.001, 0.25);
    let span = (step * 2.0 / scan_rate).min(end);
    let anchor = |position: f32, direction: f32| {
        let at = position * end;
        if direction < 0.0 {
            at.max(span)
        } else {
            at.min(end - span)
        }
    };
    let read = |position: f32| read_position(buffer, position.clamp(0.0, end) * lane.reduction);

    if block.flags & WAS_SCANNING == 0 || lane.reset_before >= 0 {
        state.scan_position = lane.position;
        state.scan_direction = 1.0;
        state.scan_old = anchor(lane.position, 1.0);
        state.scan_new = state.scan_old;
        state.scan_old_step = step;
        state.scan_new_step = step;
        state.scan_phase = 0.0;
    }
    let position_delta = (lane.position - state.scan_position) * (1.0 / block.frames as f32);
    if position_delta.abs() > 1.0e-8 {
        state.scan_direction = position_delta.signum();
    }
    for frame in raw {
        state.scan_position += position_delta;
        frame[channel] = blend(read(state.scan_old), read(state.scan_new), state.scan_phase);
        state.scan_old += state.scan_old_step;
        state.scan_new += state.scan_new_step;
        state.scan_phase += scan_rate;
        if state.scan_phase >= 1.0 {
            let mut next = anchor(state.scan_position, state.scan_direction);
            if end > 0.0 && formant {
                next = anchor(
                    (next / block.period + 0.5).floor() * (block.period / end),
                    state.scan_direction,
                );
            } else if end > 0.0 && block.flags & ROOT_KNOWN != 0 {
                let offset = state.scan_new - next;
                next = anchor(
                    (next + offset - (offset / block.period + 0.5).floor() * block.period)
                        * (1.0 / end),
                    state.scan_direction,
                );
            }
            state.scan_old = state.scan_new;
            state.scan_new = next;
            state.scan_old_step = state.scan_new_step;
            state.scan_new_step = step * state.scan_direction;
            state.scan_phase -= 1.0;
        }
    }
    state.scan_position = lane.position;
    let resume = lane.position * end;
    state.index = resume.floor();
    state.fraction = resume - state.index;
    state.bounced = 0;
}

fn play<const LANES: usize, const KEEP_FORMANT: bool>(
    state: &mut SampleLaneState,
    lane: SampleLane,
    block: SampleBlock,
    channel: usize,
    buffer: &[f32],
    raw: &mut [[f32; LANES]],
) {
    let length = block.length;
    let looped = block.flags & LOOP != 0;
    let bounce = block.flags & BOUNCE != 0;
    let mut bouncing = bounce && state.bounced != 0;
    let mut step = lane.from_step;
    let step_delta = (lane.to_step - step) * (1.0 / block.frames as f32);
    let grain_rate = (lane.to_step * (1.0 / block.period)).clamp(0.001, 0.25);
    if KEEP_FORMANT && (block.flags & WAS_FORMANT == 0 || lane.reset_before >= 0) {
        state.grain_old = state.index + state.fraction;
        state.grain_new = state.grain_old;
        state.grain_phase = 0.0;
    }
    state.index = state.index.min(length);

    for frame in raw {
        step += step_delta;
        if KEEP_FORMANT {
            let read = |mut at: f32| {
                if looped && !bounce {
                    at *= 1.0 / length;
                    at = (at - at.floor()) * length;
                } else {
                    at = at.clamp(0.0, length - 1.0);
                }
                if bouncing {
                    at = length - 1.0 - at;
                }
                read_position(buffer, at * lane.reduction)
            };
            frame[channel] = if !looped && !bounce && state.index >= length {
                0.0
            } else {
                blend(
                    read(state.grain_old),
                    read(state.grain_new),
                    state.grain_phase,
                )
            };
            state.grain_old += block.native_step;
            state.grain_new += block.native_step;
            state.grain_phase += grain_rate;
            if state.grain_phase >= 1.0 {
                let anchor =
                    ((state.index + state.fraction) / block.period + 0.5).floor() * block.period;
                state.grain_old = state.grain_new;
                state.grain_new = anchor;
                state.grain_phase -= 1.0;
            }
        } else {
            let adjusted = if bouncing {
                length - state.index
            } else {
                state.index
            };
            let position = adjusted.max(0.0) * lane.reduction;
            let start = position.floor();
            let fraction = position - start + state.fraction * lane.reduction;
            let t = if bouncing { 1.0 - fraction } else { fraction };
            frame[channel] = interpolate(buffer, start as usize, t);
        }

        state.fraction += if KEEP_FORMANT {
            block.native_step
        } else {
            step
        };
        let integral = state.fraction.floor();
        state.fraction -= integral;
        state.index += integral;
        if state.index >= length {
            if bounce && !bouncing {
                bouncing = true;
                state.index -= length;
            } else if looped {
                bouncing = false;
                state.index -= length;
            }
            state.index = state.index.min(length);
            state.fraction = 0.0;
        }
    }
    state.bounced = u32::from(bouncing);
}

fn render<const LANES: usize>(
    states: &mut [SampleLaneState],
    lanes: &[SampleLane],
    block: SampleBlock,
    level: &[[f32; LANES]],
    raw: &mut [[f32; LANES]],
    output: &mut [[f32; LANES]],
    phases: &mut [f32],
) {
    for channel in 0..LANES {
        let state = &mut states[channel];
        let lane = lanes[channel];
        let buffer = unsafe { slice::from_raw_parts(lane.buffer, lane.len) };
        if lane.reset_before >= 0 {
            state.index = lane.reset_value.floor();
            state.fraction = lane.reset_value - state.index;
            state.bounced = 0;
        }
        if block.flags & SCAN != 0 {
            scan(state, lane, block, channel, buffer, raw);
        } else if block.flags & FORMANT != 0 {
            play::<LANES, true>(state, lane, block, channel, buffer, raw);
        } else {
            play::<LANES, false>(state, lane, block, channel, buffer, raw);
        }

        let mut pan = lane.from_pan;
        let pan_delta = (lane.to_pan - pan) * (1.0 / block.frames as f32);
        let muted = lane.reset_before.max(0) as usize;
        for (index, ((raw, output), level)) in
            raw.iter_mut().zip(output.iter_mut()).zip(level).enumerate()
        {
            if index < muted {
                raw[channel] = 0.0;
            }
            pan += pan_delta;
            let level = level[channel].clamp(0.0, std::f32::consts::SQRT_2);
            output[channel] = pan * level * level * raw[channel];
        }
        let current = if state.bounced != 0 {
            block.length - state.index
        } else {
            state.index
        };
        phases[channel] = if block.flags & SCAN != 0 {
            state.scan_position
        } else {
            current * (1.0 / block.length)
        };
    }
}

/// # Safety
/// State, settings and phase output must each hold `block.lanes` elements.
/// Audio buffers must hold `block.frames * block.lanes` floats and be disjoint.
/// Every lane's immutable sample buffer must be padded and valid for `lane.len` floats.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_sample_playback(
    states: *mut SampleLaneState,
    lanes: *const SampleLane,
    block: SampleBlock,
    level: *const f32,
    raw: *mut f32,
    output: *mut f32,
    phases: *mut f32,
) {
    if block.frames == 0 {
        return;
    }
    let states = unsafe { slice::from_raw_parts_mut(states, block.lanes) };
    let lanes = unsafe { slice::from_raw_parts(lanes, block.lanes) };
    let phases = unsafe { slice::from_raw_parts_mut(phases, block.lanes) };
    if block.length < 2.0 {
        phases.fill(0.0);
        unsafe { slice::from_raw_parts_mut(raw, block.frames * block.lanes) }.fill(0.0);
        unsafe { slice::from_raw_parts_mut(output, block.frames * block.lanes) }.fill(0.0);
        return;
    }
    macro_rules! packed {
        ($width:literal) => {
            render::<$width>(
                states,
                lanes,
                block,
                slice::from_raw_parts(level.cast(), block.frames),
                slice::from_raw_parts_mut(raw.cast(), block.frames),
                slice::from_raw_parts_mut(output.cast(), block.frames),
                phases,
            )
        };
    }
    match block.lanes {
        4 => unsafe { packed!(4) },
        8 => unsafe { packed!(8) },
        _ => unreachable!("sampler requires four or eight packed audio lanes"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn root_detection_handles_a_musical_tone_and_silence() {
        let samples: Vec<_> = (0..6000)
            .map(|frame| (std::f32::consts::TAU * 440.0 * frame as f32 / 48000.0).sin())
            .collect();
        assert!((detect_root(&samples, 48000).unwrap() - 69.0).abs() < 0.03);
        assert_eq!(detect_root(&[0.0; 6000], 48000), None);
        assert_eq!(detect_root(&[0.5; 3], 48000), None);
    }

    #[test]
    fn sampler_mutes_note_offset_and_reaches_the_end() {
        let source = [0.0, 0.0, 0.0, 0.0, 0.25, 0.5, 0.75, 1.0, 0.0, 0.0, 0.0, 0.0];
        let lane = SampleLane {
            buffer: source.as_ptr(),
            len: source.len(),
            position: 0.0,
            reduction: 1.0,
            from_step: 1.0,
            to_step: 1.0,
            from_pan: 1.0,
            to_pan: 1.0,
            reset_value: -2.0,
            reset_before: 2,
        };
        let block = SampleBlock {
            frames: 12,
            lanes: 4,
            length: 8.0,
            native_step: 1.0,
            period: 1.0,
            rate: 48000.0,
            flags: 0,
        };
        let mut states = [SampleLaneState::default(); 4];
        let level = [[0.5; 4]; 12];
        let mut raw = [[0.0; 4]; 12];
        let mut output = [[0.0; 4]; 12];
        let mut phases = [0.0; 4];
        render(
            &mut states,
            &[lane; 4],
            block,
            &level,
            &mut raw,
            &mut output,
            &mut phases,
        );
        assert_eq!(
            raw.map(|frame| frame[0]),
            [0.0, 0.0, 0.0, 0.0, 0.0, 0.25, 0.5, 0.75, 1.0, 0.0, 0.0, 0.0]
        );
        assert_eq!(output[7], [0.75 * 0.25; 4]);
        assert_eq!(phases, [1.0; 4]);
    }
}

// Native host path. Share the scan and formant kernels with the 3.x
// renderer, without constructing raw audio slices through the C ABI.
#[derive(Clone, Copy, Default)]
pub struct Playback {
    lanes: [SampleLaneState; 2],
    flags: u32,
}
pub struct StereoSample {
    channels: [Vec<f32>; 2],
    pub rate: f32,
    pub root: Option<f32>,
    len: usize,
}
#[derive(Clone, Copy)]
pub struct PlayParams {
    pub step: f32,
    pub output_rate: f32,
    pub repeat: bool,
    pub bounce: bool,
    pub formant: bool,
}
impl StereoSample {
    pub fn cursor(&self, state: &Playback) -> Option<f32> {
        let lane = &state.lanes[0];
        if self.len == 0 || lane.index >= self.len as f32 {
            return None;
        }
        let pos = lane.index / self.len as f32;
        Some(if lane.bounced != 0 { 1. - pos } else { pos })
    }

    pub fn new(left: Vec<f32>, right: Vec<f32>, rate: u32) -> Self {
        let len = left.len();
        let root = detect_root(&left, rate);
        let pad = |mut samples: Vec<f32>| {
            samples.insert(0, 0.);
            samples.resize(len + 4, 0.);
            samples
        };
        let right = if right.len() == len {
            right
        } else {
            left.clone()
        };
        Self {
            channels: [pad(left), pad(right)],
            len,
            root,
            rate: rate as f32,
        }
    }
    pub fn length(&self) -> f64 {
        self.len as f64
    }
    pub fn preview(&self, x: f32) -> f32 {
        self.channels[0][1 + (x.clamp(0., 1.) * self.len.saturating_sub(1) as f32) as usize]
    }
    pub fn start(&self, position: f32) -> Playback {
        let pos = position.clamp(0., 1.) * self.len.saturating_sub(1) as f32;
        Playback {
            lanes: [SampleLaneState {
                index: pos.floor(),
                fraction: pos.fract(),
                ..Default::default()
            }; 2],
            flags: 0,
        }
    }
    pub fn next_frame(
        &self,
        state: &mut Playback,
        p: PlayParams,
        position: Option<f32>,
    ) -> [f32; 2] {
        if self.len == 0 {
            return [0.; 2];
        }
        let mut flags = 0;
        if p.repeat {
            flags |= LOOP
        }
        if p.bounce {
            flags |= BOUNCE
        }
        if position.is_some() {
            flags |= SCAN
        }
        if self.root.is_some() {
            flags |= ROOT_KNOWN;
            if p.formant {
                flags |= FORMANT
            }
        }
        let block = SampleBlock {
            frames: 1,
            lanes: 2,
            length: self.len as f32,
            native_step: self.rate / p.output_rate,
            period: self
                .root
                .map_or(1., |n| self.rate / (440. * ((n - 69.) / 12.).exp2())),
            rate: p.output_rate,
            flags: flags | state.flags,
        };
        let mut out = [[0.; 2]];
        for (i, s) in state.lanes.iter_mut().enumerate() {
            let b = &self.channels[i];
            let lane = SampleLane {
                buffer: b.as_ptr(),
                len: b.len(),
                position: position.unwrap_or(0.).clamp(0., 1.),
                reduction: 1.,
                from_step: p.step,
                to_step: p.step,
                from_pan: 1.,
                to_pan: 1.,
                reset_value: 0.,
                reset_before: -1,
            };
            if position.is_some() {
                scan(s, lane, block, i, b, &mut out);
            } else if flags & FORMANT != 0 {
                play::<2, true>(s, lane, block, i, b, &mut out);
            } else if p.repeat || s.index < block.length {
                play::<2, false>(s, lane, block, i, b, &mut out);
            }
        }
        state.flags = if position.is_some() {
            WAS_SCANNING
        } else if flags & FORMANT != 0 {
            WAS_FORMANT
        } else {
            0
        };
        out[0]
    }
}
