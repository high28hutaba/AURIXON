// SPDX-License-Identifier: GPL-3.0-or-later

use std::ffi::c_void;

const ORIGINAL: i32 = 9;
const EXTENDED: i32 = 4;
const INSTANCES: i32 = 8;
const ORIGINAL_END: i32 = ORIGINAL * INSTANCES;
const EXTENDED_END: i32 = ORIGINAL_END + EXTENDED * INSTANCES;

// The first two generations of racks stored each copy as a row of effect
// types. From Limiter onwards each new type appends a pool of eight slots.
#[no_mangle]
extern "C" fn aurixon_effect_slot(kind: i32, instance: i32) -> i32 {
    let index = if kind < ORIGINAL {
        instance * ORIGINAL + kind
    } else if kind < ORIGINAL + EXTENDED {
        ORIGINAL_END + instance * EXTENDED + kind - ORIGINAL
    } else {
        EXTENDED_END + (kind - ORIGINAL - EXTENDED) * INSTANCES + instance
    };
    index + 1
}

#[repr(C)]
#[derive(Debug, PartialEq)]
pub struct Effect {
    pub kind: i32,
    pub instance: i32,
}

#[no_mangle]
pub extern "C" fn aurixon_effect_for_slot(slot: i32) -> Effect {
    let index = slot - 1;
    if index < ORIGINAL_END {
        Effect {
            kind: index % ORIGINAL,
            instance: index / ORIGINAL,
        }
    } else if index < EXTENDED_END {
        let index = index - ORIGINAL_END;
        Effect {
            kind: ORIGINAL + index % EXTENDED,
            instance: index / EXTENDED,
        }
    } else {
        let index = index - EXTENDED_END;
        Effect {
            kind: ORIGINAL + EXTENDED + index / INSTANCES,
            instance: index % INSTANCES,
        }
    }
}

type ProcessEffect = unsafe extern "C" fn(*mut c_void, usize, *const f32, i32) -> *const f32;

// The adapter lends the chain to this call. Each effect returns its own aligned
// output or the original input when disabled. No buffer survives this block.
#[no_mangle]
unsafe extern "C" fn aurixon_effect_chain(
    slots: *const f32,
    slot_count: usize,
    context: *mut c_void,
    process: ProcessEffect,
    dry: *const f32,
    output: *mut f32,
    frames: i32,
    lanes: usize,
    mix: f32,
) {
    if frames <= 0 {
        return;
    }
    let mut wet = dry;
    if slot_count > 0 {
        for &slot in unsafe { std::slice::from_raw_parts(slots, slot_count) } {
            let id = slot.round() as usize;
            if id > 0 && id <= slot_count {
                wet = unsafe { process(context, id - 1, wet, frames) };
            }
        }
    }
    let length = frames as usize * lanes;
    if mix >= 1.0 || dry == wet {
        unsafe { std::ptr::copy(wet, output, length) };
    } else {
        let dry_gain = 1.0 - mix;
        for i in 0..length {
            unsafe {
                *output.add(i) = *dry.add(i) * dry_gain + *wet.add(i) * mix;
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stored_effect_ids_round_trip_across_all_rack_generations() {
        for kind in 0..17 {
            for instance in 0..INSTANCES {
                let id = aurixon_effect_slot(kind, instance);
                assert_eq!(aurixon_effect_for_slot(id), Effect { kind, instance });
            }
        }
        assert_eq!(aurixon_effect_slot(3, 1), 13);
        assert_eq!(aurixon_effect_slot(10, 0), 74);
        assert_eq!(aurixon_effect_slot(13, 0), 105);
        assert_eq!(aurixon_effect_slot(16, 7), 136);
    }

    #[test]
    fn empty_invalid_and_bypassed_slots_preserve_order_and_mix() {
        struct Probe {
            order: Vec<usize>,
            wet: [f32; 4],
        }
        unsafe extern "C" fn visit(
            context: *mut c_void,
            slot: usize,
            input: *const f32,
            _: i32,
        ) -> *const f32 {
            let probe = unsafe { &mut *context.cast::<Probe>() };
            probe.order.push(slot);
            if slot == 1 {
                input
            } else {
                probe.wet.as_ptr()
            }
        }
        let mut probe = Probe {
            order: Vec::new(),
            wet: [3.0; 4],
        };
        let slots = [3.0, 0.0, 9.0, 2.0, f32::NAN];
        let dry = [1.0; 4];
        let mut output = [0.0; 4];
        for count in [slots.len(), 0] {
            unsafe {
                aurixon_effect_chain(
                    slots.as_ptr(),
                    count,
                    (&mut probe as *mut Probe).cast(),
                    visit,
                    dry.as_ptr(),
                    output.as_mut_ptr(),
                    1,
                    4,
                    0.25,
                );
            }
            assert_eq!(output, if count == 0 { [1.0; 4] } else { [1.5; 4] });
        }
        assert_eq!(probe.order, [2, 1]);
    }
}
