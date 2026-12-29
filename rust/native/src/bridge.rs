// SPDX-License-Identifier: GPL-3.0-or-later
//! VST3 connects the two halves through a host proxy. Exchange an opaque
//! instance number, never a pointer. An out-of-process editor cannot resolve it.
use super::*;
use std::{
    cell::RefCell,
    collections::HashMap,
    sync::{
        atomic::{AtomicI32, AtomicU32, AtomicU64, Ordering::*},
        Arc, OnceLock, Weak,
    },
};
use vst3::ComPtr;
#[derive(Default)]
pub struct Monitor {
    pub instrument: OnceLock<Weak<crate::process::Instrument>>,
    pub key: AtomicI32,
    pub notes: [AtomicU64; 2],
    pub peaks: [AtomicU32; 2],
    pub regions: [AtomicU32; 5],
    pub heads: [[AtomicU32; 32]; 10],
    pub head_count: [AtomicU32; 10],
    pub trace: [AtomicU32; 32],
    pub random: [[AtomicU32; 2]; 4],
}
impl Monitor {
    pub fn publish(&self, l: &[f32], r: &[f32]) {
        if l.is_empty() {
            return;
        }
        for (peak, buf) in self.peaks.iter().zip([l, r]) {
            peak.fetch_max(
                buf.iter().fold(0f32, |a, b| a.max(b.abs())).to_bits(),
                Relaxed,
            );
        }
        for (i, v) in self.trace.iter().enumerate() {
            v.store(l[i * l.len() / 32].to_bits(), Relaxed);
        }
    }
}
static NEXT: AtomicU64 = AtomicU64::new(1);
fn registry() -> &'static Mutex<HashMap<u64, Weak<Monitor>>> {
    static REG: OnceLock<Mutex<HashMap<u64, Weak<Monitor>>>> = OnceLock::new();
    REG.get_or_init(Default::default)
}
pub struct Link {
    pub monitor: Arc<Monitor>,
    id: u64,
    message: RefCell<Option<ComPtr<IMessage>>>,
}
impl Default for Link {
    fn default() -> Self {
        let id = NEXT.fetch_add(1, Relaxed);
        let monitor = Arc::new(Monitor::default());
        registry()
            .lock()
            .unwrap()
            .insert(id, Arc::downgrade(&monitor));
        Self {
            id,
            monitor,
            message: Default::default(),
        }
    }
}
impl Drop for Link {
    fn drop(&mut self) {
        registry().lock().unwrap().remove(&self.id);
    }
}
impl Link {
    pub unsafe fn init(&self, ctx: *mut FUnknown) -> Option<()> {
        let host = ComRef::from_raw(ctx)?.cast::<IHostApplication>()?;
        let mut obj = ptr::null_mut();
        let (mut cid, mut iid) = (IMessage_iid, IMessage_iid);
        if host.createInstance(&mut cid, &mut iid, &mut obj) != kResultOk {
            return None;
        }
        let m = ComPtr::<IMessage>::from_raw(obj.cast())?;
        m.setMessageID(c"Aurixon.Monitor".as_ptr());
        ComRef::from_raw(m.getAttributes())?.setInt(c"instance".as_ptr(), self.id as i64);
        self.message.replace(Some(m));
        Some(())
    }
    pub unsafe fn connect(&self, p: *mut IConnectionPoint) {
        if let (Some(other), Some(m)) = (ComRef::from_raw(p), self.message.take()) {
            other.notify(m.as_ptr());
        }
    }
}
pub unsafe fn lookup(m: *mut IMessage) -> Option<Arc<Monitor>> {
    let m = ComRef::from_raw(m)?;
    let name = m.getMessageID();
    if name.is_null() || std::ffi::CStr::from_ptr(name) != c"Aurixon.Monitor" {
        return None;
    }
    let mut id = 0;
    if ComRef::from_raw(m.getAttributes())?.getInt(c"instance".as_ptr(), &mut id) != kResultOk {
        return None;
    }
    registry().lock().ok()?.get(&(id as u64))?.upgrade()
}
