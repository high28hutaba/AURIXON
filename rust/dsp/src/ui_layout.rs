// SPDX-License-Identifier: GPL-3.0-or-later
// Editor geometry originally lived in FullInterface::resized.

#[repr(C)]
#[derive(Default, Debug, PartialEq, Clone, Copy)]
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

// Tab order belongs to the host-facing UI. The three library views are
// mutually exclusive overlays; a stale close from one cannot close another.
#[repr(C)]
#[derive(Debug, PartialEq)]
struct Page {
    overlay: i32,
    voice: bool,
    effects: bool,
    matrix: bool,
    advanced: bool,
    sidebar: bool,
}

#[no_mangle]
extern "C" fn aurixon_editor_page(tab: i32, current: i32, requested: i32, show: bool) -> Page {
    let overlay = match requested {
        0 => 0,
        1..=3 if show => requested,
        1..=3 if current == requested => 0,
        _ => current,
    };
    let sidebar = overlay == 0;
    Page {
        overlay,
        voice: sidebar && tab == 0,
        effects: sidebar && tab == 1,
        matrix: sidebar && tab == 2,
        advanced: sidebar && tab == 3,
        sidebar,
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

#[repr(C)]
struct VoiceRackLayout {
    viewport: Rect,
    add_module: Rect,
    scrollbar: Rect,
}

#[no_mangle]
extern "C" fn aurixon_editor_voice_rack(
    width: i32,
    height: i32,
    padding: i32,
    gutter: i32,
    shadow_width: i32,
    oscillator_height: i32,
) -> VoiceRackLayout {
    let viewport_width = (width - gutter + shadow_width).clamp(0, width);
    let row_width = (viewport_width - padding).max(0);
    let footer_height = (oscillator_height / 4).max(28).min(height);
    let footer_y = height - footer_height;
    let viewport_height = (footer_y - padding).max(0);

    VoiceRackLayout {
        viewport: rect(0, 0, viewport_width, viewport_height),
        add_module: rect(0, footer_y, row_width, footer_height),
        scrollbar: rect(
            (width - gutter + 1).clamp(0, width),
            0,
            (gutter - 2).max(0).min(width),
            viewport_height,
        ),
    }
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
    // The host supplies logical pixels. All output rectangles (including the
    // letterbox margins) and the skin scale use the physical viewport.
    let width_ratio = width as f32 / reference_width as f32;
    let height_ratio = height as f32 / reference_height as f32;
    let tolerance = 1.0 / reference_height as f32;
    let mut scale = width_ratio * display_scale;
    let mut content = rect(0, 0, viewport.width, viewport.height);
    if width_ratio > height_ratio + tolerance {
        scale = height_ratio * display_scale;
        content.width = (scale * reference_width as f32).round() as i32;
        content.x = (viewport.width - content.width) / 2;
    } else if height_ratio > width_ratio + tolerance {
        content.height = (scale * reference_height as f32).round() as i32;
        content.y = (viewport.height - content.height) / 2;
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
        browser: rect(rack_x, body_y, x + width - rack_x, body_height),
    }
}

// Saved slot IDs preserve the original three samplers, with SoundFonts and
// samplers four and five appended later. Display order is independent of IDs.
const VOICE_ORDER: [usize; 22] = [
    0, 1, 2, 3, 4, // oscillators
    15, 16, 17, 18, 19, // SoundFonts
    5, 6, 7, 20, 21, // samplers
    8, 9, 10, 11, // filters
    12, 13, 14, // arp, chord, scale
];

#[no_mangle]
extern "C" fn aurixon_editor_voice_rows(
    mask: u32,
    oscillator_height: i32,
    padding: i32,
    width: i32,
    knob_heights: &[i32; 22],
    rows: &mut [Rect; 22],
) -> i32 {
    let mut y = 0;
    for slot in VOICE_ORDER {
        if mask & (1 << slot) == 0 {
            rows[slot] = Rect::default();
            continue;
        }
        let height = match slot {
            8..=11 => 4 * knob_heights[slot],
            12..=13 => 2 * knob_heights[slot],
            14 => knob_heights[slot],
            _ => oscillator_height,
        }
        .max(1);
        rows[slot] = rect(0, y, width, height);
        y += height + padding;
    }
    y
}

#[repr(C)]
struct EffectsLayout {
    order: Rect,
    viewport: Rect,
    scrollbar: Rect,
}

#[no_mangle]
extern "C" fn aurixon_editor_effects(
    width: i32,
    height: i32,
    scale: f32,
    gutter: i32,
    shadow: i32,
    expanded: bool,
) -> EffectsLayout {
    if expanded {
        return EffectsLayout {
            order: Rect::default(),
            viewport: rect(0, 0, width, height),
            scrollbar: Rect::default(),
        };
    }
    let preferred = (180.0 * scale).max(width as f32 * 0.28);
    let order = (preferred.round_ties_even() as i32).min((width as f32 * 0.36) as i32);
    let x = order + gutter - shadow;
    EffectsLayout {
        order: rect(0, 0, order, height),
        viewport: rect(x, 0, width - x - gutter + 2 * shadow, height),
        scrollbar: rect(width - gutter + 1, 0, (gutter - 2).max(0), height),
    }
}

#[no_mangle]
extern "C" fn aurixon_editor_window(
    available_width: i32,
    available_height: i32,
    preferred_scale: f32,
    base_width: i32,
    base_height: i32,
) -> Rect {
    let scale = preferred_scale
        .min(available_width as f32 / base_width as f32)
        .min((available_height - 50).max(1) as f32 / base_height as f32);
    rect(
        0,
        0,
        (scale * base_width as f32).round() as i32,
        (scale * base_height as f32).round() as i32,
    )
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rack_rows_follow_display_order_while_preserving_preset_ids() {
        let mut rows = [Rect::default(); 22];
        let mask = [0, 5, 8, 13, 14, 15, 21]
            .into_iter()
            .fold(0, |bits, i| bits | (1 << i));
        let height = aurixon_editor_voice_rows(mask, 110, 5, 690, &[56; 22], &mut rows);
        assert_eq!(rows[15].y, 115);
        assert_eq!(rows[5].y, 230);
        assert_eq!(rows[21].y, 345);
        assert_eq!(rows[8], rect(0, 460, 690, 224));
        assert_eq!(rows[13].height, 112);
        assert_eq!(rows[14].height, 56);
        assert_eq!(height, 867);
        assert_eq!(
            aurixon_editor_voice_rows(0, 110, 5, 690, &[56; 22], &mut rows),
            0
        );
        assert!(rows.iter().all(|r| r.height == 0));
    }

    #[test]
    fn graph_expansion_reclaims_the_effects_rail_and_window_fits_the_desktop() {
        let layout = aurixon_editor_effects(715, 733, 1.0, 10, 2, false);
        assert_eq!(layout.order.width, 200);
        assert_eq!(layout.viewport, rect(208, 0, 501, 733));
        let expanded = aurixon_editor_effects(715, 733, 1.0, 10, 2, true);
        assert_eq!(expanded.viewport, rect(0, 0, 715, 733));
        assert_eq!(expanded.order, Rect::default());
        assert_eq!(
            aurixon_editor_window(1920, 870, 2.0, 1400, 820),
            rect(0, 0, 1400, 820)
        );
    }

    #[test]
    fn voice_rack_footer_is_separate_from_scrollable_rows_at_each_size() {
        for (width, height, padding, gutter, shadow, row_height, footer) in
            [(350, 360, 3, 5, 1, 70, 28), (705, 733, 5, 10, 2, 140, 35)]
        {
            let layout =
                aurixon_editor_voice_rack(width, height, padding, gutter, shadow, row_height);
            assert_eq!(layout.viewport.width, width - gutter + shadow);
            assert_eq!(layout.viewport.height + padding, layout.add_module.y);
            assert_eq!(layout.add_module.width, layout.viewport.width - padding);
            assert_eq!(layout.add_module.height, footer);
            assert_eq!(layout.add_module.y + layout.add_module.height, height);
            assert_eq!(layout.scrollbar.height, layout.viewport.height);
        }

        let tiny = aurixon_editor_voice_rack(6, 8, 3, 10, 2, 70);
        assert_eq!(tiny.viewport, rect(0, 0, 0, 0));
        assert_eq!(tiny.add_module, rect(0, 0, 0, 8));
    }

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
    fn changing_libraries_never_reveals_an_old_rack_or_loses_the_active_tab() {
        for tab in 0..4 {
            let normal = aurixon_editor_page(tab, 0, -1, false);
            for (i, active) in [normal.voice, normal.effects, normal.matrix, normal.advanced]
                .iter()
                .enumerate()
            {
                assert_eq!(*active, i as i32 == tab);
            }
            let mut current = 0;
            for target in 1..=3 {
                let page = aurixon_editor_page(tab, current, target, true);
                assert_eq!(page.overlay, target);
                assert!(
                    !(page.voice || page.effects || page.matrix || page.advanced || page.sidebar)
                );
                if current > 0 {
                    assert_eq!(aurixon_editor_page(tab, target, current, false), page);
                }
                assert_eq!(aurixon_editor_page(tab, target, target, false), normal);
                assert_eq!(aurixon_editor_page(tab, target, 0, false), normal);
                current = target;
            }
        }
    }

    #[test]
    fn scaled_host_letterboxing_uses_device_pixels_once() {
        for scale in [1.25, 1.5, 2.0] {
            let wide = aurixon_editor_fit(1500, 820, scale, 1400, 820);
            let tall = aurixon_editor_fit(1400, 900, scale, 1400, 820);
            for frame in [wide, tall] {
                let bounds = frame.content;
                assert_eq!(frame.scale, scale);
                assert_eq!(bounds.width, (1400.0 * scale) as i32);
                assert_eq!(bounds.height, (820.0 * scale) as i32);
                assert!((2 * bounds.x + bounds.width - frame.viewport.width).abs() <= 1);
                assert!((2 * bounds.y + bounds.height - frame.viewport.height).abs() <= 1);
                let metrics = Metrics {
                    padding: 6,
                    voice_padding: 12,
                    modulation_button_width: 90,
                    knob_section_height: 70,
                };
                let panels = aurixon_editor_panels(&frame, metrics);
                assert_eq!(
                    panels.browser.x + panels.browser.width,
                    bounds.x + bounds.width
                );
                assert_eq!(panels.header.y, bounds.y);
            }
        }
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
