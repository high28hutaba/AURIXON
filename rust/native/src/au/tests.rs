// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
unsafe fn unit() -> *mut Unit {
    let p = aurixonFactory([KIND, ID, ID, 0, 0].as_ptr());
    assert!(!p.is_null());
    assert_eq!(((*p).interface.open)(&*p, ptr::null_mut()), 0);
    p
}
#[test]
fn au_parameter_identity_and_chunk() {
    unsafe {
        assert!(aurixonFactory([0; 5].as_ptr()).is_null());
        let p = unit();
        let u = &*p;
        assert!(lookup(-1).is_null());
        for i in [1, 2, 3, 4, 5, 6, 7, 9, 10, 11, 14, 15, 16, 17, 18, 257] {
            assert!(!lookup(i).is_null())
        }
        let mut len = 0;
        assert_eq!(props::info(u, 3, 0, 0, &mut len, ptr::null_mut()), 0);
        let mut ids = vec![0u32; len as usize / 4];
        assert_eq!(props::get(u, 3, 0, 0, ids.as_mut_ptr().cast(), &mut len), 0);
        assert_eq!(ids.len(), 2216);
        for &id in &ids {
            let mut f = 0.;
            assert_eq!(get_param(u, id, 0, 0, &mut f), 0);
            assert!(f.is_finite())
        }
        let i = crate::params::key("macro_control_1");
        let id = schema()[i].id;
        assert_eq!(set_param(u, id, 0, 0, 0.31, 0), 0);
        let state = u.ui.synth.au_state().unwrap();
        assert!(serde_json::from_slice::<serde_json::Value>(&state).is_ok());
        assert_eq!(set_param(u, id, 0, 0, 0.9, 0), 0);
        assert!(u.ui.restore(&state));
        let mut v = 0.;
        assert_eq!(get_param(u, id, 0, 0, &mut v), 0);
        assert_eq!(v, 0.31);
        assert_eq!(close(p), 0);
    }
}
#[test]
fn au_buffer_contract_and_midi_timing() {
    unsafe {
        let p = unit();
        let u = &*p;
        let mut list = List {
            count: 2,
            buffers: [Buffer {
                channels: 1,
                bytes: 0,
                data: ptr::null_mut(),
            }; 2],
        };
        let mut flags = 0;
        let mut block = |n, l: &mut List| render(u, &mut flags, ptr::null(), 0, n, l);
        assert_eq!(block(512, &mut list), -10867);
        let rate = 48000f64;
        assert_eq!(props::set(u, 2, 2, 0, ptr::addr_of!(rate).cast(), 8), 0);
        assert_eq!(initialize(u), 0);
        assert_eq!(block(4097, &mut list), -10874);
        assert_eq!(midi(u, 0x90, 60, 112, 128), 0);
        assert_eq!(midi(u, 0x80, 60, 0, 540), 0);
        assert_eq!(block(512, &mut list), 0);
        for b in list.buffers {
            let samples = std::slice::from_raw_parts(b.data, 512);
            assert!(samples[..128].iter().all(|&x| x == 0.));
            assert!(samples[128..].iter().any(|&x| x.abs() > 1e-6));
            assert!(samples.iter().all(|x| x.is_finite()));
        }
        assert_eq!(u.audio.lock().unwrap().events[0].0, 28);
        assert_eq!(block(512, &mut list), 0);
        assert!(u.audio.lock().unwrap().events.is_empty());
        assert_eq!(reset(u, 0, 0), 0);
        assert_eq!(uninitialize(u), 0);
        assert_eq!(close(p), 0);
    }
}

#[test]
fn au_scheduled_automation_and_host_output() {
    unsafe {
        let p = unit();
        let u = &*p;
        let i = crate::params::key("macro_control_1");
        let id = schema()[i].id;
        assert_eq!(initialize(u), 0);
        assert_eq!(set_param(u, id, 0, 0, 0., 0), 0);
        let event = Event {
            scope: 0,
            element: 0,
            id,
            kind: 1,
            body: [64, 0.75f32.to_bits(), 0, 0],
        };
        assert_eq!(schedule(u, &event, 1), 0);
        let mut samples = [[9f32; 66]; 2];
        let mut output = List {
            count: 2,
            buffers: samples.each_mut().map(|s| Buffer {
                channels: 1,
                bytes: 256,
                data: s.as_mut_ptr().add(1),
            }),
        };
        let mut flags = 0;
        assert_eq!(render(u, &mut flags, ptr::null(), 0, 64, &mut output), 0);
        assert_eq!(flags & 16, 16);
        assert_eq!(u.ui.synth.values.normalized(i), 0.);
        assert_eq!(render(u, &mut flags, ptr::null(), 0, 64, &mut output), 0);
        assert_eq!(u.ui.synth.values.normalized(i), 0.75);
        for channel in samples {
            assert_eq!((channel[0], channel[65]), (9., 9.));
            assert!(channel[1..65].iter().all(|&v| v == 0.));
        }
        assert_eq!(uninitialize(u), 0);
        assert_eq!(close(p), 0);
    }
}
