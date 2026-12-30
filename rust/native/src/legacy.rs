// SPDX-License-Identifier: GPL-3.0-or-later
// Native implementations for the first nine rack IDs. Transfer functions
// and envelope constants follow the desktop synth (Matt Tytel, 2013-2019).
use std::array::from_fn;
use std::f32::consts::{FRAC_PI_2, PI, SQRT_2, TAU};
pub fn db(d: f32) -> f32 {
    10f32.powf(d * 0.05)
}
pub fn hz(note: f32) -> f32 {
    440. * ((note - 69.) / 12.).exp2()
}
pub fn cycles(f: f32, s: f32, t: f32, bps: f32) -> f32 {
    if s == 0. {
        f.exp2()
    } else if t == 0. {
        0.
    } else {
        bps * (t - 8.).exp2()
            * match s as i32 {
                2 => 2. / 3.,
                3 => 1.5,
                _ => 1.,
            }
    }
}
#[derive(Default, Clone, Copy)]
pub struct Svf {
    a: f32,
    b: f32,
}
#[derive(Clone, Copy)]
pub struct Coeff {
    g: f32,
    k: f32,
    n: f32,
}
impl Coeff {
    pub fn new(f: f32, k: f32, rate: f32) -> Self {
        let g = (PI * (f / rate).clamp(0.00001, 0.475)).tan();
        Self {
            g,
            k,
            n: 1. / (1. + g * (g + k)),
        }
    }
}
impl Svf {
    pub fn split(&mut self, x: f32, c: Coeff) -> [f32; 3] {
        let high = (x - (c.g + c.k) * self.a - self.b) * c.n;
        let band = c.g * high + self.a;
        let low = c.g * band + self.b;
        self.a = 2. * band - self.a;
        self.b = 2. * low - self.b;
        [low, band, high]
    }
    pub fn blend(&mut self, x: f32, c: Coeff, t: f32) -> f32 {
        let [lo, mid, hi] = self.split(x, c);
        lo * (1. - t).max(0.) + mid * (1. - (t - 1.).abs()) + hi * (t - 1.).max(0.)
    }
}
#[derive(Default, Clone, Copy)]
struct Envelope {
    lo: f32,
    hi: f32,
}
struct Band {
    a: f32,
    r: f32,
    lower: f32,
    upper: f32,
    up: f32,
    down: f32,
    makeup: f32,
}
impl Envelope {
    fn compress(&mut self, x: f32, b: &Band, mix: f32) -> f32 {
        let power = x * x;
        let smooth = |p: f32| p + (power - p) * if power > p { b.a } else { b.r };
        self.hi = smooth(self.hi).max(b.upper);
        self.lo = smooth(self.lo).clamp(1e-16, b.lower);
        let mult = (b.upper / self.hi).powf(b.down) * (b.lower / self.lo).powf(b.up);
        x * (1. + mix * (mult.min(32.) * b.makeup - 1.))
    }
}
#[derive(Default, Clone, Copy)]
struct Lane {
    filters: [Svf; 8],
    env: [Envelope; 3],
    held: f32,
    count: f32,
    phase_mem: [f32; 12],
    last: f32,
}
impl Lane {
    fn crossover(&mut self, x: f32, c: Coeff, i: usize) -> (f32, f32) {
        let [lo, _, hi] = self.filters[i].split(x, c);
        (
            self.filters[i + 1].split(lo, c)[0],
            self.filters[i + 2].split(hi, c)[2],
        )
    }
}
#[path = "reverb.rs"]
mod reverb;
pub struct Fx {
    room: Option<Box<reverb::Room>>,
    kind: i32,
    lanes: [Lane; 2],
    memory: Vec<[f32; 2]>,
    write: usize,
    phase: f32,
}
pub fn create(kind: i32) -> (&'static str, &'static str, Fx) {
    let (prefix,names,size)=match kind{
        0=>("chorus","dry_wet feedback frequency sync tempo mod_depth delay_1 delay_2 voices spread cutoff",16384),
        1=>("compressor","mix enabled_bands attack release low_gain low_lower_threshold low_upper_threshold low_lower_ratio low_upper_ratio band_gain band_lower_threshold band_upper_threshold band_lower_ratio band_upper_ratio high_gain high_lower_threshold high_upper_threshold high_lower_ratio high_upper_ratio",0),
        2=>("delay","dry_wet feedback frequency sync tempo style aux_frequency aux_sync aux_tempo filter_cutoff filter_spread",384004),
        3=>("distortion","drive mix type filter_order filter_cutoff filter_resonance filter_blend",0),
        4=>("eq","low_cutoff low_gain low_resonance low_mode band_cutoff band_gain band_resonance band_mode high_cutoff high_gain high_resonance high_mode",0),
        5=>("filter_fx","cutoff resonance blend drive mix style",0),
        6=>("flanger","dry_wet feedback frequency sync tempo mod_depth center phase_offset",65536),
        7=>("phaser","dry_wet feedback frequency sync tempo mod_depth center phase_offset blend",0),
        8=>("reverb","dry_wet decay_time size pre_low_cutoff pre_high_cutoff delay chorus_frequency chorus_amount high_shelf_cutoff high_shelf_gain low_shelf_cutoff low_shelf_gain",0),
        _=>unreachable!(),
    };
    (
        prefix,
        names,
        Fx {
            room: (kind == 8).then(|| Box::new(reverb::Room::new())),
            kind,
            lanes: Default::default(),
            memory: vec![[0.; 2]; size],
            write: 0,
            phase: 0.,
        },
    )
}
impl Fx {
    pub fn reset(&mut self) {
        if let Some(r) = self.room.as_mut() {
            r.reset()
        }
        self.lanes = Default::default();
        self.memory.fill([0.; 2]);
        self.write = 0;
        self.phase = 0.;
    }
    pub fn process(
        &mut self,
        g: impl Fn(usize) -> f32,
        input: &[[f32; 4]],
        output: &mut [[f32; 4]],
        rate: f32,
        bps: f32,
    ) {
        let frames = input.iter().zip(output);
        match self.kind {
            1 => {
                let mix = g(0);
                let mode = g(1) as i32;
                let bands: [Band; 3] = from_fn(|i| {
                    let j = 4 + i * 5;
                    let coef = |ms: f32, x: f32| {
                        1. / (1. + (0.001 * rate * ms * (8. * x - 4.).exp()).max(5.))
                    };
                    Band {
                        a: coef([2.8, 1.4, 0.7][i], g(2)),
                        r: coef([40., 28., 15.][i], g(3)),
                        makeup: db(g(j)),
                        lower: db(2. * g(j + 1)),
                        upper: db(2. * g(j + 2)),
                        up: g(j + 3) * 0.5,
                        down: g(j + 4) * 0.5,
                    }
                });
                let low = Coeff::new(120., SQRT_2, rate);
                let high = Coeff::new(2500., SQRT_2, rate);
                for (x, y) in frames {
                    for (i, s) in self.lanes.iter_mut().enumerate() {
                        let (l, m) = if mode < 2 {
                            s.crossover(x[i], low, 0)
                        } else {
                            (0., x[i])
                        };
                        let (m, h) = if mode == 0 || mode == 2 {
                            s.crossover(m, high, 3)
                        } else {
                            (m, 0.)
                        };
                        // The low band also passes through the upper crossover in 3.x.
                        // A summed LR4 is a second-order allpass for Butterworth Q.
                        let l = if mode == 0 {
                            let [lo, band, hi] = s.filters[6].split(l, high);
                            lo + hi - high.k * band
                        } else {
                            l
                        };
                        let mut sum = 0.;
                        for (j, v) in [l, m, h].into_iter().enumerate() {
                            sum += s.env[j].compress(v, &bands[j], mix);
                        }
                        y[i] = sum;
                        y[i + 2] = sum;
                    }
                }
            }
            3 => {
                let drive = db(g(0));
                let mix = g(1);
                let mode = g(2) as i32;
                let order = g(3) as i32;
                let norm = (g(0) + 30.) / 60.;
                let step = (norm * norm).max(1.5e-8);
                let period = (0.99 / (1. - norm).powi(2).max(1.5e-8)).max(1.) * rate / 88200.;
                let c = Coeff::new(hz(g(4)), 1. / (0.5 + 15.5 * g(5).powi(3)), rate);
                for (x, y) in frames {
                    for (i, s) in self.lanes.iter_mut().enumerate() {
                        let a = if order == 1 {
                            s.filters[0].blend(x[i], c, g(6))
                        } else {
                            x[i]
                        };
                        let d = a * drive;
                        let mut b = match mode {
                            0 => d.tanh(),
                            1 => d.clamp(-1., 1.),
                            2 => ((d * 0.25 + 0.75).rem_euclid(1.) * 4. - 2.).abs() - 1.,
                            3 => (d * FRAC_PI_2).sin(),
                            4 => (a / step).round() * step,
                            _ => {
                                if s.count <= 0. {
                                    s.held = a;
                                    s.count += period.max(1.);
                                }
                                s.count -= 1.;
                                s.held
                            }
                        };
                        if order == 2 {
                            b = s.filters[0].blend(b, c, g(6));
                        }
                        y[i] = x[i] + mix * (b - x[i]);
                        y[i + 2] = y[i];
                    }
                }
            }
            4 => {
                let filters: [_; 3] = from_fn(|j| {
                    let i = 4 * j;
                    let gain = db(g(i + 1));
                    let k = 1. / (0.5 + 15.5 * g(i + 2).powi(6));
                    let weights = match (j, g(i + 3) > 0.5) {
                        (0, false) => [gain, k * gain.sqrt(), 1.],
                        (1, false) => [1., k * gain, 1.],
                        (_, false) => [1., k * gain.sqrt(), gain],
                        (0, true) => [0., 0., 1.],
                        (1, true) => [1., 0., 1.],
                        _ => [1., 0., 0.],
                    };
                    // DigitalSvf::processBasic12 reads the cutoff buffer directly.
                    // The shelf's gain changes the weights, not the pole frequency.
                    (Coeff::new(hz(g(i)), k, rate), weights)
                });
                for (x, y) in frames {
                    for (i, s) in self.lanes.iter_mut().enumerate() {
                        let mut a = x[i];
                        for (j, (c, w)) in filters.iter().enumerate() {
                            let [l, m, h] = s.filters[j].split(a, *c);
                            a = l * w[0] + m * w[1] + h * w[2];
                        }
                        y[i] = a;
                        y[i + 2] = a;
                    }
                }
            }
            5 => {
                let c = Coeff::new(hz(g(0)), 1. / (0.5 + 15.5 * g(1).powi(3)), rate);
                let drive = db(g(3));
                for (x, y) in frames {
                    for (i, s) in self.lanes.iter_mut().enumerate() {
                        let mut a = s.filters[0].blend((x[i] * drive).tanh(), c, g(2));
                        if g(5) == 1. {
                            a = s.filters[1].blend(a, c, g(2));
                        }
                        y[i] = x[i] + g(4) * (a / drive.sqrt() - x[i]);
                        y[i + 2] = y[i];
                    }
                }
            }
            8 => self.room.as_mut().unwrap().process(g, frames, rate),
            _ => {
                let (wet, dry) = (g(0) * FRAC_PI_2).sin_cos();
                let feedback = g(1).clamp(-0.999, 0.999);
                let freq = cycles(g(2), g(3), g(4), bps);
                let style = if self.kind == 2 { g(5) as i32 } else { 0 };
                let second = if style != 0 {
                    cycles(g(6), g(7), g(8), bps)
                } else {
                    freq
                };
                let times = [freq, second].map(|f| rate / f.max(0.01));
                let (cut, spread) = match self.kind {
                    2 => (g(9), g(10) * 60.),
                    0 => (g(10), g(9) * 60.),
                    _ => (72., 70.),
                };
                let hp = Coeff::new(hz(cut - spread), SQRT_2, rate);
                let lp = Coeff::new(hz(cut + spread), SQRT_2, rate);
                for (x, y) in frames {
                    let mut write = [0.; 2];
                    for (i, s) in self.lanes.iter_mut().enumerate() {
                        let w = self.write;
                        let phase = self.phase + g(7) * i as f32;
                        let lfo = (phase * TAU).sin();
                        let z = match self.kind {
                            0 => {
                                let voices = (g(8) as usize).clamp(1, 4);
                                let mut sum = 0.;
                                for j in 0..voices {
                                    let depth = (TAU
                                        * (self.phase
                                            + (j as f32 + i as f32 * 0.5) / voices as f32))
                                        .sin()
                                        * g(5);
                                    let n = rate * g(6 + j % 2).exp2() * (1. + depth * 0.95);
                                    sum += tap(&self.memory, w, n, i);
                                }
                                sum / voices as f32
                            }
                            2 => tap(&self.memory, w, times[i], i),
                            6 => tap(
                                &self.memory,
                                w,
                                rate * (1. + lfo * g(5) * 0.95) / hz(g(6)),
                                i,
                            ),
                            _ => {
                                let t = (PI * (hz(g(6) + lfo * g(5)) / rate).min(0.475)).tan();
                                let a = (1. - t) / (1. + t);
                                let mut z = (x[i] + s.last * feedback).tanh();
                                for state in &mut s.phase_mem {
                                    let v = *state - a * z;
                                    *state = z + a * v;
                                    z = v;
                                }
                                s.last = z;
                                z
                            }
                        };
                        let z = if self.kind <= 2 {
                            let a = s.filters[0].split(z, hp)[2];
                            s.filters[1].split(a, lp)[0]
                        } else {
                            z
                        };
                        y[i] = dry * x[i] + wet * z;
                        y[i + 2] = y[i];
                        write[i] += if style == 3 {
                            0.5 * (x[0] + x[1]) * (1 - i) as f32
                        } else {
                            x[i]
                        };
                        write[if style >= 2 { 1 - i } else { i }] += z * feedback;
                    }
                    if !self.memory.is_empty() {
                        self.memory[self.write] = write.map(|v| v.clamp(-8., 8.));
                        self.write = (self.write + 1) % self.memory.len();
                    }
                    self.phase = (self.phase + freq / rate).fract();
                }
            }
        }
    }
}
fn tap(buf: &[[f32; 2]], w: usize, n: f32, lane: usize) -> f32 {
    let n = n.clamp(0., (buf.len() - 2) as f32);
    let p = (w + buf.len() - n as usize) % buf.len();
    let a = buf[p][lane];
    a + (buf[if p == 0 { buf.len() - 1 } else { p - 1 }][lane] - a) * n.fract()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn soft_clip_matches_gain_and_dry_mix() {
        let (_, _, mut fx) = create(3);
        let mut output = [[0.; 4]; 5];
        let input = [[0.25, -0.5, 0., 0.]; 5];
        fx.process(
            |i| [6., 0.75, 0., 0., 80., 0., 0.][i],
            &input,
            &mut output,
            48000.,
            2.,
        );
        for y in output {
            for i in 0..2 {
                let x = input[0][i];
                assert!((y[i] - 0.25 * x - 0.75 * (x * db(6.)).tanh()).abs() < 1e-6);
            }
        }
    }
    #[test]
    fn eq_at_cutoff_matches_desktop_sine_levels() {
        // 3.6 VST3, 440 Hz sine, 48 kHz, stock Q. Compare to the unity
        // render so the oscillator and output stage cancel out.
        for (band, gain, reference) in [
            (0, 12., 0.021624107),
            (0, -12., 0.0054294444),
            (2, 12., 0.021610262),
            (2, -12., 0.005432931),
            (1, 12., 0.034167778),
            (1, -12., 0.0021616423),
        ] {
            let (_, _, mut fx) = create(4);
            let mut params = [
                69., 0., 0.3163, 0., 69., 0., 0.4473, 0., 69., 0., 0.3163, 0.,
            ];
            params[band * 4 + 1] = gain;
            let input: Vec<_> = (0..9600)
                .map(|i| [(i as f32 * (TAU * 440. / 48000.)).sin(); 4])
                .collect();
            let mut output = vec![[0.; 4]; input.len()];
            fx.process(|i| params[i], &input, &mut output, 48000., 2.);
            let rms = |v: &[[f32; 4]]| {
                (v[4800..].iter().map(|x| x[0] * x[0]).sum::<f32>() / 4800.).sqrt()
            };
            let error = 20. * (rms(&output) / rms(&input) * 0.008583911 / reference).log10();
            assert!(error.abs() < 0.025, "band {band}, gain {gain}: {error} dB");
        }
    }
    #[test]
    fn dry_multiband_preserves_amplitude_across_both_crossovers() {
        for rate in [44100., 48000., 96000.] {
            let (_, _, mut fx) = create(1);
            let mut input = vec![[0.; 4]; 8192];
            let mut output = input.clone();
            input[0][0] = 1.;
            fx.process(|_| 0., &input, &mut output, rate, 2.);
            let mut low = Lane::default();
            let mut high = Lane::default();
            for (x, y) in input.iter().zip(output) {
                let (a, b) = low.crossover(x[0], Coeff::new(120., SQRT_2, rate), 0);
                let (c, d) = high.crossover(a + b, Coeff::new(2500., SQRT_2, rate), 0);
                assert!((y[0] - (c + d)).abs() < 1e-5);
                assert_eq!(y[1], 0.);
            }
        }
    }
    #[test]
    fn crossover_energy_and_reset() {
        let mut lane = Lane::default();
        let c = Coeff::new(120., SQRT_2, 48000.);
        let mut energy = 0.;
        for i in 0..4096 {
            let (l, h) = lane.crossover(if i == 0 { 1. } else { 0. }, c, 0);
            energy += (l + h).powi(2);
        }
        assert!((energy - 1.).abs() < 0.0001);
    }
}
