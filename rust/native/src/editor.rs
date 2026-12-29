// SPDX-License-Identifier: GPL-3.0-or-later
//! Native editor. The host owns the UI thread and all COM callbacks.
use super::*;
use crate::{
    panel::{Panel, H, W},
    params::{schema, Values},
};
use baseview::Event;
use baseview::*;
use raw_window_handle as raw;
use std::{cell::RefCell, ffi::CStr, num::NonZeroU32, rc::Rc, sync::Arc, time::Duration};
use vst3::ComPtr;
pub type Host = Rc<RefCell<Option<ComPtr<IComponentHandler>>>>;
#[derive(Clone, Copy)]
pub enum Edit {
    State,
    Begin(usize),
    Set(usize, f64),
    End(usize),
}
fn deliver(host: &Host, edit: Edit) {
    let handler = host.borrow().clone();
    if let Some(h) = handler {
        unsafe {
            match edit {
                Edit::State => {
                    if let Some(ext) = h.cast::<IComponentHandler2>() {
                        ext.setDirty(1);
                    }
                    h.restartComponent(RestartFlags_::kParamValuesChanged as i32)
                }
                Edit::Begin(i) => h.beginEdit(schema()[i].id),
                Edit::Set(i, v) => h.performEdit(schema()[i].id, v),
                Edit::End(i) => h.endEdit(schema()[i].id),
            };
        }
    }
}

#[cfg(not(target_os = "linux"))]
mod dispatch {
    use super::*;
    // Windows and Cocoa deliver window events directly on the attaching thread.
    thread_local! {static HOSTS:RefCell<std::collections::HashMap<usize,Host>>=RefCell::default();}
    #[derive(Clone)]
    pub struct Sender(
        pub usize,
        #[cfg(target_os = "macos")] pub Option<Arc<dyn Fn(Edit) + Send + Sync>>,
    );
    impl Sender {
        pub fn send(&self, edit: Edit) {
            #[cfg(target_os = "macos")]
            if let Some(au) = &self.1 {
                return au(edit);
            }
            let h = HOSTS.with(|m| m.borrow().get(&self.0).cloned());
            if let Some(host) = h {
                deliver(&host, edit)
            }
        }
    }
    pub struct Bridge(pub Sender);
    impl Bridge {
        pub fn new(h: Host) -> Self {
            let k = Rc::as_ptr(&h) as usize;
            HOSTS.with(|m| m.borrow_mut().insert(k, h));
            Self(Sender(
                k,
                #[cfg(target_os = "macos")]
                None,
            ))
        }
    }
    impl Drop for Bridge {
        fn drop(&mut self) {
            HOSTS.with(|m| m.borrow_mut().remove(&self.0 .0));
        }
    }
}
#[cfg(target_os = "linux")]
mod dispatch {
    use super::*;
    use vst3::Steinberg::Linux::*;
    // X11 events run on their own thread. Only the host run loop may touch COM.
    #[derive(Clone, Default)]
    pub struct Sender(Arc<Mutex<Vec<Edit>>>);
    impl Sender {
        pub fn send(&self, edit: Edit) {
            let mut q = self.0.lock().unwrap();
            if let (Some(Edit::Set(i, old)), Edit::Set(j, v)) = (q.last_mut(), edit) {
                if *i == j {
                    *old = v;
                    return;
                }
            }
            q.push(edit);
        }
    }
    struct Timer(Host, Sender);
    impl Class for Timer {
        type Interfaces = (ITimerHandler,);
    }
    impl ITimerHandlerTrait for Timer {
        unsafe fn onTimer(&self) {
            let edits = std::mem::take(&mut *self.1 .0.lock().unwrap());
            for edit in edits {
                deliver(&self.0, edit);
            }
        }
    }
    pub struct Bridge(pub Sender, ComPtr<IRunLoop>, ComPtr<ITimerHandler>);
    impl Bridge {
        pub unsafe fn register(h: Host, frame: *mut IPlugFrame) -> Option<Self> {
            let r = ComRef::from_raw(frame)?.cast::<IRunLoop>()?;
            let q = Sender::default();
            let t = ComWrapper::new(Timer(h, q.clone())).to_com_ptr::<ITimerHandler>()?;
            if r.registerTimer(t.as_ptr(), 16) != kResultOk {
                return None;
            }
            Some(Self(q, r, t))
        }
    }
    impl Drop for Bridge {
        fn drop(&mut self) {
            unsafe {
                self.1.unregisterTimer(self.2.as_ptr());
                self.2.onTimer();
            }
        }
    }
}
use dispatch::{Bridge, Sender};
struct Parent(raw::RawWindowHandle);
impl raw::HasWindowHandle for Parent {
    fn window_handle(&self) -> Result<raw::WindowHandle<'_>, raw::HandleError> {
        Ok(unsafe { raw::WindowHandle::borrow_raw(self.0) })
    }
}
#[cfg(target_os = "windows")]
const PLATFORM: &[u8] = b"HWND";
#[cfg(target_os = "linux")]
const PLATFORM: &[u8] = b"X11EmbedWindowID";
#[cfg(target_os = "macos")]
const PLATFORM: &[u8] = b"NSView";

pub struct View {
    model: Arc<panel::Model>,
    values: Arc<Values>,
    host: Host,
    bridge: RefCell<Option<Bridge>>,
    window: RefCell<Option<Window>>,
}
impl View {
    pub fn create(values: Arc<Values>, host: Host, model: Arc<panel::Model>) -> *mut IPlugView {
        ComWrapper::new(Self {
            model,
            values,
            host,
            bridge: RefCell::default(),
            window: RefCell::default(),
        })
        .to_com_ptr::<IPlugView>()
        .unwrap()
        .into_raw()
    }
    fn close(&self) {
        let old = self.window.take();
        if let Some(w) = old {
            w.close()
        }
        self.bridge.take();
    }
}
impl Drop for View {
    fn drop(&mut self) {
        self.close()
    }
}
impl Class for View {
    type Interfaces = (IPlugView,);
}
impl IPlugViewTrait for View {
    unsafe fn isPlatformTypeSupported(&self, t: FIDString) -> tresult {
        if !t.is_null() && CStr::from_ptr(t).to_bytes() == PLATFORM {
            kResultOk
        } else {
            kResultFalse
        }
    }
    unsafe fn attached(&self, parent: *mut c_void, t: FIDString) -> tresult {
        if parent.is_null()
            || self.isPlatformTypeSupported(t) != kResultOk
            || self.window.borrow().is_some()
        {
            return kResultFalse;
        }
        #[cfg(target_os = "windows")]
        let p = raw::Win32WindowHandle::new(std::num::NonZeroIsize::new(parent as isize).unwrap());
        #[cfg(target_os = "macos")]
        let p = raw::AppKitWindowHandle::new(ptr::NonNull::new(parent).unwrap());
        #[cfg(target_os = "linux")]
        let p = raw::XlibWindowHandle::new(parent as usize as _);
        let parent = Parent(p.into());
        #[cfg(not(target_os = "linux"))]
        self.bridge.replace(Some(Bridge::new(self.host.clone())));
        let Some(tx) = self.bridge.borrow().as_ref().map(|b| b.0.clone()) else {
            return kResultFalse;
        };
        let values = self.values.clone();
        let model = self.model.clone();
        #[cfg(target_os = "macos")]
        let size = dpi::LogicalSize::new(W as f64, H as f64);
        #[cfg(not(target_os = "macos"))]
        let size = dpi::PhysicalSize::new(W, H);
        let settings = WindowSettings::new()
            .with_title("AURIXON")
            .with_parent(&parent)
            .with_size(size)
            .with_resizable(false);
        match Window::create(settings, move |ctx| {
            Canvas::new(ctx, values, Some(tx), model)
        }) {
            Ok(w) if w.show().is_ok() => {
                self.window.replace(Some(w));
                kResultOk
            }
            _ => {
                self.close();
                kResultFalse
            }
        }
    }
    unsafe fn removed(&self) -> tresult {
        self.close();
        kResultOk
    }
    unsafe fn onWheel(&self, _: f32) -> tresult {
        kResultFalse
    }
    unsafe fn onKeyDown(&self, _: char16, _: i16, _: i16) -> tresult {
        kResultFalse
    }
    unsafe fn onKeyUp(&self, _: char16, _: i16, _: i16) -> tresult {
        kResultFalse
    }
    unsafe fn getSize(&self, r: *mut ViewRect) -> tresult {
        if r.is_null() {
            return kInvalidArgument;
        }
        *r = ViewRect {
            left: 0,
            top: 0,
            right: W as i32,
            bottom: H as i32,
        };
        kResultOk
    }
    unsafe fn onSize(&self, r: *mut ViewRect) -> tresult {
        if r.is_null() {
            kInvalidArgument
        } else {
            kResultOk
        }
    }
    unsafe fn onFocus(&self, _: TBool) -> tresult {
        kResultOk
    }
    unsafe fn setFrame(&self, _frame: *mut IPlugFrame) -> tresult {
        #[cfg(target_os = "linux")]
        {
            self.bridge
                .replace(Bridge::register(self.host.clone(), _frame));
        }
        kResultOk
    }
    unsafe fn canResize(&self) -> tresult {
        kResultFalse
    }
    unsafe fn checkSizeConstraint(&self, r: *mut ViewRect) -> tresult {
        self.getSize(r)
    }
}

struct Canvas {
    ctx: WindowContext,
    surface: RefCell<softbuffer::Surface<WindowContext, WindowContext>>,
    panel: RefCell<Panel>,
    tx: Option<Sender>,
    _timer: TimerHandle,
}
impl Canvas {
    fn new(
        ctx: WindowContext,
        values: Arc<Values>,
        tx: Option<Sender>,
        model: Arc<panel::Model>,
    ) -> Result<Self, HandlerError> {
        let d = softbuffer::Context::new(ctx.clone())?;
        let surface = softbuffer::Surface::new(&d, ctx.clone())?;
        let timer = ctx.create_timer(Duration::from_millis(40))?;
        Ok(Self {
            ctx,
            surface: RefCell::new(surface),
            panel: RefCell::new(Panel::new(values, model)),
            tx,
            _timer: timer,
        })
    }
}
impl Drop for Canvas {
    fn drop(&mut self) {
        if let Some(e) = self.panel.get_mut().release() {
            if let Some(tx) = &self.tx {
                tx.send(e)
            }
        }
    }
}
impl WindowHandler for Canvas {
    fn draw(&self) -> Result<(), HandlerError> {
        let sz = self.ctx.size().physical;
        let (Some(w), Some(h)) = (NonZeroU32::new(sz.width), NonZeroU32::new(sz.height)) else {
            return Ok(());
        };
        let mut s = self.surface.borrow_mut();
        s.resize(w, h)?;
        let mut target = s.buffer_mut()?;
        let mut panel = self.panel.borrow_mut();
        let pix = panel.draw();
        for (y, row) in target.chunks_exact_mut(sz.width as usize).enumerate() {
            let off = (y * H as usize / sz.height as usize) * W as usize;
            for (x, d) in row.iter_mut().enumerate() {
                let p = pix.pixels()[off + x * W as usize / sz.width as usize];
                *d = ((p.red() as u32) << 16) | ((p.green() as u32) << 8) | p.blue() as u32;
            }
        }
        target.present()?;
        Ok(())
    }
    fn resized(&self, _: WindowSize) -> Result<(), HandlerError> {
        self.ctx.request_redraw();
        Ok(())
    }
    fn on_timer(&self, _: &TimerHandle) {
        let loaded = self.panel.borrow_mut().finish_load();
        if let Some(e) = loaded {
            if let Some(tx) = &self.tx {
                tx.send(e)
            }
        }
        if self.panel.borrow().changed() {
            self.ctx.request_redraw()
        }
    }
    fn on_event(&self, e: Event) -> EventStatus {
        let sz = self.ctx.size().physical;
        let mut p = self.panel.borrow_mut();
        let edits = match e {
            Event::Keyboard(ref k) if p.input(k) => Vec::new(),
            Event::Window(WindowEvent::Unfocused | WindowEvent::WillClose) => {
                p.release().into_iter().collect()
            }
            Event::Mouse(
                MouseEvent::DragEntered {
                    data: DropData::Files(ref files),
                    ..
                }
                | MouseEvent::DragMoved {
                    data: DropData::Files(ref files),
                    ..
                },
            ) if files.len() == 1 && Panel::accepts(&files[0]) => {
                return EventStatus::AcceptDrop(DropEffect::Copy)
            }
            Event::Mouse(MouseEvent::DragDropped {
                data: DropData::Files(files),
                position,
                ..
            }) if files.len() == 1 => {
                if p.drop_file(
                    &files[0],
                    position.x as f32 * W as f32 / sz.width.max(1) as f32,
                    position.y as f32 * H as f32 / sz.height.max(1) as f32,
                ) {
                    drop(p);
                    self.ctx.request_redraw();
                    return EventStatus::AcceptDrop(DropEffect::Copy);
                }
                return EventStatus::Ignored;
            }
            Event::Mouse(MouseEvent::CursorMoved { position, .. }) => p.motion(
                (position.x * W as f64 / sz.width.max(1) as f64) as f32,
                (position.y * H as f64 / sz.height.max(1) as f64) as f32,
            ),
            Event::Mouse(MouseEvent::ButtonPressed {
                button: MouseButton::Left,
                ..
            }) => p.press(false),
            Event::Mouse(MouseEvent::ButtonPressed {
                button: MouseButton::Right,
                ..
            }) => p.press(true),
            Event::Mouse(MouseEvent::ButtonReleased { .. }) => p.release().into_iter().collect(),
            Event::Mouse(MouseEvent::WheelScrolled {
                delta: ScrollDelta::Lines { y, .. } | ScrollDelta::Pixels { y, .. },
                ..
            }) => {
                p.scroll(y);
                Vec::new()
            }
            _ => return EventStatus::Ignored,
        };
        let redraw = p.changed();
        drop(p);
        for e in edits {
            if let Some(tx) = &self.tx {
                tx.send(e)
            }
        }
        if redraw {
            self.ctx.request_redraw()
        }
        EventStatus::Captured
    }
}

#[cfg(feature = "standalone")]
pub fn desktop(values: Arc<Values>, model: Arc<panel::Model>) -> Result<(), baseview::Error> {
    let settings = WindowSettings::new()
        .with_title("AURIXON")
        .with_size(dpi::LogicalSize::new(W as f64, H as f64))
        .with_resizable(true);
    let window = Window::create(settings, move |ctx| Canvas::new(ctx, values, None, model))?;
    window.show()?;
    window.run_until_closed()
}

#[cfg(target_os = "macos")]
pub fn au_window(
    parent: ptr::NonNull<c_void>,
    values: Arc<Values>,
    model: Arc<panel::Model>,
    notify: Arc<dyn Fn(Edit) + Send + Sync>,
) -> Option<Window> {
    let parent = Parent(raw::AppKitWindowHandle::new(parent).into());
    let settings = WindowSettings::new()
        .with_title("AURIXON")
        .with_parent(&parent)
        .with_size(dpi::LogicalSize::new(W as f64, H as f64))
        .with_resizable(false);
    let sender = Sender(0, Some(notify));
    let w = Window::create(settings, move |ctx| {
        Canvas::new(ctx, values, Some(sender), model)
    })
    .ok()?;
    if w.show().is_err() {
        w.close();
        return None;
    }
    Some(w)
}
