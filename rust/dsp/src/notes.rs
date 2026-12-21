// SPDX-License-Identifier: GPL-3.0-or-later

use std::slice;

const OCTAVE: i32 = 12;
const MIDI_NOTES: i32 = 128;
const PITCH_CLASSES: i32 = (1 << OCTAVE) - 1;
const SCALES: [i32; 11] = [
    0xfff, 0xab5, 0x5ad, 0x9ad, 0x6ad, 0x5ab, 0xad5, 0x6b5, 0x295, 0x4a9, 0x4e9,
];

fn scale_mask(scale: i32) -> i32 {
    SCALES[scale.clamp(0, SCALES.len() as i32 - 1) as usize]
}

#[no_mangle]
pub extern "C" fn aurixon_dsp_scale_pitch_classes(root: i32, scale: i32) -> i32 {
    let root = root.rem_euclid(OCTAVE);
    let mask = scale_mask(scale);
    ((mask << root) | (mask >> (OCTAVE - root))) & PITCH_CLASSES
}

fn snap(note: i32, root: i32, scale: i32) -> i32 {
    if root < 0 {
        return note;
    }
    let mask = aurixon_dsp_scale_pitch_classes(root.clamp(0, OCTAVE - 1), scale);
    let contains = |note: i32| mask & (1 << note.rem_euclid(OCTAVE)) != 0;
    // Prefer a lower scale degree when there is one within six semitones.
    (0..=6)
        .map(|distance| note - distance)
        .chain((1..=6).map(|distance| note + distance))
        .find(|&candidate| contains(candidate))
        .unwrap_or(note)
}

/// Expands a chord in ascending semitone order and removes duplicate snapped notes.
///
/// # Safety
/// `notes` must point to 12 writable `i32` entries.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_chord_notes(
    note: i32,
    mask: i32,
    scale_root: i32,
    scale: i32,
    notes: *mut i32,
) -> usize {
    let notes = unsafe { slice::from_raw_parts_mut(notes, OCTAVE as usize) };
    if mask < 0 {
        notes[0] = snap(note, scale_root, scale);
        return 1;
    }
    let mut count = 0;
    for semitone in 0..OCTAVE {
        if mask & (1 << semitone) == 0 {
            continue;
        }
        let pitch = snap(note + semitone, scale_root, scale);
        if pitch < MIDI_NOTES && !notes[..count].contains(&pitch) {
            notes[count] = pitch;
            count += 1;
        }
    }
    count
}

/// Expands held keys over the requested octaves and orders the arpeggio.
///
/// # Safety
/// For nonzero `held_count`, the two ranges must be valid for their respective
/// lengths and disjoint. `capacity` must be at least twice the maximum expansion.
#[no_mangle]
pub unsafe extern "C" fn aurixon_dsp_arp_sequence(
    held: *const i32,
    held_count: usize,
    mask: i32,
    octaves: i32,
    shape: i32,
    output: *mut i32,
    capacity: usize,
) -> usize {
    if held_count == 0 || capacity == 0 {
        return 0;
    }
    let octaves = octaves.clamp(1, 4);
    let held = unsafe { slice::from_raw_parts(held, held_count) };
    let output = unsafe { slice::from_raw_parts_mut(output, capacity) };
    // With CHORD active, each held pitch is already a chord tone.
    let mask = if mask < 0 { 1 } else { mask & PITCH_CLASSES };
    let mut count = 0;
    for &held in held {
        for octave in 0..octaves {
            let base = held + octave * OCTAVE;
            for semitone in 0..OCTAVE {
                let pitch = base + semitone;
                if mask & (1 << semitone) != 0 && pitch < MIDI_NOTES {
                    output[count] = pitch;
                    count += 1;
                }
            }
        }
    }
    if shape == 5 {
        return count;
    }

    output[..count].sort_unstable();
    let mut unique = 0;
    for index in 0..count {
        if unique == 0 || output[index] != output[unique - 1] {
            output[unique] = output[index];
            unique += 1;
        }
    }
    if shape == 1 || (shape == 3 && unique > 2) {
        output[..unique].reverse();
    }
    if (shape == 2 || shape == 3) && unique > 2 {
        for index in 1..unique - 1 {
            output[unique + index - 1] = output[unique - index - 1];
        }
        return unique * 2 - 2;
    }
    unique
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn snapped_chord_preserves_order_and_deduplicates() {
        let mut notes = [0; 12];
        let count = unsafe { aurixon_dsp_chord_notes(61, 0b1111, 0, 1, notes.as_mut_ptr()) };
        assert_eq!(notes[..count], [60, 62, 64]);
        let count = unsafe { aurixon_dsp_chord_notes(61, 0, 0, 1, notes.as_mut_ptr()) };
        assert_eq!(count, 0);
        let count = unsafe { aurixon_dsp_chord_notes(61, -1, 0, 1, notes.as_mut_ptr()) };
        assert_eq!(notes[..count], [60]);
    }

    #[test]
    fn preserves_arp_shape_and_chord_interpretation() {
        let held = [64, 60, 67];
        for (shape, expected) in [
            (0, &[60, 64, 67][..]),
            (2, &[60, 64, 67, 64]),
            (3, &[67, 64, 60, 64]),
            (5, &[64, 60, 67]),
        ] {
            let mut sequence = [0; 12];
            let count = unsafe {
                aurixon_dsp_arp_sequence(
                    held.as_ptr(),
                    held.len(),
                    -1,
                    1,
                    shape,
                    sequence.as_mut_ptr(),
                    sequence.len(),
                )
            };
            assert_eq!(sequence[..count], *expected);
        }
    }
}
