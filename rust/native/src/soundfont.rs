// SPDX-License-Identifier: GPL-3.0-or-later
//! SoundFont assets are loaded during state restoration. Voices keep only
//! bounded indices and cursors. There is no filesystem access in the mixer.
mod sf2;
mod sfz;
use crate::{
    legacy::{db, hz},
    params::{key, Values},
    unison,
};
use serde_json::Value;
use std::{array::from_fn, collections::HashMap, path::PathBuf, sync::Arc};

enum Pcm {
    Mono { bytes: Vec<u8>, base: usize },
    Stereo(Vec<[f32; 2]>),
}
impl Pcm {
    fn frame(&self, n: usize) -> [f32; 2] {
        match self {
            Self::Stereo(v) => v[n],
            Self::Mono { bytes, base } => {
                let i = base + 2 * n;
                [i16::from_le_bytes([bytes[i], bytes[i + 1]]) as f32 / 32768.; 2]
            }
        }
    }
}
#[derive(Clone)]
struct Region {
    pcm: usize,
    start: usize,
    end: usize,
    lo: i32,
    hi: i32,
    lv: i32,
    hv: i32,
    rate: f32,
    root: f32,
    transpose: f32,
    tracking: f32,
    pan: f32,
    gain: f32,
    vel: f32,
    env: [f32; 6],
    loops: Option<(usize, usize, bool)>,
    release: bool,
    one: bool,
}
impl Default for Region {
    fn default() -> Self {
        Self {
            pcm: 0,
            start: 0,
            end: 0,
            lo: 0,
            hi: 127,
            lv: 0,
            hv: 127,
            rate: 44100.,
            root: 60.,
            transpose: 0.,
            tracking: 1.,
            pan: 0.,
            gain: 1.,
            vel: 1.,
            env: [0., 0., 0., 0., 1., 0.002],
            loops: None,
            release: false,
            one: false,
        }
    }
}
impl Region {
    fn set_loop(&mut self, a: usize, b: usize, sustain: bool) {
        if a >= self.start && b <= self.end && b.saturating_sub(a) > 1 {
            self.loops = Some((a, b, sustain))
        }
    }
    fn envelope(&self, t: f32) -> f32 {
        let [delay, attack, hold, decay, sustain, _] = self.env;
        let t = t - delay;
        if t < 0. {
            return 0.;
        }
        if t < attack {
            return t / attack;
        }
        let t = t - attack - hold;
        if t <= 0. {
            1.
        } else if t < decay {
            1. + (sustain - 1.) * t / decay
        } else {
            sustain
        }
    }
}
struct Program {
    _name: String,
    regions: Vec<Region>,
    auto: f32,
}
impl Program {
    fn new(name: String) -> Self {
        Self {
            _name: name,
            regions: vec![],
            auto: 1.,
        }
    }
    fn analyze(&mut self, data: &[Pcm]) {
        let mut levels = Vec::new();
        let mut peak = 0f32;
        for r in &self.regions {
            let mut sum = 0.;
            for j in 0..256 {
                let pair = data[r.pcm].frame(r.start + ((r.end - r.start - 1) * j) / 256);
                for x in pair {
                    let y = x * r.gain;
                    peak = peak.max(y.abs());
                    sum += y * y;
                }
            }
            let rms = (sum / 512.).sqrt();
            if rms > 0.0001 {
                levels.push(rms);
            }
        }
        if !levels.is_empty() {
            let half = levels.len() / 2;
            let mid = *levels.select_nth_unstable_by(half, f32::total_cmp).1;
            self.auto = (0.125 / mid).min(0.9 / peak).clamp(0.125, 8.);
        }
    }
}
struct Bank {
    data: Vec<Pcm>,
    programs: Vec<Program>,
}
fn path(doc: &Value) -> Option<PathBuf> {
    let p = PathBuf::from(doc["path"].as_str()?);
    if doc["library"].as_bool() == Some(true) {
        if !p
            .components()
            .all(|x| matches!(x, std::path::Component::Normal(_)))
        {
            return None;
        }
        let home = crate::library::root()?;
        Some(home.join("User/Soundfonts").join(p))
    } else if p.is_absolute() && !p.to_string_lossy().replace('\\', "/").starts_with("//") {
        Some(p)
    } else {
        None
    }
}
fn load(file: PathBuf) -> Option<Bank> {
    let m = file.metadata().ok()?;
    if !m.is_file() || m.len() > 512 * 1024 * 1024 {
        return None;
    }
    let mut bank = match file.extension()?.to_str()?.to_ascii_lowercase().as_str() {
        "sf2" => sf2::read(&file)?,
        "sfz" => sfz::read(&file)?,
        _ => return None,
    };
    for p in &mut bank.programs {
        p.analyze(&bank.data);
    }
    if bank.programs.is_empty() {
        None
    } else {
        Some(bank)
    }
}
const LAYERS: usize = 64;
#[derive(Default, Clone, Copy)]
struct Layer {
    region: usize,
    pos: f64,
    direction: f64,
    gain: [f32; 2],
    step: f64,
    at_release: f32,
    phase: f64,
    grains: [f64; 2],
    inc: [f64; 2],
    granular: bool,
    started: f32,
    ended: bool,
}
#[derive(Clone)]
pub struct Note {
    layers: [Layer; LAYERS],
    len: usize,
    program: usize,
    vel: i32,
    key: i32,
    released: bool,
}
impl Default for Note {
    fn default() -> Self {
        Self {
            layers: [Layer::default(); LAYERS],
            len: 0,
            program: 0,
            vel: 0,
            key: 0,
            released: false,
        }
    }
}
pub struct Slot {
    bank: Arc<Bank>,
    pub index: usize,
    position_id: usize,
    ids: [usize; 16],
    pub notes: Vec<Note>,
    seed: u32,
}
pub struct Controls {
    pub destination: f32,
    pub enabled: bool,
    pub level: f32,
    pub position: f32,
    track: bool,
    key: i32,
    program: usize,
    transpose: f32,
    tune: f32,
    snap: u32,
    pan: crate::engine::Pan,
    trim: f32,
    auto_gain: f32,
    static_gain: f32,
    repeat: bool,
    bounce: bool,
    random: bool,
    formant: bool,
}
impl Slot {
    pub fn has_program(&self, p: usize) -> bool {
        self.bank
            .programs
            .get(p)
            .is_some_and(|p| !p.regions.is_empty())
    }

    pub fn load_all(doc: &Value) -> Vec<Self> {
        let mut cache = HashMap::new();
        (0..5)
            .filter_map(|i| {
                let sf = if i == 0 {
                    &doc["soundfont"]
                } else {
                    &doc["additional_soundfonts"][i - 1]
                };
                let file = path(sf)?;
                let bank = cache
                    .entry(file.clone())
                    .or_insert_with(|| load(file).map(Arc::new))
                    .clone()?;
                let prefix = if i == 0 {
                    "soundfont".into()
                } else {
                    format!("soundfont_{}", i + 1)
                };
                Some(Self {
                    index: i,
                    position_id: key(&format!("{prefix}_position")),
                    bank,
                    seed: 1,
                    notes: vec![Note::default(); 64],
                    ids: [
                        "on",
                        "program",
                        "destination",
                        "level",
                        "pan",
                        "trim",
                        "auto_level",
                        "transpose",
                        "tune",
                        "transpose_quantize",
                        "fixed_key",
                        "keytrack",
                        "random_phase",
                        "loop",
                        "bounce",
                        "formant",
                    ]
                    .map(|s| key(&format!("{prefix}_{s}"))),
                })
            })
            .collect()
    }
    pub fn controls(&self, v: &Values) -> Controls {
        let [on, p, destination, level, pan, trim, auto, transpose, tune, snap, fixed, track, random, repeat, bounce, formant] =
            self.ids.map(|j| v.get(j));
        let program = (p as usize).min(self.bank.programs.len() - 1);
        let auto_gain = if auto >= 0.5 {
            self.bank.programs[program].auto
        } else {
            1.
        };
        Controls {
            enabled: on >= 0.5,
            program,
            destination,
            level,
            position: v.get(self.position_id),
            track: track >= 0.5,
            key: fixed as i32,
            transpose,
            tune,
            snap: snap as u32,
            pan: crate::engine::Pan::new(pan),
            trim,
            auto_gain,
            static_gain: auto_gain * db(trim),
            random: random >= 0.5,
            repeat: repeat >= 0.5,
            bounce: bounce >= 0.5,
            formant: fixed >= 0. && formant >= 0.5,
        }
    }
    pub fn start(&mut self, v: &Values, index: usize, k: i16, velocity: f32) {
        let c = self.controls(v);
        let n = &mut self.notes[index];
        n.program = c.program;
        n.len = 0;
        n.released = false;
        n.vel = (velocity * 127.).round().clamp(1., 127.) as i32;
        n.key = if c.key >= 0 { c.key } else { k as i32 };
        if c.enabled {
            self.add(index, &c, 0., false);
        }
    }
    fn add(&mut self, index: usize, c: &Controls, t: f32, release: bool) {
        let n = &mut self.notes[index];
        for (j, r) in self.bank.programs[n.program].regions.iter().enumerate() {
            if n.len == LAYERS {
                break;
            }
            if r.release != release || n.key < r.lo || n.key > r.hi || n.vel < r.lv || n.vel > r.hv
            {
                continue;
            }
            let vol = r.gain * (n.vel as f32 / 127.).powf(2. * r.vel);
            let mut pos = r.start as f64;
            if c.random && !release {
                self.seed = self.seed.wrapping_mul(1664525).wrapping_add(1013904223);
                pos += (r.loops.map_or(r.end, |x| x.1) - r.start - 1) as f64
                    * (self.seed as f64 / 4294967296.);
            }
            n.layers[n.len] = Layer {
                region: j,
                pos,
                direction: 1.,
                started: t,
                gain: [vol * (1. - r.pan).sqrt(), vol * (1. + r.pan).sqrt()],
                ..Default::default()
            };
            n.len += 1;
        }
    }
    pub fn prepare(
        &mut self,
        index: usize,
        c: &Controls,
        pitch: f32,
        rate: f32,
        release: Option<f64>,
        scan: bool,
    ) {
        if self.notes[index].program != c.program {
            self.notes[index].len = 0;
            return;
        }
        if let Some(t) = release {
            let n = &mut self.notes[index];
            if !n.released {
                n.released = true;
                for l in &mut n.layers[..n.len] {
                    let r = &self.bank.programs[n.program].regions[l.region];
                    l.at_release = if scan { 1. } else { r.envelope(t as f32) };
                }
                self.add(index, c, t as f32, true);
            }
        }
        self.retune(index, c, pitch, rate, 0., 0.);
    }
    // Recalculate phase increments only. A bend must never reselect a
    // region, restart a grain or advance the note's release state.
    pub fn retune(
        &mut self,
        index: usize,
        c: &Controls,
        pitch: f32,
        rate: f32,
        transpose: f32,
        tune: f32,
    ) {
        let n = &mut self.notes[index];
        let key = if c.key >= 0 && !c.track {
            c.key as f32
        } else {
            pitch
        };
        let pitch = unison::snap(
            key,
            (c.transpose + transpose * 96.).clamp(-48., 48.),
            c.snap,
        ) + (c.tune + tune * 2.).clamp(-1., 1.);
        for l in &mut n.layers[..n.len] {
            let r = &self.bank.programs[n.program].regions[l.region];
            l.step = (r.rate / rate
                * ((((pitch - r.root) * r.tracking + r.transpose).clamp(-120., 120.)) / 12.).exp2())
                as f64;
        }
    }
    pub fn next(
        &mut self,
        index: usize,
        c: &Controls,
        t: f32,
        release: Option<f64>,
        scan: Option<f32>,
        pan: [f32; 2],
        trim: [f32; 2],
        rate: f32,
    ) -> [f32; 2] {
        let n = &mut self.notes[index];
        if n.len == 0 {
            return [0.; 2];
        }
        let p = &self.bank.programs[n.program];
        let gains = c.pan.at(pan);
        let mut out = [0.; 2];
        for l in &mut n.layers[..n.len] {
            if l.ended {
                continue;
            }
            let r = &p.regions[l.region];
            let data = &self.bank.data[r.pcm];
            let mapped = r.loops.filter(|q| !q.2 || !n.released);
            let (a, b, _) = mapped.unwrap_or((r.start, r.end, false));
            let repeat = mapped.is_some() || c.repeat || c.bounce;
            let read = |pos: f64, wrap: bool| {
                let pos = pos.clamp(r.start as f64, (r.end - 1) as f64);
                let i = pos as usize;
                let next = if wrap && i + 1 == b {
                    a
                } else {
                    (i + 1).min(r.end - 1)
                };
                let x = data.frame(i);
                let y = data.frame(next);
                from_fn::<_, 2, _>(|ch| x[ch] + (y[ch] - x[ch]) * pos.fract() as f32)
            };
            let scan = scan.filter(|_| !r.release);
            let amp =
                if let Some(off) = release.filter(|_| !r.release && (!r.one || scan.is_some())) {
                    l.at_release * (1. - (t - off as f32) / r.env[5]).max(0.)
                } else if scan.is_some() {
                    1.
                } else {
                    r.envelope(t - l.started)
                };
            if let Some(x) = scan {
                let target = r.start as f64 + (r.end - r.start - 1) as f64 * x.clamp(0., 1.) as f64;
                if l.granular && target != l.pos {
                    l.direction = (target - l.pos).signum();
                }
                l.pos = target;
            }
            let audio = if c.formant || scan.is_some() {
                let step = if c.formant {
                    (r.rate / rate) as f64
                } else {
                    l.step
                };
                let period = (r.rate / hz(r.root)).clamp(8., 4096.) as f64;
                let speed = if c.formant {
                    l.step / period
                } else {
                    1. / (rate as f64 * 0.02)
                };
                let speed = speed.clamp(0.001, 0.25);
                let anchor = (l.pos - step * l.direction / speed * 0.5)
                    .clamp(r.start as f64, (r.end - 1) as f64);
                if !l.granular {
                    l.grains = [anchor; 2];
                    l.inc = [step * l.direction; 2];
                    l.granular = true;
                    l.phase = 0.;
                }
                let first = read(l.grains[0], false);
                let second = read(l.grains[1], false);
                let mix = (0.5 - 0.5 * (l.phase * std::f64::consts::PI).cos()) as f32;
                for j in 0..2 {
                    l.grains[j] += l.inc[j];
                }
                l.phase += speed;
                if l.phase >= 1. {
                    l.grains = [l.grains[1], anchor];
                    l.inc = [l.inc[1], step * l.direction];
                    l.phase -= 1.;
                }
                from_fn(|i| first[i] + mix * (second[i] - first[i]))
            } else {
                l.granular = false;
                read(l.pos, repeat && !c.bounce)
            };
            for j in 0..2 {
                out[j] += audio[j] * l.gain[j] * amp;
            }
            if scan.is_none() {
                l.pos += l.direction * l.step;
                if repeat && (l.pos >= b as f64 || l.direction < 0. && l.pos < a as f64) {
                    let width = (b - a) as f64;
                    if c.bounce && width > 1. {
                        let w = width - 1.;
                        let distance = if l.direction < 0. {
                            a as f64 - l.pos
                        } else {
                            l.pos - a as f64
                        };
                        let folded = distance.rem_euclid(2. * w);
                        l.direction = if folded < w { 1. } else { -1. };
                        l.pos = a as f64 + folded.min(2. * w - folded);
                    } else {
                        l.pos = a as f64 + (l.pos - a as f64).rem_euclid(width);
                    }
                } else if l.pos >= r.end as f64 || l.pos < r.start as f64 {
                    l.ended = true;
                }
            }
        }
        from_fn(|j| {
            let scale = if trim[j] == 0. {
                c.static_gain
            } else {
                c.auto_gain * db((c.trim + 48. * trim[j]).clamp(-24., 24.))
            };
            out[j] * gains[j] * scale
        })
    }
}

pub fn names(path: &std::path::Path) -> Vec<String> {
    if path
        .extension()
        .is_some_and(|s| s.eq_ignore_ascii_case("sfz"))
    {
        return vec![format!(
            "0: {}",
            path.file_stem().unwrap_or_default().to_string_lossy()
        )];
    }
    sf2::names(path).unwrap_or_default()
}

// Immutable bank data shared with the editor independently of the audio lock.
#[derive(Clone)]
pub struct Preview(Arc<Bank>);
impl Slot {
    pub fn preview(&self) -> Preview {
        Preview(self.bank.clone())
    }
    pub fn cursor(&self, voice: usize) -> Option<(usize, f32)> {
        let note = self.notes.get(voice)?;
        let layer = note.layers[..note.len].iter().find(|l| !l.ended)?;
        let region = &self.bank.programs[note.program].regions[layer.region];
        Some((
            layer.region,
            ((layer.pos - region.start as f64) / (region.end - region.start).max(1) as f64)
                .clamp(0., 1.) as f32,
        ))
    }
}
impl Preview {
    pub fn next(&self, current: usize, step: i32) -> Option<usize> {
        let len = self.0.programs.len() as i32;
        (1..=len)
            .map(|n| (current as i32 + n * step).rem_euclid(len) as usize)
            .find(|&p| !self.0.programs[p].regions.is_empty())
    }
    pub fn shape(
        &self,
        program: usize,
        active: Option<usize>,
        key: i32,
        points: &mut Vec<(f32, f32)>,
        y: f32,
    ) -> Option<String> {
        let p = self.0.programs.get(program)?;
        let region = active
            .and_then(|i| p.regions.get(i))
            .or_else(|| {
                p.regions
                    .iter()
                    .find(|r| !r.release && (r.lo..=r.hi).contains(&key))
            })
            .or_else(|| p.regions.first())?;
        let data = &self.0.data[region.pcm];
        let len = region.end.checked_sub(region.start)?;
        if len == 0 {
            return None;
        }
        // Limit preview cost for long multisamples.
        for i in 0..267 {
            let mut peak = 0_f32;
            for j in 0..16 {
                let v =
                    data.frame(region.start + ((i * 16 + j) * len / (267 * 16)).min(len - 1))[0];
                if v.abs() > peak.abs() {
                    peak = v
                }
            }
            points.push((326. + i as f32, y + 70. - peak.clamp(-1., 1.) * 33.));
        }
        Some(format!("{program}: {}", p._name))
    }
}

#[test]
fn modulation_changes_rate_not_region_or_cursor() {
    let mut program = Program::new("Fixture".into());
    program.regions.push(Region {
        end: 256,
        ..Default::default()
    });
    let mut slot = Slot {
        bank: Arc::new(Bank {
            programs: vec![program],
            data: vec![Pcm::Stereo(vec![[0.1; 2]; 256])],
        }),
        index: 0,
        position_id: 0,
        ids: [0; 16],
        notes: vec![Note::default()],
        seed: 1,
    };
    let mut c = slot.controls(&Values::default());
    c.transpose = 0.;
    c.tune = 0.;
    c.snap = 0;
    c.key = -1;
    c.trim = 0.;
    c.auto_gain = 1.;
    c.static_gain = 1.;
    c.pan = crate::engine::Pan::new(0.);
    c.repeat = false;
    c.bounce = false;
    c.formant = false;
    slot.notes[0].len = 1;
    slot.notes[0].layers[0] = Layer {
        pos: 24.,
        direction: 1.,
        gain: [1.; 2],
        ..Default::default()
    };
    slot.retune(0, &c, 60., 44100., 0.125, 0.);
    assert_eq!(slot.notes[0].layers[0].pos, 24.);
    let out = slot.next(0, &c, 0.1, None, None, [0.5; 2], [0.125; 2], 44100.);
    assert_eq!(slot.notes[0].layers[0].pos, 26.);
    assert!(out[0].abs() < 1e-6 && (out[1] - 0.1 * std::f32::consts::SQRT_2 * db(6.)).abs() < 1e-5);
    c.key = 60;
    c.track = false;
    slot.retune(0, &c, 72., 44100., 0., 0.);
    assert_eq!(slot.notes[0].layers[0].step, 1.);
    assert_eq!(slot.notes[0].layers[0].region, 0);
}
