// SPDX-License-Identifier: GPL-3.0-or-later
#[path = "../skin.rs"]
mod skin;
#[path = "../skin_keys.rs"]
mod skin_keys;
fn main() -> Result<(), Box<dyn std::error::Error>> {
    let mut args = std::env::args_os().skip(1);
    let usage = "Usage: skin_convert INPUT [NEW_OUTPUT.aurixonskin]";
    let input = args.next().ok_or(usage)?;
    let output = args.next();
    if args.next().is_some() {
        return Err(usage.into());
    }
    let theme = skin::read(&std::fs::read(input)?)?;
    if let Some(path) = output {
        let out = std::fs::File::create_new(path)?;
        serde_json::to_writer_pretty(out, &theme)?;
    } else {
        println!(
            "{} skin properties, {} section overrides",
            theme.as_object().unwrap().len(),
            theme["overrides"].as_object().map_or(0, |m| m.len())
        );
    }
    Ok(())
}
