// SPDX-License-Identifier: GPL-3.0-or-later
//! Key ownership and the arpeggiator clock live in the processor, not the editor.
use crate::{
    legacy,
    params::{key, Values},
};
use aurixon_dsp::notes::{aurixon_dsp_arp_sequence, aurixon_dsp_chord_notes};
use std::array::from_fn;
const CAP: usize = 128 * 12 * 4 * 2;
#[derive(Clone, Copy)]
struct Held {
    channel: i16,
    key: i16,
    id: i32,
    velocity: f32,
    pitches: [i32; 12],
    count: usize,
    arp: bool,
}
pub struct Action {
    pub channel: i16,
    pub key: i16,
    pub id: i32,
    pub velocity: f32,
}
pub struct Keys {
    chord: [usize; 12],
    arp: [usize; 12],
    flags: [usize; 5],
    clock: [usize; 8],
    held: Vec<Held>,
    seq: Vec<i32>,
    len: usize,
    index: usize,
    dirty: bool,
    gate: usize,
    remaining: usize,
    sounding: Option<(i16, i16)>,
    seed: u32,
    mask: i32,
    shape: i32,
    octaves: i32,
}
impl Default for Keys {
    fn default() -> Self {
        let map = |name: &str| from_fn(|i| key(&format!("{name}_1_note_{i}")));
        Self {
            chord: map("chord"),
            arp: map("arp"),
            flags: [
                "chord_1_on",
                "scale_1_on",
                "scale_1_root",
                "scale_1_type",
                "arp_1_on",
            ]
            .map(key),
            clock: [
                "gate",
                "sync",
                "tempo",
                "rate",
                "keytrack_transpose",
                "keytrack_tune",
                "shape",
                "octaves",
            ]
            .map(|s| key(&format!("arp_1_{s}"))),
            held: Vec::with_capacity(2048),
            seq: vec![0; CAP],
            len: 0,
            index: 0,
            dirty: false,
            gate: 0,
            remaining: 0,
            sounding: None,
            seed: 1,
            mask: 0,
            shape: -1,
            octaves: 0,
        }
    }
}
fn mask(v: &Values, ids: &[usize; 12]) -> i32 {
    ids.iter()
        .enumerate()
        .fold(0, |m, (i, &id)| m | (((v.get(id) >= 0.5) as i32) << i))
}
impl Keys {
    pub fn enabled(&self, v: &Values) -> bool {
        [0, 1, 4].iter().any(|&i| v.get(self.flags[i]) >= 0.5)
    }
    pub fn reset(&mut self) {
        self.held.clear();
        self.gate = 0;
        self.remaining = 0;
        self.sounding = None;
        self.index = 0;
        self.len = 0;
        self.dirty = false;
    }
    pub fn clear_channel(&mut self, ch: i16) {
        self.held.retain(|h| h.channel != ch);
        self.dirty = true;
        if self.sounding.is_some_and(|(c, _)| c == ch) {
            self.sounding = None;
            self.gate = 0;
            self.remaining = 0;
        }
    }
    fn shared(&self, ch: i16, pitch: i32) -> bool {
        self.held
            .iter()
            .any(|h| !h.arp && h.channel == ch && h.pitches[..h.count].contains(&pitch))
    }
    pub fn release(&mut self, ch: i16, k: i16, id: i32) -> [Option<i16>; 12] {
        let Some(i) = self
            .held
            .iter()
            .position(|h| h.channel == ch && if id >= 0 { h.id == id } else { h.key == k })
        else {
            return [None; 12];
        };
        let h = self.held.remove(i);
        if h.arp {
            self.dirty = true;
            return [None; 12];
        }
        from_fn(|i| (i < h.count && !self.shared(ch, h.pitches[i])).then_some(h.pitches[i] as i16))
    }
    pub fn press(
        &mut self,
        v: &Values,
        ch: i16,
        key: i16,
        id: i32,
        velocity: f32,
    ) -> [Option<i16>; 12] {
        if self.held.len() >= 2048 {
            return [None; 12];
        }
        let [chord, scale, root, kind, arp] = self.flags.map(|i| v.get(i) as i32);
        let mut pitches = [0; 12];
        // SAFETY: the function writes at most twelve distinct MIDI pitches.
        let count = unsafe {
            aurixon_dsp_chord_notes(
                key as i32,
                if chord != 0 { mask(v, &self.chord) } else { -1 },
                if scale != 0 { root } else { -1 },
                kind,
                pitches.as_mut_ptr(),
            )
        };
        let out = from_fn(|i| {
            (i < count && arp == 0 && !self.shared(ch, pitches[i])).then_some(pitches[i] as i16)
        });
        self.held.push(Held {
            channel: ch,
            key,
            id,
            velocity,
            pitches,
            count,
            arp: arp != 0,
        });
        self.dirty |= arp != 0;
        out
    }
    fn rebuild(&mut self, mask: i32, shape: i32, octaves: i32) {
        let mut pitches = [0; 128];
        let mut count = 0;
        for h in self.held.iter().filter(|h| h.arp) {
            for &pitch in &h.pitches[..h.count] {
                if let Some(pos) = pitches[..count].iter().position(|&p| p == pitch) {
                    pitches.copy_within(pos + 1..count, pos);
                    count -= 1;
                }
                pitches[count] = pitch;
                count += 1;
            }
        }
        // SAFETY: <=128 unique held pitches, <=4 octaves, <=12 tones and
        // a return sweep. The fixed CAP output is disjoint from the input.
        self.len = unsafe {
            aurixon_dsp_arp_sequence(
                pitches.as_ptr(),
                count,
                mask,
                octaves,
                shape,
                self.seq.as_mut_ptr(),
                CAP,
            )
        };
        self.mask = mask;
        self.shape = shape;
        self.octaves = octaves;
        self.dirty = false;
        if self.index >= self.len {
            self.index = 0;
        }
    }
    pub fn segment(
        &mut self,
        v: &Values,
        rate: f32,
        bps: f32,
        n: usize,
    ) -> (usize, Option<(i16, i16)>, Option<Action>) {
        if !self.dirty && self.len == 0 && self.sounding.is_none() {
            return (n, None, None);
        }
        let [gate, sync, tempo, seconds, transpose, tune, shape, oct] =
            self.clock.map(|i| v.get(i));
        let mask = if v.get(self.flags[0]) >= 0.5 {
            -1
        } else {
            mask(v, &self.arp)
        };
        if self.dirty
            || self.mask != mask
            || self.shape != shape as i32
            || self.octaves != oct as i32 + 1
        {
            self.rebuild(mask, shape as i32, oct as i32 + 1);
        }
        if self.len == 0 || v.get(self.flags[4]) < 0.5 {
            self.remaining = 0;
            self.gate = 0;
            return (n, self.sounding.take(), None);
        }
        let Some(last) = self.held.iter().rev().find(|h| h.arp) else {
            return (n, self.sounding.take(), None);
        };
        let hz = match sync as i32 {
            0 => seconds.recip(),
            4 => legacy::hz((last.key as f32 + transpose + tune).clamp(0., 127.)),
            _ => legacy::cycles(0., sync, tempo, bps),
        };
        let step = ((rate / hz.max(0.01)) as usize).max(1);
        self.remaining = self.remaining.min(step);
        let off = if self.gate == 0 || self.remaining == 0 {
            self.sounding.take()
        } else {
            None
        };
        let mut on = None;
        if self.remaining == 0 {
            self.remaining = step;
            self.gate = ((step as f32 * gate) as usize).max(1);
            if self.shape == 4 {
                self.seed = self.seed.wrapping_mul(1664525).wrapping_add(1013904223);
                self.index = self.seed as usize % self.len;
            }
            let key = self.seq[self.index] as i16;
            self.index = (self.index + 1) % self.len;
            self.sounding = Some((last.channel, key));
            on = Some(Action {
                channel: last.channel,
                key,
                id: -2,
                velocity: last.velocity,
            });
        }
        let chunk = n
            .min(self.remaining)
            .min(if self.gate == 0 { n } else { self.gate });
        self.remaining -= chunk;
        self.gate = self.gate.saturating_sub(chunk);
        (chunk, off, on)
    }
}
