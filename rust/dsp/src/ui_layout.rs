// SPDX-License-Identifier: GPL-3.0-or-later
// Editor geometry originally lived in FullInterface::resized.

#[repr(C)]
#[derive(Default, Debug, PartialEq)]
struct Rect {
    x: i32,
    y: i32,
    width: i32,
    height: i32,
}

fn rect(x: i32, y: i32, width: i32, height: i32) -> Rect {
    Rect {
        x,
        y,
        width,
        height,
    }
}

#[repr(C)]
struct Frame {
    viewport: Rect,
    content: Rect,
    scale: f32,
}

#[repr(C)]
#[derive(Clone, Copy)]
struct Metrics {
    padding: i32,
    voice_padding: i32,
    modulation_button_width: i32,
    knob_section_height: i32,
}

#[repr(C)]
struct Panels {
    header: Rect,
    voice_rack: Rect,
    effects: Rect,
    modulation: Rect,
    voices: Rect,
    portamento: Rect,
    wheels: Rect,
    macros: Rect,
    keyboard: Rect,
    browser: Rect,
}

#[no_mangle]
extern "C" fn aurixon_editor_fit(
    width: i32,
    height: i32,
    display_scale: f32,
    reference_width: i32,
    reference_height: i32,
) -> Frame {
    let viewport = rect(
        0,
        0,
        (width as f32 * display_scale).ceil() as i32,
        (height as f32 * display_scale).ceil() as i32,
    );
    let width_ratio = width as f32 / reference_width as f32;
    let height_ratio = height as f32 / reference_height as f32;
    let tolerance = 1.0 / reference_height as f32;
    let mut scale = width_ratio * display_scale;
    let mut content = rect(0, 0, viewport.width, viewport.height);
    if width_ratio > height_ratio + tolerance {
        scale = height_ratio;
        content.width = (height_ratio * reference_width as f32 * display_scale) as i32;
        content.x = (width - content.width) / 2;
    } else if height_ratio > width_ratio + tolerance {
        content.height = (scale * reference_height as f32 * display_scale) as i32;
        content.y = (height - content.height) / 2;
    }
    Frame {
        viewport,
        content,
        scale,
    }
}

#[no_mangle]
extern "C" fn aurixon_editor_panels(frame: &Frame, metrics: Metrics) -> Panels {
    let Rect {
        x,
        y,
        width,
        height,
    } = frame.content;
    let padding = metrics.padding;
    let gutter = metrics.voice_padding;
    let knob_height = metrics.knob_section_height;
    let header_height = (48.0 * frame.scale) as i32;
    let macro_width = (metrics.modulation_button_width as f32 * 2.079) as i32;
    let keyboard_section = (knob_height as f32 * 0.7) as i32;
    let body_y = y + header_height;
    let body_height = height - header_height - keyboard_section;
    let rack_x = x + macro_width + 2 * gutter;
    let rack_width = 2 * (350.0 * frame.scale) as i32 + padding;
    let modulation_x = rack_x + rack_width + gutter;
    let modulation_width = width - rack_width - macro_width - 4 * gutter;
    let modulation_right = modulation_x + modulation_width;
    let voice_row = y + height - knob_height - keyboard_section;
    let portamento_width = 4 * metrics.modulation_button_width;
    let keyboard_height = keyboard_section - gutter - padding;
    let keyboard_x = x + gutter + macro_width;

    Panels {
        header: rect(x, y, width, header_height),
        voice_rack: rect(rack_x, body_y, rack_width, body_height),
        effects: rect(rack_x, body_y, rack_width + gutter, body_height),
        modulation: rect(
            modulation_x,
            body_y,
            modulation_width,
            body_height - knob_height - padding,
        ),
        voices: rect(
            modulation_x,
            voice_row,
            modulation_width - portamento_width - padding,
            knob_height,
        ),
        portamento: rect(
            modulation_right - portamento_width,
            voice_row,
            portamento_width,
            knob_height,
        ),
        wheels: rect(
            x + gutter,
            y + height - knob_height - padding,
            macro_width,
            knob_height,
        ),
        macros: rect(
            x + gutter,
            body_y,
            macro_width,
            height - header_height - knob_height - padding - 1,
        ),
        keyboard: rect(
            keyboard_x,
            y + height - keyboard_height - padding,
            modulation_right - keyboard_x,
            keyboard_height,
        ),
        browser: rect(rack_x, body_y, width - rack_x, body_height),
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn editor_routes_keep_the_same_gutters_and_keyboard_start() {
        let frame = aurixon_editor_fit(1400, 820, 1.0, 1400, 820);
        let metrics = Metrics {
            padding: 5,
            voice_padding: 10,
            modulation_button_width: 76,
            knob_section_height: 56,
        };
        let panels = aurixon_editor_panels(&frame, metrics);
        assert_eq!(panels.header, rect(0, 0, 1400, 48));
        assert_eq!(panels.voice_rack, rect(178, 48, 705, 733));
        assert_eq!(panels.effects, rect(178, 48, 715, 733));
        assert_eq!(panels.modulation, rect(893, 48, 497, 672));
        assert_eq!(panels.keyboard.x, panels.wheels.x + panels.wheels.width);
        assert_eq!(panels.browser.x, panels.voice_rack.x);
        assert_eq!(panels.voices.y, panels.portamento.y);
    }

    #[test]
    fn editor_fitting_retains_its_host_viewport_at_non_native_aspect_ratios() {
        let wide = aurixon_editor_fit(1500, 820, 1.0, 1400, 820);
        assert_eq!(wide.viewport, rect(0, 0, 1500, 820));
        assert_eq!(wide.content, rect(50, 0, 1400, 820));
        let tall = aurixon_editor_fit(1400, 900, 1.0, 1400, 820);
        assert_eq!(tall.viewport, rect(0, 0, 1400, 900));
        assert_eq!(tall.content, rect(0, 40, 1400, 820));
        let retina = aurixon_editor_fit(1400, 820, 2.0, 1400, 820);
        assert_eq!(retina.content, rect(0, 0, 2800, 1640));
        assert_eq!(retina.scale, 2.0);
    }
}
