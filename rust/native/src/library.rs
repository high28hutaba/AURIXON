// SPDX-License-Identifier: GPL-3.0-or-later
//! On-disk library operations. File IO and engine preparation run off the audio thread.
use crate::{process::Prepared, state::Patch};
use base64::{engine::general_purpose::STANDARD, Engine as _};
use serde_json::{json, Value};
use std::{
    fs,
    io::{Read, Write},
    path::{Path, PathBuf},
    sync::Arc,
};
pub fn root() -> Option<PathBuf> {
    #[cfg(target_os = "windows")]
    let home = dirs::document_dir()?.join("AURIXON");
    #[cfg(target_os = "macos")]
    let home = dirs::home_dir()?.join("Music/AURIXON");
    #[cfg(not(any(target_os = "windows", target_os = "macos")))]
    let home = dirs::data_local_dir()?.join("aurixon");
    Some(home)
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    Preset,
    Table(usize),
    Lfo(usize),
    Sample(usize),
    Font(usize),
    Skin,
}
impl Kind {
    pub fn label(self) -> &'static str {
        match self {
            Self::Preset => "Presets",
            Self::Table(_) => "Wavetables",
            Self::Lfo(_) => "LFOs",
            Self::Sample(_) => "Samples",
            Self::Font(_) => "Soundfonts",
            Self::Skin => "Skins",
        }
    }
    pub fn detect(p: &Path) -> Option<Self> {
        Some(
            match p.extension()?.to_str()?.to_ascii_lowercase().as_str() {
                "aurixon" | "vital" => Self::Preset,
                "aurixontable" | "vitaltable" => Self::Table(0),
                "aurixonlfo" | "vitallfo" => Self::Lfo(0),
                "wav" => Self::Sample(0),
                "sf2" | "sfz" => Self::Font(0),
                "aurixonskin" | "vitalskin" | "vitaltheme" => Self::Skin,
                _ => return None,
            },
        )
    }
    fn accepts(self, p: &Path) -> bool {
        Self::detect(p).is_some_and(|k| k.label() == self.label())
    }
}
pub struct Entry {
    pub file: PathBuf,
    pub name: String,
    pub folder: String,
    pub programs: Vec<String>,
}
fn visit(dir: &Path, base: &Path, kind: Kind, out: &mut Vec<Entry>, depth: usize) {
    if depth > 10 || out.len() >= 30000 {
        return;
    }
    let Ok(items) = fs::read_dir(dir) else { return };
    for entry in items.flatten() {
        if out.len() >= 30000 {
            break;
        }
        let Ok(ty) = entry.file_type() else { continue };
        let file = entry.path();
        if ty.is_dir() {
            visit(&file, base, kind, out, depth + 1)
        } else if ty.is_file() && kind.accepts(&file) {
            let name = file
                .file_stem()
                .unwrap_or_default()
                .to_string_lossy()
                .into_owned();
            let folder = dir
                .strip_prefix(base)
                .unwrap_or(dir)
                .to_string_lossy()
                .replace('\\', "/");
            let programs = if matches!(kind, Kind::Font(_)) {
                crate::soundfont::names(&file)
            } else {
                vec![]
            };
            out.push(Entry {
                file,
                name,
                folder,
                programs,
            });
        }
    }
}
pub fn scan(base: &Path, kind: Kind) -> Vec<Entry> {
    let mut out = vec![];
    if let Ok(read) = fs::read_dir(base) {
        for e in read
            .flatten()
            .filter(|e| e.file_type().is_ok_and(|t| t.is_dir()))
        {
            let bank = e.path();
            if let Ok(folders) = fs::read_dir(bank) {
                for f in folders.flatten() {
                    if f.file_type().is_ok_and(|t| t.is_dir())
                        && f.file_name()
                            .to_string_lossy()
                            .eq_ignore_ascii_case(kind.label())
                    {
                        visit(&f.path(), base, kind, &mut out, 0)
                    }
                }
            }
        }
    }
    out.sort_by_cached_key(|e| (e.name.to_lowercase(), e.folder.to_lowercase()));
    out
}
pub fn read(path: &Path, limit: u64) -> Result<Vec<u8>, String> {
    let mut data = vec![];
    let f = fs::File::open(path).map_err(|e| e.to_string())?;
    if !f.metadata().is_ok_and(|m| m.is_file() && m.len() <= limit) {
        return Err("Invalid file or file too large".into());
    }
    f.take(limit + 1)
        .read_to_end(&mut data)
        .map_err(|e| e.to_string())?;
    if data.len() as u64 > limit {
        return Err("File too large".into());
    }
    Ok(data)
}
pub(crate) fn write_item(
    settings: &mut Value,
    key: &str,
    i: usize,
    item: Value,
) -> Result<(), String> {
    let field = &mut settings[key];
    if field.is_null() {
        *field = json!([])
    }
    let array = field.as_array_mut().ok_or("Invalid patch array")?;
    if array.len() <= i {
        array.resize(i + 1, Value::Null)
    }
    array[i] = item;
    Ok(())
}
fn wav(path: &Path) -> Result<Value, String> {
    let mut wav = hound::WavReader::open(path).map_err(|e| e.to_string())?;
    let spec = wav.spec();
    if !(1..=2).contains(&spec.channels) || wav.len() > 32 * 1024 * 1024 || wav.len() == 0 {
        return Err("Expected a mono or stereo WAV".into());
    }
    let mut data = [vec![], vec![]];
    let ch = spec.channels as usize;
    let mut push = |j: usize, x: f32| {
        data[j % ch].extend_from_slice(&((x * 32768.).clamp(-32768., 32767.) as i16).to_le_bytes())
    };
    if spec.sample_format == hound::SampleFormat::Float {
        for (j, x) in wav.samples::<f32>().enumerate() {
            push(j, x.map_err(|e| e.to_string())?)
        }
    } else {
        let range = 2f32.powi(spec.bits_per_sample as i32 - 1);
        for (j, x) in wav.samples::<i32>().enumerate() {
            push(j, x.map_err(|e| e.to_string())? as f32 / range)
        }
    }
    let mut result = json!({"name":path.file_stem().unwrap_or_default().to_string_lossy(),"sample_rate":spec.sample_rate,"length":data[0].len()/2,"samples":STANDARD.encode(&data[0])});
    if ch == 2 {
        result["samples_stereo"] = json!(STANDARD.encode(&data[1]));
    }
    Ok(result)
}
pub fn prepare(
    kind: Kind,
    path: &Path,
    program: usize,
    current: Arc<Value>,
) -> Result<Prepared, String> {
    if !kind.accepts(path) {
        return Err("Unsupported file type".into());
    }
    if kind == Kind::Preset {
        // A file preset is plain JSON. DAW state additionally has a private trailer.
        let mut patch = Patch::default();
        patch.document = Patch::parse(&read(path, 128 << 20)?)
            .ok_or("Invalid preset")?
            .document;
        if patch.document["preset_name"]
            .as_str()
            .unwrap_or("")
            .is_empty()
        {
            patch.document["preset_name"] =
                json!(path.file_stem().unwrap_or_default().to_string_lossy())
        }
        return Ok(Prepared::new(patch));
    }
    let mut patch = Patch::default();
    if current["settings"].is_object() {
        patch.document = (*current).clone();
    }
    let s = &mut patch.document["settings"];
    let mut check = None;
    match kind {
        Kind::Table(i) | Kind::Lfo(i) => {
            let d: Value =
                serde_json::from_slice(&read(path, 64 << 20)?).map_err(|e| e.to_string())?;
            if matches!(kind, Kind::Lfo(_)) {
                if !d["points"].as_array().is_some_and(|p| p.len() >= 4) {
                    return Err("Invalid LFO".into());
                }
                write_item(s, "lfos", i, d)?;
            } else {
                if !d["groups"].is_array() {
                    return Err("Invalid wavetable".into());
                }
                write_item(s, "wavetables", i, d)?;
                s[format!("osc_{}_on", i + 1)] = json!(1);
            }
        }
        Kind::Font(i) | Kind::Sample(i) => {
            let font = matches!(kind, Kind::Font(_));
            let base = if font { "soundfont" } else { "sample" };
            let prefix = if i == 0 {
                base.into()
            } else {
                format!("{base}_{}", i + 1)
            };
            let item = if font {
                check = Some((i, program));
                s[format!("{prefix}_present")] = json!(1);
                s[format!("{prefix}_program")] = json!(program);
                let relative = root().and_then(|r| {
                    path.strip_prefix(r.join("User/Soundfonts"))
                        .ok()
                        .map(Path::to_path_buf)
                });
                json!({"path":relative.as_deref().unwrap_or(path).to_string_lossy(),"library":relative.is_some()})
            } else {
                wav(path)?
            };
            if i == 0 {
                s[base] = item;
            } else {
                write_item(s, &format!("additional_{base}s"), i - 1, item)?
            }
            s[format!("{prefix}_on")] = json!(1);
        }
        _ => return Err("Unsupported import".into()),
    }
    let ready = Prepared::new(patch);
    if let Some((slot, program)) = check {
        if !ready.has_program(slot, program) {
            return Err("Unable to read the requested SoundFont program".into());
        }
    }
    Ok(ready)
}
pub fn save(base: &Path, name: &str, author: &str, mut doc: Value) -> Result<PathBuf, String> {
    let name = name.trim();
    if name.is_empty()
        || name.ends_with('.')
        || name.len() > 175
        || name
            .chars()
            .any(|c| c.is_control() || "/\\:*?\"<>|".contains(c))
    {
        return Err("Choose a valid preset name".into());
    }
    let folder = base.join("User/Presets");
    fs::create_dir_all(&folder).map_err(|e| e.to_string())?;
    let path = folder.join(format!("{name}.aurixon"));
    doc["preset_name"] = json!(name);
    doc["author"] = json!(author);
    let bytes = serde_json::to_vec(&doc).map_err(|e| e.to_string())?;
    let mut file = fs::OpenOptions::new()
        .write(true)
        .create_new(true)
        .open(&path)
        .map_err(|e| {
            if e.kind() == std::io::ErrorKind::AlreadyExists {
                "Name already in use. Save a new copy.".to_string()
            } else {
                e.to_string()
            }
        })?;
    file.write_all(&bytes)
        .and_then(|_| file.sync_all())
        .map_err(|e| e.to_string())?;
    Ok(path)
}
