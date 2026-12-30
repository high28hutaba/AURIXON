// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;

impl Panel {
    fn option(&mut self, name: &str, text: &str, x: f32, y: f32, w: f32) {
        let i = key(name);
        let on = self.value(i) > 0.5;
        self.paint
            .round(x, y, w, 26., 4., if on { PURPLE } else { PAD });
        self.paint
            .text(text, x, y + 17., w, 11, if on { GRAPH } else { TEXT });
        self.bind(x, y, w, 26., Action::Param(i));
    }

    fn osc_options(&mut self, n: usize, y: f32) {
        let key_for = |tail: &str| format!("osc_{n}_{tail}");
        self.paint.round(163., y, 692., 165., 5., BODY);
        self.paint.round(163., y, 36., 165., 4., SIDE);
        self.paint
            .vertical(&format!("OSC {n}"), 181, y as usize + 82);
        self.paint.rect(206., y + 68., 641., 1., SIDE);
        self.option(&key_for("midi_track"), "NOTE TRACK", 207., y + 20., 117.);
        self.option(
            &key_for("spectral_unison"),
            "SPECTRAL UNISON",
            330.,
            y + 20.,
            148.,
        );
        for (j, (key_name, label, suffix)) in [
            ("unison_voices", "VOICES", "v"),
            ("unison_detune", "DETUNE", ""),
            ("phase", "PHASE", ""),
            ("random_phase", "RANDOM", "%"),
        ]
        .iter()
        .enumerate()
        {
            let x = 485. + 91. * j as f32;
            self.paint.round(x, y + 8., 87., 50., 4., PAD);
            self.paint.text(label, x, y + 23., 87., 10, MUTED);
            self.number(&key_for(key_name), x, y + 45., 87., suffix);
        }
        self.paint.text("STACK", 206., y + 94., 151., 11, TEXT);
        self.selector(&key_for("stack_style"), 206., y + 105., 151.);
        self.paint.round(364., y + 80., 82., 71., 4., PAD);
        self.paint.text("RANGE", 364., y + 99., 82., 10, MUTED);
        self.number(&key_for("detune_range"), 364., y + 130., 82., " st");
        for (j, (tail, label)) in [
            ("unison_blend", "BLEND"),
            ("stereo_spread", "STEREO"),
            ("frame_spread", "TABLE"),
            ("detune_power", "POWER"),
            ("distortion_spread", "DIST"),
        ]
        .iter()
        .enumerate()
        {
            self.dial(
                &key_for(tail),
                491. + 79. * j as f32,
                y + 105.,
                23.,
                label,
                75.,
                PURPLE,
            );
        }
    }
    fn voice_options(&mut self, y: f32) {
        for (x, w, t) in [
            (163., 150., "VOICE"),
            (318., 150., "OVERSAMPLING"),
            (473., 382., "OUTPUT"),
        ] {
            self.paint.round(x, y, w, 337., 5., BODY);
            self.paint.round(x, y, w, 27., 4., SIDE);
            self.paint.text(t, x, y + 18., w, 12, TEXT);
        }
        self.dial(
            "voice_transpose",
            238.,
            y + 95.,
            37.,
            "TRANSPOSE",
            120.,
            PURPLE,
        );
        self.dial("voice_tune", 238., y + 242., 37., "TUNE", 120., PURPLE);
        self.selector("oversampling", 326., y + 75., 134.);
        self.dial(
            "velocity_track",
            393.,
            y + 242.,
            37.,
            "VELOCITY",
            120.,
            PURPLE,
        );
        self.paint.round(482., y + 37., 364., 232., 6., GRAPH);
        for j in 1..8 {
            self.paint
                .rect(482. + 45.5 * j as f32, y + 37., 1., 232., PAD);
        }
        for j in 1..6 {
            self.paint
                .rect(482., y + 37. + (232. / 6.) * j as f32, 364., 1., PAD);
        }
        self.paint.stroke(
            self.scope
                .iter()
                .enumerate()
                .map(|(i, v)| (483. + 361. * i as f32 / 31., y + 153. - 110. * v)),
            2.,
            PURPLE,
        );
        for (i, label) in ["L", "R"].iter().enumerate() {
            let row = y + 283. + 22. * i as f32;
            self.paint.text(label, 482., row + 10., 18., 11, TEXT);
            self.paint.round(503., row, 343., 11., 3., PAD);
            self.paint.round(
                503.,
                row,
                343. * self.peaks[i].clamp(0., 1.),
                11.,
                3.,
                GREEN,
            );
        }
    }
    pub(super) fn advanced(&mut self) {
        self.paint.round(163., 51., 692., 26., 4., SIDE);
        self.paint.label(
            if self.parameter_list {
                "ALL PARAMETERS"
            } else {
                "OSCILLATOR SETTINGS"
            },
            174.,
            69.,
            480.,
            12,
            TEXT,
            false,
        );
        self.paint.round(705., 53., 148., 22., 4., PAD);
        self.paint.text(
            if self.parameter_list {
                "BACK TO ADVANCED"
            } else {
                "ALL PARAMETERS"
            },
            705.,
            68.,
            148.,
            11,
            TEXT,
        );
        self.bind(705., 51., 148., 26., Action::ParameterList);
        if self.parameter_list {
            self.all_parameters();
            return;
        }
        self.first = self.first.min(3);
        let mut y = 82.;
        for n in (self.first + 1..=5).take(4) {
            self.osc_options(n, y);
            y += 172.;
        }
        if self.first == 3 {
            self.voice_options(y);
        }
        self.paint.round(861., 82., 4., 681., 2., PAD);
        self.paint
            .round(861., 82. + self.first as f32 * 97., 4., 390., 2., MUTED);
    }
}

#[test]
fn advanced_routes_controls_and_keeps_parameter_list() {
    let v = Arc::new(Values::default());
    let mut p = Panel::new(v.clone(), Arc::new(Model::default()));
    p.tab = 3;
    p.draw();
    if let Ok(dest) = std::env::var("AURIXON_ADVANCED_IMAGE") {
        p.paint.pix.save_png(dest).unwrap();
    }
    p.motion(220., 115.);
    p.press(false);
    assert_eq!(v.get(key("osc_1_midi_track")), 0.);
    p.motion(347., 196.);
    p.press(false);
    assert_eq!(v.get(key("osc_1_stack_style")), 1.);
    for _ in 0..3 {
        p.scroll(-1.);
        p.draw();
    }
    p.motion(220., 286.);
    p.press(false);
    assert_eq!(v.get(key("osc_5_midi_track")), 0.);
    p.motion(452., 510.);
    p.press(false);
    assert_eq!(v.get(key("oversampling")), 2.);
    p.motion(793., 63.);
    p.press(false);
    p.draw();
    assert!(p.parameter_list);
    assert_eq!(p.first, 0);
    p.press(false);
    p.draw();
    assert!(!p.parameter_list);
}
