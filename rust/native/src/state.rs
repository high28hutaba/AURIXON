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
impl Patch {
    pub fn parse(bytes: &[u8]) -> Option<Self> {
        let end = bytes.iter().position(|b| *b == 0).unwrap_or(bytes.len());
        let doc: Value = serde_json::from_slice(&bytes[..end]).ok()?;
        doc.get("settings")?.as_object()?;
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
