// SPDX-License-Identifier: GPL-3.0-or-later
use super::{
    params::{key, Values},
    sources::{Sample, Table},
};
use crate::effects::{Rack, BLOCK};
use serde_json::Value;
use std::array::from_fn;

#[derive(Clone, Copy)]
struct HeldNote {
    ch: i16,
    key: i16,
    id: i32,
    velocity: f32,
}
fn matches_key(note: HeldNote, ch: i16, k: i16, id: i32) -> bool {
    note.ch == ch
        && if id >= 0 {
            note.id == id
        } else {
            note.key == k
                && if id == -1 {
                    note.id >= -1
                } else {
                    note.id == id
                }
        }
}

#[derive(Default, Clone, Copy)]
struct Glide {
    from: f32,
    start: f64,
    duration: f64,
    power: f32,
}
impl Glide {
    fn new(
        v: &Values,
        keys: &Keys,
        source: Option<f32>,
        target: i16,
        overlap: bool,
        start: f64,
    ) -> Self {
        let Some(from) = source else {
            return Self::default();
        };
        let duration = v.get(keys.glide[0]).exp2();
        if duration <= 0.001 || (!overlap && v.get(keys.glide[2]) < 0.5) || from == target as f32 {
            return Self::default();
        }
        let scale = if v.get(keys.glide[3]) >= 0.5 {
            (target as f32 - from).abs() / 12.
        } else {
            1.
        };
        Self {
            from,
            start,
            duration: (duration * scale) as f64,
            power: -v.get(keys.glide[1]),
        }
    }
    fn pitch(&self, key: i16, age: f64) -> f32 {
        if age >= self.start + self.duration || self.duration == 0. {
            return key as f32;
        }
        let t = ((age - self.start) / self.duration).clamp(0., 1.) as f32;
        self.from + (key as f32 - self.from) * curve(t, self.power)
    }
}
#[derive(Default, Clone, Copy)]
struct Voice {
    glide: Glide,
    active: bool,
    key: i16,
    channel: i16,
    id: i32,
    velocity: f32,
    lift: f32,
    pressure: Option<f32>,
    random: f32,
    random_state: [crate::random_lfo::State; 4],
    held: bool,
    age: f64,
    level: f32,
    release: Option<f64>,
    phases: [[f32; 16]; 5],
    positions: [aurixon_dsp::Playback; 5],
    smoothed: [[f32; 2]; 8],
    filters: [crate::filters::Memory; 4],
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
    fn new(read: impl Fn(usize) -> f32, ids: [usize; 9]) -> Self {
        let [delay, attack, hold, decay, sustain, release, ap, dp, rp] = ids.map(read);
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
            curve(t / self.attack, -self.ap)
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
#[derive(Clone, Copy)]
enum Source {
    Env(usize),
    Lfo(usize),
    Rand(usize),
    Macro(usize),
    Note,
    Octave,
    Velocity,
    Lift,
    Pressure,
    Slide,
    Wheel(usize),
    Bend,
    Stereo,
    Random,
}
pub const EXPRESSIONS: [&str; 10] = [
    "note",
    "note_in_octave",
    "velocity",
    "lift",
    "aftertouch",
    "slide",
    "mod_wheel",
    "pitch_wheel",
    "stereo",
    "random",
];
#[derive(Default, Clone, Copy)]
struct Expression {
    wheel: Option<f32>,
    pressure: f32,
    slide: f32,
}

const CUTOFF: usize = 10;
const PITCH: usize = 14;
const GLOBAL_PITCH: usize = 19;
const FINE: usize = 20;
const MASTER: usize = 21;
const SF_LEVEL: usize = 22;
const SF_POS: usize = 27;
const SMP_POS: usize = 32;
const FRAME: usize = 37;
const OSC_TUNE: usize = 42;
const SAMPLER_PITCH: usize = 47;
const SAMPLER_TUNE: usize = 52;
const OSC_PHASE: usize = 57;
const OSC_PAN: usize = 62;
const SMP_PAN: usize = 67;
const SF_PAN: usize = 72;
const SF_PITCH: usize = 77;
const SF_TUNE: usize = 82;
const SF_TRIM: usize = 87;
const FILTER_MIX: usize = 92;
const FILTER_RESONANCE: usize = 96;
const FILTER_DRIVE: usize = 100;
const FILTER_BLEND: usize = 104;
const FILTER_TRACK: usize = 108;
const AMOUNT: usize = 112;
pub(crate) const TARGETS: [&str; AMOUNT] = [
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
    "filter_1_cutoff",
    "filter_2_cutoff",
    "filter_3_cutoff",
    "filter_4_cutoff",
    "osc_1_transpose",
    "osc_2_transpose",
    "osc_3_transpose",
    "osc_4_transpose",
    "osc_5_transpose",
    "voice_transpose",
    "voice_tune",
    "volume",
    "soundfont_level",
    "soundfont_2_level",
    "soundfont_3_level",
    "soundfont_4_level",
    "soundfont_5_level",
    "soundfont_position",
    "soundfont_2_position",
    "soundfont_3_position",
    "soundfont_4_position",
    "soundfont_5_position",
    "sample_position",
    "sample_2_position",
    "sample_3_position",
    "sample_4_position",
    "sample_5_position",
    "osc_1_wave_frame",
    "osc_2_wave_frame",
    "osc_3_wave_frame",
    "osc_4_wave_frame",
    "osc_5_wave_frame",
    "osc_1_tune",
    "osc_2_tune",
    "osc_3_tune",
    "osc_4_tune",
    "osc_5_tune",
    "sample_transpose",
    "sample_2_transpose",
    "sample_3_transpose",
    "sample_4_transpose",
    "sample_5_transpose",
    "sample_tune",
    "sample_2_tune",
    "sample_3_tune",
    "sample_4_tune",
    "sample_5_tune",
    "osc_1_phase",
    "osc_2_phase",
    "osc_3_phase",
    "osc_4_phase",
    "osc_5_phase",
    "osc_1_pan",
    "osc_2_pan",
    "osc_3_pan",
    "osc_4_pan",
    "osc_5_pan",
    "sample_pan",
    "sample_2_pan",
    "sample_3_pan",
    "sample_4_pan",
    "sample_5_pan",
    "soundfont_pan",
    "soundfont_2_pan",
    "soundfont_3_pan",
    "soundfont_4_pan",
    "soundfont_5_pan",
    "soundfont_transpose",
    "soundfont_2_transpose",
    "soundfont_3_transpose",
    "soundfont_4_transpose",
    "soundfont_5_transpose",
    "soundfont_tune",
    "soundfont_2_tune",
    "soundfont_3_tune",
    "soundfont_4_tune",
    "soundfont_5_tune",
    "soundfont_trim",
    "soundfont_2_trim",
    "soundfont_3_trim",
    "soundfont_4_trim",
    "soundfont_5_trim",
    "filter_1_mix",
    "filter_2_mix",
    "filter_3_mix",
    "filter_4_mix",
    "filter_1_resonance",
    "filter_2_resonance",
    "filter_3_resonance",
    "filter_4_resonance",
    "filter_1_drive",
    "filter_2_drive",
    "filter_3_drive",
    "filter_4_drive",
    "filter_1_blend",
    "filter_2_blend",
    "filter_3_blend",
    "filter_4_blend",
    "filter_1_keytrack",
    "filter_2_keytrack",
    "filter_3_keytrack",
    "filter_4_keytrack",
];

pub(crate) struct Routing(Vec<Route>, Vec<Route>);
impl Routing {
    pub fn prepare(settings: &Value) -> Self {
        Self(Route::load(settings, false), Route::load(settings, true))
    }
    pub fn swap(&mut self, engine: &mut Engine) {
        std::mem::swap(&mut self.0, &mut engine.routes);
        std::mem::swap(&mut self.1, &mut engine.block_controls);
    }
}

struct Route {
    source: Source,
    row: usize,
    target: usize,
    ids: [usize; 5],
    depth: f32,
    muted: bool,
    right: f32,
    bipolar: bool,
    power: f32,
}
impl Route {
    fn load(doc: &Value, block_controls: bool) -> Vec<Self> {
        let Some(mods) = doc["modulations"].as_array() else {
            return Vec::new();
        };
        let names = &TARGETS;
        let mut routes: Vec<Self> = mods
            .iter()
            .take(64)
            .enumerate()
            .filter_map(|(i, m)| {
                let src = m["source"].as_str()?;
                let numbered = |name: &str, n: usize| {
                    src.strip_prefix(name)?
                        .parse::<usize>()
                        .ok()?
                        .checked_sub(1)
                        .filter(|i| *i < n)
                };
                let source = if let Some(j) = numbered("env_", 6) {
                    Source::Env(j)
                } else if let Some(j) = numbered("lfo_", 8) {
                    Source::Lfo(j)
                } else if let Some(j) = numbered("random_", 4) {
                    Source::Rand(j)
                } else if let Some(j) = numbered("macro_control_", 8) {
                    Source::Macro(key(&format!("macro_control_{}", j + 1)))
                } else {
                    match src {
                        "note" => Source::Note,
                        "note_in_octave" => Source::Octave,
                        "velocity" => Source::Velocity,
                        "lift" => Source::Lift,
                        "aftertouch" => Source::Pressure,
                        "slide" => Source::Slide,
                        "mod_wheel" => Source::Wheel(key("mod_wheel")),
                        "pitch_wheel" => Source::Bend,
                        "stereo" => Source::Stereo,
                        "random" => Source::Random,
                        _ => return None,
                    }
                };
                let name = m["destination"].as_str()?;
                let target = if block_controls {
                    if !matches!(source, Source::Macro(_))
                        || names.contains(&name)
                        || name.starts_with("modulation_")
                    {
                        return None;
                    }
                    crate::params::named(name)?
                } else if let Some(pos) = names.iter().position(|&n| n == name) {
                    pos
                } else {
                    AMOUNT
                        + name
                            .strip_prefix("modulation_")?
                            .strip_suffix("_amount")?
                            .parse::<usize>()
                            .ok()?
                            .checked_sub(1)
                            .filter(|j| *j < 64)?
                };
                let ids = ["amount", "bypass", "bipolar", "power", "stereo"]
                    .map(|s| key(&format!("modulation_{}_{s}", i + 1)));
                Some(Self {
                    source,
                    row: i,
                    target,
                    ids,
                    depth: 0.,
                    muted: false,
                    right: 1.,
                    bipolar: false,
                    power: 0.,
                })
            })
            .collect();
        if block_controls {
            return routes;
        }
        // Resolve dependencies once, including modulation of a modulation
        // amount. A cycle is only visited once and cannot recurse.
        for i in 0..routes.len() {
            if let Some(j) = (i..routes.len()).find(|&j| {
                !routes[i..]
                    .iter()
                    .any(|r| r.target == AMOUNT + routes[j].row)
            }) {
                routes.swap(i, j);
            }
        }
        routes
    }
    fn update(&mut self, v: &Values) {
        let [amount, bypass, bipolar, power, stereo] = self.ids.map(|i| v.get(i));
        self.muted = bypass >= 0.5;
        self.depth = if bypass >= 0.5 { 0. } else { amount };
        self.bipolar = bipolar >= 0.5;
        self.power = -power;
        self.right = if stereo >= 0.5 { -1. } else { 1. };
    }
    fn delta(&self, value: f32, depth: f32) -> f32 {
        let x = if self.bipolar { value * 2. - 1. } else { value };
        curve(x.abs(), self.power).copysign(x) * depth * if self.bipolar { 0.5 } else { 1. }
    }
}
fn macro_value(v: &Values, controls: &[Route], i: usize) -> f32 {
    let mut n = v.normalized(i);
    for r in controls {
        if r.target == i && !r.muted {
            if let Source::Macro(m) = r.source {
                n += r.delta(v.get(m), r.depth) as f64;
            }
        }
    }
    crate::params::schema()[i].plain(n) as f32
}
// All three source types use the same equal-power pan law. Keep the
// unmodulated gains on the fast path, including hard-panned patches.
#[derive(Clone, Copy)]
pub(crate) struct Pan {
    location: f32,
    gains: [f32; 2],
}
impl Pan {
    pub fn new(location: f32) -> Self {
        let angle = (location + 1.) * std::f32::consts::FRAC_PI_4;
        Self {
            location,
            gains: [angle.cos(), angle.sin()].map(|x| x * std::f32::consts::SQRT_2),
        }
    }
    pub fn at(&self, delta: [f32; 2]) -> [f32; 2] {
        if delta == [0.; 2] {
            return self.gains;
        }
        let [l, r] = delta
            .map(|x| ((self.location + 2. * x).clamp(-1., 1.) + 1.) * std::f32::consts::FRAC_PI_4);
        [
            l.cos() * std::f32::consts::SQRT_2,
            r.sin() * std::f32::consts::SQRT_2,
        ]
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
    fn pan(&self, v: &Values) -> Option<Pan> {
        (v.get(self.on) >= 0.5).then(|| Pan::new(v.get(self.pan)))
    }
    fn tuning(&self, v: &Values, root: Option<f32>) -> Tuning {
        Tuning {
            track: root.is_some() || v.get(self.track) > 0.5,
            root: root.unwrap_or(60.),
            transpose: v.get(self.transpose),
            tune: v.get(self.tune),
            snap: v.get(self.snap) as u32,
        }
    }
}

struct Tuning {
    track: bool,
    root: f32,
    transpose: f32,
    tune: f32,
    snap: u32,
}
impl Tuning {
    // As in the desktop pitch buffer, quantize the modulated semitones
    // first. Fine tuning must remain continuous across a snapped interval.
    #[inline]
    fn note(&self, key: f32, movement: f32, fine: f32) -> f32 {
        let base = if self.track { key } else { self.root };
        crate::unison::snap(base, self.transpose + 96. * movement, self.snap)
            + self.tune
            + 2. * fine
    }
}
#[test]
fn tuning_applies_movement_before_snap_and_fine_after() {
    let v = Values::default();
    let channel = Channel::new("osc_1", "midi_track");
    v.restore(&serde_json::json!({"osc_1_transpose_quantize":1,"osc_1_midi_track":1}));
    let t = channel.tuning(&v, None);
    assert_eq!(t.note(62., 3. / 96., 0.25), 62.5);
    assert_eq!(t.note(62., 8. / 96., -0.125), 73.75);
    v.set(channel.track, 0.);
    assert_eq!(channel.tuning(&v, None).note(70., 0., 0.), 60.);
    assert_eq!(channel.tuning(&v, Some(48.)).note(70., 0., 0.), 70.);
}
struct Osc {
    unison: crate::unison::Parameters,
    c: Channel,
    frame: usize,
    phase: usize,
    warp: [usize; 6],
    morph: [usize; 3],
    table: Table,
}
struct Sampler {
    c: Channel,
    position: usize,
    auto_root: usize,
    formant: usize,
    repeat: usize,
    bounce: usize,
    sample: Sample,
}
struct Keys {
    oversampling: usize,
    env: [[usize; 9]; 6],
    poly: usize,
    glide: [usize; 4],
    legato: usize,
    stereo: usize,
    rotate: usize,
    volume: usize,
    tune: usize,
    transpose: usize,
    bend: usize,
    wheel: usize,
    velocity: usize,
    amplitude: usize,
    tempo: usize,
    bypass: usize,
}
impl Default for Keys {
    fn default() -> Self {
        Self {
            oversampling: key("oversampling"),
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
            glide: [
                "portamento_time",
                "portamento_slope",
                "portamento_force",
                "portamento_scale",
            ]
            .map(key),
            legato: key("legato"),
            stereo: key("stereo_routing"),
            rotate: key("stereo_mode"),
            volume: key("volume"),
            tune: key("voice_tune"),
            transpose: key("voice_transpose"),
            bend: key("pitch_bend_range"),
            wheel: key("pitch_wheel"),
            velocity: key("velocity_track"),
            amplitude: key("voice_amplitude"),
            tempo: key("beats_per_minute"),
            bypass: key("bypass"),
        }
    }
}
pub struct Engine {
    pub(crate) soundfonts: Vec<crate::soundfont::Slot>,
    routes: Vec<Route>,
    block_controls: Vec<Route>,
    keyboard: crate::keyboard::Keys,
    pub(crate) rack: Rack,
    pub beats_per_second: f32,
    pub rate: f32,
    osc: [Osc; 5],
    smp: [Sampler; 5],
    keys: Keys,
    random_ids: [crate::random_lfo::Ids; 4],
    synced_random: [crate::random_lfo::State; 4],
    random_output: [[f32; 2]; 4],
    decimator: crate::decimator::Cascade,
    voices: Vec<Voice>,
    mono_stack: Vec<HeldNote>,
    last_key: [Option<i16>; 16],
    filters: [crate::filters::Ids; 4],
    pub(crate) lfos: [crate::lfo::Lfo; 8],
    pub(crate) clock: f64,
    pedal: [bool; 16],
    bend: [f32; 16],
    expression: [Expression; 16],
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
            routes: Route::load(doc, false),
            block_controls: Route::load(doc, true),
            soundfonts: crate::soundfont::Slot::load_all(doc),
            keyboard: Default::default(),
            rack: Rack::load(doc),
            beats_per_second: doc["beats_per_minute"]
                .as_f64()
                .unwrap_or(2.)
                .clamp(1. / 3., 5.) as f32,
            rate: 44100.,
            keys: Keys::default(),
            random_ids: from_fn(crate::random_lfo::Ids::new),
            synced_random: Default::default(),
            random_output: [[0.5; 2]; 4],
            decimator: Default::default(),
            voices: vec![Voice::default(); 64],
            mono_stack: Vec::with_capacity(128),
            last_key: [None; 16],
            filters: from_fn(crate::filters::Ids::new),
            lfos: from_fn(|i| crate::lfo::Lfo::new(i, doc)),
            clock: 0.,
            pedal: [false; 16],
            bend: [0.; 16],
            expression: Default::default(),
            seed: 123456,
            osc: from_fn(|i| {
                let p = format!("osc_{}", i + 1);
                Osc {
                    unison: crate::unison::Parameters::new(&p),
                    c: Channel::new(&p, "midi_track"),
                    frame: key(&format!("{p}_wave_frame")),
                    phase: key(&format!("{p}_phase")),
                    warp: [
                        "distortion_type",
                        "distortion_amount",
                        "distortion_phase",
                        "mod_source",
                        "mod_soundfont",
                        "mod_source_extra",
                    ]
                    .map(|k| key(&format!("{p}_{k}"))),
                    morph: [
                        "spectral_morph_type",
                        "spectral_morph_amount",
                        "random_amplitude_pattern",
                    ]
                    .map(|s| key(&format!("{p}_{s}"))),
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
                    auto_root: key(&format!("{p}_auto_root")),
                    formant: key(&format!("{p}_formant")),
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
    pub fn show_notes(&self, m: &crate::bridge::Monitor) {
        use std::sync::atomic::Ordering::{Relaxed, Release};
        for (dst, src) in m.random.iter().zip(self.random_output) {
            for (store, x) in dst.iter().zip(src) {
                store.store((1. + x).to_bits(), Relaxed);
            }
        }
        let mut count = [0usize; 10];
        let mut publish = |i: usize, pos: f32| {
            if count[i] < 32 {
                m.heads[i][count[i]].store(pos.to_bits(), Relaxed);
                count[i] += 1;
            }
        };
        for (id, voice) in self.voices.iter().enumerate().filter(|(_, v)| v.active) {
            for (i, s) in self.smp.iter().enumerate() {
                if let Some(pos) = s.sample.cursor(&voice.positions[i]) {
                    publish(i, pos);
                }
            }
            for sf in &self.soundfonts {
                if let Some((region, pos)) = sf.cursor(id) {
                    publish(5 + sf.index, pos);
                    m.regions[sf.index].store(region as u32, Relaxed);
                }
            }
        }
        for (i, n) in count.into_iter().enumerate() {
            m.head_count[i].store(n as u32, Release);
        }
        let mut bits = [0u64; 2];
        for v in &self.voices {
            if v.active && v.held && (0..128).contains(&v.key) {
                bits[v.key as usize / 64] |= 1u64 << (v.key % 64);
            }
        }
        for (v, b) in m.notes.iter().zip(bits) {
            v.store(b, std::sync::atomic::Ordering::Relaxed);
        }
    }
    pub fn preset_tempo(&mut self, values: &Values) {
        self.beats_per_second = values.get(self.keys.tempo);
    }
    pub fn host_tempo(&mut self, values: &Values, bpm: f64) {
        if !(1.0..=1000.).contains(&bpm) {
            return;
        }
        self.beats_per_second = bpm as f32 / 60.;
        // The desktop engine stores beats per second even though the serialized
        // control is named beats_per_minute. Keep it in sync for host saves.
        let i = self.keys.tempo;
        let normalized = crate::params::schema()[i].norm(self.beats_per_second as f64);
        if values.normalized(i) != normalized {
            values.set(i, normalized)
        }
    }
    pub fn set_beat(&mut self, beat: f64) {
        self.clock = beat / self.beats_per_second as f64;
    }
    pub fn reset(&mut self) {
        self.voices.fill(Voice::default());
        self.mono_stack.clear();
        self.last_key.fill(None);
        self.rack.reset();
        self.synced_random = Default::default();
        self.decimator = Default::default();
        // Free-running sync time belongs to the host, not the voice pool.
        self.keyboard.reset();
        self.pedal.fill(false);
        self.bend.fill(0.);
        self.expression.fill(Expression::default());
    }
    pub fn note_on(&mut self, v: &Values, ch: i16, k: i16, id: i32, vel: f32) {
        if !(0..16).contains(&ch) || !(0..128).contains(&k) {
            return;
        }
        if self.keyboard.enabled(v) {
            for pitch in self.keyboard.release(ch, k, id).into_iter().flatten() {
                self.stop(v, ch, pitch, -3);
            }
            for pitch in self.keyboard.press(v, ch, k, id, vel).into_iter().flatten() {
                self.start(v, ch, pitch, -3, vel);
            }
        } else {
            self.start(v, ch, k, id, vel);
        }
    }
    fn start(&mut self, v: &Values, ch: i16, k: i16, id: i32, vel: f32) {
        let poly = (v.get(self.keys.poly) as usize).clamp(1, 64);
        let old = self.last_key[ch as usize].replace(k);
        let overlap = self.voices[..poly]
            .iter()
            .any(|x| x.held && x.active && x.channel == ch);
        let mut from = old.map(f32::from);
        if poly == 1 {
            self.voices[1..]
                .iter_mut()
                .filter(|x| x.active)
                .for_each(|x| x.active = false);
            let current = &mut self.voices[0];
            if current.active && current.held && current.channel == ch {
                from = Some(current.glide.pitch(current.key, current.age));
            }
            if self.mono_stack.len() == 128 {
                self.mono_stack.remove(0);
            }
            self.mono_stack.push(HeldNote {
                ch,
                key: k,
                id,
                velocity: vel,
            });
            if overlap && v.get(self.keys.legato) >= 0.5 {
                current.glide = Glide::new(v, &self.keys, from, k, true, current.age);
                current.key = k;
                current.id = id;
                current.velocity = vel;
                current.pressure = None;
                current.lift = 0.;
                return;
            }
        } else {
            self.mono_stack.clear();
        }
        let glide = Glide::new(v, &self.keys, from, k, overlap, 0.);
        let note_seed = self.seed;
        let mut random = || {
            self.seed = self.seed.wrapping_mul(1664525).wrapping_add(1013904223);
            (self.seed >> 8) as f32 / 16777216.
        };
        let voices = &mut self.voices[..poly];
        let (idx, target) = voices
            .iter_mut()
            .enumerate()
            .min_by(|(_, a), (_, b)| {
                a.active
                    .cmp(&b.active)
                    .then(a.held.cmp(&b.held))
                    .then(b.age.total_cmp(&a.age))
            })
            .unwrap();
        for s in &mut self.soundfonts {
            s.start(v, idx, k, vel);
        }
        *target = Voice {
            glide,
            active: true,
            key: k,
            channel: ch,
            id,
            velocity: vel,
            // Do not consume an extra oscillator random phase from the legacy sequence.
            random: ((note_seed.wrapping_mul(0x9e3779b1) >> 8) as f32) / 16777216.,
            held: true,
            phases: from_fn(|i| {
                let amount = v.get(self.osc[i].c.random);
                from_fn(|_| (amount * random()).fract())
            }),
            positions: from_fn(|i| {
                let s = &self.smp[i];
                let p = v.get(s.position);
                s.sample.start(p + (1. - p) * v.get(s.c.random) * random())
            }),
            ..Voice::default()
        };
    }
    pub fn note_off(&mut self, values: &Values, ch: i16, k: i16, id: i32) {
        self.release_key(values, ch, k, id, 0.)
    }
    pub fn release_key(&mut self, values: &Values, ch: i16, k: i16, id: i32, lift: f32) {
        if !(0..16).contains(&ch) || (id < 0 && !(0..128).contains(&k)) {
            return;
        }
        for pitch in self.keyboard.release(ch, k, id).into_iter().flatten() {
            self.stop_with_velocity(values, ch, pitch, -3, lift);
        }
        self.stop_with_velocity(values, ch, k, id, lift);
    }
    pub fn key_pressure(&mut self, ch: i16, key: i16, id: i32, value: f32) {
        if !value.is_finite() {
            return;
        }
        for voice in &mut self.voices {
            if voice.active
                && voice.channel == ch
                && if id >= 0 {
                    voice.id == id
                } else {
                    voice.key == key
                }
            {
                voice.pressure = Some(value.clamp(0., 1.));
            }
        }
    }
    fn stop(&mut self, values: &Values, ch: i16, k: i16, id: i32) {
        self.stop_with_velocity(values, ch, k, id, 0.)
    }
    fn stop_with_velocity(&mut self, values: &Values, ch: i16, k: i16, id: i32, lift: f32) {
        if !self.mono_stack.is_empty() {
            if values.get(self.keys.poly) > 1. {
                self.mono_stack.clear();
            } else if let Some(i) = self
                .mono_stack
                .iter()
                .position(|&n| matches_key(n, ch, k, id))
            {
                self.mono_stack.remove(i);
                if i != self.mono_stack.len() {
                    return;
                }
                if let Some(prior) = self.mono_stack.pop() {
                    self.start(values, prior.ch, prior.key, prior.id, prior.velocity);
                    return;
                }
            }
        }
        if let Some(v) = self
            .voices
            .iter_mut()
            .filter(|v| {
                v.active
                    && v.held
                    && matches_key(
                        HeldNote {
                            ch: v.channel,
                            key: v.key,
                            id: v.id,
                            velocity: v.velocity,
                        },
                        ch,
                        k,
                        id,
                    )
            })
            .max_by(|a, b| a.age.total_cmp(&b.age))
        {
            v.held = false;
            v.lift = if lift.is_finite() {
                lift.clamp(0., 1.)
            } else {
                0.
            };
            if !self.pedal[ch as usize] {
                v.release()
            }
        }
    }
    pub fn control(&mut self, ch: usize, cc: usize, n: f32) {
        if ch >= 16 || !n.is_finite() {
            return;
        }
        let n = n.clamp(0., 1.);
        if cc == 120 || cc == 123 {
            self.keyboard.clear_channel(ch as i16);
            self.mono_stack.retain(|x| x.ch != ch as i16);
            self.last_key[ch] = None;
        }
        match cc {
            1 => self.expression[ch].wheel = Some(n),
            74 => self.expression[ch].slide = n,
            128 => self.expression[ch].pressure = n,
            129 => self.bend[ch] = 2. * n - 1.,
            64 => self.pedal[ch] = n >= 0.5,
            121 => {
                self.expression[ch] = Default::default();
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
                121 => {
                    v.pressure = None;
                    if !v.held {
                        v.release();
                    }
                }
                120 => v.active = false,
                123 => v.release(),
                64 if !self.pedal[ch] && !v.held => v.release(),
                _ => {}
            }
        }
    }
    pub fn render(&mut self, v: &Values, l: &mut [f32], r: &mut [f32]) {
        let rate = self.rate;
        let factor = self.decimator.prepare(rate, v.get(self.keys.oversampling));
        let mut offset = 0;
        while offset < l.len() {
            let (n, off, on) = self.keyboard.segment(
                v,
                self.rate,
                self.beats_per_second,
                (l.len() - offset).min(BLOCK / factor),
            );
            if let Some((ch, k)) = off {
                self.stop(v, ch, k, -2);
            }
            if let Some(event) = on {
                self.start(v, event.channel, event.key, event.id, event.velocity);
            }
            if factor == 1 {
                self.block(
                    v,
                    &mut l[offset..offset + n],
                    &mut r[offset..offset + n],
                    factor,
                );
            } else {
                let (mut left, mut right) = ([0.; BLOCK], [0.; BLOCK]);
                self.rate = rate * factor as f32;
                self.block(v, &mut left[..n * factor], &mut right[..n * factor], factor);
                self.rate = rate;
                l[offset..offset + n].copy_from_slice(&left[..n]);
                r[offset..offset + n].copy_from_slice(&right[..n]);
            }
            offset += n;
        }
    }
    fn block(&mut self, v: &Values, l: &mut [f32], r: &mut [f32], factor: usize) {
        self.random_output = [[0.5; 2]; 4];
        let mut direct = [[0.; 2]; BLOCK];
        let filters = crate::filters::Routing::new(&self.filters, v);
        let lfos = self
            .lfos
            .each_ref()
            .map(|l| l.reader(v, self.beats_per_second, self.rate));
        let time = self.clock;
        self.clock += l.len() as f64 / self.rate as f64;
        let osc_bus = self
            .osc
            .each_ref()
            .map(|s| filters.bus(v.get(s.c.destination)));
        let sample_bus = self
            .smp
            .each_ref()
            .map(|s| filters.bus(v.get(s.c.destination)));
        let keys = &self.keys;
        if v.get(keys.bypass) >= 0.5 {
            self.voices.fill(Voice::default());
            self.mono_stack.clear();
            self.last_key.fill(None);
            return;
        }
        // Macro destinations on envelopes and FX are in normalized space.
        // Apply them before the parameter's display curve, leaving saved values alone.
        for route in &mut self.block_controls {
            route.update(v);
        }
        let controls = &self.block_controls;
        let read = |i| macro_value(v, controls, i);
        let envelopes = keys.env.each_ref().map(|ids| Envelope::new(read, *ids));
        let mut base = [0.; AMOUNT];
        let mut banks: [Option<crate::soundfont::Controls>; 5] = from_fn(|_| None);
        let mut scan = [false; 5];
        let mut scan_sample = [false; 5];
        for sf in &self.soundfonts {
            let i = sf.index;
            let c = sf.controls(v);
            base[SF_LEVEL + i] = c.level;
            base[SF_POS + i] = c.position;
            scan[i] = c.position > 0.
                || self
                    .routes
                    .iter()
                    .any(|r| r.target == SF_POS + i && v.get(r.ids[1]) < 0.5);
            if c.enabled {
                banks[i] = Some(c);
            }
        }
        for i in 0..5 {
            base[OSC_PHASE + i] = v.get(self.osc[i].phase) - 0.5;
            base[SMP_POS + i] = v.get(self.smp[i].position);
            scan_sample[i] = base[SMP_POS + i] > 0.
                || self
                    .routes
                    .iter()
                    .any(|r| r.target == SMP_POS + i && v.get(r.ids[1]) < 0.5);
            base[i] = v.get(self.osc[i].c.level);
            base[5 + i] = v.get(self.smp[i].c.level);
        }
        for route in &mut self.routes {
            route.update(v)
        }
        let master = v.get(keys.volume);
        let amplitude = v.get(keys.amplitude);
        let mut master_mod = [[0.; 2]; BLOCK];
        let frame_count = l.len();
        // Synced master routes keep running during release tails even when
        // no voices are left. Voice-local routes override this below.
        for route in self
            .routes
            .iter()
            .filter(|r| r.target == MASTER && !r.muted)
        {
            if let Source::Lfo(i) = route.source {
                if lfos[i].synced() {
                    for (j, pair) in master_mod[..l.len()].iter_mut().enumerate() {
                        let t = time + j as f64 / self.rate as f64;
                        let signal = lfos[i].value(t, t.max(0.), None);
                        pair[0] += route.delta(signal[0], route.depth);
                        pair[1] += route.delta(signal[1], route.depth) * route.right;
                    }
                }
            }
        }
        let master_gain = |delta: f32| {
            let raw = (master + 7399.44 * delta).clamp(0., 7399.44);
            if raw <= 0. {
                0.
            } else {
                crate::legacy::db(raw.sqrt() - 80.)
            }
        };
        let static_gain = master_gain(0.);
        let last = self
            .voices
            .iter()
            .enumerate()
            .filter(|(_, v)| v.active)
            .min_by(|a, b| a.1.age.total_cmp(&b.1.age))
            .map(|(i, _)| i);
        // Shared random sources run once per frame, independent of polyphony.
        let random = self
            .random_ids
            .each_ref()
            .map(|id| id.read(v, self.beats_per_second));
        let mut synced = [[[0.; 2]; BLOCK]; 4];
        let mut used = [false; 4];
        for route in &self.routes {
            let Source::Rand(i) = route.source else {
                continue;
            };
            if route.muted || !random[i].shared || used[i] {
                continue;
            }
            used[i] = true;
            let params = random[i].for_note(last.map_or(60., |slot| self.voices[slot].key as f32));
            for (j, out) in synced[i][..l.len()].iter_mut().enumerate() {
                *out = self.synced_random[i].tick(
                    params,
                    time + j as f64 / self.rate as f64,
                    self.rate,
                    12345 + i as u32,
                );
            }
        }
        let mut osc_mod = [false; 5];
        let mut sample_mod = [false; 5];
        for route in self.routes.iter().filter(|r| !r.muted) {
            let dest = route.target;
            if (GLOBAL_PITCH..=FINE).contains(&dest) {
                osc_mod.fill(true);
                sample_mod.fill(true);
                break;
            }
            for (first, mask) in [(PITCH, &mut osc_mod), (SAMPLER_PITCH, &mut sample_mod)] {
                if (first..first + 5).contains(&dest) {
                    mask[dest - first] = true;
                }
            }
            if (OSC_TUNE..SAMPLER_PITCH).contains(&dest) {
                osc_mod[dest - OSC_TUNE] = true;
            }
            if (SAMPLER_TUNE..OSC_PHASE).contains(&dest) {
                sample_mod[dest - SAMPLER_TUNE] = true;
            }
        }
        let osc_tuning = self.osc.each_ref().map(|s| s.c.tuning(v, None));
        let sample_tuning = self.smp.each_ref().map(|s| {
            s.c.tuning(v, s.sample.root.filter(|_| v.get(s.auto_root) > 0.5))
        });
        let retune_sf = self.routes.iter().any(|r| {
            !r.muted
                && ((GLOBAL_PITCH..=FINE).contains(&r.target)
                    || (SF_PITCH..SF_TRIM).contains(&r.target))
        });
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
        for osc in &mut self.osc {
            let [kind, amount, pattern] = osc.morph.map(|i| v.get(i));
            osc.table.morph(kind as i32, amount, pattern as u32);
        }
        let mut sources = [15; 5];
        let warps: [_; 5] = from_fn(|i| {
            let [kind, amount, phase, osc, soundfont, extra] = self.osc[i].warp.map(|id| v.get(id));
            sources[i] = match kind as i32 {
                7 | 10 if (0.0..5.0).contains(&osc) && osc as usize != i => osc as usize,
                7 | 10 => usize::from(i == 0),
                8 | 11 => {
                    if i < 2 {
                        2
                    } else {
                        1
                    }
                }
                9 | 12 if extra >= 6. => 10 + (extra as usize - 6).min(4),
                9 | 12 if soundfont > 0.5 => 10,
                9 | 12 if extra >= 1. => 5 + (extra as usize - 1).min(4),
                9 | 12 => (osc as usize).clamp(5, 9),
                _ => 15,
            };
            self.osc[i].unison.warps(v, kind as i32, amount, phase)
        });
        // Oscillators may reference higher numbered sources. Break a cycle
        // deterministically with silence rather than feeding back stale audio.
        let mut order = [0; 5];
        let mut done = [false; 5];
        for slot in &mut order {
            let i = (0..5)
                .find(|&i| !done[i] && (sources[i] >= 5 || done[sources[i]]))
                .unwrap_or_else(|| done.iter().position(|&v| !v).unwrap());
            *slot = i;
            done[i] = true;
        }
        let osc_gains = self.osc.each_ref().map(|s| s.c.pan(v));
        let stacks = self
            .osc
            .each_ref()
            .map(|s| s.unison.prepare(v, v.get(s.frame)));
        let sample_gains = self.smp.each_ref().map(|s| s.c.pan(v));
        for (index, voice) in self.voices.iter_mut().enumerate().filter(|(_, x)| x.active) {
            let expr = self.expression[voice.channel as usize];
            let gliding = voice.age < voice.glide.start + voice.glide.duration;
            let start_key = voice.glide.pitch(voice.key, voice.age);
            let start_pitch = start_key
                + transpose
                + (self.bend[voice.channel as usize] + v.get(keys.wheel)) * v.get(keys.bend);
            for sf in &mut self.soundfonts {
                if let Some(c) = &banks[sf.index] {
                    sf.prepare(
                        index,
                        c,
                        start_pitch,
                        self.rate,
                        voice.release,
                        scan[sf.index],
                    );
                }
            }
            let random = random.map(|r| r.for_note(start_pitch));
            let lfos = lfos.map(|r| r.for_note(start_pitch));
            let velocity = 1. + (voice.velocity - 1.) * v.get(keys.velocity);
            let mut steps = stacks;
            let mut playback = self.smp.each_ref().map(|s| aurixon_dsp::PlayParams {
                step: 1.,
                output_rate: self.rate,
                repeat: v.get(s.repeat) > 0.5,
                bounce: v.get(s.bounce) > 0.5,
                formant: v.get(s.formant) > 0.5,
            });
            let mut last_pitch = [f32::NAN; 5];
            let mut last_sample = [f32::NAN; 5];
            let dynamic = gliding || osc_mod.contains(&true) || sample_mod.contains(&true);
            // Only routed destinations change between frames. Avoid filling
            // 112 stereo controls for every oversampled voice sample.
            let mut levels = base.map(|x| [x, x]);
            let mut pitch = start_pitch;
            for (frame, ((left, right), dry)) in
                l.iter_mut().zip(r.iter_mut()).zip(&mut direct).enumerate()
            {
                voice.envelope(&envelopes[0]);
                if !voice.active {
                    break;
                }
                for r in &self.routes {
                    if r.target < AMOUNT {
                        levels[r.target] = [base[r.target]; 2];
                    }
                }
                if gliding {
                    pitch = start_pitch + (voice.glide.pitch(voice.key, voice.age) - start_key);
                }
                let mut evaluated = [None; 6];
                let mut shaped = [None; 8];
                let mut stochastic = [None; 4];
                let mut amounts = [[0.; 2]; 64];
                for route in &self.routes {
                    let depth = amounts[route.row].map(|x| (route.depth + x).clamp(-1., 1.));
                    if route.muted || depth == [0.; 2] {
                        continue;
                    }
                    let signal = match route.source {
                        Source::Env(i) => {
                            [*evaluated[i].get_or_insert_with(|| envelopes[i].value(voice)); 2]
                        }
                        Source::Lfo(i) => *shaped[i].get_or_insert_with(|| {
                            lfos[i].tick(
                                time + frame as f64 / self.rate as f64,
                                voice.age,
                                voice.release,
                                &mut voice.smoothed[i],
                            )
                        }),
                        Source::Rand(i) => *stochastic[i].get_or_insert_with(|| {
                            if random[i].shared {
                                synced[i][frame]
                            } else {
                                voice.random_state[i].tick(
                                    random[i],
                                    voice.age,
                                    self.rate,
                                    voice.random.to_bits().wrapping_add(i as u32),
                                )
                            }
                        }),
                        Source::Macro(i) => [v.get(i); 2],
                        Source::Note => [(pitch / 127.).clamp(0., 1.); 2],
                        Source::Octave => [voice.key.rem_euclid(12) as f32 / 12.; 2],
                        Source::Velocity => [voice.velocity; 2],
                        Source::Lift => [voice.lift; 2],
                        Source::Pressure => [voice.pressure.unwrap_or(expr.pressure); 2],
                        Source::Slide => [expr.slide; 2],
                        Source::Wheel(i) => [expr.wheel.unwrap_or_else(|| v.get(i)); 2],
                        Source::Bend => {
                            [0.5 + 0.5
                                * (self.bend[voice.channel as usize] + v.get(keys.wheel))
                                    .clamp(-1., 1.); 2]
                        }
                        Source::Stereo => [1., 0.],
                        Source::Random => [voice.random; 2],
                    };
                    let left = route.delta(signal[0], depth[0]);
                    let right = if depth[0] == depth[1] && signal[0] == signal[1] {
                        left
                    } else {
                        route.delta(signal[1], depth[1])
                    } * route.right;
                    if route.target >= AMOUNT {
                        let pair = &mut amounts[route.target - AMOUNT];
                        pair[0] += 2. * left;
                        pair[1] += 2. * right;
                    } else {
                        let pair = &mut levels[route.target];
                        pair[0] += left;
                        pair[1] += right;
                    }
                }
                if Some(index) == last {
                    master_mod[frame] = levels[MASTER];
                    if frame + 1 == frame_count {
                        for (dst, value) in self.random_output.iter_mut().zip(stochastic) {
                            if let Some(x) = value {
                                *dst = x;
                            }
                        }
                    }
                }
                if dynamic || frame == 0 {
                    let key = pitch + 96. * levels[GLOBAL_PITCH][0] + 2. * levels[FINE][0];
                    for i in 0..5 {
                        if sample_gains[i].is_some() && (frame == 0 || gliding || sample_mod[i]) {
                            let t = &sample_tuning[i];
                            let delta = t.note(
                                key,
                                levels[SAMPLER_PITCH + i][0],
                                levels[SAMPLER_TUNE + i][0],
                            ) - t.root;
                            if delta != last_sample[i] {
                                playback[i].step = self.smp[i].sample.rate
                                    * (delta.clamp(-196., 196.) / 12.).exp2()
                                    / self.rate;
                                last_sample[i] = delta;
                            }
                        }
                        if osc_gains[i].is_some() && (frame == 0 || gliding || osc_mod[i]) {
                            let note = osc_tuning[i].note(
                                key,
                                levels[PITCH + i][0],
                                levels[OSC_TUNE + i][0],
                            );
                            if note != last_pitch[i] {
                                steps[i]
                                    .tune(crate::legacy::hz(note.clamp(-120., 210.)) / self.rate);
                                last_pitch[i] = note;
                            }
                        }
                    }
                }
                if (gliding || retune_sf) && frame % 8 == 0 {
                    let global = 96. * levels[GLOBAL_PITCH][0] + 2. * levels[FINE][0];
                    for sf in &mut self.soundfonts {
                        let i = sf.index;
                        if let Some(c) = &banks[i] {
                            sf.retune(
                                index,
                                c,
                                pitch + global,
                                self.rate,
                                levels[SF_PITCH + i][0],
                                levels[SF_TUNE + i][0],
                            );
                        }
                    }
                }
                let mut bus = [[0.; 2]; 7];
                let mut raw = [[0.; 2]; 16];
                for i in 0..5 {
                    if let Some(pan) = sample_gains[i] {
                        let gain = pan.at(levels[SMP_PAN + i]);
                        let pair = &mut bus[sample_bus[i]];
                        let params = playback[i];
                        let x = self.smp[i].sample.next_frame(
                            &mut voice.positions[i],
                            params,
                            scan_sample[i].then_some(levels[SMP_POS + i][0]),
                        );
                        raw[i + 5] = x;
                        pair[0] += x[0] * gain[0] * levels[5 + i][0].clamp(0., 1.).powi(2);
                        pair[1] += x[1] * gain[1] * levels[5 + i][1].clamp(0., 1.).powi(2);
                    }
                }
                for sf in &mut self.soundfonts {
                    let i = sf.index;
                    if let Some(c) = &banks[i] {
                        let x = sf.next(
                            index,
                            c,
                            voice.age as f32,
                            voice.release,
                            scan[i].then_some(levels[SF_POS + i][0]),
                            levels[SF_PAN + i],
                            levels[SF_TRIM + i],
                            self.rate,
                        );
                        raw[i + 10] = x;
                        let pair = &mut bus[filters.bus(c.destination)];
                        for ch in 0..2 {
                            pair[ch] += x[ch] * levels[SF_LEVEL + i][ch].clamp(0., 1.).powi(2);
                        }
                    }
                }
                for i in order {
                    if let Some(pan) = osc_gains[i] {
                        let gain = pan.at(levels[OSC_PAN + i]);
                        let pair = &mut bus[osc_bus[i]];
                        let x = steps[i].next(
                            &mut self.osc[i].table,
                            &mut voice.phases[i],
                            256. * levels[FRAME + i][0],
                            levels[OSC_PHASE + i],
                            &warps[i],
                            raw[sources[i]],
                        );
                        raw[i] = x;
                        pair[0] += x[0] * gain[0] * levels[i][0].clamp(0., 1.).powi(2);
                        pair[1] += x[1] * gain[1] * levels[i][1].clamp(0., 1.).powi(2);
                    }
                }
                // 3.x squares the entire voice control before the effect chain.
                let amp = (voice.level * velocity * amplitude).powi(2);
                filters.run(
                    &mut bus,
                    &mut voice.filters,
                    crate::filters::Modulation {
                        cutoff: &levels[CUTOFF..PITCH],
                        mix: &levels[FILTER_MIX..FILTER_RESONANCE],
                        resonance: &levels[FILTER_RESONANCE..FILTER_DRIVE],
                        drive: &levels[FILTER_DRIVE..FILTER_BLEND],
                        blend: &levels[FILTER_BLEND..FILTER_TRACK],
                        track: &levels[FILTER_TRACK..AMOUNT],
                    },
                    pitch,
                    self.rate,
                );
                let pair = bus[0];
                let bypass = bus[1];
                dry[0] += bypass[0] * amp;
                dry[1] += bypass[1] * amp;
                *left += pair[0] * amp;
                *right += pair[1] * amp;
                voice.age += 1. / self.rate as f64;
            }
        }
        self.rack
            .render(read, l, r, self.rate, self.beats_per_second);
        for ((x, y), d) in l.iter_mut().zip(r.iter_mut()).zip(&direct) {
            *x += d[0];
            *y += d[1];
        }
        self.decimator.reduce(l, r);
        let n = l.len() / factor;
        for ((left, right), modulation) in l[..n]
            .iter_mut()
            .zip(&mut r[..n])
            .zip(master_mod.into_iter().step_by(factor))
        {
            let volume = if modulation == [0.; 2] {
                [static_gain; 2]
            } else if modulation[0] == modulation[1] {
                [master_gain(modulation[0]); 2]
            } else {
                modulation.map(master_gain)
            };
            let (x, y) = (*left, *right);
            *left = ((x * main + y * cross) * volume[0]).clamp(-2.1, 2.1);
            *right = ((y * main + x * inverse) * volume[1]).clamp(-2.1, 2.1);
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn mono_legato_resumes_the_previous_id_without_resetting_envelopes() {
        let v = Values::default();
        v.restore(&serde_json::json!({"polyphony":1,"legato":1,"portamento_time":-2,"portamento_slope":0,"oversampling":0}));
        let mut e = Engine::default();
        e.rate = 48000.;
        e.note_on(&v, 0, 60, 101, 0.8);
        e.render(&v, &mut [0.; 128], &mut [0.; 128]);
        let age = e.voices[0].age;
        let phases = e.voices[0].phases;
        e.note_on(&v, 0, 72, 102, 0.9);
        let x = &e.voices[0];
        assert_eq!(x.phases, phases);
        assert_eq!(x.age, age);
        assert_eq!(x.glide.pitch(x.key, age), 60.);
        assert_eq!(x.glide.pitch(x.key, age + 0.125), 66.);
        e.render(&v, &mut [0.; 1200], &mut [0.; 1200]);
        let old = e.voices[0].glide.pitch(72, e.voices[0].age);
        assert!((old - 61.2).abs() < 0.001);
        e.release_key(&v, 0, -1, 102, 0.55);
        let x = &e.voices[0];
        assert_eq!((x.id, x.key, x.held), (101, 60, true));
        assert_eq!(x.glide.pitch(60, x.age), old);
        e.note_off(&v, 0, 60, 101);
        assert!(e.voices[0].release.is_some());
        assert!(e.mono_stack.is_empty());
    }
    #[test]
    fn mono_retrigger_ignores_released_keys_and_glides_only_when_forced() {
        let v = Values::default();
        v.restore(&serde_json::json!({"polyphony":1,"legato":0,"portamento_time":-1,"portamento_scale":1}));
        let mut e = Engine::default();
        e.note_on(&v, 0, 60, 1, 1.);
        e.render(&v, &mut [0.; 128], &mut [0.; 128]);
        e.note_on(&v, 0, 66, 2, 0.9);
        assert_eq!(e.voices[0].age, 0.);
        assert_eq!(e.voices[0].glide.duration, 0.25);
        e.note_off(&v, 0, 60, 1);
        e.note_off(&v, 0, 66, 2);
        e.note_on(&v, 0, 72, 3, 1.);
        assert_eq!(e.voices[0].glide.duration, 0.);
        e.note_off(&v, 0, 72, 3);
        v.set(key("portamento_force"), 1.);
        e.note_on(&v, 0, 60, 4, 1.);
        assert_eq!(e.voices[0].glide.duration, 0.5);
        e.control(0, 123, 0.);
        assert!(e.mono_stack.is_empty());
        e.note_on(&v, 0, 48, 5, 1.);
        assert_eq!(e.voices[0].glide.duration, 0.);
    }
    #[test]
    fn rand_source_selects_both_lanes_and_survives_a_block_split() {
        let doc = serde_json::json!({"oversampling":0,"osc_1_level":0,"osc_1_on":1,"osc_1_destination":4,
            "random_4_style":1, "random_4_sync_type":1,"random_4_stereo":1,
            "modulations":[{"source":"random_4","destination":"osc_1_level"}],"modulation_1_amount":1});
        let v = Values::default();
        v.restore(&doc);
        let mut e = Engine::from_settings(&doc);
        e.note_on(&v, 0, 60, 1, 1.);
        let mut l = [0.; 512];
        let mut r = [0.; 512];
        e.render(&v, &mut l, &mut r);
        let output = e.random_output[3];
        assert_ne!(output[0], output[1]);
        assert_ne!(l, r);
        // Match the host's fresh output buffers for each additive 1x render.
        l.fill(0.);
        r.fill(0.);
        e.render(&v, &mut l[..31], &mut r[..31]);
        assert_eq!(e.random_output[3], output);
        l.fill(0.);
        r.fill(0.);
        v.set(key("modulation_1_bypass"), 1.);
        e.render(&v, &mut l, &mut r);
        assert!(l.into_iter().chain(r).all(|x| x == 0.));
    }
    #[test]
    fn expression_tracks_key_channel_and_release() {
        let routes: Vec<_> = EXPRESSIONS
            .iter()
            .map(|name| serde_json::json!({"source":name,"destination":"osc_1_level"}))
            .collect();
        let doc = serde_json::json!({"modulations":routes});
        let mut e = Engine::from_settings(&doc);
        assert_eq!(e.routes.len(), EXPRESSIONS.len());
        let v = Values::default();
        e.note_on(&v, 1, 60, 10, 0.25);
        e.note_on(&v, 1, 64, 11, 0.75);
        e.control(1, 1, 0.4);
        e.control(1, 74, 0.33);
        e.control(1, 128, 0.1);
        e.key_pressure(1, 60, 10, 0.8);
        e.release_key(&v, 1, -1, 11, 0.9);
        let first = e.voices.iter().find(|x| x.id == 10).unwrap();
        let second = e.voices.iter().find(|x| x.id == 11).unwrap();
        assert_eq!(first.pressure, Some(0.8));
        assert!(second.pressure.is_none());
        assert_eq!(second.lift, 0.9);
        assert_ne!(first.random, second.random);
        assert_eq!(e.expression[1].wheel, Some(0.4));
        assert_eq!(e.expression[1].slide, 0.33);
        assert_eq!(e.expression[0].pressure, 0.);
        e.control(1, 121, 0.);
        assert!(e.expression[1].wheel.is_none());
        assert!(e.voices.iter().all(|voice| voice.pressure.is_none()));
    }
    #[test]
    fn modulation_from_pressure_is_audible_only_on_addressed_channel() {
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_level":0,"osc_1_destination":4,
          "modulation_1_amount":1,"modulations":[{"source":"aftertouch","destination":"osc_1_level"}]});
        let v = Values::default();
        v.restore(&doc);
        let mut e = Engine::from_settings(&doc);
        e.note_on(&v, 3, 60, 9, 1.);
        let mut peak = |ch| {
            e.control(ch, 128, 0.75);
            let mut l = [0.; 512];
            let mut r = l;
            e.render(&v, &mut l, &mut r);
            l.into_iter().map(f32::abs).fold(0., f32::max)
        };
        assert_eq!(peak(2), 0.);
        assert!(peak(3) > 0.01);
    }
    #[test]
    fn stereo_pan_routes_clear_and_respect_hard_pan() {
        let v = Values::default();
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_pan":-1,"osc_1_destination":4,"osc_1_level":0.8,
        "macro_control_1":1,"modulation_1_amount":1,"modulations":[{"source":"macro_control_1","destination":"osc_1_pan"}]});
        v.restore(&doc);
        let mut e = Engine::from_settings(&doc);
        e.note_on(&v, 0, 60, 0, 1.);
        let mut peaks = || {
            let mut l = [0.; 512];
            let mut r = l;
            e.render(&v, &mut l, &mut r);
            [l, r].map(|x| x.into_iter().map(f32::abs).fold(0., f32::max))
        };
        let [l, r] = peaks();
        assert!(l < 0.00001 && r > 0.01, "{l} {r}");
        v.set(key("modulation_1_bypass"), 1.);
        let [l, r] = peaks();
        assert!(r < 0.00001 && l > 0.01, "{l} {r}");
        assert_eq!(v.get(key("osc_1_pan")), -1.);
    }
    #[test]
    fn destinations_are_unique_and_registered() {
        for (i, name) in TARGETS.iter().enumerate() {
            assert!(!TARGETS[..i].contains(name), "{name}");
            assert!(crate::params::named(name).is_some(), "{name}");
        }
        for (start, name) in [
            (OSC_PAN, "osc_5_pan"),
            (SMP_PAN, "sample_5_pan"),
            (SF_PAN, "soundfont_5_pan"),
            (SF_PITCH, "soundfont_5_transpose"),
            (SF_TUNE, "soundfont_5_tune"),
            (SF_TRIM, "soundfont_5_trim"),
        ] {
            assert_eq!(TARGETS[start + 4], name);
        }
    }
    #[test]
    fn modulation_targets_all_source_slots() {
        let doc = serde_json::json!({"modulations":[{"source":"lfo_1","destination":"sample_position"},{"source":"lfo_2","destination":"sample_5_position"},{"source":"env_2","destination":"osc_5_wave_frame"}]});
        let routes = Route::load(&doc, false);
        for target in [SMP_POS, SMP_POS + 4, FRAME + 4] {
            assert!(routes.iter().any(|r| r.target == target));
        }
    }
    #[test]
    fn macro_controls_shape_envelopes_and_effects_without_changing_saved_values() {
        let doc = serde_json::json!({"macro_control_1":0.5,"env_2_attack":0.0,"reverb_decay_time":0.0,
        "modulation_1_amount":0.5,"modulation_2_amount":0.25,
        "modulations":[{"source":"macro_control_1","destination":"env_2_attack"},{"source":"macro_control_1","destination":"reverb_decay_time"}]});
        let v = Values::default();
        v.restore(&doc);
        let mut routes = Route::load(&doc, true);
        for r in &mut routes {
            r.update(&v)
        }
        let a = key("env_2_attack");
        assert!((macro_value(&v, &routes, a) - 0.594605).abs() < 1e-4);
        assert!((macro_value(&v, &routes, key("reverb_decay_time")) - 1.5).abs() < 1e-4);
        assert_eq!(v.get(a), 0.);
    }
    #[test]
    fn oversampled_modulation_releases_and_keeps_host_time() {
        for mode in 1..=3 {
            let doc = serde_json::json!({"oversampling":mode,"osc_1_on":1,"osc_1_level":0,"env_2_sustain":1,
            "modulation_3_amount":1,"modulations":[{},{},{"source":"env_2","destination":"osc_1_level"}]});
            let v = Values::default();
            v.restore(&doc);
            let mut e = Engine::from_settings(&doc);
            e.rate = 48000.;
            e.note_on(&v, 0, 60, 1, 1.);
            let mut l = [0.; 1025];
            let mut r = l;
            e.render(&v, &mut l, &mut r);
            assert!(l.iter().any(|x| x.abs() > 0.01));
            v.set(key("modulation_3_bypass"), 1.);
            e.render(&v, &mut l, &mut r);
            assert!(l[768..].iter().chain(&r[768..]).all(|x| x.abs() < 1e-6));
            assert_eq!(e.rate, 48000.);
            assert!((e.clock - 2050. / 48000.).abs() < 1e-9);
            e.reset();
            e.render(&v, &mut l, &mut r);
            assert!(l.iter().chain(&r).all(|&x| x == 0.));
        }
    }
    #[test]
    fn matrix_levels_obey_bypass_and_bipolar() {
        // Check modulation at the source, before the halfband filter's tail.
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_level":0,"env_2_sustain":1,"modulation_3_amount":1,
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
                    engine.note_off(&v, 0, 60, 1)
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
    fn pitch_envelope_is_independent_of_host_block_boundaries() {
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_destination":4,
            "osc_1_unison_voices":1,"osc_1_random_phase":0,"osc_1_phase":0.5,
            "env_1_attack":0,"env_2_attack":0,"env_2_hold":0,"env_2_decay":0.25,
            "env_2_decay_power":-2,"env_2_sustain":0,"modulation_1_amount":0.31,
            "modulations":[{"source":"env_2","destination":"osc_1_transpose"}]});
        let v = Values::default();
        v.restore(&doc);
        let render = |stride| {
            let mut e = Engine::from_settings(&doc);
            e.note_on(&v, 0, 60, 1, 1.);
            let mut l = [0.; 256];
            let mut r = l;
            for (a, b) in l.chunks_mut(stride).zip(r.chunks_mut(stride)) {
                e.render(&v, a, b);
            }
            l
        };
        let reference = render(256);
        assert!(reference.iter().any(|x| x.abs() > 0.01));
        for stride in [1, 7, 31, 67] {
            let test = render(stride);
            assert!(
                reference
                    .iter()
                    .zip(test)
                    .all(|(x, y)| (x - y).abs() < 1e-5),
                "block {stride}"
            );
        }
        v.set(key("modulation_1_bypass"), 1.);
        assert!(reference
            .iter()
            .zip(render(256))
            .any(|(x, y)| (x - y).abs() > 0.01));
    }
    #[test]
    fn phase_modulation_reads_each_channel_without_retuning() {
        // Check modulation at the source, before the halfband filter's tail.
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_random_phase":0,"osc_1_phase":0.5,
            "osc_1_unison_voices":1,"osc_1_destination":4,"env_1_attack":0,
            "macro_control_1":1,"modulation_1_amount":0.25,"modulation_1_stereo":1,
            "modulations":[{"source":"macro_control_1","destination":"osc_1_phase"}]});
        let v = Values::default();
        v.restore(&doc);
        let mut engine = Engine::from_settings(&doc);
        engine.note_on(&v, 0, 60, 0, 1.);
        let mut l = [0.; 256];
        let mut r = l;
        engine.render(&v, &mut l, &mut r);
        assert!(l.iter().zip(r).any(|(a, b)| (a - b).abs() > 0.0001));
        v.set(key("macro_control_1"), 0.);
        // Render accumulates into the output buffers cleared by the host adapter.
        l.fill(0.);
        r.fill(0.);
        engine.render(&v, &mut l, &mut r);
        assert!(l.iter().any(|x| x.abs() > 0.0001));
        assert!(l.iter().zip(r).all(|(a, b)| (a - b).abs() < 0.00001));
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
    fn voice_amplitude_precedes_the_rack_and_uses_the_squared_curve() {
        let peak = |level: f32| {
            let doc = serde_json::json!({"voice_amplitude":level,"osc_1_on":1,"osc_1_level":0.2,"env_1_attack":0.,"beats_per_minute":2.45});
            let v = Values::default();
            v.restore(&doc);
            let mut engine = Engine::from_settings(&doc);
            engine.preset_tempo(&v);
            assert!((engine.beats_per_second - 2.45).abs() < 1e-5);
            engine.note_on(&v, 0, 60, 1, 1.);
            let mut left = [0.; 512];
            engine.render(&v, &mut left, &mut [0.; 512]);
            left.into_iter().map(f32::abs).fold(0., f32::max)
        };
        let full = peak(1.);
        assert!(full > 0. && (peak(0.5) / full - 0.25).abs() < 0.0001);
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
            audio.note_off(&v, ch, 60, ch as i32)
        }
        assert!(audio.voices[0].release.is_some());
        assert!(audio.voices[1].release.is_none());
        audio.control(1, 64, 0.);
        assert!(audio.voices[1].release.is_some());
    }

    #[test]
    fn nested_amount_and_sync_follow_transport() {
        // Check modulation at the source, before the halfband filter's tail.
        let doc = serde_json::json!({"oversampling":0,"osc_1_on":1,"osc_1_level":0,"env_2_sustain":1,"env_2_attack":0,
            "lfo_1_sync_type":1, "lfo_1_sync":1,"lfo_1_tempo":8,"lfo_1_phase":0,"lfo_1_delay_time":0,"lfo_1_fade_time":0,
            "lfos":[{"points":[0,1,0.5,1,0.5,0,1,0],"powers":[0,0,0,0]}],
            "modulation_1_amount":0,"modulation_2_amount":0.5,
            "modulations":[{"source":"env_2","destination":"osc_1_level"},{"source":"lfo_1","destination":"modulation_1_amount"}]});
        let v = Values::default();
        v.restore(&doc);
        let mut engine = Engine::from_settings(&doc);
        engine.note_on(&v, 0, 60, 0, 1.);
        let mut read = |beat| {
            engine.set_beat(beat);
            let mut l = [0.; 512];
            let mut r = l;
            engine.render(&v, &mut l, &mut r);
            l.iter().map(|s| s.abs()).fold(0., f32::max)
        };
        assert_eq!(read(2.), 0.);
        assert!(read(1.6) > 0.01);
        v.set(key("modulation_2_bypass"), 1.);
        assert_eq!(read(1.6), 0.);
    }
    #[test]
    fn voice_filters_can_chain_without_feeding_direct_out() {
        let render = |dest, link, on| {
            let doc = serde_json::json!({"osc_1_destination":dest,"osc_1_on":1,"osc_1_random_phase":0,
                "filter_1_on":on,"filter_1_cutoff":96,"filter_1_resonance":0,
                "filter_2_on":1,"filter_2_cutoff":8,"filter_2_resonance":0,"filter_2_filter_input":link});
            let v = Values::default();
            v.restore(&doc);
            let mut engine = Engine::from_settings(&doc);
            engine.note_on(&v, 0, 72, 0, 1.);
            let mut l = [0.; 1024];
            let mut r = l;
            engine.render(&v, &mut l, &mut r);
            l.iter().map(|s| s * s).sum::<f32>()
        };
        assert!(render(0, 1, 1) < 0.05 * render(0, 0, 1));
        assert_eq!(render(4, 1, 1), render(4, 0, 0));
    }

    #[test]
    fn overlapping_chords_keep_shared_notes_until_last_key_up() {
        let v = Values::default();
        v.set(key("chord_1_on"), 1.);
        let mut engine = Engine::default();
        engine.note_on(&v, 0, 60, 21, 1.);
        engine.note_on(&v, 0, 64, 22, 1.);
        let held = |e: &Engine| {
            e.voices
                .iter()
                .filter(|x| x.held)
                .map(|x| x.key)
                .collect::<Vec<_>>()
        };
        assert_eq!(held(&engine), vec![60, 64, 67, 68, 71]);
        v.set(key("chord_1_on"), 0.);
        engine.note_off(&v, 0, 60, 21);
        assert_eq!(held(&engine), vec![64, 68, 71]);
        engine.note_off(&v, 0, 64, 22);
        assert!(held(&engine).is_empty());
    }
    #[test]
    fn arp_gate_has_sample_boundaries_across_irregular_blocks() {
        let v = Values::default();
        v.set(key("arp_1_on"), 1.);
        let mut engine = Engine::default();
        engine.rate = 48000.;
        engine.note_on(&v, 0, 60, 1, 1.);
        let mut process = |n: usize, release: bool| {
            if release {
                engine.note_off(&v, 0, 60, 1);
            }
            engine.render(&v, &mut vec![0.; n], &mut vec![0.; n]);
            engine.voices.iter().find(|v| v.held).map(|v| v.key)
        };
        assert_eq!(process(3000, false), Some(60));
        assert_eq!(process(1, false), None);
        assert_eq!(process(3000, false), Some(64));
        assert_eq!(process(1, true), None);
    }
    #[test]
    fn scale_ownership_survives_parameter_changes() {
        let v = Values::default();
        v.set(key("scale_1_on"), 1.);
        let mut engine = Engine::default();
        engine.note_on(&v, 1, 61, 987, 1.);
        assert_eq!(engine.voices[0].key, 60);
        v.set(key("scale_1_root"), 1.);
        engine.note_off(&v, 1, 61, 987);
        assert!(!engine.voices[0].held);
    }
}
