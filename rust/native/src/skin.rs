// SPDX-License-Identifier: GPL-3.0-or-later
// Converts palette references to the desktop skin format outside the audio callback.
use crate::skin_keys::{COLORS, SECTIONS, VALUES};
use serde_json::{json, Value};
struct Palette<'a>(&'a Value);
fn number(x: &Value, default: f64) -> f64 {
    x.as_f64().unwrap_or(default)
}
fn rgba(stop: &Value, glow: bool) -> [f64; 4] {
    let lift = number(&stop["h"], 1.).clamp(0., 65536.);
    let [r, g, b] = ["r", "g", "b"].map(|c| number(&stop[c], 0.).clamp(0., 1.) * lift);
    let a = number(&stop["a"], 1.).clamp(0., 1.);
    if !glow {
        return [r.min(1.), g.min(1.), b.min(1.), a];
    }
    let peak = r.max(g).max(b);
    if peak <= 1. {
        return [0.; 4];
    }
    [
        r / peak,
        g / peak,
        b / peak,
        (0.86 * (peak - 1.).powi(2)).min(1.) * a,
    ]
}
fn color([r, g, b, a]: [f64; 4]) -> Value {
    let argb = [a, r, g, b].map(|x| (255. * x.clamp(0., 1.)).round() as u8);
    Value::String(format!("{:08x}", u32::from_be_bytes(argb)))
}
fn corner(slot: &Value, n: usize) -> &Value {
    let style = number(&slot["style"], 0.).clamp(0., 3.) as usize;
    let index = [[0; 4], [0, 1, 0, 1], [0, 0, 1, 1], [0, 1, 2, 3]][style][n];
    slot.get(["0", "1", "2", "3"][index])
        .filter(|s| s.is_object())
        .unwrap_or(&slot["0"])
}
impl Palette<'_> {
    fn lookup(&self, section: &str, key: &str) -> Option<&Value> {
        let i = self.0["color_map"][section][key].as_f64()?;
        if i.fract() != 0. || i < 0. {
            return None;
        }
        self.0["colors"]
            .get(i as usize)
            .filter(|s| s["0"].is_object())
    }
    fn slot(&self, section: &str, key: &str) -> Option<&Value> {
        self.lookup(section, key)
            .or_else(|| self.lookup("Global", key))
    }
    fn lighting(&self, section: &str, key: &str, default: f64) -> f64 {
        [section, "Global"]
            .iter()
            .find_map(|&s| self.0["value_map"][s][key].as_f64().filter(|n| *n >= 0.))
            .unwrap_or(default)
    }
    fn section(&self, section: &str) -> Value {
        let mut out = json!({});
        for &(target, key) in COLORS {
            if let Some(slot) = self.lookup(section, key) {
                let mut base = rgba(&slot["0"], false);
                if target == "Lighten Screen" {
                    base[3] *= 0.5
                }
                out[target] = color(base);
            }
        }
        let scale = self.lighting(section, "BloomScale", 1.);
        out["Theme Bloom Size"] = self.lighting(section, "BloomSize", 30.).into();
        for (key, target) in [
            ("PowerButtonOn", "Power Glow"),
            ("RotaryColor", "Rotary Glow"),
            ("TabSelectorPrimary", "Tab Glow"),
        ] {
            if let Some(slot) = self.slot(section, key) {
                let mut glow = rgba(&slot["0"], true);
                glow[3] *= scale;
                out[target] = color(glow);
            }
        }
        let fill = self.slot(section, "LineFillColor");
        let line = self.slot(section, "LineColor");
        for (i, suffix) in ["Top Left", "Top Right", "Bottom Left", "Bottom Right"]
            .iter()
            .enumerate()
        {
            if let Some(slot) = line {
                let stop = corner(slot, i);
                out[format!("Curve Stroke {suffix}")] = color(rgba(stop, false));
                let mut glow = rgba(stop, true);
                glow[3] *= scale;
                out[format!("Curve Glow {suffix}")] = color(glow);
            }
            if let Some(slot) = fill {
                let stop = corner(slot, i);
                let mut base = rgba(stop, false);
                if matches!(section, "Oscillator" | "Sample") {
                    base[3] += (1. - base[3]) * (0.75 * scale * rgba(stop, true)[3]).min(1.);
                }
                out[format!("Curve Fill {suffix}")] = color(base);
            }
        }
        if let Some(slot) = fill {
            let a = number(&slot["0"]["a"], 1.);
            let b = number(&slot["2"]["a"], 1.);
            if number(&slot["style"], 0.) != 0. && a > 0.001 && b < a {
                out["Widget Fill Fade Edge"] = (1.45 - b / a).into();
            }
        }
        if section == "Keyboard" {
            for (key, target) in [
                ("WhiteKeyColor", "Widget Secondary 1"),
                ("BlackKeyColor", "Widget Secondary 2"),
                ("WheelFill", "Linear Slider"),
                ("WheelLine", "Widget Accent 1"),
                ("WheelMarker", "Widget Primary 1"),
            ] {
                if let Some(slot) = self.slot(section, key) {
                    let mut base = rgba(&slot["0"], false);
                    if key == "WheelMarker" {
                        if let Some(global) = self.lookup("Global", key) {
                            base[3] *= rgba(&global["0"], false)[3]
                        }
                    }
                    out[target] = color(base);
                }
            }
        }
        out
    }
}
pub fn read(bytes: &[u8]) -> Result<Value, &'static str> {
    let doc: Value =
        serde_json::from_slice(bytes.strip_prefix(&[0xef, 0xbb, 0xbf]).unwrap_or(bytes))
            .map_err(|_| "Invalid skin JSON")?;
    if doc.get("palette").is_none() {
        if !COLORS.iter().any(|(target, _)| {
            doc[*target]
                .as_str()
                .is_some_and(|s| s.len() == 8 && u32::from_str_radix(s, 16).is_ok())
        }) {
            return Err("No recognized skin colors");
        }
        return Ok(doc);
    }
    let p = Palette(&doc["palette"]);
    if !p.0["colors"].is_array() || !p.0["color_map"]["Global"].is_object() {
        return Err("Missing palette");
    }
    let mut out = p.section("Global");
    if !COLORS.iter().any(|(target, _)| out[*target].is_string()) {
        return Err("No usable palette colors");
    }
    out["synth_version"] = json!(0x609);
    out["Label Connection"] = json!("00000000");
    for &(target, key) in VALUES {
        if let Some(v) = p.0["value_map"]["Global"][key]
            .as_f64()
            .filter(|x| *x > -99998.)
        {
            out[target] = v.into()
        }
    }
    for &(section, target) in SECTIONS {
        if section == "Keyboard" || p.0["color_map"][section].is_object() {
            out["overrides"][target] = p.section(section)
        }
    }
    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn factory_round_trip() {
        let mut total = 0;
        for f in std::fs::read_dir("../../factory/skins").unwrap() {
            let path = f.unwrap().path();
            if !path.extension().is_some_and(|e| e == "aurixonskin") {
                continue;
            }
            let raw = std::fs::read(path).unwrap();
            let skin = read(&raw).unwrap();
            assert_eq!(skin, serde_json::from_slice::<Value>(&raw).unwrap());
            total += 1;
        }
        assert!(total >= 10);
    }
    #[test]
    fn palette_fallback_and_local_bloom() {
        let d = json!({"palette":{"colors":[{"style":1,"0":{"r":1,"h":2},"1":{"b":1}}],
    "color_map":{"Global":{"Background":0,"LineColor":0},"Envelope":{"LineColor":-1}},
    "value_map":{"Global":{"BloomSize":17},"Envelope":{"BloomScale":0}}}});
        let t = read(d.to_string().as_bytes()).unwrap();
        assert_eq!(t["Background"], "ffff0000");
        assert_eq!(t["Curve Stroke Top Right"], "ff0000ff");
        assert_eq!(t["Curve Glow Top Left"], "dbff0000");
        assert_eq!(t["overrides"]["Envelope"]["Theme Bloom Size"], 17.);
        assert_eq!(
            t["overrides"]["Envelope"]["Curve Glow Top Left"],
            "00ff0000"
        );
        assert!(read(b"{}").is_err());
    }
}
