// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use std::mem::size_of;
#[repr(C)]
#[derive(Default, Clone, Copy)]
pub(super) struct Host {
    pub data: usize,
    pub tempo: Option<unsafe extern "C" fn(Raw, *mut f64, *mut f64) -> Status>,
    other: [usize; 3],
}
#[derive(Clone, Copy)]
pub(super) struct Config {
    pub rate: f64,
    pub frames: u32,
    pub host: Host,
    pub allocate: bool,
    offline: u32,
}
impl Default for Config {
    fn default() -> Self {
        Self {
            rate: 44100.,
            frames: 4096,
            host: Host::default(),
            allocate: true,
            offline: 0,
        }
    }
}
#[repr(C)]
#[derive(PartialEq, Clone, Copy)]
struct Format {
    rate: f64,
    format: u32,
    flags: u32,
    packet_bytes: u32,
    packet_frames: u32,
    frame_bytes: u32,
    channels: u32,
    bits: u32,
    reserved: u32,
}
fn format(rate: f64) -> Format {
    Format {
        rate,
        format: u32::from_be_bytes(*b"lpcm"),
        flags: 41,
        packet_bytes: 4,
        packet_frames: 1,
        frame_bytes: 4,
        channels: 2,
        bits: 32,
        reserved: 0,
    }
}
#[repr(C)]
struct Info {
    name: [u8; 52],
    unit_name: Raw,
    clump: u32,
    cf_name: Raw,
    unit: u32,
    min: f32,
    max: f32,
    default: f32,
    flags: u32,
}
fn describe(id: u32, scope: u32, el: u32) -> Result<(u32, bool), i32> {
    if id == 11 && scope <= 2 {
        return Ok((4, false));
    }
    if id == 3 && matches!(scope, 1 | 2) {
        return Ok((0, false));
    }
    if !matches!((id, scope), (2 | 8 | 51, 2) | (_, 0)) {
        return Err(SCOPE);
    }
    if id == 4 {
        if param(el).is_none() {
            return Err(BAD_PARAM);
        }
    } else if el != 0 {
        return Err(ELEMENT);
    }
    let (size, w) = match id {
        #[cfg(target_os = "macos")]
        0 | 50 => (size_of::<Raw>(), true),
        #[cfg(target_os = "macos")]
        31 | 36 => (size_of::<[Raw; 2]>(), id == 36),
        2 => (8, true),
        3 => (
            4 * schema().iter().filter(|p| !p.name.is_empty()).count(),
            false,
        ),
        4 => (size_of::<Info>(), false),
        8 => (size_of::<Format>(), true),
        12 | 20 => (8, false),
        13 | 22 => (4, false),
        14 | 37 | 51 => (4, true),
        27 => (size_of::<Host>(), true),
        _ => return Err(BAD_PROP),
    };
    Ok((size as u32, w))
}
pub(super) unsafe extern "C" fn info(
    _u: &Unit,
    id: u32,
    scope: u32,
    el: u32,
    len: *mut u32,
    write: *mut u8,
) -> Status {
    match describe(id, scope, el) {
        Ok((n, w)) => {
            if !len.is_null() {
                *len = n
            }
            if !write.is_null() {
                *write = w as u8
            }
            0
        }
        Err(e) => e,
    }
}
pub(super) unsafe extern "C" fn get(
    u: &Unit,
    id: u32,
    scope: u32,
    el: u32,
    data: Raw,
    len: *mut u32,
) -> Status {
    if len.is_null() {
        return INVALID;
    }
    let n = match describe(id, scope, el) {
        Ok((n, _)) => n,
        Err(e) => return e,
    };
    if n == 0 {
        *len = 0;
        return 0;
    }
    if data.is_null() || *len < n {
        return INVALID;
    }
    *len = n;
    let Ok(c) = u.cfg.try_lock().map(|c| *c) else {
        return BUSY;
    };
    macro_rules! put {
        ($v:expr) => {
            ptr::write_unaligned(data.cast(), $v)
        };
    }
    match id {
        #[cfg(target_os = "macos")]
        0 | 50 | 31 | 36 => return apple::get(u, id, data),
        2 => put!(c.rate),
        3 => {
            for (i, p) in schema().iter().filter(|p| !p.name.is_empty()).enumerate() {
                ptr::write_unaligned(data.cast::<u32>().add(i), p.id)
            }
        }
        4 => {
            let Some(i) = param(el) else { return BAD_PARAM };
            let p = &schema()[i];
            let mut name = [0; 52];
            for (d, s) in name[..51].iter_mut().zip(p.label.bytes()) {
                *d = s
            }
            let unit = match p.steps {
                0 => 0,
                1 => 2,
                _ => 1,
            };
            #[cfg(target_os = "macos")]
            let (cf_name, flags) = (apple::string(&p.label), (3 << 30) | (1 << 27) | (1 << 4));
            #[cfg(not(target_os = "macos"))]
            let (cf_name, flags) = (ptr::null_mut(), 3 << 30);
            put!(Info {
                name,
                unit_name: ptr::null_mut(),
                clump: 0,
                cf_name,
                unit,
                min: 0.,
                max: scale(i) as f32,
                default: (p.default * scale(i)) as f32,
                flags
            })
        }
        8 => put!(format(c.rate)),
        11 => put!(u32::from(scope != 1)),
        12 => put!(0f64),
        13 => put!([0i16, 2]),
        14 => put!(c.frames),
        20 => put!(10f64),
        22 => put!(u.last.swap(0, AcqRel)),
        27 => put!(c.host),
        37 => put!(c.offline),
        51 => put!(c.allocate as u32),
        _ => return BAD_PROP,
    }
    0
}
pub(super) unsafe extern "C" fn set(
    u: &Unit,
    id: u32,
    scope: u32,
    el: u32,
    data: *const c_void,
    len: u32,
) -> Status {
    let n = match describe(id, scope, el) {
        Ok((n, true)) => n,
        Ok(_) => return -10865,
        Err(e) => return e,
    };
    if data.is_null() || !(len == n || id == 27 && len == 32) {
        return INVALID;
    }
    if id == 36 {
        #[cfg(target_os = "macos")]
        if !apple::set_preset(u, data) {
            return VALUE;
        }
    } else if matches!(id, 0 | 50) {
        #[cfg(target_os = "macos")]
        if !apple::restore(u, ptr::read_unaligned(data.cast())) {
            return VALUE;
        }
    } else {
        let Ok(mut c) = u.cfg.try_lock() else {
            return BUSY;
        };
        if u.active.load(Acquire) && matches!(id, 2 | 8 | 14 | 51) {
            return -10849;
        }
        let word = ptr::read_unaligned(data.cast::<u32>());
        match id {
            2 | 8 => {
                let rate = ptr::read_unaligned(data.cast::<f64>());
                if !(8000.0..=384000.0).contains(&rate)
                    || id == 8 && ptr::read_unaligned(data.cast::<Format>()) != format(rate)
                {
                    return FORMAT;
                }
                c.rate = rate;
            }
            14 if (1..=65536).contains(&word) => c.frames = word,
            27 => {
                c.host = Host::default();
                ptr::copy_nonoverlapping(
                    data.cast::<u8>(),
                    ptr::addr_of_mut!(c.host).cast(),
                    len as usize,
                )
            }
            37 => c.offline = word,
            51 => c.allocate = word != 0,
            _ => return VALUE,
        }
    }
    if let Ok(l) = u.listeners.lock().map(|l| l.clone()) {
        for (k, f, d) in l {
            if id == k {
                f(d as Raw, u.ui.handle.load(Acquire), id, scope, el)
            }
        }
    }
    0
}
