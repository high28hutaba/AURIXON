// SPDX-License-Identifier: GPL-3.0-or-later

use std::{ffi::c_void, slice};

#[repr(C)]
#[derive(Clone, Copy, Default)]
struct Transport {
    tempo: f64,
    quarter_notes: f64,
    sample_rate: f64,
    frames: i32,
    engine_block_size: i32,
    has_position: i32,
    is_playing: i32,
}

fn for_each_block(
    clock: &mut f64,
    input: Transport,
    mut begin: impl FnMut(f64, i32),
    mut render: impl FnMut(f64, i32, i32),
) {
    let tempo = if input.has_position != 0 && input.tempo.is_finite() && input.tempo > 0.0 {
        input.tempo
    } else {
        0.0
    };
    if input.is_playing != 0 && tempo > 0.0 && input.quarter_notes.is_finite() {
        let seconds = input.quarter_notes / (tempo / 60.0);
        if seconds.is_finite() {
            *clock = seconds;
        }
    }

    let frames = input.frames.max(0);
    begin(tempo, frames);
    if input.engine_block_size <= 0 || input.sample_rate <= 0.0 || !input.sample_rate.is_finite() {
        return;
    }

    let sample_time = 1.0 / input.sample_rate;
    let mut offset = 0;
    while offset < frames {
        let count = (frames - offset).min(input.engine_block_size);
        render(*clock, offset, count);
        *clock += f64::from(count) * sample_time;
        offset += count;
    }
}

type BeginBlock = unsafe extern "C" fn(*mut c_void, f64, i32);
type RenderBlock = unsafe extern "C" fn(*mut c_void, f64, i32, i32);

/// The adapter owns the clock for this plug-in instance and provides non-reentrant, synchronous
/// callbacks. Nothing from the host is retained after the function returns.
#[no_mangle]
unsafe extern "C" fn aurixon_host_process_block(
    clock: *mut f64,
    input: Transport,
    context: *mut c_void,
    begin: BeginBlock,
    render: RenderBlock,
) {
    for_each_block(
        unsafe { &mut *clock },
        input,
        |tempo, frames| unsafe { begin(context, tempo, frames) },
        |seconds, offset, count| unsafe { render(context, seconds, offset, count) },
    );
}

fn copy_channel<const LANES: usize>(source: *const f32, target: &mut [f32], channel: usize) {
    let source = unsafe { slice::from_raw_parts(source.cast::<[f32; LANES]>(), target.len()) };
    for (input, output) in source.iter().zip(target) {
        *output = input[channel];
    }
}

/// The input contains `frames * lanes` packed floats. The destination holds `frames` floats
/// and is disjoint from the input.
#[no_mangle]
unsafe extern "C" fn aurixon_host_copy_channel(
    engine_output: *const f32,
    host_output: *mut f32,
    frames: usize,
    lanes: usize,
    channel: usize,
) {
    if frames == 0 || channel >= lanes {
        return;
    }
    let target = unsafe { slice::from_raw_parts_mut(host_output, frames) };
    match lanes {
        4 => copy_channel::<4>(engine_output, target, channel),
        8 => copy_channel::<8>(engine_output, target, channel),
        _ => unreachable!("the engine uses four or eight packed lanes"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn host_seeks_and_loop_jumps_resynchronize_before_the_first_subblock() {
        let mut clock = 8.0;
        let mut blocks = Vec::new();
        let mut start = None;
        let mut input = Transport {
            tempo: 120.0,
            quarter_notes: 16.0,
            sample_rate: 48000.0,
            frames: 301,
            engine_block_size: 128,
            has_position: 1,
            is_playing: 1,
        };
        for_each_block(
            &mut clock,
            input,
            |tempo, frames| start = Some((tempo, frames)),
            |time, offset, frames| blocks.push((time, offset, frames)),
        );
        assert_eq!(start, Some((120.0, 301)));
        assert_eq!(blocks[0], (8.0, 0, 128));
        assert_eq!(blocks[1], (8.0 + 128.0 / 48000.0, 128, 128));
        assert_eq!((blocks[2].1, blocks[2].2), (256, 45));

        input.quarter_notes = -2.0;
        input.frames = 16;
        for_each_block(
            &mut clock,
            input,
            |_, _| (),
            |time, offset, frames| assert_eq!((time, offset, frames), (-1.0, 0, 16)),
        );
        assert_eq!(clock, -1.0 + 16.0 / 48000.0);
    }

    #[test]
    fn missing_or_invalid_position_does_not_reset_running_time() {
        let mut clock = 3.0;
        let mut input = Transport {
            tempo: 90.0,
            quarter_notes: 8.0,
            sample_rate: 48000.0,
            frames: 128,
            engine_block_size: 128,
            is_playing: 1,
            ..Transport::default()
        };
        for_each_block(
            &mut clock,
            input,
            |tempo, _| assert_eq!(tempo, 0.0),
            |time, _, _| assert_eq!(time, 3.0),
        );
        let time = clock;
        input.has_position = 1;
        input.tempo = f64::NAN;
        input.frames = 0;
        for_each_block(
            &mut clock,
            input,
            |tempo, frames| assert_eq!((tempo, frames), (0.0, 0)),
            |_, _, _| unreachable!("zero-frame blocks do not render"),
        );
        assert_eq!(clock, time);
    }

    #[test]
    fn deinterleaving_preserves_host_channels_for_each_lane_width() {
        let four = [0.5, 0.25, 0.0, 0.0, 0.75, 0.125, 0.0, 0.0];
        let eight = [
            0.25, 0.5, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.125, 0.75, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0,
        ];
        let mut result = [0.0; 2];
        unsafe { aurixon_host_copy_channel(four.as_ptr(), result.as_mut_ptr(), 2, 4, 0) };
        assert_eq!(result, [0.5, 0.75]);
        unsafe { aurixon_host_copy_channel(eight.as_ptr(), result.as_mut_ptr(), 2, 8, 1) };
        assert_eq!(result, [0.5, 0.75]);
    }
}
