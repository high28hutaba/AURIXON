# AURIXON

[日本語](README.ja.md) · [Downloads](https://github.com/high28hutaba/AURIXON/releases)

AURIXON is an open-source wavetable synthesizer by Futaba / HIGH28. It expands the upstream spectral-warping synth with a configurable voice rack, performance tools, and its own library and themes.

![AURIXON voice rack and modulation editor](docs/images/aurixon-voice.png)

## What changed

| Area | AURIXON |
| --- | --- |
| Voice rack | Add and remove up to five oscillators, five samplers, five SoundFont modules, and four voice filters. Route sources and filters between stages. |
| Performance | Add Scale, Chord, or Arpeggiator modules. The on-screen keyboard shows played and generated notes and hides notes outside the active scale. |
| Sound shaping | Rearrange the effects rack, route modulation in the matrix, and choose a saved harmonic pattern for RAND AMP. |
| Library | Switch between the AURIXON and Legacy libraries. The preset and wavetable browsers can load a random item from the current results. |
| Appearance | Ten bundled themes are available in Advanced → Skin. Legacy content imports through the compatible formats. |

## New in 4.1

**Factory categories.** Choose **Replace Factory** when prompted to install the organised library. The browser lists BASIC, BASS, KEYS, LEAD and PLUCK next to User. Adding a new directory of presets under `factory/Presets/` creates a new category on the next library refresh. Favourites that point to old paths may need to be starred again.

**Preset Randomizer.** Open the preset menu and choose **Preset Randomizer**. Choose a style, adjust the sliders and press **Roll**. **Vary** uses the current patch. Tick section locks to protect settings. For Sequence or Percussion, select a scale or drum and use **+ Pool** to build a shortlist. Choose Any to clear it. **KEEP** stores up to six patches. Click a slot to recall it, or right-click it to remove it. **Export** opens the preset save dialog. The DAW project stores the panel settings, compressed history and kept patches. Large patches (64 MiB or more before compression) should be exported separately.

The generator, original wave and sample synthesis, level matching and screening are adapted from [korcankaraokcu's Randomizer 1.3.0](https://github.com/korcankaraokcu/vital-randomizer/tree/2475c0fcba5e27da367fb57d40093dfa6a080b07) under GPLv3. An internal AURIXON engine auditions each candidate. A separate instrument installation is unnecessary.

**Memory.** Granular and Reverse Reverb share one spare buffer per instance. On Windows x64, loading the VST3 in a test host used 296.46 MiB of private memory, down from 358.46 MiB in 4.0.0. [Test conditions](docs/4.1-validation.md)

## Changes in 4.0

The 3.x editor and host integration are retained. Parts of voice rendering and effects processing now run in Rust. The effects rack adds **Limiter**, **Granular**, **Reverse Reverb** and **Allpass Phase**. SoundFont searches also match program names.

[Compatibility and CPU measurements](docs/4.0-validation.md)

### Platforms

| OS | Formats | Default library |
| --- | --- | --- |
| Windows x64 | VST3, standalone | `AURIXON` under Documents |
| [macOS Universal](README-macOS.md) | AU, VST3, standalone | `~/Music/AURIXON` |
| Linux x86_64 | VST3, standalone | `$XDG_DATA_HOME/aurixon` or `~/.local/share/aurixon` |

On Linux, copy the extracted `AURIXON.vst3` directory into `~/.vst3/` and rescan in your DAW. The Mac package is ad hoc signed and has no Apple notarization. Save a copy of existing projects before upgrading.

## Windows

The Windows x64 installer includes VST3 and an optional standalone app. Choose **Check for Updates** from the preset menu to query GitHub Releases. On Windows, AURIXON downloads the installer on request and verifies the download before enabling **Open installer**. Save your work and close the DAW or standalone app before clicking **Install** in the setup window. In-app upgrades keep user data. Running Setup directly also preserves existing user content. The Legacy library stays in its own directory.

See [Build from source](docs/build-windows.md) for the Windows build and installer sources.

## Factory library

Setup installs factory presets, wavetables, LFO shapes and samples to `Documents/AURIXON/Factory`. When update checks are enabled, AURIXON checks the installed files against the GitHub inventory at startup. If files are missing or differ, choose **Replace Factory** to refresh the installed content. This replaces the Factory library and keeps the User folder.

Middle-click a preset in the browser to audition one second of C4 without loading it into your project. In a sampler, assign a unipolar LFO to **POSITION** with the slider at 0% and the modulation amount at 100%. An upward slope moves from the sample's start to its end, and a downward slope plays it in reverse. The waveform shows the current position. The target icon enables **Auto Root** for audio with a detectable pitch, and the wave icon enables pitch-synchronous **Preserve Formants** playback.

## Community and support

[Join the AURIXON Discord](https://discord.gg/PhpnzSR3Ye) to ask questions, report bugs, or share feedback.

## License and attribution

AURIXON is a modified distribution of the [upstream synthesizer](https://github.com/mtytel/vital), originally developed by Matt Tytel and contributors. The original copyright and licensing notices are retained. This project is licensed under the [GNU General Public License, version 3 or later](LICENSE). The applicable notices for bundled dependencies remain with their sources.

## Star history

[![GitHub star history for AURIXON](https://api.star-history.com/svg?repos=high28hutaba/AURIXON&type=Date)](https://www.star-history.com/#high28hutaba/AURIXON&Date)
