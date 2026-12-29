// SPDX-License-Identifier: GPL-3.0-or-later
// Stereo port of the desktop halfband cascade (Matt Tytel, 2013-2019).
// Only the last stage needs the sharp transition near the host Nyquist limit.
const FAST: [[f32; 2]; 2] = [[0.16713512, 0.041355472], [0.74213, 0.3878933]];
const SHARP: [[f32; 2]; 6] = [
    [0.09302242, 0.024388384],
    [0.31231806, 0.19402999],
    [0.5483791, 0.43385568],
    [0.73719853, 0.65012497],
    [0.872235, 0.81041867],
    [0.9754978, 0.9259797],
];

#[derive(Default)]
struct Stage {
    delays: [[f32; 4]; 6],
}
impl Stage {
    fn half(&mut self, x: &mut [f32], y: &mut [f32], taps: &[[f32; 2]]) {
        for i in 0..x.len() / 2 {
            let mut lanes = [x[2 * i], x[2 * i + 1], y[2 * i], y[2 * i + 1]];
            for (d, k) in self.delays.iter_mut().zip(taps) {
                for j in 0..4 {
                    let input = lanes[j];
                    let out = d[j] + k[j % 2] * input;
                    d[j] = input - k[j % 2] * out;
                    lanes[j] = out;
                }
            }
            x[i] = (lanes[0] + lanes[1]) * 0.5;
            y[i] = (lanes[2] + lanes[3]) * 0.5;
        }
    }
}
#[derive(Default)]
pub struct Cascade {
    stages: [Stage; 3],
    depth: usize,
    host_rate: u32,
}
impl Cascade {
    pub fn prepare(&mut self, rate: f32, setting: f32) -> usize {
        let rate = rate as u32;
        let depth = (setting as usize)
            .min(3)
            .saturating_sub((rate / 44100).max(1).ilog2() as usize);
        if depth != self.depth || rate != self.host_rate {
            self.stages = Default::default();
            self.depth = depth;
            self.host_rate = rate
        }
        1 << depth
    }
    pub fn reduce(&mut self, x: &mut [f32], y: &mut [f32]) {
        let mut len = x.len();
        for i in 0..self.depth {
            let taps: &[[f32; 2]] = if i + 1 == self.depth { &SHARP } else { &FAST };
            self.stages[i].half(&mut x[..len], &mut y[..len], taps);
            len /= 2;
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn desktop_rate_selection() {
        let mut c = Cascade::default();
        for (hz, factor) in [
            (44100, 8),
            (48000, 8),
            (88200, 4),
            (96000, 4),
            (192000, 2),
            (384000, 1),
        ] {
            assert_eq!(c.prepare(hz as f32, 3.), factor);
        }
    }
    #[test]
    fn dc_nyquist_and_channel_isolation() {
        for setting in 1..=3 {
            let mut c = Cascade::default();
            let factor = c.prepare(44100., setting as f32);
            let mut x = vec![1.; factor * 2048];
            let mut y = x.clone();
            for v in y.iter_mut().step_by(2) {
                *v = -1.
            }
            for (a, b) in x.chunks_mut(128).zip(y.chunks_mut(128)) {
                c.reduce(a, b)
            }
            assert!((x[x.len() - 128] - 1.).abs() < 1e-5);
            assert!(y[y.len() - 128].abs() < 1e-5);
        }
    }
}
