// SPDX-License-Identifier: GPL-3.0-or-later
use super::*;
use crate::{
    library::{self, Entry, Kind},
    process::Prepared,
};
use keyboard_types::{Key, KeyState, KeyboardEvent, NamedKey};
use std::{
    path::{Path, PathBuf},
    thread::JoinHandle,
};

#[derive(PartialEq, Eq, Clone, Copy)]
pub(super) enum Mode {
    Closed,
    Browse,
    Save,
    Menu,
    Message,
}
#[derive(Clone, Copy, PartialEq)]
pub(super) enum Pick {
    Open(Kind, i32),
    Menu,
    Save,
    Confirm,
    Close,
    Folder(usize),
    File(usize),
    Program(usize),
    Field(usize),
    Shuffle,
    Init,
}
enum ResultData {
    Files(Vec<Entry>, i32),
    Prepared(Prepared),
    Skin(Vec<u8>),
    Saved(Value),
}
pub(super) struct Browser {
    pub mode: Mode,
    kind: Kind,
    files: Vec<Entry>,
    folders: Vec<String>,
    folder: usize,
    selected: Option<usize>,
    scroll: [usize; 3],
    input: [String; 2],
    focus: usize,
    message: String,
    job: Option<JoinHandle<Result<ResultData, String>>>,
    revision: u64,
}
impl Default for Browser {
    fn default() -> Self {
        Self {
            mode: Mode::Closed,
            kind: Kind::Preset,
            files: vec![],
            folders: vec![],
            folder: 0,
            selected: None,
            scroll: [0; 3],
            input: Default::default(),
            focus: 0,
            message: String::new(),
            job: None,
            revision: 0,
        }
    }
}
impl Drop for Browser {
    fn drop(&mut self) {
        if let Some(job) = self.job.take() {
            let _ = job.join();
        }
    }
}
impl Browser {
    pub fn visible(&self) -> bool {
        self.mode != Mode::Closed
    }
    fn error(&mut self, m: &str) {
        self.mode = Mode::Message;
        self.message = m.into()
    }
    fn run(
        &mut self,
        revision: u64,
        job: impl FnOnce() -> Result<ResultData, String> + Send + 'static,
    ) {
        self.revision = revision;
        self.mode = Mode::Message;
        self.message = "Loading…".into();
        match std::thread::Builder::new()
            .name("AURIXON library".into())
            .stack_size(8 << 20)
            .spawn(job)
        {
            Ok(j) => self.job = Some(j),
            Err(e) => self.error(&e.to_string()),
        }
    }
    fn matches(&self) -> Vec<usize> {
        let q = self.input[0].to_lowercase();
        self.files
            .iter()
            .enumerate()
            .filter(|(_, e)| {
                (self.folder == 0 || self.folders.get(self.folder) == Some(&e.folder))
                    && (q.is_empty()
                        || e.name.to_lowercase().contains(&q)
                        || e.programs.iter().any(|n| n.to_lowercase().contains(&q)))
            })
            .map(|(i, _)| i)
            .collect()
    }
    fn programs(&self) -> Vec<usize> {
        let Some(entry) = self.selected.and_then(|i| self.files.get(i)) else {
            return vec![];
        };
        let q = self.input[0].to_lowercase();
        let all = entry.name.to_lowercase().contains(&q);
        entry
            .programs
            .iter()
            .enumerate()
            .filter(|(_, s)| all || s.to_lowercase().contains(&q))
            .map(|(j, _)| j)
            .collect()
    }
    pub fn scroll(&mut self, x: f32, dy: f32) {
        if self.mode != Mode::Browse {
            return;
        }
        let col = if x < 450. {
            0
        } else if matches!(self.kind, Kind::Font(_)) && x > 820. {
            2
        } else {
            1
        };
        let len = match col {
            0 => self.folders.len(),
            1 => self.matches().len(),
            _ => self.programs().len(),
        };
        self.scroll[col] = self.scroll[col]
            .saturating_add_signed(if dy > 0. { -3 } else { 3 })
            .min(len.saturating_sub(16))
    }
}
impl Panel {
    pub(super) fn snapshot(&self) -> Value {
        let mut doc = if self.doc["settings"].is_object() {
            (*self.doc).clone()
        } else {
            crate::state::Patch::default().document
        };
        self.vals.save(&mut doc["settings"]);
        doc
    }
    pub fn import(&mut self, path: PathBuf, kind: Kind, program: usize) {
        if self.browser.job.is_some() {
            return;
        }
        let current = if matches!(kind, Kind::Preset | Kind::Skin) {
            self.doc.clone()
        } else {
            Arc::new(self.snapshot())
        };
        self.dirty = true;
        self.browser.run(self.revision, move || {
            if kind == Kind::Skin {
                return library::read(&path, 2 << 20).map(ResultData::Skin);
            }
            library::prepare(kind, &path, program, current).map(ResultData::Prepared)
        })
    }
    pub fn drop_file(&mut self, path: &Path, x: f32, y: f32) -> bool {
        let Some(mut kind) = Kind::detect(path) else {
            return false;
        };
        for &(a, b, w, h, act) in &self.hits {
            if let Action::Pick(Pick::Open(k, 0)) = act {
                if k.label() == kind.label() && x >= a && x < a + w && y >= b && y < b + h + 106. {
                    kind = k;
                    break;
                }
            }
        }
        if matches!(kind, Kind::Lfo(_)) {
            kind = Kind::Lfo(self.lfo - 1)
        }
        self.import(path.into(), kind, 0);
        true
    }
    pub fn finish_load(&mut self) -> Option<Edit> {
        if !self.browser.job.as_ref()?.is_finished() {
            return None;
        }
        let result = self
            .browser
            .job
            .take()?
            .join()
            .unwrap_or_else(|_| Err("Unable to load file".into()));
        self.dirty = true;
        self.browser.mode = Mode::Closed;
        if self.browser.revision != self.model.revision.load(Acquire) {
            return None;
        }
        match result {
            Err(msg) => self.browser.error(&msg),
            Ok(ResultData::Skin(d)) => {
                if !self.skin(&d) {
                    self.browser.error("Invalid theme")
                }
            }
            Ok(ResultData::Saved(doc)) => {
                if let Some(inst) = self
                    .model
                    .monitor
                    .lock()
                    .unwrap()
                    .instrument
                    .get()
                    .and_then(|p| p.upgrade())
                {
                    inst.saved_as(&doc);
                }
                self.model.restore(doc);
                return Some(Edit::State);
            }
            Ok(ResultData::Prepared(ready)) => {
                let monitor = self.model.monitor.lock().unwrap().clone();
                let Some(instrument) = monitor.instrument.get().and_then(|p| p.upgrade()) else {
                    self.browser
                        .error("Host did not connect the processor to this editor.");
                    return None;
                };
                let doc = ready.patch.document.clone();
                if !instrument.install(ready) {
                    self.browser.error("Could not switch programs.");
                    return None;
                }
                self.vals.restore(&doc["settings"]);
                self.model.restore(doc);
                return Some(Edit::State);
            }
            Ok(ResultData::Files(files, step)) => {
                let b = &mut self.browser;
                b.mode = Mode::Browse;
                b.files = files;
                b.folders = vec!["All".into()];
                let mut folders: Vec<_> = b.files.iter().map(|e| e.folder.clone()).collect();
                folders.sort();
                folders.dedup();
                b.folders.extend(folders);
                b.input = Default::default();
                b.focus = 0;
                b.folder = 0;
                b.selected = None;
                b.scroll = [0; 3];
                if step != 0 && !b.files.is_empty() {
                    let name = match b.kind {
                        Kind::Preset => &self.doc["preset_name"],
                        Kind::Lfo(i) => &self.doc["settings"]["lfos"][i]["name"],
                        Kind::Sample(0) => &self.doc["settings"]["sample"]["name"],
                        Kind::Sample(i) => {
                            &self.doc["settings"]["additional_samples"][i - 1]["name"]
                        }
                        Kind::Table(i) => &self.doc["settings"]["wavetables"][i]["name"],
                        _ => &Value::Null,
                    };
                    let pos = b
                        .files
                        .iter()
                        .position(|e| Some(e.name.as_str()) == name.as_str());
                    let idx = pos.map_or(if step < 0 { b.files.len() - 1 } else { 0 }, |i| {
                        (i as i32 + step).rem_euclid(b.files.len() as i32) as usize
                    });
                    self.pick(Pick::File(idx));
                }
            }
        }
        None
    }
    pub(super) fn pick(&mut self, pick: Pick) {
        if self.browser.job.is_some() {
            return;
        }
        self.dirty = true;
        match pick {
            Pick::Open(k, step) => {
                self.browser.kind = k;
                self.browser.run(self.revision, move || {
                    Ok(ResultData::Files(
                        library::scan(&library::root().ok_or("Library unavailable")?, k),
                        step,
                    ))
                });
            }
            Pick::Menu => self.browser.mode = Mode::Menu,
            Pick::Save => {
                self.browser.mode = Mode::Save;
                self.browser.input = [
                    self.doc["preset_name"].as_str().unwrap_or("").to_owned(),
                    self.doc["author"].as_str().unwrap_or("").to_owned(),
                ];
                self.browser.focus = 0;
            }
            Pick::Confirm => {
                let [name, author] = self.browser.input.clone();
                let mut doc = self.snapshot();
                self.browser.run(self.revision, move || {
                    library::save(
                        &library::root().ok_or("Library unavailable")?,
                        &name,
                        &author,
                        doc.clone(),
                    )?;
                    doc["preset_name"] = Value::String(name.trim().into());
                    doc["author"] = Value::String(author);
                    Ok(ResultData::Saved(doc))
                })
            }
            Pick::Close => self.browser.mode = Mode::Closed,
            Pick::Folder(i) => {
                self.browser.folder = i;
                self.browser.scroll[1..].fill(0);
                self.browser.selected = None;
            }
            Pick::File(i) => {
                let b = &mut self.browser;
                if matches!(b.kind, Kind::Font(_)) {
                    b.selected = Some(i);
                    b.scroll[2] = 0;
                } else if let Some(e) = b.files.get(i) {
                    let (f, k) = (e.file.clone(), b.kind);
                    self.import(f, k, 0);
                }
            }
            Pick::Program(p) => {
                let b = &self.browser;
                if let Some(e) = b.selected.and_then(|i| b.files.get(i)) {
                    self.import(e.file.clone(), b.kind, p);
                }
            }
            Pick::Shuffle => {
                let list = self.browser.matches();
                if list.is_empty() {
                    return;
                }
                let seed = std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .unwrap_or_default()
                    .subsec_nanos() as usize;
                self.pick(Pick::File(list[seed % list.len()]));
                if matches!(self.browser.kind, Kind::Font(_)) {
                    let programs = self.browser.programs();
                    if !programs.is_empty() {
                        self.pick(Pick::Program(programs[(seed / 17) % programs.len()]))
                    }
                }
            }
            Pick::Init => {
                self.browser.kind = Kind::Preset;
                self.browser.run(self.revision, || {
                    let root = library::root().ok_or("Library unavailable")?;
                    for p in [
                        "User/Presets/default.aurixon",
                        "Factory/Init/default.aurixon",
                        "factory/Init/default.aurixon",
                    ] {
                        let f = root.join(p);
                        if f.is_file() {
                            return library::prepare(Kind::Preset, &f, 0, Arc::default())
                                .map(ResultData::Prepared);
                        }
                    }
                    Ok(ResultData::Prepared(Prepared::new(Default::default())))
                })
            }
            Pick::Field(i) => self.browser.focus = i,
        }
    }
    pub fn input(&mut self, event: &KeyboardEvent) -> bool {
        if !self.browser.visible() {
            return false;
        }
        if event.state == KeyState::Up {
            return true;
        }
        if event.key == Key::Named(NamedKey::Escape) {
            self.pick(Pick::Close);
            return true;
        }
        if !matches!(self.browser.mode, Mode::Save | Mode::Browse) {
            return false;
        }
        self.dirty = true;
        let b = &mut self.browser;
        let s = &mut b.input[b.focus];
        match &event.key {
            Key::Named(NamedKey::Backspace) => {
                s.pop();
            }
            Key::Named(NamedKey::Tab) if b.mode == Mode::Save => {
                b.focus = 1 - b.focus;
                return true;
            }
            Key::Named(NamedKey::Enter) => {
                let next = if b.mode == Mode::Save {
                    Pick::Confirm
                } else if let Some(&p) = b.programs().first() {
                    Pick::Program(p)
                } else if let Some(&i) = b.matches().first() {
                    Pick::File(i)
                } else {
                    return true;
                };
                self.pick(next);
                return true;
            }
            Key::Character(c) if s.len() < 175 && !c.chars().any(char::is_control) => s.push_str(c),
            _ => return true,
        }
        if b.mode == Mode::Browse {
            b.scroll[1..].fill(0);
            b.selected = b.matches().first().copied();
        }
        true
    }
    pub(super) fn overlay(&mut self) {
        let b = &self.browser;
        if !b.visible() {
            return;
        }
        let hover = self.hit();
        self.hits.clear();
        self.hits
            .push((0., 0., W as f32, H as f32, Action::Pick(Pick::Close)));
        let paint = &mut self.paint;
        let hits = &mut self.hits;
        let mut button = |p: &mut PaintBox,
                          x: f32,
                          y: f32,
                          w: f32,
                          h: f32,
                          text: &str,
                          pick: Pick,
                          active: bool| {
            let action = Action::Pick(pick);
            p.round(
                x,
                y,
                w,
                h,
                3.,
                if active {
                    0x705a9e
                } else if Some(action) == hover {
                    BODY
                } else {
                    PAD
                },
            );
            p.label(text, x + 10., y + h * 0.5 + 5., w - 18., 14, TEXT, false);
            hits.push((x, y, w, h, action));
        };
        match b.mode {
            Mode::Closed => {}
            Mode::Message => {
                paint.round(452., 310., 500., 140., 8., GRAPH);
                paint.text(&shorten(&b.message, 63), 467., 372., 470., 15, TEXT);
                if b.job.is_none() {
                    button(paint, 650., 399., 105., 31., "Close", Pick::Close, true);
                }
            }
            Mode::Menu => {
                paint.round(818., 47., 215., 188., 5., GRAPH);
                for (j, (text, pick)) in [
                    ("Browse Presets", Pick::Open(Kind::Preset, 0)),
                    ("Save Preset", Pick::Save),
                    ("Initialize Preset", Pick::Init),
                    ("Load Skin", Pick::Open(Kind::Skin, 0)),
                    ("SoundFonts", Pick::Open(Kind::Font(0), 0)),
                ]
                .into_iter()
                .enumerate()
                {
                    button(
                        paint,
                        825.,
                        54. + 35. * j as f32,
                        201.,
                        33.,
                        text,
                        pick,
                        false,
                    );
                }
            }
            Mode::Save => {
                paint.round(387., 292., 630., 208., 6., SIDE);
                for (j, label) in ["NAME", "AUTHOR"].iter().enumerate() {
                    let y = 319. + 48. * j as f32;
                    paint.text(label, 401., y + 22., 112., 12, TEXT);
                    let s = format!("{}{}", b.input[j], if b.focus == j { "|" } else { "" });
                    button(paint, 517., y, 472., 36., &s, Pick::Field(j), b.focus == j);
                }
                button(paint, 417., 434., 275., 39., "Cancel", Pick::Close, false);
                button(
                    paint,
                    704.,
                    434.,
                    285.,
                    39.,
                    "Save to User / Presets",
                    Pick::Confirm,
                    true,
                );
            }
            Mode::Browse => {
                let font = matches!(b.kind, Kind::Font(_));
                paint.round(196., 51., 1012., 553., 6., 0x737779);
                paint.round(197., 52., 1010., 551., 6., GRAPH);
                paint.label(
                    &b.kind.label().to_uppercase(),
                    222.,
                    86.,
                    202.,
                    15,
                    GREEN,
                    false,
                );
                let query = if b.input[0].is_empty() {
                    if font {
                        "Search SoundFonts and programs".into()
                    } else {
                        "Search".into()
                    }
                } else {
                    format!("{}|", b.input[0])
                };
                button(paint, 456., 62., 529., 34., &query, Pick::Field(0), false);
                button(paint, 995., 62., 115., 34., "Random", Pick::Shuffle, false);
                button(paint, 1116., 62., 80., 34., "Close", Pick::Close, false);
                paint.rect(208., 106., 984., 1., BODY);
                paint.label("FOLDERS", 221., 129., 192., 11, MUTED, false);
                paint.label("FILES", 467., 129., 330., 11, MUTED, false);
                if font {
                    paint.label("PROGRAMS", 839., 129., 342., 11, MUTED, false);
                }
                for (row, (i, f)) in b
                    .folders
                    .iter()
                    .enumerate()
                    .skip(b.scroll[0])
                    .take(16)
                    .enumerate()
                {
                    let f = f.strip_suffix(&format!("/{}", b.kind.label())).unwrap_or(f);
                    button(
                        paint,
                        209.,
                        140. + 28. * row as f32,
                        237.,
                        27.,
                        &shorten(f, 29),
                        Pick::Folder(i),
                        i == b.folder,
                    );
                }
                let matched = b.matches();
                if matched.is_empty() {
                    paint.label("No matching files", 469., 163., 314., 14, MUTED, false);
                }
                for (row, i) in matched.into_iter().skip(b.scroll[1]).take(16).enumerate() {
                    let e = &b.files[i];
                    button(
                        paint,
                        456.,
                        140. + 28. * row as f32,
                        if font { 359. } else { 736. },
                        27.,
                        &shorten(&e.name, if font { 43 } else { 89 }),
                        Pick::File(i),
                        Some(i) == b.selected,
                    );
                }
                if let Some(e) = b.selected.and_then(|i| b.files.get(i)) {
                    for (row, i) in b
                        .programs()
                        .into_iter()
                        .skip(b.scroll[2])
                        .take(16)
                        .enumerate()
                    {
                        button(
                            paint,
                            824.,
                            140. + 28. * row as f32,
                            368.,
                            27.,
                            &shorten(&e.programs[i], 43),
                            Pick::Program(i),
                            false,
                        );
                    }
                }
            }
        }
    }
}
#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn load_save_and_reopen() {
        let dir =
            std::env::temp_dir().join(format!("aurixon-native-{}-browser", std::process::id()));
        std::fs::create_dir(&dir).unwrap();
        let doc = serde_json::json!({"settings":{"osc_1_level":0.29,"extra_data":"keep"}});
        let p = library::save(&dir, "Roundtrip", "Test", doc.clone()).unwrap();
        assert!(library::save(&dir, "Roundtrip", "Test", doc.clone()).is_err());
        assert!(library::save(&dir, "../unsafe", "Test", doc).is_err());
        let entries = library::scan(&dir, Kind::Preset);
        assert_eq!(entries.len(), 1);
        let inst = Arc::new(crate::process::Instrument::default());
        let model = Arc::new(Model::default());
        model
            .monitor
            .lock()
            .unwrap()
            .instrument
            .set(Arc::downgrade(&inst))
            .ok();
        let mut panel = Panel::new(Arc::default(), model);
        panel.draw();
        assert!(panel.drop_file(&p, 0., 0.));
        for _ in 0..500 {
            if matches!(panel.finish_load(), Some(Edit::State)) {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        assert!((inst.values.get(key("osc_1_level")) - 0.29).abs() < 1e-5);
        panel.draw();
        assert_eq!(panel.snapshot()["settings"]["extra_data"], "keep");
        assert_eq!(panel.snapshot()["preset_name"], "Roundtrip");
        std::fs::remove_file(p).unwrap();
        for d in ["User/Presets", "User", ""] {
            std::fs::remove_dir(dir.join(d)).unwrap();
        }
    }
    #[test]
    fn find_program_in_bank() {
        let mut b = Browser::default();
        b.files.push(Entry {
            folder: "User".into(),
            file: "demo.sf2".into(),
            name: "Bank".into(),
            programs: vec!["Piano".into(), "Pad".into()],
        });
        b.input[0] = "PaD".into();
        assert_eq!(b.matches(), vec![0]);
        b.selected = Some(0);
        assert_eq!(b.programs(), vec![1]);
    }
}
