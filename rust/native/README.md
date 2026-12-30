# AURIXON native VST3, AUv2 and standalone test builds

This experimental target uses Rust throughout the plug-in, including the VST3 entry points. Use an isolated DAW profile and copies of projects. It registers with the same class ID as the production instrument. Do not install alongside the release or overwrite a working project.

Build with `cargo build --locked --release --manifest-path rust/native/Cargo.toml` from the repository root. The native-vst3 workflow packages the module and renders a MIDI test signal on each platform.

The parameter table follows the original Windows host enumeration and the internal parameter definitions in the desktop source. Order and numerical IDs matter even for repeated display names. State tests cover the factory presets and preservation of extra fields. Retaining settings does not imply equivalent audio. The development editor follows the 3.x Voice layout. Drag a knob vertically or right-click to reset it. Scroll the rack and use Add Module to add a voice source. Drop a theme onto the editor to preview its base colors. Click the preset title to browse, type to search, or drag a preset onto the editor. Source selectors browse their corresponding libraries. The Save dialog creates new presets under User/Presets and refuses to overwrite existing files. Bank changes from the editor need a host that connects the VST3 controller and processor in the same process. Modulation editing, FX controls, Matrix and Advanced pages are incomplete. The SF2 and SFZ players restore local sample references from patch state. SFZ currently covers WAV data, key and velocity ranges, group inheritance, includes and a subset of the playback opcodes. External banks must be available locally. Full visual editing, modulation, synthesis and effects parity, standalone and AU are still in development.

The VST3 glue adapts helpers from the vst3 crate's gain example. See vst3-LICENSE-MIT.txt.

## 検証専用

製品版と同じプラグインIDを使います。専用のDAW設定とプロジェクトのコピーで検証してください。製品版との同時インストールや既存プロジェクトの上書きは避けてください。旧版の設定を保持できても、音色や操作の再現には未実装の部分があります。

## Local compatibility checks

Run the original project fixture in tests/desktop_reaper_project.lua in an isolated 3.6.0 instance. Keep its original.rpp and original.chunk together. From the repository root, use Python with pedalboard and NumPy to compare the VST3 binaries.

```sh
python tests/desktop_reaper_state.py "$STOCK" "$CANDIDATE" "$FIXTURE/original.rpp" "$FIXTURE/original.chunk"
python tests/native_phase_check.py "$STOCK" "$CANDIDATE" "$FIXTURE/original.chunk"
python tests/native_rack.py "$CANDIDATE"
python tests/native_eq.py "$CANDIDATE"
python tests/native_keys.py "$CANDIDATE"
python tests/native_levels.py "$STOCK" "$CANDIDATE" --fixed-phase
python tests/native_bank.py "$CANDIDATE" "$STOCK"
```

The keyboard test exercises the MIDI input, scale and chord expansion and arpeggiator timing with irregular host blocks. The levels command reports each patch separately and can compare median RMS using `--repeats 3`. Random start overrides apply only in memory. Pass `--limit-db` with the desired tolerance to flag regressions. Matching levels alone does not establish identical sound.

The fixed-phase check uses a single test tone to detect changes to level and waveform alignment. It overrides phase randomization and unison in memory. For the separate DAW check, use an isolated REAPER profile with only the candidate plug-in directory on the VST path, render a copy of original.rpp and check both channels and the note-off tail. Keep project files and audio local.

Native processing includes Wave Source playback, unison, transpose snap, PCM playback, per-voice filter routing and the 17 effect types across 136 slot IDs. The first nine effects have native implementations with differences from the desktop signal path. Reverb, modulation effects and alternate filter models are approximations. The LFO reader supports custom point shapes, tempo sync and host seeking. Matrix support includes envelope, macro and LFO routing to source levels, filter cutoff, pitch, master volume and other modulation depths. Unported routes are preserved as settings. Check the actual rendered levels and tails before using these builds. The original output ceiling is above digital full scale.

## Editor and playback checks

The VOICE, EFFECTS and MATRIX pages use the 3.x layout. In ADVANCE, scroll through five oscillator sections to reach global tuning, oversampling and the output monitor. Each oscillator has stack, detune, stereo, frame and distortion spread controls. DIST changes the warp depth across unison pairs. ALL PARAMETERS opens the previous list for inspecting individual settings. Spectral morph spread and the full display settings are still pending. Editing the LFO curve, moving an existing effect and changing a matrix route update the running instrument without replacing the voice engine. Select a source and destination in MATRIX, then drag the amount. Clear route removes the connection while retaining row automation. The available menus cover the native modulation targets. Other saved connections remain in the preset.

The EQ test plays an isolated 440 Hz sine through each band at the cutoff frequency. It compares the gain relative to a flat EQ against measurements from 3.6.0. The oscillator and sampler evaluate pitch modulation before transpose snap, then add fine tuning. Tests check an envelope sweep with host buffers of 1, 7, 31, 67 and 256 samples.

Use `python tests/native_levels.py STOCK_VST3 CANDIDATE_VST3 --fixed-phase` to compare factory presets with the same MIDI note, phase and block size. This measures level differences. Verify tone, time-dependent effects, held notes and project recall in a DAW separately. Restoring a preset preserves the running clock for synchronized LFOs.

Add `--triad` to play three notes at once under the same conditions. Use `--triad --rate 44100 --block 256 --velocity 96` to reproduce the second playback profile. This changes four variables together, so use the individual options to isolate a cause. Pass `--limit-db 0.5` to flag absolute RMS differences above half a decibel.

The Wave Source and Audio File Source readers cache band-limited frames by morph setting and pitch band. The latter supports embedded PCM, window blending, cycle selection, time and spectral interpolation. The warp popup and arrows use the same set of oscillator, sample and SoundFont inputs. Per-frame spectral transforms use the shared Rust kernels. Pitch-dependent vocoding, random-pattern identity, per-voice spectral spread and multi-frame time skew still need parity checks.

## Rust standalone

Build with `cargo build --locked --release --manifest-path rust/native/Cargo.toml --features standalone --bin AURIXON`. Linux development hosts also need the ALSA headers. Run the executable with `--self-test` for an offline note-on, stereo output and note-off check. Launching normally opens the default output device and available MIDI inputs. Start at low monitor levels. Audio device selection and settings persistence are still in development.

The same 3.x-style panel and engine run in both targets. The standalone output is clamped at digital full scale. The native plug-in retains the desktop host ceiling. Sample playback uses the shared Rust scan, formant and root detection kernels. Position modulation and wave frame routes are active for all five slots. The reverb uses the sixteen-line feedback network, with remaining differences in parameter smoothing, sample-rate conversion and interpolation.

## Theme conversion

Build with `cargo build --release --locked --manifest-path rust/native/Cargo.toml --bin skin_convert`. Run `skin_convert INPUT` to report the parsed property and section counts. Supply a new output path ending in .aurixonskin to write the converted skin. The converter refuses to overwrite existing files. It supports the desktop skin JSON and palette-based themes, including four-corner gradients and bloom values. It does not execute embedded custom shaders or provide the plug-in editor.

## Performance controls

On VOICE, set VOICES to 1 for last-note priority. LEGATO preserves the current phase and amplitude envelope while notes overlap. GLIDE follows the 3.x time, slope, force and octave-scale controls. Pressing a new key during a slide continues from its current pitch. With more than one voice, the most recently played note on the same MIDI channel supplies the glide source.

Scroll over the RAND tabs to reach sources 3 and 4. The graph shows the last active voice's modulation signal when routed. SYNC shares the random source between voices. Click the caption under the rate value to cycle through time, tempo, dotted, triplet and keyboard tracking. The same rate control is available on the LFO panel. Sustain Envelope, Loop Point and Loop Hold use the LFO phase control to set the boundary.

## Mac verification

The development workflow packages the AUv2 MusicDevice as AURIXON.component. Its identity is `aumu Aurx Aurx`. Both plug-ins share the same Rust panel, parameter table and synthesis engine. The component restores the existing `jucePluginState` dictionary entry. Use `auval -v aumu Aurx Aurx` after registration in a dedicated macOS test account.

Use a separate empty fixture directory for each format. With the appropriate release and candidate scanned in succession, run `tests/desktop_reaper_project.lua` with `AURIXON_REAPER_FORMAT=AU` or `VST3`. Set `AURIXON_TEST_DIR` to that directory and `AURIXON_EXPECT_PARAMS` to the parameter count from the release host. The three values of `AURIXON_REAPER_VALIDATION` are `original`, `candidate`, and `reopened`. For AU, the third run opens the candidate project directly. Check both editor reopen and automation playback in the DAW.

With scanned plug-ins and an Ardour installation that includes the Lua session utility, run `tests/ardour_session.lua` with the session directory, `create` then `reopen`, and `AudioUnit` or `VST3` as the third argument. Use different directories for the two formats. These checks measure stereo output and release and restore Macro 1 from disk.
