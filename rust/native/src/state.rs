// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use params::Values;
use serde_json::{json, Value};

const MAX_STATE: usize = 256 * 1024 * 1024;
pub struct Patch {
    pub document: Value,
    trailer: Vec<u8>,
}
impl Default for Patch {
    fn default() -> Self {
        let mut trailer = vec![0; 18];
        trailer.extend_from_slice(b"JUCEPrivateData");
        Self {
            document: json!({"author":"","preset_name":"Init Preset","synth_version":"3.6.0","settings":{}}),
            trailer,
        }
    }
}
// Before rack slots were serialized, 3.x used a factorial-number-system
// permutation of nine types and a separate switch for each instance.
fn migrate_rack(settings: &mut serde_json::Map<String, Value>) {
    if !settings.keys().any(|k| k.starts_with("effect_slot_")) {
        let names = [
            "chorus",
            "compressor",
            "delay",
            "distortion",
            "eq",
            "filter_fx",
            "flanger",
            "phaser",
            "reverb",
        ];
        let mut order = [0usize, 1, 2, 3, 4, 5, 6, 7, 8];
        let mut code = settings
            .get("effect_chain_order")
            .and_then(Value::as_f64)
            .unwrap_or_default()
            .clamp(0., 362879.) as usize;
        for n in (1..=order.len()).rev() {
            let start = n - 1 - code % n;
            order[start..n].rotate_left(1);
            code /= n;
        }
        let mut slot = 0;
        for kind in order {
            for instance in 0..8 {
                let prefix = names[kind];
                let on = if instance == 0 {
                    format!("{prefix}_on")
                } else {
                    format!("{prefix}_{}_on", instance + 1)
                };
                if settings
                    .get(&on)
                    .and_then(Value::as_f64)
                    .is_some_and(|x| x > 0.5)
                {
                    settings.insert(
                        format!("effect_slot_{slot}"),
                        Value::from(1 + kind + instance * 9),
                    );
                    slot += 1;
                }
            }
        }
    }
    // 3.6 writes every position, including the 32 extended slots absent
    // in earlier presets. Never replace an existing order or newer fields.
    for i in 0..104 {
        settings
            .entry(format!("effect_slot_{i}"))
            .or_insert(Value::from(0));
    }
}
impl Patch {
    pub fn parse(bytes: &[u8]) -> Option<Self> {
        let end = bytes.iter().position(|b| *b == 0).unwrap_or(bytes.len());
        let mut doc: Value = serde_json::from_slice(&bytes[..end]).ok()?;
        migrate_rack(doc.get_mut("settings")?.as_object_mut()?);
        Some(Self {
            document: doc,
            trailer: bytes[end..].to_vec(),
        })
    }
    pub unsafe fn read(stream: *mut IBStream) -> Option<Self> {
        let stream = ComRef::from_raw(stream)?;
        let mut buf = [0u8; 16384];
        let mut bytes = Vec::new();
        loop {
            let mut n = 0;
            let result = stream.read(buf.as_mut_ptr().cast(), buf.len() as i32, &mut n);
            if n < 0 || n as usize > buf.len() || bytes.len() + n as usize > MAX_STATE {
                return None;
            }
            if n == 0 {
                break;
            }
            bytes.extend_from_slice(&buf[..n as usize]);
            if result != kResultOk {
                break;
            }
        }
        Self::parse(&bytes)
    }
    pub fn encode(&self, values: &Values) -> Option<Vec<u8>> {
        let mut doc = self.document.clone();
        values.save(&mut doc["settings"]);
        migrate_rack(doc["settings"].as_object_mut()?);
        let mut bytes = serde_json::to_vec(&doc).ok()?;
        bytes.extend_from_slice(&self.trailer);
        Some(bytes)
    }
    pub unsafe fn write(&self, values: &Values, stream: *mut IBStream) -> tresult {
        let Some(stream) = ComRef::from_raw(stream) else {
            return kInvalidArgument;
        };
        let Some(mut bytes) = self.encode(values) else {
            return kResultFalse;
        };
        let mut offset = 0;
        while offset < bytes.len() {
            let data = &mut bytes[offset..];
            let mut count = 0;
            if stream.write(data.as_mut_ptr().cast(), data.len() as i32, &mut count) != kResultOk
                || count < 1
                || count as usize > data.len()
            {
                return kResultFalse;
            }
            offset += count as usize;
        }
        kResultOk
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn legacy_order_and_explicit_silent_rack() {
        // Code 1 swaps Phaser and Reverb. Multiple instances retain their order.
        let p = Patch::parse(
            br#"{"settings":{"effect_chain_order":1,"phaser_on":1,"reverb_on":1,"reverb_2_on":1}}"#,
        )
        .unwrap();
        let s = &p.document["settings"];
        assert_eq!(s["effect_slot_0"], 9);
        assert_eq!(s["effect_slot_1"], 18);
        assert_eq!(s["effect_slot_2"], 8);
        assert_eq!(s["effect_slot_103"], 0);
        let empty = Patch::parse(
            br#"{"settings":{"effect_slot_0":0,"reverb_on":1,"effect_slot_107":135}}"#,
        )
        .unwrap();
        assert_eq!(empty.document["settings"]["effect_slot_0"], 0);
        assert_eq!(empty.document["settings"]["effect_slot_107"], 135);
    }
    #[test]
    fn all_factory_documents_keep_private_data() {
        let mut count = 0;
        for entry in std::fs::read_dir("../../factory/Presets").unwrap() {
            let path = entry.unwrap().path();
            if !path.extension().is_some_and(|e| e == "aurixon") {
                continue;
            }
            let mut bytes = std::fs::read(path).unwrap();
            bytes.extend_from_slice(b"\0host-private\0");
            let source = Patch::parse(&bytes).unwrap();
            let values = Values::default();
            values.restore(&source.document["settings"]);
            values.set(params::key("osc_1_transpose"), 0.5625);
            let encoded = source.encode(&values).unwrap();
            let saved = Patch::parse(&encoded).unwrap();
            assert_eq!(source.trailer, saved.trailer);
            assert_eq!(
                saved.document["settings"]["osc_1_transpose"].as_f64(),
                Some(6.)
            );
            for (k, v) in source.document["settings"].as_object().unwrap() {
                if k != "osc_1_transpose" {
                    assert_eq!(saved.document["settings"][k], *v, "{k}")
                }
            }
            count += 1;
        }
        assert!(count >= 14);
    }
    #[test]
    fn reject_invalid_documents() {
        for s in ["", "null", "{}", r#"{"settings":[]}"#] {
            assert!(Patch::parse(s.as_bytes()).is_none());
        }
    }
}
