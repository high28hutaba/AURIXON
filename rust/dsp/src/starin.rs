// SPDX-License-Identifier: GPL-3.0-or-later

use std::slice;

const HISTORY: usize = 1 << 19;
const ROOM_HISTORY: usize = 1 << 13;
const RATE_BEATS: [f32; 13] = [
    4.0,
    2.0,
    1.0,
    0.5,
    0.25,
    0.125,
    0.0625,
    1.5,
    0.75,
    0.375,
    2.0 / 3.0,
    1.0 / 3.0,
    1.0 / 6.0,
];
const REVERSE_BEATS: [f32; 6] = [0.25, 0.5, 1.0, 2.0, 4.0, 8.0];

#[repr(C)]
#[derive(Clone, Copy)]
pub struct StarinSettings {
    pub mix: f32,
    pub grain_ms: f32,
    pub spray: f32,
    pub scatter: f32,
    pub reverb: f32,
    pub reverse: f32,
    pub room_size: f32,
    pub stereo: f32,
    pub beats_per_second: f32,
    pub sample_rate: f32,
    pub grain_rate: i32,
    pub reverse_length: i32,
    pub granular: i32,
}

#[derive(Clone, Copy, Default)]
struct Grain {
    position: f32,
    increment: f32,
    progress: f32,
    progress_step: f32,
    level: [f32; 2],
}

impl Grain {
    fn new(position: f32, increment: f32, duration: f32, level: [f32; 2]) -> Self {
        Self {
            position: position.rem_euclid(HISTORY as f32),
            increment,
            progress: 0.0,
            progress_step: 1.0 / duration,
            level,
        }
    }

    fn sample(&mut self, history: &[[f32; 2]], head: usize, available: usize) -> [f32; 2] {
        if self.progress_step == 0.0 || self.progress >= 1.0 {
            return [0.0; 2];
        }
        let floor = self.position.floor();
        let position = floor as usize & (HISTORY - 1);
        let after = (position + 1) & (HISTORY - 1);
        let behind = head.wrapping_sub(position) & (HISTORY - 1);
        let window = 4.0 * self.progress * (1.0 - self.progress);
        let window = window * window;
        let fraction = self.position - floor;
        self.position += self.increment;
        if self.position < 0.0 {
            self.position += HISTORY as f32;
        } else if self.position >= HISTORY as f32 {
            self.position -= HISTORY as f32;
        }
        self.progress += self.progress_step;
        if behind <= 1 || behind >= available {
            return [0.0; 2];
        }
        std::array::from_fn(|channel| {
            let first = history[position][channel];
            let second = history[after][channel];
            (first + fraction * (second - first)) * window * self.level[channel]
        })
    }
}

struct Room {
    lines: Box<[[f32; 4]]>,
    head: usize,
    available: usize,
    low: [f32; 4],
}

impl Room {
    fn new() -> Self {
        Self {
            lines: vec![[0.0; 4]; ROOM_HISTORY].into_boxed_slice(),
            head: 0,
            available: 0,
            low: [0.0; 4],
        }
    }

    fn reset(&mut self) {
        self.head = 0;
        self.available = 0;
        self.low = [0.0; 4];
    }

    fn tick(&mut self, input: [f32; 2], delays: [usize; 4], feedback: f32) -> [f32; 2] {
        let read: [f32; 4] = std::array::from_fn(|line| {
            let delay = delays[line];
            if delay > self.available {
                return 0.0;
            }
            self.lines[self.head.wrapping_sub(delay) & (ROOM_HISTORY - 1)][line]
        });
        for (low, sample) in self.low.iter_mut().zip(read) {
            *low += 0.33 * (sample - *low);
        }
        let [a, b, c, d] = self.low;
        let gain = feedback * 0.5;
        self.lines[self.head] = [
            input[0] + gain * (a + b + c + d),
            input[1] + gain * (a - b + c - d),
            input[1] + gain * (a + b - c - d),
            -input[0] + gain * (a - b - c + d),
        ];
        self.head = (self.head + 1) & (ROOM_HISTORY - 1);
        self.available = (self.available + 1).min(ROOM_HISTORY - 1);
        [
            (read[0] + read[1] - read[3]) * 0.35,
            (read[2] - read[3] + read[1]) * 0.35,
        ]
    }
}

struct Timing {
    interval: f32,
    grain_length: f32,
    reverse_length: f32,
    room_delays: [usize; 4],
    room_feedback: f32,
    decimation: usize,
}

impl Timing {
    fn new(settings: StarinSettings) -> Self {
        let decimation = (settings.sample_rate / 48000.0).ceil().max(1.0) as usize;
        let rate = settings.sample_rate.max(1000.0) / decimation as f32;
        let beats = settings.beats_per_second.clamp(0.5, 8.0);
        let size = settings.room_size.clamp(0.0, 1.0);
        let beat_samples = rate / beats;
        let interval = beat_samples * RATE_BEATS[settings.grain_rate.clamp(0, 12) as usize];
        let reverse_length =
            beat_samples * REVERSE_BEATS[settings.reverse_length.clamp(0, 5) as usize];
        Self {
            interval,
            grain_length: (settings.grain_ms.clamp(8.0, 220.0) * rate * 0.001).max(8.0),
            reverse_length: reverse_length.min((HISTORY - 16) as f32 * 0.5),
            room_delays: [0.027, 0.036, 0.044, 0.053]
                .map(|delay| ((0.43 + 1.12 * size) * rate * delay) as usize)
                .map(|delay| delay.clamp(2, ROOM_HISTORY - 1)),
            room_feedback: 0.49 + 0.48 * size,
            decimation,
        }
    }
}

pub struct Starin {
    history: Box<[[f32; 2]]>,
    grains: [Grain; 16],
    reverse: [Grain; 3],
    grain_index: usize,
    reverse_index: usize,
    room: Room,
    head: usize,
    available: usize,
    until_grain: f32,
    until_reverse: f32,
    rng: u32,
    input: [f32; 2],
    wet: [f32; 2],
    last_wet: [f32; 2],
    sub_frame: usize,
    sample_rate: f32,
    mix: f32,
}

impl Starin {
    pub fn new() -> Self {
        Self {
            history: vec![[0.0; 2]; HISTORY].into_boxed_slice(),
            grains: [Grain::default(); 16],
            reverse: [Grain::default(); 3],
            grain_index: 0,
            reverse_index: 0,
            room: Room::new(),
            head: 0,
            available: 0,
            until_grain: 0.0,
            until_reverse: 0.0,
            rng: 0x716fc229,
            input: [0.0; 2],
            wet: [0.0; 2],
            last_wet: [0.0; 2],
            sub_frame: 0,
            sample_rate: 0.0,
            mix: -1.0,
        }
    }

    fn reset(&mut self) {
        self.grains.fill(Grain::default());
        self.reverse.fill(Grain::default());
        self.grain_index = 0;
        self.reverse_index = 0;
        self.room.reset();
        self.head = 0;
        self.available = 0;
        self.until_grain = 0.0;
        self.until_reverse = 0.0;
        self.rng = 0x716fc229;
        self.input = [0.0; 2];
        self.wet = [0.0; 2];
        self.last_wet = [0.0; 2];
        self.sub_frame = 0;
        self.sample_rate = 0.0;
        self.mix = -1.0;
    }

    fn random(&mut self) -> f32 {
        self.rng = self.rng.wrapping_mul(1_664_525).wrapping_add(1_013_904_223);
        (self.rng >> 8) as f32 * (1.0 / 16_777_216.0)
    }

    fn tick(&mut self, input: [f32; 2], settings: StarinSettings, timing: &Timing) -> [f32; 2] {
        if self.available == 0 {
            self.until_grain = timing.interval;
            self.until_reverse = timing.reverse_length * 0.5;
        }
        self.history[self.head] = input;
        self.head = (self.head + 1) & (HISTORY - 1);
        self.available = (self.available + 1).min(HISTORY - 1);
        self.until_grain -= 1.0;
        self.until_reverse -= 1.0;
        if settings.granular != 0 && self.until_grain <= 0.0 {
            self.until_grain += timing.interval;
            let spray = settings.spray.clamp(0.0, 1.0);
            let scatter = settings.scatter.clamp(0.0, 1.0);
            let width = settings.stereo.clamp(0.0, 1.0);
            let count = 1 + (spray * 2.5) as usize;
            for grain in 0..count {
                const OCTAVES: [f32; 6] = [0.25, 0.5, 0.5, 2.0, 2.0, 4.0];
                let pitch = if self.random() < scatter {
                    OCTAVES[(self.random() * OCTAVES.len() as f32) as usize]
                } else {
                    1.0
                };
                let pan = (self.random() * 2.0 - 1.0) * width;
                let duration = timing.grain_length * (1.0 + (self.random() - 0.5) * spray * 0.45);
                // Keep the first grain close to the previous beat so short transients
                // remain audible even at slow divisions. Spray offsets the other grains.
                let lookback = if grain == 0 {
                    timing.interval - duration * 0.25
                } else {
                    duration * 0.23 + self.random() * spray * timing.interval * 0.8
                };
                let delay = lookback.max(duration * (pitch - 1.0).max(0.0) + 4.0);
                let gain = 0.36 / (count as f32).sqrt();
                let position = self.head as f32 - delay;
                self.grains[self.grain_index] = Grain::new(
                    position,
                    pitch,
                    duration,
                    [gain * (1.0 - pan * 0.7), gain * (1.0 + pan * 0.7)],
                );
                self.grain_index = (self.grain_index + 1) % self.grains.len();
            }
        }
        if settings.granular != 0 {
            let mut stereo = [0.0; 2];
            for grain in &mut self.grains {
                let [left, right] = grain.sample(&self.history, self.head, self.available);
                stereo[0] += left;
                stereo[1] += right;
            }
            return Self::width(stereo, settings.stereo);
        }

        if self.until_reverse <= 0.0 {
            self.until_reverse += timing.reverse_length * 0.5;
            self.reverse[self.reverse_index] = Grain::new(
                self.head as f32 - 4.0,
                -1.0,
                timing.reverse_length,
                [0.72; 2],
            );
            self.reverse_index = (self.reverse_index + 1) % self.reverse.len();
        }

        let mut reverse_sum = [0.0; 2];
        for grain in &mut self.reverse {
            let [left, right] = grain.sample(&self.history, self.head, self.available);
            reverse_sum[0] += left;
            reverse_sum[1] += right;
        }

        let reverb = settings.reverb.clamp(0.0, 1.0);
        let reverse = settings.reverse.clamp(0.0, 1.0);
        let cloud = reverse_sum.map(|sample| sample * reverse);
        let room_send = std::array::from_fn(|channel| {
            0.54 * cloud[channel] + (0.52 - 0.32 * reverse) * input[channel]
        });
        let room = self
            .room
            .tick(room_send, timing.room_delays, timing.room_feedback);
        Self::width(
            std::array::from_fn(|channel| cloud[channel] + reverb * room[channel]),
            settings.stereo,
        )
    }

    fn width([left, right]: [f32; 2], width: f32) -> [f32; 2] {
        let mid = 0.5 * (left + right);
        let side = 0.5 * (left - right) * width.clamp(0.0, 1.0);
        [mid + side, mid - side]
    }

    fn render<const LANES: usize>(
        &mut self,
        input: &[[f32; LANES]],
        output: &mut [[f32; LANES]],
        settings: StarinSettings,
    ) {
        let timing = Timing::new(settings);
        if self.sample_rate != settings.sample_rate {
            self.reset();
            self.sample_rate = settings.sample_rate;
        }
        self.until_grain = self.until_grain.min(timing.interval);
        self.until_reverse = self.until_reverse.min(timing.reverse_length * 0.5);
        let target_mix = settings.mix.clamp(0.0, 1.0);
        if self.mix < 0.0 {
            self.mix = target_mix;
        }
        let smoothing = (150.0 / settings.sample_rate.max(1000.0)).min(1.0);
        let step = 1.0 / timing.decimation as f32;
        for (input, output) in input.iter().zip(output) {
            self.input[0] += input[0];
            self.input[1] += input[1];
            self.sub_frame += 1;
            if self.sub_frame == timing.decimation {
                let decimated = self.input.map(|value| value * step);
                self.input = [0.0; 2];
                self.sub_frame = 0;
                self.last_wet = self.wet;
                self.wet = self.tick(decimated, settings, &timing);
            }
            let fraction = (self.sub_frame + 1) as f32 * step;
            let wet: [f32; 2] = std::array::from_fn(|channel| {
                self.last_wet[channel] + fraction * (self.wet[channel] - self.last_wet[channel])
            });
            self.mix += smoothing * (target_mix - self.mix);
            for (lane, output) in output.iter_mut().enumerate() {
                *output = input[lane] + self.mix * (wet[lane & 1] - input[lane]);
            }
        }
    }
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_starin_create() -> *mut Starin {
    Box::into_raw(Box::new(Starin::new()))
}

#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_starin_destroy(starin: *mut Starin) {
    if !starin.is_null() {
        drop(unsafe { Box::from_raw(starin) });
    }
}

#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_starin_reset(starin: *mut Starin) {
    unsafe { &mut *starin }.reset();
}

// The input and output are separate, engine-owned packed audio buffers.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_starin_process(
    starin: *mut Starin,
    audio: *const f32,
    output: *mut f32,
    frames: usize,
    lanes: usize,
    settings: StarinSettings,
) {
    let state = unsafe { &mut *starin };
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
        _ => unreachable!("Starin requires four or eight packed lanes"),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn starin_retains_the_dry_path_and_renders_a_stereo_tail_across_blocks() {
        let mut settings = StarinSettings {
            mix: 0.0,
            grain_ms: 72.0,
            spray: 0.55,
            scatter: 0.72,
            reverb: 0.55,
            reverse: 0.35,
            room_size: 0.78,
            stereo: 0.8,
            beats_per_second: 2.0,
            sample_rate: 96000.0,
            grain_rate: 3,
            reverse_length: 2,
            granular: 0,
        };
        let mut input = vec![[0.0; 4]; 96000];
        for (frame, sample) in input.iter_mut().enumerate().take(12000) {
            let tone = (frame as f32 * 220.0 * std::f32::consts::TAU / 96000.0).sin() * 0.3;
            *sample = [tone; 4];
        }

        let mut effect = Starin::new();
        let mut output = vec![[0.0; 4]; input.len()];
        effect.render(&input, &mut output, settings);
        assert_eq!(input, output);

        settings.mix = 1.0;
        effect.reset();
        effect.render(&input, &mut output, settings);
        assert!(output.iter().flatten().all(|sample| sample.is_finite()));
        assert!(output[12000..]
            .iter()
            .any(|frame| (frame[0] - frame[1]).abs() > 0.001));

        effect.reset();
        let mut chunks = vec![[0.0; 4]; input.len()];
        for (input, output) in input.chunks(127).zip(chunks.chunks_mut(127)) {
            effect.render(input, output, settings);
        }
        assert_eq!(output, chunks);
        effect.reset();
        settings.granular = 1;
        effect.render(&input, &mut chunks, settings);
        assert!(chunks[12000..]
            .iter()
            .flatten()
            .any(|sample| sample.abs() > 0.001));
        assert_ne!(output, chunks);
    }
}
