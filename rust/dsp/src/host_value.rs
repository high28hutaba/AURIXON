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

#[cfg(test)]
mod tests {
    use super::*;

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
