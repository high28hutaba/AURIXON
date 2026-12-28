// SPDX-License-Identifier: GPL-3.0-or-later
use crate::params::key;
#[cfg(test)]
use crate::params::Values;
use aurixon_dsp::{
    allpass::*, aurixon_dsp_limit, color::*, rack::aurixon_effect_for_slot, starin::*, tone::*,
};
use serde_json::Value;
pub const BLOCK: usize = 128;
type Audio = [[f32; 4]; BLOCK];

enum Unit {
    Desktop(Box<crate::legacy::Fx>),
    Shift(Box<FrequencyShifter>),
    Color(Box<ColorRetuner>),
    Gain,
    Drive([f32; 4]),
    Limit(f32),
    Texture(Box<Starin>, bool),
    Phase(Box<AllpassPhase>),
}
pub(crate) struct Slot {
    id: i32,
    unit: Unit,
    on: usize,
    controls: Vec<usize>,
}
impl Slot {
    pub(crate) fn from_id(id: i32) -> Option<Self> {
        let spec = aurixon_effect_for_slot(id);
        let (prefix, names, unit) = match spec.kind {
            0..=8 => {
                let (p, s, u) = crate::legacy::create(spec.kind as i32);
                (p, s, Unit::Desktop(Box::new(u)))
            }
            9 => (
                "shiftfx",
                "shift mix",
                Unit::Shift(Box::new(FrequencyShifter::new())),
            ),
            10 => (
                "colorfx",
                "mix low high fine note scale keys",
                Unit::Color(Box::new(ColorRetuner::new())),
            ),
            11 => ("gainfx", "gain pan", Unit::Gain),
            12 => ("drivefx", "drive mix shape", Unit::Drive([0.; 4])),
            13 => ("limitfx", "input ceiling release", Unit::Limit(1.)),
            14 => (
                "grainfx",
                "mix grain spray scatter stereo rate",
                Unit::Texture(Box::new(Starin::new()), true),
            ),
            15 => (
                "reversefx",
                "mix reverb reverse size stereo length",
                Unit::Texture(Box::new(Starin::new()), false),
            ),
            16 => (
                "allpassfx",
                "frequency q intensity mix",
                Unit::Phase(Box::new(AllpassPhase::new())),
            ),
            _ => return None,
        };
        let name = if spec.instance == 0 {
            prefix.to_owned()
        } else {
            format!("{}_{}", prefix, spec.instance + 1)
        };
        let index = |suffix: &str| key(&format!("{name}_{suffix}"));
        Some(Self {
            id,
            on: index("on"),
            controls: names.split_whitespace().map(index).collect(),
            unit,
        })
    }
    fn reset(&mut self) {
        // Each pointer belongs exclusively to this slot for the duration of the call.
        unsafe {
            match &mut self.unit {
                Unit::Desktop(s) => s.reset(),
                Unit::Shift(s) => aurixon_dsp_frequency_shift_reset(&mut **s),
                Unit::Color(s) => aurixon_dsp_color_reset(&mut **s),
                Unit::Gain => (),
                Unit::Drive(dc) => dc.fill(0.),
                Unit::Limit(gain) => *gain = 1.,
                Unit::Texture(s, _) => aurixon_dsp_starin_reset(&mut **s),
                Unit::Phase(s) => aurixon_dsp_allpass_reset(&mut **s),
            }
        }
    }
    fn process(
        &mut self,
        read: impl Fn(usize) -> f32 + Copy,
        input: &Audio,
        output: &mut Audio,
        n: usize,
        rate: f32,
        bps: f32,
    ) {
        let get = |i: usize| read(self.controls[i]);
        if let Unit::Desktop(s) = &mut self.unit {
            return s.process(get, &input[..n], &mut output[..n], rate, bps);
        }
        let a = input.as_ptr().cast();
        let b = output.as_mut_ptr().cast();
        let x = [[get(0); 4]; BLOCK];
        let y = [[get(1); 4]; BLOCK];
        let first = x.as_ptr().cast();
        let second = y.as_ptr().cast();
        // The desktop kernels take four lanes per frame. The input, control and
        // output arrays are disjoint and live through the entire synchronous call.
        assert!(n <= BLOCK);
        unsafe {
            match &mut self.unit {
                Unit::Desktop(_) => unreachable!(),
                Unit::Shift(s) => {
                    aurixon_dsp_frequency_shift(&mut **s, a, b, first, second, n, 4, rate)
                }
                Unit::Color(s) => aurixon_dsp_color_process(
                    &mut **s,
                    a,
                    b,
                    first,
                    n,
                    4,
                    ColorSettings {
                        rate,
                        low: get(1),
                        high: get(2),
                        fine: get(3),
                        mask: aurixon_dsp_color_pitch_classes(
                            get(4) as i32,
                            get(5) as i32,
                            get(6) as i32,
                        ),
                    },
                ),
                Unit::Gain => aurixon_dsp_gain_pan(a, b, first, second, n, 4),
                Unit::Drive(dc) => aurixon_dsp_wave_drive(
                    a,
                    b,
                    first,
                    second,
                    n,
                    4,
                    get(2) as i32,
                    rate,
                    dc.as_mut_ptr(),
                ),
                Unit::Limit(gain) => aurixon_dsp_limit(
                    a,
                    b,
                    n,
                    4,
                    10f32.powf(get(0) / 20.),
                    10f32.powf(get(1) / 20.),
                    -(-1000. / (rate * get(2))).exp_m1(),
                    gain,
                ),
                Unit::Texture(s, grain) => aurixon_dsp_starin_process(
                    &mut **s,
                    a,
                    b,
                    n,
                    4,
                    StarinSettings {
                        mix: get(0),
                        grain_ms: if *grain { get(1) } else { 72. },
                        spray: if *grain { get(2) } else { 0. },
                        scatter: if *grain { get(3) } else { 0. },
                        reverb: if *grain { 0. } else { get(1) },
                        reverse: if *grain { 0. } else { get(2) },
                        room_size: if *grain { 0. } else { get(3) },
                        stereo: get(4),
                        beats_per_second: bps,
                        sample_rate: rate,
                        grain_rate: if *grain { get(5) as i32 } else { 0 },
                        reverse_length: if *grain { 0 } else { get(5) as i32 },
                        granular: *grain as i32,
                    },
                ),
                Unit::Phase(s) => aurixon_dsp_allpass_process(
                    &mut **s,
                    a,
                    b,
                    n,
                    4,
                    AllpassSettings {
                        frequency: get(0),
                        quality: get(1),
                        stages: get(2),
                        mix: get(3),
                        sample_rate: rate,
                    },
                ),
            }
        }
    }
}
pub struct Rack {
    slots: Vec<Slot>,
    bypass: usize,
    mix: usize,
}
impl Rack {
    // Called with preallocated storage and any new effect already constructed.
    pub(crate) fn reorder(
        &mut self,
        before: &[i32],
        order: &[i32],
        next: &mut Vec<Slot>,
        mut new: Option<Slot>,
    ) -> bool {
        if !self.slots.iter().map(|s| s.id).eq(before.iter().copied()) {
            return false;
        }
        for &id in order {
            if let Some(i) = self.slots.iter().position(|s| s.id == id) {
                next.push(self.slots.swap_remove(i));
            } else {
                next.push(new.take().unwrap());
            }
        }
        std::mem::swap(next, &mut self.slots);
        true
    }

    pub fn load(doc: &Value) -> Self {
        let mut used = [false; 137];
        let slots = (0..136)
            .filter_map(|i| {
                let id = doc.get(format!("effect_slot_{i}"))?.as_f64()?;
                if !(1.0..=136.).contains(&id)
                    || id.fract() != 0.
                    || std::mem::replace(&mut used[id as usize], true)
                {
                    return None;
                }
                Slot::from_id(id as i32)
            })
            .collect();
        Self {
            slots,
            bypass: key("effect_chain_bypass"),
            mix: key("effect_chain_mix"),
        }
    }
    pub fn reset(&mut self) {
        for slot in &mut self.slots {
            slot.reset()
        }
    }
    pub fn render(
        &mut self,
        read: impl Fn(usize) -> f32 + Copy,
        l: &mut [f32],
        r: &mut [f32],
        rate: f32,
        bps: f32,
    ) {
        if self.slots.is_empty() || read(self.bypass) >= 0.5 {
            return;
        }
        let n = l.len();
        let mut a = [[0.; 4]; BLOCK];
        let mut b = [[0.; 4]; BLOCK];
        for i in 0..n {
            a[i] = [l[i], r[i], l[i], r[i]]
        }
        let (mut src, mut dst) = (&mut a, &mut b);
        for slot in &mut self.slots {
            if read(slot.on) >= 0.5 {
                slot.process(read, src, dst, n, rate, bps);
                std::mem::swap(&mut src, &mut dst);
            }
        }
        let mix = read(self.mix);
        for i in 0..n {
            l[i] += mix * (src[i][0] - l[i]);
            r[i] += mix * (src[i][1] - r[i]);
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;
    #[test]
    fn gain_and_bypass() {
        let doc = json!({"effect_slot_0":75,"gainfx_gain":-6.0,"gainfx_on":1.0,"effect_slot_1":75,"effect_slot_2":1e19});
        let mut rack = Rack::load(&doc);
        let v = Values::default();
        v.restore(&doc);
        assert_eq!(rack.slots.len(), 1);
        let mut l = [0.5; 11];
        let mut r = l;
        rack.render(|i| v.get(i), &mut l, &mut r, 48000., 2.);
        assert!((l[10] - 0.25059).abs() < 0.001, "{}", l[10]);
        assert_eq!(l, r);
        let before = l;
        v.set(key("effect_chain_bypass"), 1.);
        rack.render(|i| v.get(i), &mut l, &mut r, 48000., 2.);
        assert_eq!(l, before);
    }
    #[test]
    fn all_instances() {
        let v = Values::default();
        for id in 1..=136 {
            let mut slot = Slot::from_id(id).unwrap();
            let mut input = [[0.; 4]; BLOCK];
            input[0] = [0.5; 4];
            let mut output = [[f32::NAN; 4]; BLOCK];
            slot.process(|i| v.get(i), &input, &mut output, 127, 44100., 2.5);
            assert!(
                output[..127].iter().flatten().all(|x| x.is_finite()),
                "{id}"
            );
            assert!(output[127][0].is_nan());
            slot.reset();
        }
    }
}
