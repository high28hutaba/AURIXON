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

#[repr(C)]
#[derive(Default)]
struct Zone {
    rpn_msb: u8,
    rpn_lsb: u8,
    data_lsb: u8,
    members: u8,
}

impl Zone {
    fn control(&mut self, other: &mut Zone, key: u8, data: u8) {
        // RPN 6 sets the number of member channels. Store selector bytes plus
        // one so an incomplete selection cannot masquerade as a zero MSB.
        match key {
            101 => {
                self.rpn_msb = data + 1;
                self.data_lsb = 0;
            }
            100 => {
                self.rpn_lsb = data + 1;
                self.data_lsb = 0;
            }
            98 | 99 => {
                self.rpn_msb = 0;
                self.rpn_lsb = 0;
                self.data_lsb = 0;
            }
            38 => self.data_lsb = data + 1,
            6 if self.rpn_msb == 1 && self.rpn_lsb == 7 => {
                let count = if self.data_lsb == 0 {
                    u16::from(data)
                } else {
                    (u16::from(data) << 7) | u16::from(self.data_lsb - 1)
                };
                if count <= 15 {
                    self.members = count as u8;
                    if count > 0 {
                        other.members = other.members.min(14u8.saturating_sub(self.members));
                    }
                }
            }
            _ => {}
        }
    }
}

#[repr(C)]
#[derive(Default)]
struct MidiState {
    channels: [Expression; 16],
    lower: Zone,
    upper: Zone,
}

#[no_mangle]
extern "C" fn aurixon_decode_midi(
    input: &mut MidiState,
    status: u8,
    key: u8,
    data: u8,
    mpe: bool,
) -> Event {
    let key = key & 127;
    let data = data & 127;
    match status {
        0xb0 => input.lower.control(&mut input.upper, key, data),
        0xbf => input.upper.control(&mut input.lower, key, data),
        _ => {}
    }
    let lower = i32::from(input.lower.members);
    let upper = i32::from(input.upper.members);
    let channel = i32::from(status & 15);
    let state = &mut input.channels[channel as usize];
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
    fn zone_configuration_respects_rpn_selection_and_both_channel_limits() {
        let mut state = MidiState::default();
        state.lower.members = 15;
        let mut send = |status, key, data| aurixon_decode_midi(&mut state, status, key, data, true);
        send(0xbf, 100, 6);
        send(0xbf, 6, 5);
        assert_eq!(send(0xef, 0, 64).first, -1);
        send(0xbf, 101, 0);
        send(0xbf, 6, 5);
        assert_eq!(send(0xef, 0, 64).first, 10);
        assert_eq!(send(0xe0, 0, 64).last, 9);
        send(0xbf, 6, 15);
        assert_eq!(send(0xef, 0, 64).first, 0);
        assert_eq!(send(0xe0, 0, 64).first, -1);
        send(0xbf, 99, 0);
        send(0xbf, 98, 6);
        send(0xbf, 6, 0);
        assert_eq!(send(0xef, 0, 64).first, 0);
    }

    #[test]
    fn expression_is_per_channel_and_lsb_zero_switches_resolution() {
        let mut state = MidiState::default();
        let mut send = |status, key, data| aurixon_decode_midi(&mut state, status, key, data, true);
        assert_eq!(send(0xd1, 90, 0).value, 90.0 / 127.0);
        assert_eq!(send(0xb1, 102, 0).value, 11520.0 / 16383.0);
        assert_eq!(send(0xd2, 90, 0).value, 90.0 / 127.0);
        assert_eq!(send(0xb1, 106, 127).value, 127.0 / 16383.0);
        assert_eq!(send(0xb1, 74, 127).value, 1.0);
        assert_eq!(send(0xb1, 102, 1).value, 11521.0 / 16383.0);
    }

    #[test]
    fn master_pedals_member_bends_and_velocity_zero_follow_legacy_rules() {
        let mut state = MidiState::default();
        state.lower.members = 6;
        state.upper.members = 3;
        let mut send = |status, key, data| aurixon_decode_midi(&mut state, status, key, data, true);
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
        let plain = aurixon_decode_midi(&mut state, 0xe0, 127, 127, false);
        assert_eq!(
            (plain.action, plain.first, plain.value),
            (Action::Pitch, -1, 1.0)
        );
    }
}
