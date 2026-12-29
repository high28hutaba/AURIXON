// SPDX-License-Identifier: GPL-3.0-or-later
//! AU properties returning retained Core Foundation objects.
use super::*;
const NIL: Raw = ptr::null_mut();
#[link(name = "CoreFoundation", kind = "framework")]
extern "C" {
    static kCFTypeDictionaryKeyCallBacks: u8;
    static kCFTypeDictionaryValueCallBacks: u8;
    fn CFDictionaryCreateMutable(a: Raw, n: isize, k: *const u8, v: *const u8) -> Raw;
    fn CFDictionarySetValue(d: Raw, k: Raw, v: Raw);
    fn CFDictionaryGetValue(d: Raw, k: Raw) -> Raw;
    fn CFDictionaryGetTypeID() -> usize;
    fn CFStringCreateWithBytes(a: Raw, p: *const u8, n: isize, enc: u32, external: u8) -> Raw;
    fn CFNumberCreate(a: Raw, kind: isize, p: *const i32) -> Raw;
    fn CFDataCreate(a: Raw, data: *const u8, n: isize) -> Raw;
    fn CFDataGetLength(d: Raw) -> isize;
    fn CFDataGetTypeID() -> usize;
    fn CFDataGetBytePtr(d: Raw) -> *const u8;
    fn CFGetTypeID(obj: Raw) -> usize;
    fn CFRelease(obj: Raw);
    fn CFBundleGetBundleWithIdentifier(id: Raw) -> Raw;
    fn CFBundleCopyBundleURL(bundle: Raw) -> Raw;
}
unsafe fn string(s: &str) -> Raw {
    CFStringCreateWithBytes(NIL, s.as_ptr(), s.len() as isize, 0x08000100, 0)
}
unsafe fn insert(d: Raw, key: &str, v: Raw) {
    let k = string(key);
    CFDictionarySetValue(d, k, v);
    CFRelease(k);
    CFRelease(v);
}
#[repr(C)]
struct Preset {
    number: i32,
    name: Raw,
}
pub(super) unsafe fn get(u: &Unit, id: u32, out: Raw) -> Status {
    match id {
        31 => {
            let key = string("audio.vial.synth.component");
            let bundle = CFBundleGetBundleWithIdentifier(key);
            CFRelease(key);
            if bundle.is_null() {
                return BAD_PROP;
            }
            let url = CFBundleCopyBundleURL(bundle);
            if url.is_null() {
                return BAD_PROP;
            }
            ptr::write_unaligned(out.cast(), [url, string("AurixonRustViewFactory")]);
        }
        36 => ptr::write_unaligned(
            out.cast(),
            Preset {
                number: -1,
                name: string("AURIXON"),
            },
        ),
        _ => {
            let Some(mut bytes) = u.ui.synth.au_state() else {
                return BUSY;
            };
            let d = CFDictionaryCreateMutable(
                NIL,
                0,
                ptr::addr_of!(kCFTypeDictionaryKeyCallBacks),
                ptr::addr_of!(kCFTypeDictionaryValueCallBacks),
            );
            for (k, n) in [
                ("version", 0),
                ("type", KIND),
                ("subtype", ID),
                ("manufacturer", ID),
            ] {
                insert(d, k, CFNumberCreate(NIL, 3, &(n as i32)))
            }
            insert(d, "name", string("AURIXON"));
            // Match the 3.x stream.writeString convention without the VST trailer.
            bytes.push(0);
            insert(
                d,
                "jucePluginState",
                CFDataCreate(NIL, bytes.as_ptr(), bytes.len() as isize),
            );
            ptr::write_unaligned(out.cast(), d);
        }
    }
    0
}
pub(super) unsafe fn restore(u: &Unit, d: Raw) -> bool {
    if d.is_null() || CFGetTypeID(d) != CFDictionaryGetTypeID() {
        return false;
    }
    let k = string("jucePluginState");
    let data = CFDictionaryGetValue(d, k);
    CFRelease(k);
    if data.is_null() || CFGetTypeID(data) != CFDataGetTypeID() {
        return false;
    }
    let len = CFDataGetLength(data);
    (1..=256 * 1024 * 1024).contains(&len)
        && u.ui.restore(std::slice::from_raw_parts(
            CFDataGetBytePtr(data),
            len as usize,
        ))
}
#[test]
fn cf_roundtrip() {
    unsafe {
        let unit = aurixonFactory([KIND, ID, ID, 0, 0].as_ptr());
        let mut dict = NIL;
        assert_eq!(get(&*unit, 0, ptr::addr_of_mut!(dict).cast()), 0);
        assert!(restore(&*unit, dict));
        CFRelease(dict);
        close(unit);
    }
}
