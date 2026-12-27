// SPDX-License-Identifier: GPL-3.0-or-later

const WAVE_DRIVE_SLOTS: [u8; 7] = [0, 3, 6, 1, 2, 4, 5];
const WAVE_DRIVE_SHAPES: [u8; 7] = [0, 3, 4, 1, 5, 6, 2];

fn shape_index(value: f32) -> usize {
    value.round().clamp(0.0, 6.0) as usize
}

#[no_mangle]
pub extern "C" fn aurixon_host_parameter_normalize(
    value: f32,
    min: f32,
    span: f32,
    wave_drive: bool,
) -> f32 {
    if wave_drive {
        return f32::from(WAVE_DRIVE_SLOTS[shape_index(value)]) / 6.0;
    }
    (value - min) / span
}

#[no_mangle]
pub extern "C" fn aurixon_host_parameter_denormalize(
    normalized: f32,
    min: f32,
    span: f32,
    indexed: bool,
    wave_drive: bool,
) -> f32 {
    let value = normalized * span + min;
    if wave_drive {
        return f32::from(WAVE_DRIVE_SHAPES[shape_index(value)]);
    }
    if indexed {
        value.round()
    } else {
        value
    }
}

#[repr(i32)]
#[derive(Debug, PartialEq)]
enum ParameterKind {
    Hidden,
    Reserved,
    Automatable,
    WaveDriveShape,
}

// The host derives IDs from the order of published parameters. Retired controls
// must still consume their old slots, even after their engine value disappears.
fn classify(name: &[u8], has_value: bool) -> ParameterKind {
    if (name.starts_with(b"colorfx_") && (name.ends_with(b"_tilt") || name.ends_with(b"_pivot")))
        || matches!(
            name,
            b"sample_speed" | b"sample_2_speed" | b"sample_3_speed"
        )
    {
        ParameterKind::Reserved
    } else if !has_value
        || name.starts_with(b"effect_slot_")
        || name.starts_with(b"effect_collapsed_")
    {
        ParameterKind::Hidden
    } else if name.starts_with(b"drivefx_") && name.ends_with(b"_shape") {
        ParameterKind::WaveDriveShape
    } else {
        ParameterKind::Automatable
    }
}

#[no_mangle]
unsafe extern "C" fn aurixon_host_parameter_kind(
    name: *const u8,
    length: usize,
    has_value: bool,
) -> ParameterKind {
    classify(
        unsafe { std::slice::from_raw_parts(name, length) },
        has_value,
    )
}

// Values correspond to ValueDetails::ValueScale. Host text conversion has
// historically treated square-root text input as linear.
#[no_mangle]
pub extern "C" fn aurixon_host_scale_value(
    value: f32,
    scale: i32,
    invert: bool,
    from_text: bool,
) -> f32 {
    match (scale, from_text) {
        (2, false) => value * value,
        (3, false) => value * value * value,
        (4, false) => (value * value) * (value * value),
        (5, false) | (2, true) => value.sqrt(),
        (6, false) => {
            let scaled = 2.0_f32.powf(value);
            if invert {
                scaled.recip()
            } else {
                scaled
            }
        }
        (3, true) => value.powf(1.0 / 3.0),
        (4, true) => value.powf(0.25),
        (6, true) => if invert { value.recip() } else { value }.log2(),
        _ => value,
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn retired_host_slots_are_preserved_and_rack_metadata_is_private() {
        assert_eq!(classify(b"sample_3_speed", false), ParameterKind::Reserved);
        assert_eq!(classify(b"colorfx_2_tilt", true), ParameterKind::Reserved);
        assert_eq!(classify(b"effect_slot_1", true), ParameterKind::Hidden);
        assert_eq!(classify(b"effect_collapsed_7", true), ParameterKind::Hidden);
        assert_eq!(
            classify(b"drivefx_2_shape", true),
            ParameterKind::WaveDriveShape
        );
        assert_eq!(classify(b"osc_1_level", true), ParameterKind::Automatable);
        for scale in [1, 2, 3, 4, 6] {
            for invert in [true, false] {
                let value = aurixon_host_scale_value(2.0, scale, invert, false);
                assert!((aurixon_host_scale_value(value, scale, invert, true) - 2.0).abs() < 1e-5);
            }
        }
    }

    #[test]
    fn wave_drive_retains_old_automation_positions() {
        for (shape, old_position) in [0.0, 0.5, 1.0].into_iter().enumerate() {
            assert_eq!(
                aurixon_host_parameter_normalize(shape as f32, 0.0, 6.0, true),
                old_position
            );
            assert_eq!(
                aurixon_host_parameter_denormalize(old_position, 0.0, 6.0, true, true),
                shape as f32
            );
        }
        for shape in 0..7 {
            let slider = aurixon_host_parameter_normalize(shape as f32, 0.0, 6.0, true);
            assert_eq!(
                aurixon_host_parameter_denormalize(slider, 0.0, 6.0, true, true),
                shape as f32
            );
        }
    }

    #[test]
    fn automatable_linear_and_indexed_parameters_use_the_same_span() {
        assert_eq!(aurixon_host_parameter_normalize(8.0, 4.0, 8.0, false), 0.5);
        assert_eq!(
            aurixon_host_parameter_denormalize(0.51, -1.0, 5.0, false, false),
            1.55
        );
        assert_eq!(
            aurixon_host_parameter_denormalize(0.51, -1.0, 5.0, true, false),
            2.0
        );
        assert_eq!(
            aurixon_host_parameter_denormalize(0.1, -1.0, 5.0, true, false),
            -1.0
        );
    }
}
