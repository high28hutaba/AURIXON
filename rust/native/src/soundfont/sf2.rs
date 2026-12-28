// SPDX-License-Identifier: GPL-3.0-or-later
//! SF2 hydra tables, decoded once when a patch is restored.
use super::{Bank, Pcm, Program, Region};
use std::{collections::HashMap, path::Path};

fn word(b: &[u8], i: usize) -> Option<usize> {
    Some(u16::from_le_bytes(b.get(i..i + 2)?.try_into().ok()?) as usize)
}
fn long(b: &[u8], i: usize) -> Option<usize> {
    Some(u32::from_le_bytes(b.get(i..i + 4)?.try_into().ok()?) as usize)
}
fn chunks(
    mut b: &[u8],
    out: &mut HashMap<[u8; 4], (usize, usize)>,
    mut offset: usize,
    root: bool,
) -> Option<()> {
    while b.len() >= 8 {
        let name: [u8; 4] = b[..4].try_into().ok()?;
        let n = long(b, 4)?;
        let data = b.get(8..8 + n)?;
        if root && &name == b"LIST" && matches!(data.get(..4), Some(b"sdta" | b"pdta")) {
            chunks(&data[4..], out, offset + 12, false)?;
        } else if !root {
            out.insert(name, (offset + 8, n));
        }
        let jump = (8 + n + (n & 1)).min(b.len());
        b = &b[jump..];
        offset += jump;
    }
    Some(())
}
#[derive(Clone)]
struct Zone([Option<i32>; 61]);
impl Zone {
    fn get(&self, id: usize, d: i32) -> i32 {
        self.0[id].unwrap_or(d)
    }
    fn range(&self, op: usize) -> (i32, i32) {
        let v = self.get(op, 0x7f00);
        (v & 255, (v >> 8) & 255)
    }
}
fn zones(
    h: &[u8],
    bags: &[u8],
    gens: &[u8],
    stride: usize,
    index: usize,
    target: usize,
    budget: &mut usize,
) -> Option<Vec<Zone>> {
    // Preset headers have 12 reserved bytes after wPresetBagNdx.
    let bag = |i| word(h, stride * i + if stride == 38 { 24 } else { 20 });
    let mut global = Zone([None; 61]);
    let mut result = Vec::new();
    for i in bag(index)?..bag(index + 1)? {
        *budget = budget.checked_sub(1)?;
        let mut z = global.clone();
        for j in word(bags, 4 * i)?..word(bags, 4 * i + 4)? {
            *budget = budget.checked_sub(1)?;
            let op = word(gens, 4 * j)?;
            if op < 61 {
                let v = word(gens, 4 * j + 2)?;
                z.0[op] = Some(if op == target {
                    v as i32
                } else {
                    v as i16 as i32
                });
            }
        }
        if z.0[target].is_some() {
            result.push(z)
        } else if result.is_empty() {
            global = z;
        }
    }
    Some(result)
}
pub(super) fn read(path: &Path) -> Option<Bank> {
    let bytes = std::fs::read(path).ok()?;
    if bytes.get(..4)? != b"RIFF" || bytes.get(8..12)? != b"sfbk" {
        return None;
    }
    let mut table = HashMap::new();
    chunks(bytes.get(12..8 + long(&bytes, 4)?)?, &mut table, 12, true)?;
    let get = |k: &[u8; 4]| {
        let &(p, n) = table.get(k)?;
        bytes.get(p..p + n)
    };
    let (base, sz) = *table.get(b"smpl")?;
    let ph = get(b"phdr")?;
    let sh = get(b"shdr")?;
    let mut programs = Vec::new();
    let mut budget = 4_000_000usize;
    let mut left = 262144usize;
    for index in 0..(ph.len() / 38).saturating_sub(1).min(16384) {
        let h = &ph[index * 38..];
        let name = String::from_utf8_lossy(&h[..20])
            .trim_end_matches('\0')
            .trim()
            .to_owned();
        let mut program = Program::new(format!("{}: {}", word(h, 20)?, name));
        for p in zones(ph, get(b"pbag")?, get(b"pgen")?, 38, index, 41, &mut budget)? {
            for i in zones(
                get(b"inst")?,
                get(b"ibag")?,
                get(b"igen")?,
                22,
                p.get(41, 0) as usize,
                53,
                &mut budget,
            )? {
                let s = sh.get(i.get(53, 0) as usize * 46..)?.get(..46)?;
                if word(s, 44)? & 0x8000 != 0 {
                    continue;
                }
                let bounds = |op| {
                    let (a, b) = i.range(op);
                    let (x, y) = p.range(op);
                    (a.max(x), b.min(y))
                };
                let (lo, hi) = bounds(43);
                let (lv, hv) = bounds(44);
                if lo > hi || lv > hv {
                    continue;
                }
                let amount = |op, d| i.get(op, d) + p.get(op, 0);
                let pos = |at, fine, coarse| -> Option<usize> {
                    let n = long(s, at)? as i64
                        + amount(fine, 0) as i64
                        + 32768 * amount(coarse, 0) as i64;
                    Some(n.clamp(0, sz as i64 / 2) as usize)
                };
                let start = pos(20, 0, 4)?;
                let end = pos(24, 1, 12)?;
                if end <= start + 1 {
                    continue;
                }
                let time = |op| {
                    let v = amount(op, -12000);
                    if v <= -12000 {
                        0.
                    } else {
                        (v.min(8000) as f32 / 1200.).exp2()
                    }
                };
                let mode = i.get(54, 0) & 3;
                let root = i.get(58, -1);
                let mut region = Region {
                    lo,
                    hi,
                    lv,
                    hv,
                    start,
                    end,
                    rate: long(s, 36)?.clamp(1, 384000) as f32,
                    root: if root >= 0 {
                        root
                    } else if s[40] <= 127 {
                        s[40] as i32
                    } else {
                        60
                    } as f32,
                    transpose: amount(51, 0) as f32
                        + 0.01 * (amount(52, 0) + s[41] as i8 as i32) as f32,
                    tracking: amount(56, 100) as f32 * 0.01,
                    pan: (amount(17, 0) as f32 / 500.).clamp(-1., 1.),
                    gain: crate::legacy::db((-(amount(48, 0) as f32) / 100.).clamp(-100., 6.)),
                    env: [
                        time(33),
                        time(34),
                        time(35),
                        time(36),
                        crate::legacy::db(-0.1 * amount(37, 0).max(0) as f32),
                        time(38).max(0.002),
                    ],
                    ..Default::default()
                };
                if mode == 1 || mode == 3 {
                    region.set_loop(pos(28, 2, 45)?, pos(32, 3, 50)?, mode == 3);
                }
                left = left.checked_sub(1)?;
                program.regions.push(region);
            }
        }
        programs.push(((word(h, 22)?, word(h, 20)?), program));
    }
    programs.sort_by_key(|p| p.0);
    Some(Bank {
        data: vec![Pcm::Mono { bytes, base }],
        programs: programs.into_iter().map(|p| p.1).collect(),
    })
}

#[test]
fn preset_indices_precede_reserved_fields() {
    let mut headers = [0u8; 76];
    headers[38 + 24] = 1;
    headers[36] = 255;
    let result = zones(
        &headers,
        &[0, 0, 0, 0, 1, 0, 0, 0],
        &[41, 0, 3, 0],
        38,
        0,
        41,
        &mut 12,
    )
    .unwrap();
    assert_eq!(result.len(), 1);
    assert_eq!(result[0].get(41, -1), 3);
}

// The library index needs only the preset headers. Seek over sample chunks.
pub(super) fn names(path: &Path) -> Option<Vec<String>> {
    use std::io::{Read, Seek, SeekFrom};
    let mut f = std::fs::File::open(path).ok()?;
    let mut head = [0u8; 12];
    f.read_exact(&mut head).ok()?;
    if &head[..4] != b"RIFF" || &head[8..] != b"sfbk" {
        return None;
    }
    let mut at = 12u64;
    let mut end = (8 + long(&head, 4)? as u64).min(f.metadata().ok()?.len());
    let mut inside = false;
    for _ in 0..4096 {
        if at + 8 > end {
            return None;
        }
        f.seek(SeekFrom::Start(at)).ok()?;
        f.read_exact(&mut head[..8]).ok()?;
        let n = long(&head, 4)? as u64;
        at += 8;
        if at + n > end {
            return None;
        }
        if !inside && &head[..4] == b"LIST" && n >= 4 {
            f.read_exact(&mut head[8..]).ok()?;
            if &head[8..] == b"pdta" {
                inside = true;
                end = at + n;
                at += 4;
                continue;
            }
        } else if inside && &head[..4] == b"phdr" && n <= 38 * 16385 && n % 38 == 0 {
            let mut data = vec![0u8; n as usize];
            f.read_exact(&mut data).ok()?;
            let mut list = vec![];
            for h in data
                .chunks_exact(38)
                .take((n as usize / 38).saturating_sub(1))
            {
                let name = String::from_utf8_lossy(&h[..20]);
                let pr = word(h, 20)?;
                list.push((
                    (word(h, 22)?, pr),
                    format!("{pr}: {}", name.trim_end_matches(char::from(0)).trim()),
                ));
            }
            list.sort_by_key(|p| p.0);
            return Some(list.into_iter().map(|p| p.1).collect());
        }
        at += n + (n & 1);
    }
    None
}
