// SPDX-License-Identifier: GPL-3.0-or-later
//! AUCocoaUIBase adapter. NSView owns the same Rust Canvas as the VST3 editor.
use super::*;
use crate::{
    editor::{self, Edit},
    panel::{H, W},
};
use std::{
    cell::RefCell,
    collections::HashMap,
    ffi::{c_char, CStr},
    sync::{Once, OnceLock, Weak},
};

type Registry = Mutex<HashMap<usize, Weak<Shared>>>;
fn instances() -> &'static Registry {
    static ALL: OnceLock<Registry> = OnceLock::new();
    ALL.get_or_init(Default::default)
}
thread_local! {static CHILDREN:RefCell<HashMap<usize,baseview::Window>>=RefCell::default();}
#[repr(C)]
struct Size {
    w: f64,
    h: f64,
}
#[repr(C)]
struct Rect {
    x: f64,
    y: f64,
    size: Size,
}
#[repr(C)]
struct Super {
    receiver: Raw,
    parent: Raw,
}
#[link(name = "objc")]
extern "C" {
    fn objc_getClass(s: *const c_char) -> Raw;
    fn objc_getProtocol(s: *const c_char) -> Raw;
    fn objc_allocateClassPair(parent: Raw, name: *const c_char, n: usize) -> Raw;
    fn objc_registerClassPair(class: Raw);
    fn class_addMethod(class: Raw, selector: Raw, f: *const (), types: *const c_char) -> bool;
    fn class_addProtocol(class: Raw, proto: Raw) -> bool;
    fn sel_registerName(name: *const c_char) -> Raw;
    fn objc_msgSend();
    fn objc_msgSendSuper();
}
#[repr(C)]
struct Notification {
    kind: u32,
    unit: Raw,
    id: u32,
    scope: u32,
    element: u32,
}
#[link(name = "AudioToolbox", kind = "framework")]
extern "C" {
    fn AUEventListenerNotify(listener: Raw, obj: Raw, e: *const Notification) -> Status;
}
fn notify(ui: &Shared, e: Edit) {
    let unit = ui.handle.load(Acquire);
    if unit.is_null() {
        return;
    }
    let (kind, id) = match e {
        Edit::State => (0, u32::MAX),
        Edit::Begin(i) => (1, schema()[i].id),
        Edit::Set(i, _) => (0, schema()[i].id),
        Edit::End(i) => (2, schema()[i].id),
    };
    unsafe {
        AUEventListenerNotify(
            ptr::null_mut(),
            ptr::null_mut(),
            &Notification {
                kind,
                unit,
                id,
                scope: 0,
                element: 0,
            },
        );
    }
}
unsafe fn send(id: Raw, sel: &CStr) -> Raw {
    let msg: unsafe extern "C" fn(Raw, Raw) -> Raw = std::mem::transmute(objc_msgSend as *const ());
    msg(id, sel_registerName(sel.as_ptr()))
}
unsafe extern "C" fn version(_: Raw, _: Raw) -> u32 {
    0
}
unsafe extern "C" fn make(_: Raw, _: Raw, h: Raw, _: Size) -> Raw {
    let Some(ui) = instances()
        .lock()
        .ok()
        .and_then(|m| m.get(&(h as usize))?.upgrade())
    else {
        return ptr::null_mut();
    };
    let init: unsafe extern "C" fn(Raw, Raw, Rect) -> Raw =
        std::mem::transmute(objc_msgSend as *const ());
    let alloc = send(objc_getClass(c"AurixonRustPanel".as_ptr()), c"alloc");
    let view = init(
        alloc,
        sel_registerName(c"initWithFrame:".as_ptr()),
        Rect {
            x: 0.,
            y: 0.,
            size: Size {
                w: W as f64,
                h: H as f64,
            },
        },
    );
    let Some(parent) = ptr::NonNull::new(view) else {
        return ptr::null_mut();
    };
    send(view, c"autorelease");
    let cb = ui.clone();
    let Some(window) = editor::au_window(
        parent,
        ui.synth.values.clone(),
        ui.model.clone(),
        Arc::new(move |edit| notify(&cb, edit)),
    ) else {
        return ptr::null_mut();
    };
    CHILDREN.with(|children| children.borrow_mut().insert(view as usize, window));
    view
}
unsafe extern "C" fn dealloc(view: Raw, cmd: Raw) {
    if let Ok(Some(w)) =
        CHILDREN.try_with(|children| children.borrow_mut().remove(&(view as usize)))
    {
        w.close()
    }
    let msg: unsafe extern "C" fn(*mut Super, Raw) =
        std::mem::transmute(objc_msgSendSuper as *const ());
    msg(
        &mut Super {
            receiver: view,
            parent: objc_getClass(c"NSView".as_ptr()),
        },
        cmd,
    );
}
pub(super) unsafe fn register(h: Raw, ui: &Arc<Shared>) {
    if h.is_null() {
        return;
    }
    static REGISTER: Once = Once::new();
    REGISTER.call_once(|| {
        let panel = objc_allocateClassPair(
            objc_getClass(c"NSView".as_ptr()),
            c"AurixonRustPanel".as_ptr(),
            0,
        );
        if !panel.is_null() {
            class_addMethod(
                panel,
                sel_registerName(c"dealloc".as_ptr()),
                dealloc as _,
                c"v@:".as_ptr(),
            );
            objc_registerClassPair(panel);
        }
        let class = objc_allocateClassPair(
            objc_getClass(c"NSObject".as_ptr()),
            c"AurixonRustViewFactory".as_ptr(),
            0,
        );
        if !class.is_null() {
            let proto = objc_getProtocol(c"AUCocoaUIBase".as_ptr());
            if !proto.is_null() {
                class_addProtocol(class, proto);
            }
            class_addMethod(
                class,
                sel_registerName(c"interfaceVersion".as_ptr()),
                version as _,
                c"I@:".as_ptr(),
            );
            class_addMethod(
                class,
                sel_registerName(c"uiViewForAudioUnit:withSize:".as_ptr()),
                make as _,
                c"@@:^v{CGSize=dd}".as_ptr(),
            );
            objc_registerClassPair(class);
        }
    });
    if let Ok(mut m) = instances().lock() {
        m.insert(h as usize, Arc::downgrade(ui));
    }
}
pub(super) fn remove(h: Raw) {
    if let Ok(mut m) = instances().lock() {
        m.remove(&(h as usize));
    }
}
