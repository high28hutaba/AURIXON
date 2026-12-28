# AURIXON native VST3 test build

This experimental target uses Rust throughout the plug-in, including the VST3 entry points. Use an isolated DAW profile and copies of projects. It registers with the same class ID as the production instrument. Do not install alongside the release or overwrite a working project.

Build with `cargo build --locked --release --manifest-path rust/native/Cargo.toml` from the repository root. The native-vst3 workflow packages the module and renders a MIDI test signal on each platform.

The parameter table follows the original Windows host enumeration and the internal parameter definitions in the desktop source. Order and numerical IDs matter even for repeated display names. State tests cover the factory presets and preservation of extra fields. Retaining settings does not imply equivalent audio. The development editor follows the 3.x Voice layout. Drag a knob vertically or right-click to reset it. Scroll the rack and use Add Module to add a voice source. Drop a theme onto the editor to preview its base colors. The preset browser, modulation editing, FX controls, Matrix and Advanced pages are incomplete. The SF2 and SFZ players restore local sample references from patch state. SFZ currently covers WAV data, key and velocity ranges, group inheritance, includes and a subset of the playback opcodes. External banks must be available locally. Full visual editing, modulation, synthesis and effects parity, standalone and AU are still in development.

The VST3 glue adapts helpers from the vst3 crate's gain example. See vst3-LICENSE-MIT.txt.

## 検証専用

製品版と同じプラグインIDを使います。専用のDAW設定とプロジェクトのコピーで検証してください。製品版との同時インストールや既存プロジェクトの上書きは避けてください。旧版の設定を保持できても、音色や操作の再現には未実装の部分があります。

## Local compatibility checks

Run the original project fixture in tests/desktop_reaper_project.lua in an isolated 3.6.0 instance. Keep its original.rpp and original.chunk together. From the repository root, use Python with pedalboard and NumPy to compare the VST3 binaries.

```sh
python tests/desktop_reaper_state.py "$STOCK" "$CANDIDATE" "$FIXTURE/original.rpp" "$FIXTURE/original.chunk"
python tests/native_phase_check.py "$STOCK" "$CANDIDATE" "$FIXTURE/original.chunk"
python tests/native_rack.py "$CANDIDATE"
python tests/native_keys.py "$CANDIDATE"
python tests/native_levels.py "$STOCK" "$CANDIDATE" --fixed-phase
python tests/native_bank.py "$CANDIDATE" "$STOCK"
```

The keyboard test exercises the MIDI input, scale and chord expansion and arpeggiator timing with irregular host blocks. The levels command reports each patch separately and can compare median RMS using `--repeats 3`. Random start overrides apply only in memory. Pass `--limit-db` with the desired tolerance to flag regressions. Matching levels alone does not establish identical sound.

The fixed-phase check uses a single test tone to detect changes to level and waveform alignment. It overrides phase randomization and unison in memory. For the separate DAW check, use an isolated REAPER profile with only the candidate plug-in directory on the VST path, render a copy of original.rpp and check both channels and the note-off tail. Keep project files and audio local.

Native processing includes Wave Source playback, unison, transpose snap, PCM playback, per-voice filter routing and the 17 effect types across 136 slot IDs. The first nine effects have native implementations with differences from the desktop signal path. Reverb, modulation effects and alternate filter models are approximations. The LFO reader supports custom point shapes, tempo sync and host seeking. Matrix support includes envelope, macro and LFO routing to source levels, filter cutoff, pitch, master volume and other modulation depths. Unported routes are preserved as settings. Check the actual rendered levels and tails before using these builds. The original output ceiling is above digital full scale.

## Theme conversion

Build with `cargo build --release --locked --manifest-path rust/native/Cargo.toml --bin skin_convert`. Run `skin_convert INPUT` to report the parsed property and section counts. Supply a new output path ending in .aurixonskin to write the converted skin. The converter refuses to overwrite existing files. It supports the desktop skin JSON and palette-based themes, including four-corner gradients and bloom values. It does not execute embedded custom shaders or provide the plug-in editor.
