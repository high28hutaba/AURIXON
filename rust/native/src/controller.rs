// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use params::{index, schema, Values, MIDI};
use state::Patch;
use std::sync::Arc;
pub struct Controller(Arc<Values>, editor::Host, pub(crate) Arc<panel::Model>);
impl IPluginBaseTrait for Controller {
    unsafe fn initialize(&self, _: *mut FUnknown) -> tresult {
        kResultOk
    }
    unsafe fn terminate(&self) -> tresult {
        self.1.take();
        kResultOk
    }
}
impl IConnectionPointTrait for Controller {
    unsafe fn connect(&self, _: *mut IConnectionPoint) -> tresult {
        kResultOk
    }
    unsafe fn disconnect(&self, _: *mut IConnectionPoint) -> tresult {
        kResultOk
    }
    unsafe fn notify(&self, m: *mut IMessage) -> tresult {
        if let Some(m) = bridge::lookup(m) {
            *self.2.monitor.lock().unwrap() = m;
            kResultOk
        } else {
            kResultFalse
        }
    }
}
impl Controller {
    pub const CID: TUID = uid(0xABCDEF01, 0x1234ABCD, 0x41757278, 0x41757278);
    pub fn new() -> Self {
        Self(Arc::default(), Default::default(), Default::default())
    }
}
impl Class for Controller {
    type Interfaces = (IEditController, IMidiMapping, IConnectionPoint);
}
impl IMidiMappingTrait for Controller {
    unsafe fn getMidiControllerAssignment(
        &self,
        bus: i32,
        channel: i16,
        cc: CtrlNumber,
        id: *mut ParamID,
    ) -> tresult {
        if bus != 0 || !(0..16).contains(&channel) || !(0..130).contains(&cc) || id.is_null() {
            return kResultFalse;
        }
        *id = MIDI + channel as u32 * 130 + cc as u32;
        kResultOk
    }
}
impl IEditControllerTrait for Controller {
    unsafe fn setComponentState(&self, stream: *mut IBStream) -> tresult {
        let Some(patch) = Patch::read(stream) else {
            return kResultFalse;
        };
        self.0.restore(&patch.document["settings"]);
        self.2.restore(patch.document);
        kResultOk
    }
    unsafe fn setState(&self, _: *mut IBStream) -> tresult {
        kNotImplemented
    }
    unsafe fn getState(&self, _: *mut IBStream) -> tresult {
        kNotImplemented
    }
    unsafe fn getParameterCount(&self) -> i32 {
        schema().len() as i32
    }
    unsafe fn getParameterInfo(&self, i: i32, info: *mut ParameterInfo) -> tresult {
        let Some(p) = schema().get(i as usize) else {
            return kInvalidArgument;
        };
        let Some(out) = info.as_mut() else {
            return kInvalidArgument;
        };
        out.id = p.id;
        out.stepCount = p.steps;
        out.defaultNormalizedValue = p.default;
        out.unitId = 0;
        out.flags = p.flags;
        copy_wstring(p.label, &mut out.title);
        copy_wstring(p.label, &mut out.shortTitle);
        copy_wstring("", &mut out.units);
        kResultOk
    }
    unsafe fn getParamStringByValue(&self, id: u32, n: f64, s: *mut String128) -> tresult {
        let Some(i) = index(id) else {
            return kInvalidArgument;
        };
        if s.is_null() {
            return kInvalidArgument;
        }
        copy_wstring(&schema()[i].text(n), &mut *s);
        kResultOk
    }
    unsafe fn getParamValueByString(&self, id: u32, s: *mut TChar, n: *mut f64) -> tresult {
        let Some(i) = index(id) else {
            return kInvalidArgument;
        };
        if s.is_null() || n.is_null() {
            return kInvalidArgument;
        }
        let mut len = 0;
        while len < 128 && *s.add(len) != 0 {
            len += 1
        }
        let text = String::from_utf16_lossy(std::slice::from_raw_parts(s, len));
        let Some(value) = schema()[i].parse(&text) else {
            return kResultFalse;
        };
        *n = value;
        kResultOk
    }
    unsafe fn normalizedParamToPlain(&self, id: u32, n: f64) -> f64 {
        index(id).map_or(0., |i| schema()[i].plain(n))
    }
    unsafe fn plainParamToNormalized(&self, id: u32, v: f64) -> f64 {
        index(id).map_or(0., |i| schema()[i].norm(v))
    }
    unsafe fn getParamNormalized(&self, id: u32) -> f64 {
        index(id).map_or(0., |i| self.0.normalized(i))
    }
    unsafe fn setParamNormalized(&self, id: u32, n: f64) -> tresult {
        let Some(i) = index(id) else {
            return kInvalidArgument;
        };
        self.0.set(i, n);
        kResultOk
    }
    unsafe fn setComponentHandler(&self, handler: *mut IComponentHandler) -> tresult {
        self.1
            .replace(ComRef::from_raw(handler).map(|h| h.to_com_ptr()));
        kResultOk
    }
    unsafe fn createView(&self, name: *const c_char) -> *mut IPlugView {
        if name.is_null() || std::ffi::CStr::from_ptr(name).to_bytes() != b"editor" {
            return ptr::null_mut();
        }
        editor::View::create(self.0.clone(), self.1.clone(), self.2.clone())
    }
}
