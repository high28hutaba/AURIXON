"""Exercise SoundFont position scanning and rack effect IDs through the VST3."""

from pathlib import Path
import sys
from tempfile import TemporaryDirectory

import numpy as np
from pedalboard import load_plugin

from desktop_sfz_smoke import RATE, load_sfz, tone


def render(plugin, duration=0.38, release=0.29):
    audio = plugin(
        [([0x90, 60, 112], 0.01), ([0x80, 60, 0], release)],
        duration=duration, sample_rate=RATE, num_channels=2, buffer_size=256,
    )
    assert np.isfinite(audio).all(), "Non-finite plugin output"
    return audio


def rms(audio):
    return np.sqrt(np.mean(audio ** 2))


def steady(audio):
    return audio[:, int(0.12 * RATE):int(0.26 * RATE)]


def spectrum(audio):
    return np.abs(np.fft.rfft(audio * np.hanning(len(audio))))


def check_rack(plugin, mapping):
    def rack(slot=0, **controls):
        load_sfz(
            plugin, mapping, effect_slot_0=slot, soundfont_destination=3,
            effect_chain_mix=1, effect_chain_bypass=0, voice_stereo=0,
            **controls,
        )
        return steady(render(plugin))

    dry = rack()
    assert rms(dry) > 0.005, "Dry test tone is inaudible"
    for offset in (250, -250):
        shifted = rack(73, shiftfx_on=1, shiftfx_shift=offset, shiftfx_mix=1)
        frequencies = np.fft.rfftfreq(shifted.shape[1], 1 / RATE)
        magnitudes = spectrum(shifted[0])
        assert abs(frequencies[np.argmax(magnitudes)] - (1000 + offset)) < 9, offset
        image = np.argmin(abs(frequencies - (1000 - offset)))
        assert magnitudes[image] < 0.15 * magnitudes.max(), (offset, "unwanted sideband")

    gain = rack(75, gainfx_on=1, gainfx_gain=-12)
    assert 0.22 < rms(gain) / rms(dry) < 0.29, "Gain stage did not apply -12 dB"
    pan = rack(75, gainfx_on=1, gainfx_pan=-1)
    assert rms(pan[1]) < 0.02 * rms(pan[0]), "Pan did not attenuate the right channel"

    color = rack(74, colorfx_on=1, colorfx_mode=1, colorfx_tilt=12, colorfx_pivot=200, colorfx_mix=1)
    assert rms(color) > 1.4 * rms(dry), "Color did not boost frequencies above its pivot"
    modes = [rack(76, drivefx_on=1, drivefx_shape=mode, drivefx_drive=22, drivefx_mix=1)
             for mode in range(7)]
    for a, b in zip(modes, modes[1:]):
        assert rms(a - b) > 0.02, "Wave Drive modes produced equivalent output"
    legacy = rack(13, distortion_2_on=1, distortion_2_type=1, distortion_2_drive=24,
                  distortion_2_mix=1)
    assert rms(legacy - dry) > 0.02, "Legacy Distortion copy was not resolved by its original ID"


def check_color_notes(plugin, mapping):
    def color(slot, **parameters):
        load_sfz(
            plugin, mapping, effect_slot_0=slot, soundfont_destination=3,
            effect_chain_mix=1, effect_chain_bypass=0,
            colorfx_on=1, colorfx_mode=0, colorfx_octave=4, colorfx_boost=12,
            colorfx_q=25, colorfx_mix=1, **parameters,
        )
        return rms(steady(render(plugin)))

    dry = color(0, colorfx_note=9)
    a = color(74, colorfx_note=9)
    g_sharp = color(74, colorfx_note=8)
    c_major = color(74, colorfx_note=0, colorfx_scale=1)
    c_minor = color(74, colorfx_note=0, colorfx_scale=2)
    assert a > 2.8 * dry and a > 1.6 * g_sharp, (dry, a, g_sharp)
    assert c_major > 1.6 * c_minor, (c_major, c_minor)


def check_scan(plugin, mapping):
    load_sfz(plugin, mapping)
    decaying = render(plugin, duration=1.05, release=0.77)
    load_sfz(
        plugin, mapping, soundfont_position=0.25,
        modulations=[{"source": "lfo_1", "destination": "soundfont_position"}],
        modulation_1_amount=0.55,
    )
    scanning = render(plugin, duration=1.05, release=0.77)
    held = slice(int(0.52 * RATE), int(0.75 * RATE))
    released = slice(int(0.99 * RATE), None)
    assert rms(decaying[:, held]) < 0.001, "Ordinary SFZ sustain behavior changed"
    assert rms(scanning[:, held]) > 0.01, "Position scan faded during a held note"
    assert rms(scanning[:, released]) < 0.001, "Position scan did not release the note"


def main():
    plugin = load_plugin(str(Path(sys.argv[1]).resolve()))
    with TemporaryDirectory(prefix="aurixon-rack-") as directory:
        root = Path(directory)
        tone(root / "tone.wav", 1000)
        flat = root / "flat.sfz"
        flat.write_text("<region> key=60 sample=tone.wav\n", encoding="ascii")
        fading = root / "fading.sfz"
        fading.write_text(
            "<region> key=60 sample=tone.wav ampeg_decay=0.055 ampeg_sustain=0 ampeg_release=0.07\n",
            encoding="ascii",
        )
        check_rack(plugin, flat)
        tone(root / "a440.wav", 440)
        tuned = root / "a440.sfz"
        tuned.write_text("<region> key=60 sample=a440.wav\n", encoding="ascii")
        check_color_notes(plugin, tuned)
        check_scan(plugin, fading)
    print("The rack effects, legacy slot mapping, and SoundFont hold/release passed.")


if __name__ == "__main__":
    main()
