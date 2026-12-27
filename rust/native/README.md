# AURIXON native VST3 test build

This experimental target uses Rust throughout the plug-in, including the VST3 entry points. Use an isolated DAW profile and copies of projects. It registers with the same class ID as the production instrument. Do not install alongside the release or overwrite a working project.

Build with `cargo build --locked --release --manifest-path rust/native/Cargo.toml` from the repository root. The native-vst3 workflow packages the module and renders a MIDI test signal on each platform.

The parameter table follows the original Windows host enumeration and the internal parameter definitions in the desktop source. Order and numerical IDs matter even for repeated display names. State tests cover the factory presets and preservation of extra fields. Retaining settings does not imply equivalent audio. The engine implements a subset of synthesis and uses the host's generic parameter editor. Full modulation, SoundFonts, effects parity, the custom editor, AU and standalone are still in development.

The VST3 glue adapts helpers from the vst3 crate's gain example. See vst3-LICENSE-MIT.txt.

## 検証専用

製品版と同じプラグインIDを使います。専用のDAW設定とプロジェクトのコピーで検証してください。製品版との同時インストールや既存プロジェクトの上書きは避けてください。旧版の設定を保持できても、音色や操作の再現には未実装の部分があります。
