// SPDX-License-Identifier: GPL-3.0-or-later
// Factory exports and string helpers adapted from vst3-rs 0.3.0 examples/gain.rs.
// See vst3-LICENSE-MIT.txt for its MIT notice.
#![allow(non_upper_case_globals)]
#![allow(non_camel_case_types)]
#![allow(non_snake_case)]

use std::{
    ffi::{c_char, c_void, CString},
    ptr,
    sync::Mutex,
};
use vst3::{uid, Class, ComRef, ComWrapper, Steinberg::Vst::*, Steinberg::*};
mod controller;
mod editor;
mod effects;
mod engine;
mod filters;
mod keyboard;
mod legacy;
mod lfo;
mod panel;
mod params;
mod process;
mod state;
mod unison;
use controller::Controller;
use process::Processor;

const PLUGIN_NAME: &str = "AURIXON";

fn copy_cstring(src: &str, dst: &mut [c_char]) {
    let c_string = CString::new(src).unwrap_or_else(|_| CString::default());
    let bytes = c_string.as_bytes_with_nul();

    for (src, dst) in bytes.iter().zip(dst.iter_mut()) {
        *dst = *src as c_char;
    }

    if bytes.len() > dst.len() {
        if let Some(last) = dst.last_mut() {
            *last = 0;
        }
    }
}

fn copy_wstring(src: &str, dst: &mut [TChar]) {
    let mut len = 0;
    for (src, dst) in src.encode_utf16().zip(dst.iter_mut()) {
        *dst = src as TChar;
        len += 1;
    }

    if len < dst.len() {
        dst[len] = 0;
    } else if let Some(last) = dst.last_mut() {
        *last = 0;
    }
}

// Processor and controller communicate via host state and parameter queues.
// Implement the optional connection point for hosts that query both halves.
macro_rules! base {
    ($ty:ty) => {
        impl IPluginBaseTrait for $ty {
            unsafe fn initialize(&self, _: *mut FUnknown) -> tresult {
                kResultOk
            }
            unsafe fn terminate(&self) -> tresult {
                kResultOk
            }
        }
        impl IConnectionPointTrait for $ty {
            unsafe fn connect(&self, _: *mut IConnectionPoint) -> tresult {
                kResultOk
            }
            unsafe fn disconnect(&self, _: *mut IConnectionPoint) -> tresult {
                kResultOk
            }
            unsafe fn notify(&self, _: *mut IMessage) -> tresult {
                kResultFalse
            }
        }
    };
}
base!(Processor);
base!(Controller);

struct Factory {}

impl Class for Factory {
    type Interfaces = (IPluginFactory2,);
}

impl IPluginFactoryTrait for Factory {
    unsafe fn getFactoryInfo(&self, info: *mut PFactoryInfo) -> tresult {
        let info = &mut *info;

        copy_cstring("AURIXON", &mut info.vendor);
        copy_cstring("https://aurixon.high28.net", &mut info.url);
        copy_cstring("", &mut info.email);
        info.flags = PFactoryInfo_::FactoryFlags_::kUnicode as int32;

        kResultOk
    }

    unsafe fn countClasses(&self) -> i32 {
        2
    }

    unsafe fn getClassInfo(&self, index: i32, info: *mut PClassInfo) -> tresult {
        match index {
            0 => {
                let info = &mut *info;
                info.cid = Processor::CID;
                info.cardinality = PClassInfo_::ClassCardinality_::kManyInstances as int32;
                copy_cstring("Audio Module Class", &mut info.category);
                copy_cstring(PLUGIN_NAME, &mut info.name);

                kResultOk
            }
            1 => {
                let info = &mut *info;
                info.cid = Controller::CID;
                info.cardinality = PClassInfo_::ClassCardinality_::kManyInstances as int32;
                copy_cstring("Component Controller Class", &mut info.category);
                copy_cstring(PLUGIN_NAME, &mut info.name);

                kResultOk
            }
            _ => kInvalidArgument,
        }
    }

    unsafe fn createInstance(
        &self,
        cid: FIDString,
        iid: FIDString,
        obj: *mut *mut c_void,
    ) -> tresult {
        if obj.is_null() || cid.is_null() || iid.is_null() {
            return kInvalidArgument;
        }
        *obj = ptr::null_mut();
        let instance = match ptr::read_unaligned(cid.cast::<TUID>()) {
            Processor::CID => Some(
                ComWrapper::new(Processor::new())
                    .to_com_ptr::<FUnknown>()
                    .unwrap(),
            ),
            Controller::CID => Some(
                ComWrapper::new(Controller::new())
                    .to_com_ptr::<FUnknown>()
                    .unwrap(),
            ),
            _ => None,
        };

        if let Some(instance) = instance {
            let ptr = instance.as_ptr();
            ((*(*ptr).vtbl).queryInterface)(ptr, iid as *mut TUID, obj)
        } else {
            kInvalidArgument
        }
    }
}

#[cfg(target_os = "windows")]
#[no_mangle]
extern "system" fn InitDll() -> bool {
    true
}

#[cfg(target_os = "windows")]
#[no_mangle]
extern "system" fn ExitDll() -> bool {
    true
}

#[cfg(target_os = "macos")]
#[no_mangle]
extern "system" fn bundleEntry(_bundle_ref: *mut c_void) -> bool {
    true
}

#[cfg(target_os = "macos")]
#[no_mangle]
extern "system" fn bundleExit() -> bool {
    true
}

#[cfg(target_os = "linux")]
#[no_mangle]
extern "system" fn ModuleEntry(_library_handle: *mut c_void) -> bool {
    true
}

#[cfg(target_os = "linux")]
#[no_mangle]
extern "system" fn ModuleExit() -> bool {
    true
}

#[no_mangle]
extern "system" fn GetPluginFactory() -> *mut IPluginFactory {
    ComWrapper::new(Factory {})
        .to_com_ptr::<IPluginFactory>()
        .unwrap()
        .into_raw()
}

impl IPluginFactory2Trait for Factory {
    unsafe fn getClassInfo2(&self, index: i32, info: *mut PClassInfo2) -> tresult {
        if info.is_null() {
            return kInvalidArgument;
        }
        let mut basic: PClassInfo = std::mem::zeroed();
        let result = self.getClassInfo(index, &mut basic);
        if result != kResultOk {
            return result;
        }
        let info = &mut *info;
        info.cid = basic.cid;
        info.cardinality = basic.cardinality;
        info.name = basic.name;
        info.category = basic.category;
        info.classFlags = 0;
        copy_cstring(
            if index == 0 { "Instrument|Synth" } else { "" },
            &mut info.subCategories,
        );
        copy_cstring("AURIXON", &mut info.vendor);
        copy_cstring("4.0.0-dev", &mut info.version);
        copy_cstring("VST 3", &mut info.sdkVersion);
        kResultOk
    }
}
mod soundfont;
mod sources;
