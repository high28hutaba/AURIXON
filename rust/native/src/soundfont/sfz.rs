// SPDX-License-Identifier: GPL-3.0-or-later
use super::{Bank, Pcm, Program, Region};
use std::{
    collections::HashMap,
    path::{Path, PathBuf},
};
type Ops = HashMap<String, String>;

fn expand(
    path: &Path,
    root: &Path,
    out: &mut String,
    stack: &mut Vec<PathBuf>,
    budget: &mut usize,
) -> Option<()> {
    let path = path.canonicalize().ok()?;
    let size = usize::try_from(path.metadata().ok()?.len()).ok()?;
    *budget = budget.checked_sub(size + 1)?;
    if !path.starts_with(root) || stack.len() > 12 || stack.contains(&path) {
        return None;
    }
    let src = std::fs::read_to_string(&path).ok()?;
    stack.push(path);
    let mut comment = false;
    for line in src.trim_start_matches('\u{feff}').lines() {
        let mut rest = line;
        let mut clean = String::new();
        while !rest.is_empty() {
            if comment {
                if let Some((_, tail)) = rest.split_once("*/") {
                    comment = false;
                    rest = tail;
                } else {
                    break;
                }
            } else if let Some(pos) = rest.find('/') {
                clean.push_str(&rest[..pos]);
                rest = &rest[pos + 1..];
                if rest.starts_with('/') {
                    break;
                }
                if let Some(tail) = rest.strip_prefix('*') {
                    comment = true;
                    rest = tail;
                    clean.push(' ');
                } else {
                    clean.push('/');
                }
            } else {
                clean.push_str(rest);
                break;
            }
        }
        if let Some(t) = clean.trim().strip_prefix("#include") {
            let rel = t.trim().trim_matches('"').replace('\\', "/");
            if rel.starts_with('/') || rel.contains(':') {
                return None;
            }
            let local = stack.last()?.parent()?.join(&rel);
            let target = if local.exists() {
                local
            } else {
                stack.first()?.parent()?.join(rel)
            };
            expand(&target, root, out, stack, budget)?;
        } else {
            out.push_str(&clean);
            out.push('\n');
        }
    }
    stack.pop();
    Some(())
}
fn number(v: &Ops, key: &str, default: f32) -> f32 {
    v.get(key)
        .and_then(|x| x.parse::<f32>().ok())
        .filter(|x| x.is_finite())
        .unwrap_or(default)
}
fn note(x: &str) -> Option<i32> {
    if let Ok(v) = x.parse::<i32>() {
        return Some(v.clamp(0, 127));
    }
    let n = match x.chars().next()?.to_ascii_uppercase() {
        'C' => 0,
        'D' => 2,
        'E' => 4,
        'F' => 5,
        'G' => 7,
        'A' => 9,
        'B' => 11,
        _ => return None,
    };
    let (s, n) = if let Some(s) = x[1..].strip_prefix('#') {
        (s, n + 1)
    } else if let Some(s) = x[1..].strip_prefix('b') {
        (s, n - 1)
    } else {
        (&x[1..], n)
    };
    Some((n + 12 * (1 + s.parse::<i32>().ok()?.clamp(-1, 9))).clamp(0, 127))
}
fn wave(file: &Path, budget: &mut usize) -> Option<(Pcm, usize, f32)> {
    let mut reader = hound::WavReader::open(file).ok()?;
    let spec = reader.spec();
    let channels = spec.channels as usize;
    if !(1..=2).contains(&channels) || spec.sample_rate == 0 || spec.bits_per_sample == 0 {
        return None;
    }
    let n = reader.duration() as usize;
    *budget = budget.checked_sub(n)?;
    let mut samples = Vec::with_capacity(n);
    let mut append = |i: usize, x: f32| {
        let x = if x.is_finite() { x.clamp(-8., 8.) } else { 0. };
        if i % channels == 0 {
            samples.push([x, x]);
        } else {
            samples[i / channels][1] = x;
        }
    };
    if spec.sample_format == hound::SampleFormat::Float {
        for (i, x) in reader.samples::<f32>().enumerate() {
            append(i, x.ok()?);
        }
    } else {
        let scale = 2f32.powi(1 - spec.bits_per_sample as i32);
        for (i, x) in reader.samples::<i32>().enumerate() {
            append(i, x.ok()? as f32 * scale);
        }
    }
    if samples.is_empty() {
        return None;
    }
    let len = samples.len();
    Some((Pcm::Stereo(samples), len, spec.sample_rate as f32))
}
// Find opcode boundaries independently of whitespace inside a sample name.
fn opcodes(s: &str, ops: &mut Ops) {
    let mut pending = None;
    for (i, _) in s.match_indices('=') {
        let before = s[..i].trim_end();
        let begin = before.rfind(char::is_whitespace).map_or(0, |i| i + 1);
        let Some(name) = before.get(begin..) else {
            continue;
        };
        if name.is_empty() || !name.chars().all(|c| c.is_ascii_alphanumeric() || c == '_') {
            continue;
        }
        if let Some((k, start)) = pending.take() {
            if begin < start {
                pending = Some((k, start));
                continue;
            }
            ops.insert(k, s[start..begin].trim().trim_matches('"').to_owned());
        }
        pending = Some((name.to_ascii_lowercase(), i + 1));
    }
    if let Some((k, start)) = pending {
        ops.insert(k, s[start..].trim().trim_matches('"').to_owned());
    }
}
pub(super) fn read(path: &Path) -> Option<Bank> {
    let dir = path.parent()?;
    let mut root = dir;
    for _ in 0..3 {
        if let Some(parent) = root.parent() {
            if parent.parent().is_some() {
                root = parent;
            }
        }
    }
    let root = root.canonicalize().ok()?;
    let mut text = String::new();
    expand(path, &root, &mut text, &mut Vec::new(), &mut 8_388_608)?;
    let mut levels: [Ops; 4] = Default::default();
    let mut folder = dir.to_owned();
    let mut program = Program::new(path.file_stem()?.to_string_lossy().into_owned());
    let mut data = Vec::new();
    let mut cache = HashMap::new();
    let mut budget = 64_000_000;
    for chunk in text.split('<').skip(1).take(65536) {
        let Some((tag, s)) = chunk.split_once('>') else {
            continue;
        };
        let level = match tag.trim() {
            "control" => {
                let mut ctl = Ops::new();
                opcodes(s, &mut ctl);
                if let Some(p) = ctl.get("default_path") {
                    folder = dir.join(p.replace('\\', "/"));
                }
                continue;
            }
            "global" => 0,
            "master" => 1,
            "group" => 2,
            "region" => 3,
            _ => continue,
        };
        let mut ops = if level == 0 {
            Ops::new()
        } else {
            levels[level - 1].clone()
        };
        opcodes(s, &mut ops);
        if level < 3 {
            levels[level..].fill(ops);
            continue;
        }
        let Some(sample) = ops.get("sample") else {
            continue;
        };
        let rel = sample.replace('\\', "/");
        if rel.starts_with('/') || rel.contains(':') || !rel.to_ascii_lowercase().ends_with(".wav")
        {
            continue;
        }
        let Ok(file) = folder.join(rel).canonicalize() else {
            continue;
        };
        if !file.starts_with(&root) {
            continue;
        }
        let (pcm, len, rate) = if let Some(&a) = cache.get(&file) {
            a
        } else {
            let Some((audio, len, rate)) = wave(&file, &mut budget) else {
                continue;
            };
            let meta = (data.len(), len, rate);
            cache.insert(file, meta);
            data.push(audio);
            meta
        };
        let get = |k: &str, d| number(&ops, k, d);
        let key = |k: &str| ops.get(k).and_then(|x| note(x));
        let k = key("key");
        let start = get("offset", 0.) as usize;
        let end = (get("end", len as f32) as usize).saturating_add(1).min(len);
        if start >= end {
            continue;
        }
        let mode = ops.get("loop_mode").map(String::as_str).unwrap_or("");
        let mut r = Region {
            pcm,
            rate,
            start,
            end,
            lo: key("lokey").or(k).unwrap_or(0),
            hi: key("hikey").or(k).unwrap_or(127),
            lv: get("lovel", 0.) as i32,
            hv: get("hivel", 127.) as i32,
            root: key("pitch_keycenter").or(k).unwrap_or(60) as f32,
            transpose: get("transpose", 0.).clamp(-120., 120.)
                + get("tune", 0.).clamp(-1200., 1200.) * 0.01,
            tracking: get("pitch_keytrack", 100.).clamp(-1200., 1200.) * 0.01,
            pan: (get("pan", 0.) * 0.01).clamp(-1., 1.),
            gain: crate::legacy::db(get("volume", 0.).clamp(-100., 24.)),
            vel: get("amp_veltrack", 100.).clamp(0., 200.) * 0.01,
            one: mode == "one_shot",
            release: ops.get("trigger").is_some_and(|x| x == "release"),
            env: [
                get("ampeg_delay", 0.),
                get("ampeg_attack", 0.),
                get("ampeg_hold", 0.),
                get("ampeg_decay", 0.),
                get("ampeg_sustain", 100.).clamp(0., 100.) * 0.01,
                get("ampeg_release", 0.).max(0.002),
            ]
            .map(|x| x.max(0.)),
            ..Default::default()
        };
        if matches!(mode, "loop_continuous" | "loop_sustain" | "") {
            r.set_loop(
                get("loop_start", start as f32) as usize,
                (get("loop_end", 0.) as usize).saturating_add(1),
                mode == "loop_sustain",
            );
        }
        program.regions.push(r);
    }
    Some(Bank {
        data,
        programs: vec![program],
    })
}
