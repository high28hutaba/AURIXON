// SPDX-License-Identifier: GPL-3.0-or-later
//! AUv2 MusicDevice. All host pointers are borrowed until the end of the call,
//! except listener contexts and the component instance (valid until Close).
use crate::{
    bridge::Monitor,
    panel::Model,
    params::{index, schema},
    process::{Instrument, Prepared},
    state::Patch,
};
use std::{
    ffi::c_void,
    ptr,
    sync::{
        atomic::{AtomicBool, AtomicI32, AtomicPtr, Ordering::*},
        Arc, Mutex,
    },
};
type Raw = *mut c_void;
type Status = i32;
const INVALID: i32 = -50;
const BUSY: i32 = -10863;
const BAD_PARAM: i32 = -10878;
const BAD_PROP: i32 = -10879;
const VALUE: i32 = -10851;
const ELEMENT: i32 = -10877;
const SCOPE: i32 = -10866;
const FORMAT: i32 = -10868;
const KIND: u32 = u32::from_be_bytes(*b"aumu");
const ID: u32 = u32::from_be_bytes(*b"Aurx");
#[cfg(target_os = "macos")]
mod apple;
mod props;
#[cfg(test)]
mod tests;
#[cfg(target_os = "macos")]
mod view;

#[repr(C)]
struct Interface {
    open: unsafe extern "C" fn(&Unit, Raw) -> Status,
    close: unsafe extern "C" fn(*mut Unit) -> Status,
    lookup: extern "C" fn(i16) -> *const c_void,
    reserved: Raw,
}
#[repr(C)]
struct Unit {
    interface: Interface,
    ui: Arc<Shared>,
    active: AtomicBool,
    last: AtomicI32,
    #[cfg(target_os = "macos")]
    preset: Mutex<String>,
    cfg: Mutex<props::Config>,
    audio: Mutex<Audio>,
    listeners: Mutex<Vec<(u32, Listener, usize)>>,
    notifications: Mutex<Vec<(Notify, usize)>>,
}
struct Shared {
    handle: AtomicPtr<c_void>,
    synth: Arc<Instrument>,
    model: Arc<Model>,
    monitor: Arc<Monitor>,
}
impl Shared {
    fn restore(&self, bytes: &[u8]) -> bool {
        let Some(patch) = Patch::parse(bytes) else {
            return false;
        };
        let doc = patch.document.clone();
        if !self.synth.install(Prepared::new(patch)) {
            return false;
        }
        self.model.restore(doc);
        true
    }
}
#[derive(Clone, Copy)]
enum Change {
    Midi([u8; 3]),
    Set(usize, f64),
}
#[derive(Default)]
struct Audio {
    left: Vec<f32>,
    right: Vec<f32>,
    events: Vec<(u32, u64, Change)>,
    serial: u64,
    overflow: bool,
}
impl Audio {
    fn push(&mut self, at: u32, c: Change) -> Status {
        if self.events.len() >= self.events.capacity() {
            self.overflow = true;
            return BUSY;
        }
        self.serial = self.serial.wrapping_add(1);
        self.events.push((at, self.serial, c));
        0
    }
}
#[no_mangle]
unsafe extern "C" fn aurixonFactory(desc: *const u32) -> *mut Unit {
    if desc.is_null() || *desc != KIND || *desc.add(1) != ID || *desc.add(2) != ID {
        return ptr::null_mut();
    }
    let synth = Arc::new(Instrument::default());
    let monitor = Arc::new(Monitor::default());
    monitor.instrument.set(Arc::downgrade(&synth)).ok();
    let model = Arc::new(Model::default());
    model.connect(monitor.clone());
    Box::into_raw(Box::new(Unit {
        interface: Interface {
            open,
            close,
            lookup,
            reserved: ptr::null_mut(),
        },
        ui: Arc::new(Shared {
            handle: AtomicPtr::default(),
            synth,
            model,
            monitor,
        }),
        active: AtomicBool::default(),
        last: AtomicI32::default(),
        #[cfg(target_os = "macos")]
        preset: Mutex::new("AURIXON".to_owned()),
        cfg: Mutex::default(),
        audio: Mutex::default(),
        listeners: Mutex::default(),
        notifications: Mutex::default(),
    }))
}
unsafe extern "C" fn open(u: &Unit, h: Raw) -> Status {
    u.ui.handle.store(h, Release);
    #[cfg(target_os = "macos")]
    view::register(h, &u.ui);
    0
}
unsafe extern "C" fn close(p: *mut Unit) -> Status {
    if p.is_null() {
        return INVALID;
    }
    let u = Box::from_raw(p);
    let _h = u.ui.handle.swap(ptr::null_mut(), AcqRel);
    #[cfg(target_os = "macos")]
    view::remove(_h);
    0
}
extern "C" fn lookup(sel: i16) -> *const c_void {
    (match sel {
        1 => initialize as *const (),
        2 => uninitialize as _,
        3 => props::info as _,
        4 => props::get as _,
        5 => props::set as _,
        6 => get_param as _,
        7 => set_param as _,
        9 => reset as _,
        10 => listen as _,
        11 => unlisten as _,
        14 => render as _,
        15 => add_notify as _,
        16 => del_notify as _,
        17 => schedule as _,
        18 => unlisten_data as _,
        0x101 => midi as _,
        _ => ptr::null(),
    }) as _
}
unsafe extern "C" fn initialize(u: &Unit) -> Status {
    let Ok(cfg) = u.cfg.try_lock() else {
        return BUSY;
    };
    let Ok(mut a) = u.audio.try_lock() else {
        return BUSY;
    };
    if !u.active.load(Acquire) {
        *a = Audio {
            left: vec![0.; cfg.frames as usize],
            right: vec![0.; cfg.frames as usize],
            events: Vec::with_capacity(4096),
            ..Default::default()
        };
        u.active.store(true, Release);
    }
    0
}
unsafe extern "C" fn uninitialize(u: &Unit) -> Status {
    u.active.store(false, Release);
    reset(u, 0, 0)
}
unsafe extern "C" fn reset(u: &Unit, _scope: u32, _bus: u32) -> Status {
    let Ok(mut a) = u.audio.try_lock() else {
        return BUSY;
    };
    a.events.clear();
    a.overflow = false;
    if u.ui.synth.au_reset() {
        0
    } else {
        BUSY
    }
}
fn param(id: u32) -> Option<usize> {
    index(id).filter(|&i| !schema()[i].name.is_empty())
}
fn scale(i: usize) -> f64 {
    schema()[i].steps.max(1) as f64
}
unsafe extern "C" fn get_param(u: &Unit, id: u32, scope: u32, el: u32, out: *mut f32) -> Status {
    if out.is_null() {
        return INVALID;
    }
    if scope != 0 {
        return SCOPE;
    }
    if el != 0 {
        return ELEMENT;
    }
    let Some(i) = param(id) else { return BAD_PARAM };
    *out = (u.ui.synth.values.normalized(i) * scale(i)) as f32;
    0
}
unsafe extern "C" fn set_param(
    u: &Unit,
    id: u32,
    scope: u32,
    el: u32,
    v: f32,
    offset: u32,
) -> Status {
    if scope != 0 {
        return SCOPE;
    }
    if el != 0 {
        return ELEMENT;
    }
    let Some(i) = param(id) else { return BAD_PARAM };
    if !v.is_finite() {
        return VALUE;
    }
    let v = (v as f64 / scale(i)).clamp(0., 1.);
    if offset == 0 {
        u.ui.synth.values.set(i, v);
        return 0;
    }
    let Ok(mut a) = u.audio.try_lock() else {
        return BUSY;
    };
    a.push(offset, Change::Set(i, v))
}
#[repr(C)]
struct Event {
    scope: u32,
    element: u32,
    id: u32,
    kind: u32,
    body: [u32; 4],
}
unsafe extern "C" fn schedule(u: &Unit, p: *const Event, n: u32) -> Status {
    if n > 4096 || p.is_null() {
        return INVALID;
    }
    for i in 0..n as usize {
        let e = &*p.add(i);
        if e.kind != 1 {
            return INVALID;
        }
        let rc = set_param(
            u,
            e.id,
            e.scope,
            e.element,
            f32::from_bits(e.body[1]),
            e.body[0],
        );
        if rc != 0 {
            return rc;
        }
    }
    0
}
unsafe extern "C" fn midi(u: &Unit, s: u32, b: u32, c: u32, t: u32) -> Status {
    if !u.active.load(Acquire) {
        return -10867;
    }
    if s > 255 || b > 127 || c > 127 {
        return INVALID;
    }
    let Ok(mut a) = u.audio.try_lock() else {
        return BUSY;
    };
    a.push(t, Change::Midi([s as u8, b as u8, c as u8]))
}
type Listener = unsafe extern "C" fn(Raw, Raw, u32, u32, u32);
unsafe extern "C" fn listen(u: &Unit, id: u32, f: Option<Listener>, d: Raw) -> Status {
    let Some(f) = f else { return INVALID };
    let Ok(mut l) = u.listeners.lock() else {
        return BUSY;
    };
    l.push((id, f, d as usize));
    0
}
unsafe extern "C" fn unlisten(u: &Unit, id: u32, f: Listener) -> Status {
    let Ok(mut l) = u.listeners.lock() else {
        return BUSY;
    };
    l.retain(|&(k, g, _)| k != id || g as usize != f as usize);
    0
}
unsafe extern "C" fn unlisten_data(u: &Unit, id: u32, f: Listener, d: Raw) -> Status {
    let Ok(mut l) = u.listeners.lock() else {
        return BUSY;
    };
    l.retain(|&(k, g, h)| k != id || g as usize != f as usize || h != d as usize);
    0
}
#[repr(C)]
#[derive(Clone, Copy)]
struct Buffer {
    channels: u32,
    bytes: u32,
    data: *mut f32,
}
#[repr(C)]
struct List {
    count: u32,
    buffers: [Buffer; 2],
}
type Notify = unsafe extern "C" fn(Raw, *mut u32, *const c_void, u32, u32, *mut List) -> Status;
unsafe extern "C" fn add_notify(u: &Unit, f: Option<Notify>, d: Raw) -> Status {
    let Some(f) = f else { return INVALID };
    let Ok(mut l) = u.notifications.lock() else {
        return BUSY;
    };
    if l.len() >= 64 {
        return BUSY;
    }
    l.push((f, d as usize));
    0
}
unsafe extern "C" fn del_notify(u: &Unit, f: Notify, d: Raw) -> Status {
    let Ok(mut l) = u.notifications.lock() else {
        return BUSY;
    };
    l.retain(|&(g, h)| g as usize != f as usize || h != d as usize);
    0
}

unsafe extern "C" fn render(
    u: &Unit,
    flags: *mut u32,
    time: *const c_void,
    bus: u32,
    n: u32,
    list: *mut List,
) -> Status {
    let rc = run(u, flags, time, bus, n, list);
    if rc != 0 {
        u.last.store(rc, Release)
    }
    rc
}
unsafe fn run(
    u: &Unit,
    flags: *mut u32,
    time: *const c_void,
    bus: u32,
    n: u32,
    list: *mut List,
) -> Status {
    if !u.active.load(Acquire) {
        return -10867;
    }
    if bus != 0 {
        return ELEMENT;
    }
    if list.is_null() || (*list).count != 2 {
        return INVALID;
    }
    let Ok(cfg) = u.cfg.try_lock().map(|c| *c) else {
        return BUSY;
    };
    if n > cfg.frames {
        return -10874;
    }
    let mut bits = if flags.is_null() { 0 } else { *flags & !16 };
    let mut callbacks = [None; 64];
    if let Ok(l) = u.notifications.try_lock() {
        for (dst, src) in callbacks.iter_mut().zip(l.iter()) {
            *dst = Some(*src)
        }
    }
    for &(f, d) in callbacks.iter().flatten().rev() {
        f(d as Raw, &mut (bits | 4), time, bus, n, list);
    }
    let mut transport = None;
    if let Some(tempo) = cfg.host.tempo {
        let (mut beat, mut bpm) = (f64::NAN, 0.);
        if tempo(cfg.host.data as Raw, &mut beat, &mut bpm) == 0 {
            transport = Some((beat, bpm))
        }
    }
    let Ok(mut audio) = u.audio.try_lock() else {
        return BUSY;
    };
    let Audio {
        left,
        right,
        events,
        overflow,
        ..
    } = &mut *audio;
    let frames = n as usize;
    if left.len() < frames {
        return -10874;
    }
    for buf in &(*list).buffers {
        if buf.channels != 1
            || (!buf.data.is_null() && buf.bytes < n * 4)
            || (buf.data.is_null() && !cfg.allocate)
        {
            return INVALID;
        }
    }
    events.sort_unstable_by_key(|e| (e.0, e.1));
    let mut start = 0;
    let mut k = 0;
    while start < frames {
        let first = k;
        while k < events.len() && events[k].0 as usize == start {
            k += 1
        }
        let end = events.get(k).map_or(n, |e| e.0.min(n)) as usize;
        let midi = events[first..k].iter().filter_map(|e| match e.2 {
            Change::Midi(m) => Some(m),
            Change::Set(i, v) => {
                u.ui.synth.values.set(i, v);
                None
            }
        });
        let clock =
            transport.map(|(beat, bpm)| (beat + start as f64 * bpm / (60. * cfg.rate), bpm));
        u.ui.synth.output_timed(
            &u.ui.monitor,
            cfg.rate as f32,
            midi,
            *overflow,
            &mut left[start..end],
            &mut right[start..end],
            clock,
        );
        *overflow = false;
        start = end;
    }
    events.drain(..k);
    for e in events {
        e.0 -= n
    }
    let mut silent = true;
    for (buf, src) in (*list).buffers.iter_mut().zip([left, right]) {
        silent &= src[..frames].iter().all(|&v| v == 0.);
        if buf.data.is_null() {
            buf.data = src.as_mut_ptr()
        } else {
            ptr::copy(src.as_ptr(), buf.data, frames)
        }
        buf.bytes = n * 4;
    }
    drop(audio);
    if silent {
        bits |= 16
    }
    if !flags.is_null() {
        *flags = bits
    }
    for &(f, d) in callbacks.iter().flatten() {
        f(d as Raw, &mut (bits | 8), time, bus, n, list);
    }
    0
}
