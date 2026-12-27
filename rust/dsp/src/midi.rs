// SPDX-License-Identifier: GPL-3.0-or-later

#[repr(C)]
#[derive(Default, Copy, Clone)]
struct Expression {
    pressure: u8,
    slide: u8,
    // Zero denotes a 7-bit source. Store an incoming fine value plus one.
    pressure_fine: u8,
    slide_fine: u8,
}

fn expressive_value(coarse: u8, fine: u8) -> f32 {
    if fine == 0 {
        f32::from(coarse) / 127.0
    } else {
        f32::from((u16::from(coarse) << 7) + u16::from(fine - 1)) / 16383.0
    }
}

#[repr(i32)]
#[derive(Debug, PartialEq, Copy, Clone)]
enum Action {
    Ignore,
    NoteOn,
    NoteOff,
    PolyPressure,
    Pressure,
    Slide,
    Pitch,
    MemberPitch,
    ModWheel,
    Sustain,
    Sostenuto,
    AllNotesOff,
    AllSoundsOff,
    Bank,
    Folder,
}

#[repr(C)]
struct Event {
    action: Action,
    channel: i32,
    first: i32,
    last: i32,
    number: i32,
    value: f32,
    learn: i32,
}

// The native MIDI device supplies the current zone sizes after processing RPN.
// Member channel ranges are inclusive, matching the voice allocator.
#[no_mangle]
extern "C" fn aurixon_decode_midi(
    channels: &mut [Expression; 16],
    status: u8,
    key: u8,
    data: u8,
    mpe: bool,
    lower: i32,
    upper: i32,
) -> Event {
    let key = key & 127;
    let data = data & 127;
    let channel = i32::from(status & 15);
    let state = &mut channels[channel as usize];
    let (first, last) = match channel {
        0 if mpe && lower > 0 => (1, lower),
        15 if mpe && upper > 0 => (15 - upper, 14),
        _ => (-1, -1),
    };
    let mut event = Event {
        action: Action::Ignore,
        channel,
        first,
        last,
        number: i32::from(key),
        value: f32::from(data) / 127.0,
        learn: -1,
    };
    event.action = match status & 0xf0 {
        0x90 if data > 0 => Action::NoteOn,
        0x80 | 0x90 => Action::NoteOff,
        0xa0 => Action::PolyPressure,
        0xd0 => {
            state.pressure = key;
            Action::Pressure
        }
        0xe0 => {
            event.value = 2.0 * expressive_value(data, key + 1) - 1.0;
            if mpe && first < 0 {
                Action::MemberPitch
            } else {
                Action::Pitch
            }
        }
        0xb0 => {
            // Keep CC learn active on pedals, expression and sound-off, but
            // never on bank selection, folder selection or channel resets.
            if !matches!(key, 0 | 32 | 121 | 123) {
                event.learn = i32::from(key);
            }
            match key {
                0 => Action::Bank,
                1 => Action::ModWheel,
                32 => Action::Folder,
                64 => Action::Sustain,
                66 => Action::Sostenuto,
                74 => {
                    state.slide = data;
                    Action::Slide
                }
                102 => {
                    state.pressure_fine = data + 1;
                    Action::Pressure
                }
                106 => {
                    state.slide_fine = data + 1;
                    Action::Slide
                }
                120 => Action::AllSoundsOff,
                121 | 123 => Action::AllNotesOff,
                _ => Action::Ignore,
            }
        }
        _ => Action::Ignore,
    };
    event.value = match event.action {
        Action::Pressure => expressive_value(state.pressure, state.pressure_fine),
        Action::Slide => expressive_value(state.slide, state.slide_fine),
        Action::Sustain | Action::Sostenuto => {
            if data >= 64 {
                1.0
            } else {
                0.0
            }
        }
        _ => event.value,
    };
    event
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn expression_is_per_channel_and_lsb_zero_switches_resolution() {
        let mut state = [Expression::default(); 16];
        let mut send =
            |status, key, data| aurixon_decode_midi(&mut state, status, key, data, true, 7, 7);
        assert_eq!(send(0xd1, 90, 0).value, 90.0 / 127.0);
        assert_eq!(send(0xb1, 102, 0).value, 11520.0 / 16383.0);
        assert_eq!(send(0xd2, 90, 0).value, 90.0 / 127.0);
        assert_eq!(send(0xb1, 106, 127).value, 127.0 / 16383.0);
        assert_eq!(send(0xb1, 74, 127).value, 1.0);
        assert_eq!(send(0xb1, 102, 1).value, 11521.0 / 16383.0);
    }

    #[test]
    fn master_pedals_member_bends_and_velocity_zero_follow_legacy_rules() {
        let mut state = [Expression::default(); 16];
        let mut send =
            |status, key, data| aurixon_decode_midi(&mut state, status, key, data, true, 6, 3);
        let low = send(0xb0, 64, 63);
        assert_eq!(
            (low.action, low.first, low.last, low.value, low.learn),
            (Action::Sustain, 1, 6, 0.0, 64)
        );
        let high = send(0xbf, 66, 64);
        assert_eq!((high.first, high.last, high.value), (12, 14, 1.0));
        assert_eq!(send(0x92, 60, 0).action, Action::NoteOff);
        assert_eq!(send(0xe2, 127, 127).action, Action::MemberPitch);
        assert_eq!(send(0xef, 0, 0).value, -1.0);
        assert_eq!(send(0xb2, 123, 0).learn, -1);
        assert_eq!(send(0xb2, 120, 0).learn, 120);
        let plain = aurixon_decode_midi(&mut state, 0xe0, 127, 127, false, 15, 0);
        assert_eq!(
            (plain.action, plain.first, plain.value),
            (Action::Pitch, -1, 1.0)
        );
    }
}
