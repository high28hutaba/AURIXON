// SPDX-License-Identifier: GPL-3.0-or-later
use serde_json::Value;
use std::sync::{
    atomic::{AtomicU64, Ordering::Relaxed},
    OnceLock,
};
pub const MIDI: u32 = 1835232512;
pub struct Param {
    pub id: u32,
    pub name: &'static str,
    pub label: &'static str,
    pub flags: i32,
    pub steps: i32,
    pub default: f64,
    lo: f64,
    hi: f64,
    kind: u8,
    offset: f64,
    mult: f64,
    invert: bool,
    unit: &'static str,
    choices: &'static str,
}
impl Param {
    fn wave(&self) -> bool {
        self.name.starts_with("drivefx_") && self.name.ends_with("_shape")
    }
    pub fn plain(&self, n: f64) -> f64 {
        aurixon_dsp::host_value::aurixon_host_parameter_denormalize(
            n.clamp(0., 1.) as f32,
            self.lo as f32,
            (self.hi - self.lo) as f32,
            self.kind == 0,
            self.wave(),
        ) as f64
    }
    pub fn norm(&self, v: f64) -> f64 {
        if self.hi <= self.lo {
            return self.default;
        }
        aurixon_dsp::host_value::aurixon_host_parameter_normalize(
            v as f32,
            self.lo as f32,
            (self.hi - self.lo) as f32,
            self.wave(),
        )
        .clamp(0., 1.) as f64
    }
    fn display(&self, v: f64) -> f64 {
        aurixon_dsp::host_value::aurixon_host_scale_value(
            v as f32,
            self.kind as i32,
            self.invert,
            false,
        ) as f64
            * self.mult
            + self.offset
    }
    pub fn text(&self, n: f64) -> String {
        let v = self.plain(n);
        if !self.choices.is_empty() && v >= 0.0 {
            if let Some(choice) = self.choices.split('|').nth(v as usize) {
                return choice.to_owned();
            }
        }
        format!("{:.5}{}", self.display(v), self.unit)
    }
    pub fn parse(&self, text: &str) -> Option<f64> {
        if !self.choices.is_empty() {
            if let Some(i) = self
                .choices
                .split('|')
                .position(|c| c.eq_ignore_ascii_case(text))
            {
                return Some(self.norm(i as f64));
            }
        }
        let x = text
            .trim_end_matches(self.unit)
            .trim()
            .parse::<f64>()
            .ok()?;
        if !x.is_finite() || self.mult == 0. {
            return None;
        }
        let x = (x - self.offset) / self.mult;
        let v = aurixon_dsp::host_value::aurixon_host_scale_value(
            x as f32,
            self.kind as i32,
            self.invert,
            true,
        ) as f64;
        v.is_finite().then(|| self.norm(v))
    }
}
pub fn schema() -> &'static [Param] {
    static SCHEMA: OnceLock<Vec<Param>> = OnceLock::new();
    SCHEMA.get_or_init(|| {
        include_str!("params.tsv")
            .lines()
            .map(|l| {
                let f: Vec<_> = l.split('\t').collect();
                Param {
                    id: f[0].parse().unwrap(),
                    name: f[1],
                    label: f[2],
                    flags: f[3].parse().unwrap(),
                    steps: f[4].parse().unwrap(),
                    default: f[5].parse().unwrap(),
                    lo: f[6].parse().unwrap(),
                    hi: f[7].parse().unwrap(),
                    kind: f[8].parse().unwrap(),
                    offset: f[9].parse().unwrap(),
                    mult: f[10].parse().unwrap(),
                    invert: f[11] == "1",
                    unit: f[12],
                    choices: f[13],
                }
            })
            .collect()
    })
}
pub fn index(id: u32) -> Option<usize> {
    if id >= MIDI {
        return (id - MIDI < 2080).then(|| schema().len() - 2080 + (id - MIDI) as usize);
    }
    schema()[..schema().len() - 2080]
        .binary_search_by_key(&id, |p| p.id)
        .ok()
}
// Resolve parameter names once for the engine, editor and preset loader.
// The MIDI proxy parameters are addressed by ID only and share an empty name.
pub fn named(name: &str) -> Option<usize> {
    static MAP: OnceLock<std::collections::HashMap<&'static str, usize>> = OnceLock::new();
    MAP.get_or_init(|| {
        schema()
            .iter()
            .enumerate()
            .filter(|(_, p)| !p.name.is_empty())
            .map(|(i, p)| (p.name, i))
            .collect()
    })
    .get(name)
    .copied()
}
pub fn key(name: &str) -> usize {
    named(name).expect("unknown parameter")
}
#[test]
fn name_lookup_preserves_host_indices() {
    for (i, p) in schema().iter().enumerate() {
        assert_eq!(index(p.id), Some(i));
        if !p.name.is_empty() {
            assert_eq!(named(p.name), Some(i));
        }
    }
    assert_eq!(named(""), None);
    assert_eq!(named("missing_parameter"), None);
}
pub struct Values(Vec<AtomicU64>);
impl Default for Values {
    fn default() -> Self {
        Self(
            schema()
                .iter()
                .map(|p| AtomicU64::new(p.default.to_bits()))
                .collect(),
        )
    }
}
impl Values {
    pub fn copy_from(&self, other: &Self) {
        for (dst, src) in self.0.iter().zip(&other.0) {
            dst.store(src.load(Relaxed), Relaxed);
        }
    }

    pub fn normalized(&self, i: usize) -> f64 {
        f64::from_bits(self.0[i].load(Relaxed))
    }
    pub fn get(&self, i: usize) -> f32 {
        schema()[i].plain(self.normalized(i)) as f32
    }
    pub fn set(&self, i: usize, v: f64) {
        if v.is_finite() {
            self.0[i].store(v.clamp(0., 1.).to_bits(), Relaxed);
        }
    }
    pub fn restore(&self, settings: &Value) {
        for (i, p) in schema().iter().enumerate() {
            self.set(
                i,
                settings
                    .get(p.name)
                    .and_then(Value::as_f64)
                    .map_or(p.default, |v| p.norm(v)),
            );
        }
    }
    pub fn save(&self, settings: &mut Value) {
        for (i, p) in schema().iter().enumerate() {
            if p.name.is_empty() || p.label.starts_with("Retired ") {
                continue;
            }
            let value = self.normalized(i);
            if settings
                .get(p.name)
                .and_then(Value::as_f64)
                .is_some_and(|v| p.norm(v) == value)
            {
                continue;
            }
            settings[p.name] = Value::from(p.plain(value));
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ids() {
        assert_eq!(schema().len(), 4296);
        for (i, p) in schema().iter().enumerate() {
            assert_eq!(index(p.id), Some(i), "{}", p.name);
            assert!(p.default.is_finite() && p.default >= 0. && p.default <= 1.);
        }
    }
}
