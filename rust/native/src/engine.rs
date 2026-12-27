// SPDX-License-Identifier: GPL-3.0-or-later
use super::{
    params::{key, Values},
    sources::{Sample, Table},
};
use crate::effects::{Rack, BLOCK};
use serde_json::Value;
use std::array::from_fn;

#[derive(Default, Clone, Copy)]
struct Voice {
    active: bool,
    key: i16,
    channel: i16,
    id: i32,
    velocity: f32,
    held: bool,
    age: f64,
    level: f32,
    release: Option<f64>,
    phases: [[f32; 16]; 5],
    positions: [f64; 5],
}
impl Voice {
    fn release(&mut self) {
        self.held = false;
        self.release.get_or_insert(self.age);
    }
    fn envelope(&mut self, e: &Envelope) {
        self.active = self
            .release
            .map_or(true, |t| self.age - t < e.release as f64);
        self.level = e.value(self);
    }
}
impl Envelope {
    fn new(v: &Values, ids: [usize; 9]) -> Self {
        let [delay, attack, hold, decay, sustain, release, ap, dp, rp] = ids.map(|i| v.get(i));
        Self {
            delay: delay.powi(4),
            attack: attack.powi(4),
            hold: hold.powi(4),
            decay: decay.powi(4),
            sustain,
            release: release.powi(4),
            ap,
            dp,
            rp,
        }
    }
    fn value(&self, voice: &Voice) -> f32 {
        let held_until = voice.release.unwrap_or(voice.age);
        let t = held_until as f32 - self.delay;
        let level = if t < 0. {
            0.
        } else if t < self.attack {
            curve(t / self.attack, self.ap)
        } else if t < self.attack + self.hold {
            1.
        } else if t < self.attack + self.hold + self.decay {
            1. - (1. - self.sustain) * curve((t - self.attack - self.hold) / self.decay, self.dp)
        } else {
            self.sustain
        };
        if voice.release.is_none() {
            return level;
        }
        let dt = (voice.age - held_until) as f32;
        if dt >= self.release {
            0.
        } else {
            level * (1. - curve(dt / self.release, self.rp))
        }
    }
}
fn curve(t: f32, p: f32) -> f32 {
    if p.abs() < 1e-4 {
        t
    } else {
        (t * p).exp_m1() / p.exp_m1()
    }
}
struct Envelope {
    delay: f32,
    attack: f32,
    hold: f32,
    decay: f32,
    sustain: f32,
    release: f32,
    ap: f32,
    dp: f32,
    rp: f32,
}
// Matrix rows keep their original indices, including gaps and bypassed rows.
// Resolve all control IDs while loading a patch, never during note rendering.
struct LevelRoute {
    env: usize,
    target: usize,
    ids: [usize; 5],
    depth: f32,
    right: f32,
    bipolar: bool,
    power: f32,
}
impl LevelRoute {
    fn load(doc: &Value) -> Vec<Self> {
        let Some(mods) = doc["modulations"].as_array() else {
            return Vec::new();
        };
        let names = [
            "osc_1_level",
            "osc_2_level",
            "osc_3_level",
            "osc_4_level",
            "osc_5_level",
            "sample_level",
            "sample_2_level",
            "sample_3_level",
            "sample_4_level",
            "sample_5_level",
        ];
        mods.iter()
            .take(64)
            .enumerate()
            .filter_map(|(i, m)| {
                let env = m["source"]
                    .as_str()?
                    .strip_prefix("env_")?
                    .parse::<usize>()
                    .ok()?;
                if !(1..=6).contains(&env) {
                    return None;
                }
                let name = m["destination"].as_str()?;
                let target = names.iter().position(|&n| n == name)?;
                let ids = ["amount", "bypass", "bipolar", "power", "stereo"]
                    .map(|s| key(&format!("modulation_{}_{s}", i + 1)));
                Some(Self {
                    env: env - 1,
                    target,
                    ids,
                    depth: 0.,
                    right: 1.,
                    bipolar: false,
                    power: 0.,
                })
            })
            .collect()
    }
    fn update(&mut self, v: &Values) {
        let [amount, bypass, bipolar, power, stereo] = self.ids.map(|i| v.get(i));
        self.depth = if bypass >= 0.5 { 0. } else { amount };
        self.bipolar = bipolar >= 0.5;
        self.power = -power;
        self.right = if stereo >= 0.5 { -1. } else { 1. };
    }
    fn delta(&self, value: f32) -> f32 {
        let x = if self.bipolar { value * 2. - 1. } else { value };
        curve(x.abs(), self.power).copysign(x) * self.depth * if self.bipolar { 0.5 } else { 1. }
    }
}
struct Channel {
    destination: usize,
    on: usize,
    level: usize,
    pan: usize,
    transpose: usize,
    tune: usize,
    snap: usize,
    track: usize,
    random: usize,
}
impl Channel {
    fn new(prefix: &str, track: &str) -> Self {
        let id = |s: &str| key(&format!("{prefix}_{s}"));
        Self {
            destination: id("destination"),
            on: id("on"),
            level: id("level"),
            pan: id("pan"),
            transpose: id("transpose"),
            tune: id("tune"),
            snap: id("transpose_quantize"),
            track: id(track),
            random: id("random_phase"),
        }
    }
    fn gains(&self, v: &Values) -> [f32; 2] {
        if v.get(self.on) < 0.5 {
            return [0.; 2];
        }
        let theta = (v.get(self.pan) + 1.) * std::f32::consts::FRAC_PI_4;
        let gain = std::f32::consts::SQRT_2;
        [theta.cos() * gain, theta.sin() * gain]
    }
    fn pitch(&self, v: &Values, key: f32, root: f32) -> f32 {
        let base = if v.get(self.track) > 0.5 { key } else { root };
        crate::unison::snap(base, v.get(self.transpose), v.get(self.snap) as u32) + v.get(self.tune)
    }
}
struct Osc {
    unison: crate::unison::Parameters,
    c: Channel,
    frame: usize,
    phase: usize,
    table: Table,
}
struct Sampler {
    c: Channel,
    position: usize,
    repeat: usize,
    bounce: usize,
    sample: Sample,
}
struct Keys {
    env: [[usize; 9]; 6],
    poly: usize,
    stereo: usize,
    rotate: usize,
    volume: usize,
    tune: usize,
    transpose: usize,
    bend: usize,
    wheel: usize,
    velocity: usize,
    amplitude: usize,
    bypass: usize,
}
impl Default for Keys {
    fn default() -> Self {
        Self {
            env: from_fn(|i| {
                [
                    "delay",
                    "attack",
                    "hold",
                    "decay",
                    "sustain",
                    "release",
                    "attack_power",
                    "decay_power",
                    "release_power",
                ]
                .map(|s| key(&format!("env_{}_{s}", i + 1)))
            }),
            poly: key("polyphony"),
            stereo: key("stereo_routing"),
            rotate: key("stereo_mode"),
            volume: key("volume"),
            tune: key("voice_tune"),
            transpose: key("voice_transpose"),
            bend: key("pitch_bend_range"),
            wheel: key("pitch_wheel"),
            velocity: key("velocity_track"),
            amplitude: key("voice_amplitude"),
            bypass: key("bypass"),
        }
    }
}
pub struct Engine {
    routes: Vec<LevelRoute>,
    rack: Rack,
    pub beats_per_second: f32,
    pub rate: f32,
    osc: [Osc; 5],
    smp: [Sampler; 5],
    keys: Keys,
    voices: [Voice; 64],
    pedal: [bool; 16],
    bend: [f32; 16],
    seed: u32,
}
impl Default for Engine {
    fn default() -> Self {
        Self::from_settings(&Value::Null)
    }
}
impl Engine {
    pub fn from_settings(doc: &Value) -> Self {
        let mut planner = realfft::RealFftPlanner::new();
        Self {
            routes: LevelRoute::load(doc),
            rack: Rack::load(doc),
            beats_per_second: 2.,
            rate: 44100.,
            keys: Keys::default(),
            voices: [Voice::default(); 64],
            pedal: [false; 16],
            bend: [0.; 16],
            seed: 123456,
            osc: from_fn(|i| {
                let p = format!("osc_{}", i + 1);
                Osc {
                    unison: crate::unison::Parameters::new(&p),
                    c: Channel::new(&p, "midi_track"),
                    frame: key(&format!("{p}_wave_frame")),
                    phase: key(&format!("{p}_phase")),
                    table: Table::load(&doc["wavetables"][i], &mut planner),
                }
            }),
            smp: from_fn(|i| {
                let p = if i == 0 {
                    "sample".to_owned()
                } else {
                    format!("sample_{}", i + 1)
                };
                Sampler {
                    c: Channel::new(&p, "keytrack"),
                    position: key(&format!("{p}_position")),
                    repeat: key(&format!("{p}_loop")),
                    bounce: key(&format!("{p}_bounce")),
                    sample: Sample::load(if i == 0 {
                        &doc["sample"]
                    } else {
                        &doc["additional_samples"][i - 1]
                    }),
                }
            }),
        }
    }
    pub fn reset(&mut self) {
        self.voices.fill(Voice::default());
        self.rack.reset();
        self.pedal.fill(false);
        self.bend.fill(0.);
    }
    pub fn note_on(&mut self, v: &Values, ch: i16, k: i16, id: i32, vel: f32) {
        if !(0..16).contains(&ch) || !(0..128).contains(&k) {
            return;
        }
        let mut random = || {
            self.seed = self.seed.wrapping_mul(1664525).wrapping_add(1013904223);
            (self.seed >> 8) as f32 / 16777216.
        };
        let voices = &mut self.voices[..(v.get(self.keys.poly) as usize).clamp(1, 64)];
        let target = voices
            .iter_mut()
            .min_by(|a, b| {
                a.active
                    .cmp(&b.active)
                    .then(a.held.cmp(&b.held))
                    .then(b.age.total_cmp(&a.age))
            })
            .unwrap();
        *target = Voice {
            active: true,
            key: k,
            channel: ch,
            id,
            velocity: vel,
            held: true,
            phases: from_fn(|i| {
                let phase = v.get(self.osc[i].phase);
                let amount = v.get(self.osc[i].c.random);
                from_fn(|_| (phase + 0.5 + amount * random()).fract())
            }),
            positions: from_fn(|i| {
                let s = &self.smp[i];
                let p = v.get(s.position);
                (p + (1. - p) * v.get(s.c.random) * random()) as f64 * s.sample.length()
            }),
            ..Voice::default()
        };
    }
    pub fn note_off(&mut self, ch: i16, k: i16, id: i32) {
        if let Some(v) = self
            .voices
            .iter_mut()
            .filter(|v| {
                v.active
                    && v.held
                    && v.channel == ch
                    && if id >= 0 { v.id == id } else { v.key == k }
            })
            .max_by(|a, b| a.age.total_cmp(&b.age))
        {
            v.held = false;
            if !self.pedal[ch as usize] {
                v.release()
            }
        }
    }
    pub fn control(&mut self, ch: usize, cc: usize, n: f32) {
        match cc {
            129 => self.bend[ch] = 2. * n - 1.,
            64 => self.pedal[ch] = n >= 0.5,
            121 => {
                self.bend[ch] = 0.;
                self.pedal[ch] = false;
            }
            _ => {}
        }
        for v in self
            .voices
            .iter_mut()
            .filter(|v| v.active && v.channel as usize == ch)
        {
            match cc {
                120 => v.active = false,
                123 => v.release(),
                64 | 121 if !self.pedal[ch] && !v.held => v.release(),
                _ => {}
            }
        }
    }
    pub fn render(&mut self, v: &Values, l: &mut [f32], r: &mut [f32]) {
        for (left, right) in l.chunks_mut(BLOCK).zip(r.chunks_mut(BLOCK)) {
            self.block(v, left, right);
        }
    }
    fn block(&mut self, v: &Values, l: &mut [f32], r: &mut [f32]) {
        let mut direct = [[0.; 2]; BLOCK];
        let osc_bus = self
            .osc
            .each_ref()
            .map(|s| (v.get(s.c.destination) == 4.) as usize);
        let sample_bus = self
            .smp
            .each_ref()
            .map(|s| (v.get(s.c.destination) == 4.) as usize);
        let keys = &self.keys;
        if v.get(keys.bypass) >= 0.5 {
            self.voices.fill(Voice::default());
            return;
        }
        let envelopes = keys.env.each_ref().map(|ids| Envelope::new(v, *ids));
        let mut base = [0.; 10];
        for i in 0..5 {
            base[i] = v.get(self.osc[i].c.level);
            base[5 + i] = v.get(self.smp[i].c.level);
        }
        for route in &mut self.routes {
            route.update(v)
        }
        let db = v.get(keys.volume).sqrt() - 80.;
        let volume = if db <= -80. {
            0.
        } else {
            10f32.powf(db / 20.) * v.get(keys.amplitude)
        };
        let rotate = v.get(keys.rotate) >= 0.5;
        let width = v.get(keys.stereo);
        let phase = if rotate {
            -width * std::f32::consts::TAU
        } else {
            (1. - width) * std::f32::consts::FRAC_PI_4
        };
        let (cross, main) = phase.sin_cos();
        let inverse = if rotate { -cross } else { cross };
        let transpose = v.get(keys.transpose) + v.get(keys.tune);
        let osc_gains = self.osc.each_ref().map(|s| s.c.gains(v));
        let stacks = self
            .osc
            .each_ref()
            .map(|s| s.unison.prepare(v, v.get(s.frame)));
        let sample_gains = self.smp.each_ref().map(|s| s.c.gains(v));
        for voice in self.voices.iter_mut().filter(|x| x.active) {
            let pitch = voice.key as f32
                + transpose
                + (self.bend[voice.channel as usize] + v.get(keys.wheel)) * v.get(keys.bend);
            let velocity = 1. + (voice.velocity - 1.) * v.get(keys.velocity);
            let mut steps = stacks;
            for (i, s) in self.osc.iter().enumerate() {
                if osc_gains[i] != [0.; 2] {
                    steps[i]
                        .tune(440. * ((s.c.pitch(v, pitch, 60.) - 69.) / 12.).exp2() / self.rate);
                }
            }
            let playback = self.smp.each_ref().map(|s| {
                let step =
                    s.sample.rate * ((s.c.pitch(v, pitch, 60.) - 60.) / 12.).exp2() / self.rate;
                (step as f64, v.get(s.repeat) > 0.5, v.get(s.bounce) > 0.5)
            });
            for ((left, right), dry) in l.iter_mut().zip(r.iter_mut()).zip(&mut direct) {
                voice.envelope(&envelopes[0]);
                if !voice.active {
                    break;
                }
                let mut levels = base.map(|x| [x, x]);
                let mut evaluated = [None; 6];
                for route in &self.routes {
                    if route.depth == 0. {
                        continue;
                    }
                    let signal = *evaluated[route.env]
                        .get_or_insert_with(|| envelopes[route.env].value(voice));
                    let delta = route.delta(signal);
                    let pair = &mut levels[route.target];
                    pair[0] += delta;
                    pair[1] += delta * route.right;
                }
                let mut bus = [[0.; 2]; 2];
                for i in 0..5 {
                    if osc_gains[i] != [0.; 2] {
                        let pair = &mut bus[osc_bus[i]];
                        let x = steps[i].next(&self.osc[i].table, &mut voice.phases[i]);
                        pair[0] += x[0] * osc_gains[i][0] * levels[i][0].clamp(0., 1.).powi(2);
                        pair[1] += x[1] * osc_gains[i][1] * levels[i][1].clamp(0., 1.).powi(2);
                    }
                    if sample_gains[i] != [0.; 2] {
                        let pair = &mut bus[sample_bus[i]];
                        let (step, repeat, bounce) = playback[i];
                        let x =
                            self.smp[i]
                                .sample
                                .next(&mut voice.positions[i], step, repeat, bounce);
                        pair[0] +=
                            x[0] * sample_gains[i][0] * levels[5 + i][0].clamp(0., 1.).powi(2);
                        pair[1] +=
                            x[1] * sample_gains[i][1] * levels[5 + i][1].clamp(0., 1.).powi(2);
                    }
                }
                let amp = voice.level * velocity;
                let [pair, bypass] = bus;
                dry[0] += bypass[0] * amp;
                dry[1] += bypass[1] * amp;
                *left += pair[0] * amp;
                *right += pair[1] * amp;
                voice.age += 1. / self.rate as f64;
            }
        }
        self.rack.render(v, l, r, self.rate, self.beats_per_second);
        for ((left, right), dry) in l.iter_mut().zip(r.iter_mut()).zip(&direct) {
            let (x, y) = (*left + dry[0], *right + dry[1]);
            *left = ((x * main + y * cross) * volume).clamp(-2.1, 2.1);
            *right = ((y * main + x * inverse) * volume).clamp(-2.1, 2.1);
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn matrix_levels_obey_bypass_and_bipolar() {
        let doc = serde_json::json!({"osc_1_on":1,"osc_1_level":0,"env_2_sustain":1,"modulation_3_amount":1,
      "modulations":[{},{},{"source":"env_2","destination":"osc_1_level"}]});
        let v = Values::default();
        v.restore(&doc);
        let mut engine = Engine::from_settings(&doc);
        engine.note_on(&v, 0, 60, 1, 1.);
        let mut render = || {
            let mut l = [0.; 1024];
            let mut r = l;
            engine.render(&v, &mut l, &mut r);
            l.iter().map(|x| x.abs()).fold(0., f32::max)
        };
        assert!(render() > 0.01);
        v.set(key("modulation_3_bypass"), 1.);
        assert_eq!(render(), 0.);
        v.set(key("modulation_3_bypass"), 0.);
        v.set(key("modulation_3_bipolar"), 1.);
        assert!(render() > 0.01);
    }
    #[test]
    fn all_factory_patches_sound() {
        let mut count = 0;
        for entry in std::fs::read_dir("../../factory/Presets").unwrap() {
            let path = entry.unwrap().path();
            if !path.extension().is_some_and(|e| e == "aurixon") {
                continue;
            }
            let patch = crate::state::Patch::parse(&std::fs::read(&path).unwrap()).unwrap();
            let settings = &patch.document["settings"];
            let v = Values::default();
            v.restore(settings);
            let mut engine = Engine::from_settings(settings);
            engine.rate = 48000.;
            engine.note_on(&v, 0, 60, 1, 100. / 127.);
            let mut peak = 0f32;
            for i in 0..300 {
                if i == 210 {
                    engine.note_off(0, 60, 1)
                }
                let mut l = [0.; 128];
                let mut r = l;
                engine.render(&v, &mut l, &mut r);
                for sample in l.iter().chain(&r) {
                    assert!(sample.is_finite(), "{path:?}");
                    peak = peak.max(sample.abs());
                }
            }
            assert!(peak > 1e-4, "silent {path:?}");
            count += 1;
        }
        assert!(count >= 14);
    }
    #[test]
    fn direct_out_bypasses_effects() {
        let render = |dest| {
            let doc = serde_json::json!({"osc_1_destination":dest,"osc_1_on":1,"effect_slot_0":75,"gainfx_on":1,"gainfx_gain":-60});
            let v = Values::default();
            v.restore(&doc);
            let mut engine = Engine::from_settings(&doc);
            engine.note_on(&v, 0, 60, 0, 0.85);
            let mut left = [0.; 511];
            let mut right = left;
            engine.render(&v, &mut left, &mut right);
            left.iter().map(|x| x.abs()).fold(0f32, f32::max)
        };
        let direct = render(4);
        assert!(direct > 0.001);
        assert!(render(3) < direct * 0.002);
    }
    #[test]
    fn pedal_releases_only_its_channel() {
        let v = Values::default();
        let mut audio = Engine::default();
        for ch in 0..2 {
            audio.note_on(&v, ch, 60, ch as i32, 0.8);
        }
        audio.control(1, 64, 1.);
        for ch in 0..2 {
            audio.note_off(ch, 60, ch as i32)
        }
        assert!(audio.voices[0].release.is_some());
        assert!(audio.voices[1].release.is_none());
        audio.control(1, 64, 0.);
        assert!(audio.voices[1].release.is_some());
    }
}
