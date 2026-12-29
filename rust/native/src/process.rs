// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use engine::Engine;
use params::{index, Values, MIDI};
use state::Patch;

use std::sync::Arc;
pub struct Processor {
    pub(crate) link: bridge::Link,
    instrument: Arc<Instrument>,
}
pub struct Instrument {
    pub values: Arc<Values>,
    patch: Mutex<Patch>,
    pub banks: Mutex<[Option<crate::soundfont::Preview>; 5]>,
    audio: Mutex<Runtime>,
}
#[derive(Clone, Copy)]
enum Command {
    Param(usize, f64),
    Control(usize, usize, f32),
    Key(i16, i16, i32, f32),
    Off(i16, i16, i32, f32),
    Pressure(i16, i16, i32, f32),
}
struct Runtime {
    mouse: i32,
    engine: Engine,
    commands: Vec<(i32, usize, Command)>,
}
impl Processor {
    pub const CID: TUID = uid(0xABCDEF01, 0x9182FAEB, 0x41757278, 0x41757278);
    pub fn new() -> Self {
        let instrument = Arc::new(Instrument::default());
        let link = bridge::Link::default();
        link.monitor
            .instrument
            .set(Arc::downgrade(&instrument))
            .ok();
        Self { link, instrument }
    }
}
impl std::ops::Deref for Processor {
    type Target = Instrument;
    fn deref(&self) -> &Instrument {
        &self.instrument
    }
}
impl Default for Instrument {
    fn default() -> Self {
        Self {
            values: Arc::default(),
            patch: Mutex::new(Patch::default()),
            banks: Default::default(),
            audio: Mutex::new(Runtime {
                mouse: 0,
                engine: Engine::default(),
                commands: Vec::with_capacity(16384),
            }),
        }
    }
}
// Audio data, bank parsing and FFT plans are prepared without holding a
// processor lock. The discarded engine is destroyed by the calling UI thread.
pub struct Prepared {
    pub patch: Patch,
    engine: Box<Engine>,
}
impl Prepared {
    pub fn has_program(&self, slot: usize, program: usize) -> bool {
        self.engine
            .soundfonts
            .iter()
            .any(|s| s.index == slot && s.has_program(program))
    }

    pub fn new(patch: Patch) -> Self {
        let engine = Box::new(Engine::from_settings(&patch.document["settings"]));
        Self { patch, engine }
    }
}
impl Instrument {
    pub(crate) fn edit_rack(
        &self,
        before: &[i32],
        order: &[i32],
        settings: &serde_json::Value,
    ) -> bool {
        let mut next = Vec::with_capacity(order.len());
        let mut new = None;
        for (i, &id) in order.iter().enumerate() {
            if !(1..=136).contains(&id) || order[..i].contains(&id) {
                return false;
            }
            if !before.contains(&id) {
                if new.is_some() {
                    return false;
                }
                new = crate::effects::Slot::from_id(id);
                if new.is_none() {
                    return false;
                }
            }
        }
        let Ok(mut patch) = self.patch.lock() else {
            return false;
        };
        let Ok(mut audio) = self.audio.lock() else {
            return false;
        };
        let changed = audio.engine.rack.reorder(before, order, &mut next, new);
        drop(audio);
        if changed {
            for i in 0..136 {
                let name = format!("effect_slot_{i}");
                patch.document["settings"][&name] = settings[&name].clone();
            }
        }
        changed
    }
    pub(crate) fn edit_matrix(
        &self,
        before: &serde_json::Value,
        settings: &serde_json::Value,
    ) -> bool {
        let mut routes = crate::engine::Routing::prepare(settings);
        let mut rows = settings["modulations"].clone();
        let Ok(mut patch) = self.patch.lock() else {
            return false;
        };
        if &patch.document["settings"]["modulations"] != before {
            return false;
        }
        let Ok(mut audio) = self.audio.lock() else {
            return false;
        };
        routes.swap(&mut audio.engine);
        drop(audio);
        std::mem::swap(&mut patch.document["settings"]["modulations"], &mut rows);
        true
    }
    pub fn edit_curve(&self, slot: usize, settings: &serde_json::Value) -> bool {
        let mut curve = crate::lfo::Lfo::new(slot, settings);
        let Ok(mut patch) = self.patch.lock() else {
            return false;
        };
        if crate::library::write_item(
            &mut patch.document["settings"],
            "lfos",
            slot,
            settings["lfos"][slot].clone(),
        )
        .is_err()
        {
            return false;
        }
        let Ok(mut audio) = self.audio.lock() else {
            return false;
        };
        std::mem::swap(&mut audio.engine.lfos[slot], &mut curve);
        true
    }
    pub fn saved_as(&self, doc: &serde_json::Value) {
        if let Ok(mut patch) = self.patch.lock() {
            for field in ["preset_name", "author"] {
                patch.document[field] = doc[field].clone();
            }
        }
    }
    pub fn install(&self, mut ready: Prepared) -> bool {
        let values = Values::default();
        values.restore(&ready.patch.document["settings"]);
        let Ok(mut current) = self.patch.lock() else {
            return false;
        };
        let mut banks: [Option<crate::soundfont::Preview>; 5] = Default::default();
        for sf in &ready.engine.soundfonts {
            banks[sf.index] = Some(sf.preview());
        }
        let Ok(mut audio) = self.audio.lock() else {
            return false;
        };
        ready.engine.rate = audio.engine.rate;
        ready.engine.clock = audio.engine.clock;

        self.values.copy_from(&values);
        audio.mouse = 0;
        std::mem::swap(&mut audio.engine, &mut *ready.engine);
        drop(audio);
        *self.banks.lock().unwrap() = banks;
        *current = ready.patch;
        true
    }
}
impl Class for Processor {
    type Interfaces = (IComponent, IAudioProcessor, IConnectionPoint);
}
impl IComponentTrait for Processor {
    unsafe fn getControllerClassId(&self, id: *mut TUID) -> tresult {
        if id.is_null() {
            return kInvalidArgument;
        }
        *id = Controller::CID;
        kResultOk
    }
    unsafe fn setIoMode(&self, _: IoMode) -> tresult {
        kResultOk
    }
    unsafe fn getBusCount(&self, m: MediaType, d: BusDirection) -> i32 {
        i32::from(
            (m == MediaTypes_::kEvent as i32 && d == BusDirections_::kInput as i32)
                || (m == MediaTypes_::kAudio as i32 && d == BusDirections_::kOutput as i32),
        )
    }
    unsafe fn getBusInfo(&self, m: MediaType, d: BusDirection, i: i32, b: *mut BusInfo) -> tresult {
        if i != 0 || self.getBusCount(m, d) == 0 || b.is_null() {
            return kInvalidArgument;
        }
        let b = &mut *b;
        let midi = m == MediaTypes_::kEvent as i32;
        b.mediaType = m;
        b.direction = d;
        b.channelCount = if midi { 16 } else { 2 };
        b.busType = BusTypes_::kMain as i32;
        b.flags = BusInfo_::BusFlags_::kDefaultActive as u32;
        copy_wstring(if midi { "MIDI" } else { "Output" }, &mut b.name);
        kResultOk
    }
    unsafe fn getRoutingInfo(&self, _: *mut RoutingInfo, _: *mut RoutingInfo) -> tresult {
        kNotImplemented
    }
    unsafe fn activateBus(&self, m: MediaType, d: BusDirection, i: i32, _: TBool) -> tresult {
        if i == 0 && self.getBusCount(m, d) == 1 {
            kResultOk
        } else {
            kInvalidArgument
        }
    }
    unsafe fn setActive(&self, on: TBool) -> tresult {
        if on == 0 {
            if let Ok(mut audio) = self.audio.lock() {
                audio.engine.reset()
            }
        }
        kResultOk
    }
    unsafe fn setState(&self, stream: *mut IBStream) -> tresult {
        let Some(patch) = Patch::read(stream) else {
            return kResultFalse;
        };
        let ready = Prepared::new(patch);
        if self.install(ready) {
            kResultOk
        } else {
            kResultFalse
        }
    }
    unsafe fn getState(&self, stream: *mut IBStream) -> tresult {
        let Ok(doc) = self.patch.lock() else {
            return kResultFalse;
        };
        doc.write(&self.values, stream)
    }
}
impl IAudioProcessorTrait for Processor {
    unsafe fn setBusArrangements(
        &self,
        _: *mut SpeakerArrangement,
        ni: i32,
        outs: *mut SpeakerArrangement,
        no: i32,
    ) -> tresult {
        if ni == 0 && no == 1 && !outs.is_null() && *outs == SpeakerArr::kStereo {
            kResultOk
        } else {
            kResultFalse
        }
    }
    unsafe fn getBusArrangement(
        &self,
        d: BusDirection,
        i: i32,
        a: *mut SpeakerArrangement,
    ) -> tresult {
        if d != BusDirections_::kOutput as i32 || i != 0 || a.is_null() {
            return kInvalidArgument;
        }
        *a = SpeakerArr::kStereo;
        kResultOk
    }
    unsafe fn canProcessSampleSize(&self, s: i32) -> tresult {
        if s == SymbolicSampleSizes_::kSample32 as i32 {
            kResultOk
        } else {
            kResultFalse
        }
    }
    unsafe fn getLatencySamples(&self) -> u32 {
        0
    }
    unsafe fn getTailSamples(&self) -> u32 {
        0
    }
    unsafe fn setupProcessing(&self, s: *mut ProcessSetup) -> tresult {
        let Some(s) = s.as_ref() else {
            return kInvalidArgument;
        };
        if !(1000.0..=1536000.0).contains(&s.sampleRate)
            || self.canProcessSampleSize(s.symbolicSampleSize) != kResultOk
        {
            return kResultFalse;
        }
        let Ok(mut audio) = self.audio.lock() else {
            return kResultFalse;
        };
        audio.engine.rate = s.sampleRate as f32;
        kResultOk
    }
    unsafe fn setProcessing(&self, state: TBool) -> tresult {
        self.setActive(state)
    }
    unsafe fn process(&self, d: *mut ProcessData) -> tresult {
        let Some(data) = d.as_ref() else {
            return kInvalidArgument;
        };
        if data.numSamples < 0 || self.canProcessSampleSize(data.symbolicSampleSize) != kResultOk {
            return kInvalidArgument;
        }
        let mut buffers = None;
        if data.numOutputs > 0 && data.numSamples > 0 {
            let Some(bus) = data.outputs.as_mut() else {
                return kInvalidArgument;
            };
            let ptr = bus.__field0.channelBuffers32;
            if bus.numChannels != 2
                || ptr.is_null()
                || (*ptr).is_null()
                || (*ptr.add(1)).is_null()
                || *ptr == *ptr.add(1)
            {
                return kInvalidArgument;
            }
            let left = std::slice::from_raw_parts_mut(*ptr, data.numSamples as usize);
            let right = std::slice::from_raw_parts_mut(*ptr.add(1), data.numSamples as usize);
            left.fill(0.);
            right.fill(0.);
            bus.silenceFlags = 0;
            buffers = Some((left, right));
        }
        // A program change is prepared away from this callback. Never block the
        // audio thread, allocate, or retain a host pointer beyond this block.
        let Ok(mut runtime) = self.audio.try_lock() else {
            return kResultOk;
        };
        let Runtime {
            engine,
            commands,
            mouse,
        } = &mut *runtime;
        engine.preset_tempo(&self.values);
        if let Some(ctx) = data.processContext.as_ref() {
            if ctx.state & (ProcessContext_::StatesAndFlags_::kTempoValid as u32) != 0
                && (1.0..=1000.).contains(&ctx.tempo)
            {
                engine.host_tempo(&self.values, ctx.tempo);
            }
            let musical = ProcessContext_::StatesAndFlags_::kProjectTimeMusicValid as u32;
            let playing = ProcessContext_::StatesAndFlags_::kPlaying as u32;
            if ctx.state & (musical | playing) == musical | playing
                && ctx.projectTimeMusic.is_finite()
            {
                engine.set_beat(ctx.projectTimeMusic);
            }
        }
        let monitor = &self.link.monitor;
        let held = monitor.key.load(std::sync::atomic::Ordering::Relaxed);
        if held != *mouse {
            if *mouse > 0 {
                engine.note_off(&self.values, 0, (*mouse - 1) as i16, i32::MAX);
            }
            if held > 0 {
                engine.note_on(&self.values, 0, (held - 1) as i16, i32::MAX, 0.85);
            }
            *mouse = held;
        }
        commands.clear();
        let mut overflow = false;
        let mut push = |offset: i32, cmd: Command| {
            if commands.len() == commands.capacity() {
                overflow = true;
                return;
            }
            commands.push((offset.clamp(0, data.numSamples), commands.len(), cmd))
        };
        if let Some(changes) = ComRef::from_raw(data.inputParameterChanges) {
            for q in 0..changes.getParameterCount() {
                let Some(queue) = ComRef::from_raw(changes.getParameterData(q)) else {
                    continue;
                };
                let id = queue.getParameterId();
                let Some(i) = index(id) else { continue };
                for pt in 0..queue.getPointCount() {
                    let (mut t, mut n) = (0, 0.);
                    if queue.getPoint(pt, &mut t, &mut n) == kResultOk && n.is_finite() {
                        if id >= MIDI {
                            let k = (id - MIDI) as usize;
                            push(
                                t,
                                Command::Control(k / 130, k % 130, n.clamp(0., 1.) as f32),
                            )
                        } else {
                            push(t, Command::Param(i, n))
                        }
                    }
                }
            }
        }
        if let Some(events) = ComRef::from_raw(data.inputEvents) {
            for i in 0..events.getEventCount() {
                let mut e: Event = std::mem::zeroed();
                if events.getEvent(i, &mut e) != kResultOk || e.busIndex != 0 {
                    continue;
                }
                let cmd = match e.r#type as Event_::EventTypes {
                    Event_::EventTypes_::kNoteOnEvent => {
                        let n = e.__field0.noteOn;
                        if !n.velocity.is_finite() {
                            continue;
                        }
                        if n.velocity > 0. {
                            Command::Key(n.channel, n.pitch, n.noteId, n.velocity.min(1.))
                        } else {
                            Command::Off(n.channel, n.pitch, n.noteId, 0.)
                        }
                    }
                    Event_::EventTypes_::kNoteOffEvent => {
                        let n = e.__field0.noteOff;
                        Command::Off(n.channel, n.pitch, n.noteId, n.velocity)
                    }
                    Event_::EventTypes_::kPolyPressureEvent => {
                        let n = e.__field0.polyPressure;
                        Command::Pressure(n.channel, n.pitch, n.noteId, n.pressure)
                    }
                    _ => continue,
                };
                push(e.sampleOffset, cmd);
            }
        }
        commands.sort_unstable_by_key(|&(time, order, _)| (time, order));
        let mut start = 0;
        for &(time, _, cmd) in commands.iter() {
            let end = time as usize;
            if start < end {
                if let Some((l, r)) = buffers.as_mut() {
                    engine.render(&self.values, &mut l[start..end], &mut r[start..end]);
                }
            }
            match cmd {
                Command::Param(i, v) => self.values.set(i, v),
                Command::Control(ch, cc, v) => engine.control(ch, cc, v),
                Command::Key(ch, key, id, v) => engine.note_on(&self.values, ch, key, id, v),
                Command::Off(ch, key, id, lift) => {
                    engine.release_key(&self.values, ch, key, id, lift)
                }
                Command::Pressure(ch, key, id, x) => engine.key_pressure(ch, key, id, x),
            }
            start = end;
        }
        if let Some((l, r)) = buffers {
            engine.render(&self.values, &mut l[start..], &mut r[start..]);
            monitor.publish(l, r);
            engine.show_notes(monitor);
        }
        if overflow {
            engine.reset();
        }
        kResultOk
    }
}

#[cfg(any(feature = "standalone", target_os = "macos", test))]
impl Instrument {
    #[cfg(any(target_os = "macos", test))]
    pub fn au_reset(&self) -> bool {
        let Ok(mut audio) = self.audio.try_lock() else {
            return false;
        };
        audio.engine.reset();
        audio.mouse = 0;
        true
    }
    #[cfg(any(target_os = "macos", test))]
    pub fn au_state(&self) -> Option<Vec<u8>> {
        let mut bytes = self.patch.lock().ok()?.encode(&self.values)?;
        if let Some(n) = bytes.iter().position(|&x| x == 0) {
            bytes.truncate(n);
        }
        Some(bytes)
    }
    #[cfg(feature = "standalone")]
    pub fn output(
        &self,
        monitor: &bridge::Monitor,
        rate: f32,
        events: impl Iterator<Item = [u8; 3]>,
        overflow: bool,
        l: &mut [f32],
        r: &mut [f32],
    ) {
        self.output_timed(monitor, rate, events, overflow, l, r, None);
    }
    pub fn output_timed(
        &self,
        monitor: &bridge::Monitor,
        rate: f32,
        events: impl Iterator<Item = [u8; 3]>,
        overflow: bool,
        l: &mut [f32],
        r: &mut [f32],
        transport: Option<(f64, f64)>,
    ) {
        l.fill(0.);
        r.fill(0.);
        let Ok(mut audio) = self.audio.try_lock() else {
            return;
        };
        let Runtime { mouse, engine, .. } = &mut *audio;
        engine.rate = rate;
        engine.preset_tempo(&self.values);
        if let Some((beat, bpm)) = transport {
            if (1.0..=1000.0).contains(&bpm) {
                engine.host_tempo(&self.values, bpm);
            }
            if beat.is_finite() {
                engine.set_beat(beat);
            }
        }
        let held = monitor.key.load(std::sync::atomic::Ordering::Relaxed);
        if *mouse != held {
            if *mouse > 0 {
                engine.note_off(&self.values, 0, (*mouse - 1) as i16, i32::MAX);
            }
            if held > 0 {
                engine.note_on(&self.values, 0, (held - 1) as i16, i32::MAX, 0.85);
            }
            *mouse = held;
        }
        for [status, n, v] in events {
            let ch = (status & 15) as i16;
            match status & 0xf0 {
                0x90 if v > 0 => engine.note_on(&self.values, ch, n as i16, -1, v as f32 / 127.),
                0x80 | 0x90 => engine.release_key(&self.values, ch, n as i16, -1, v as f32 / 127.),
                0xa0 => engine.key_pressure(ch, n as i16, -1, v as f32 / 127.),
                0xd0 => engine.control(ch as usize, 128, n as f32 / 127.),
                0xb0 => engine.control(ch as usize, n as usize, v as f32 / 127.),
                0xe0 => engine.control(
                    ch as usize,
                    129,
                    (n as u16 + 128 * v as u16) as f32 / 16384.,
                ),
                _ => {}
            }
        }
        if overflow {
            engine.reset();
            *mouse = 0;
        }
        engine.render(&self.values, l, r);
        monitor.publish(l, r);
        engine.show_notes(monitor);
    }
}

#[test]
fn transport_survives_reset_and_patch_install() {
    let inst = Instrument::default();
    {
        let mut audio = inst.audio.lock().unwrap();
        audio.engine.clock = 0.14;
        audio.engine.reset();
        assert_eq!(audio.engine.clock, 0.14);
    }
    assert!(inst.install(Prepared::new(Patch::default())));
    assert_eq!(inst.audio.lock().unwrap().engine.clock, 0.14);
}

#[test]
fn legacy_host_tempo_saved_after_processing() {
    let inst = Instrument::default();
    let mut audio = inst.audio.lock().unwrap();
    let i = crate::params::key("beats_per_minute");
    audio.engine.host_tempo(&inst.values, 147.);
    assert!((inst.values.get(i) - 2.45).abs() < 1e-5);
    audio.engine.host_tempo(&inst.values, f64::NAN);
    assert!((inst.values.get(i) - 2.45).abs() < 1e-5);
    audio.engine.host_tempo(&inst.values, 120.);
    drop(audio);
    let patch = Patch::parse(&inst.au_state().unwrap()).unwrap();
    assert!(
        (patch.document["settings"]["beats_per_minute"]
            .as_f64()
            .unwrap()
            - 2.)
            .abs()
            < 1e-5
    );
}
