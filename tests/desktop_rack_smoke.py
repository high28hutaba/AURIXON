"""Exercise SoundFont position scanning and rack effect IDs through the VST3."""

from pathlib import Path
import sys
import wave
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

    modes = [rack(76, drivefx_on=1, drivefx_shape=mode, drivefx_drive=22, drivefx_mix=1)
             for mode in range(7)]
    for a, b in zip(modes, modes[1:]):
        assert rms(a - b) > 0.02, "Wave Drive modes produced equivalent output"
    legacy = rack(13, distortion_2_on=1, distortion_2_type=1, distortion_2_drive=24,
                  distortion_2_mix=1)
    assert rms(legacy - dry) > 0.02, "Legacy Distortion copy was not resolved by its original ID"


def check_color_notes(plugin, folder):
    path = folder / "detuned.wav"
    t = np.arange(RATE) / RATE
    samples = 2000 * (np.sin(2 * np.pi * 278 * t) + np.sin(2 * np.pi * 446 * t)
                      + 0.5 * np.sin(2 * np.pi * 392 * t))
    with wave.open(str(path), "wb") as output:
        output.setparams((1, 2, RATE, RATE, "NONE", "not compressed"))
        output.writeframes(samples.astype("<i2").tobytes())
    mapping = folder / "detuned.sfz"
    mapping.write_text("<region> key=60 sample=detuned.wav\n", encoding="ascii")

    def render_color(**parameters):
        settings = dict(colorfx_on=1, colorfx_note=0, colorfx_scale=1, colorfx_mix=1,
                        colorfx_low=20, colorfx_high=20000, colorfx_fine=0)
        settings.update(parameters)
        load_sfz(plugin, mapping, effect_slot_0=74, soundfont_destination=3, effect_chain_mix=1,
                 effect_chain_bypass=0, **settings)
        audio = render(plugin, duration=1.0, release=0.87)[0, int(0.35 * RATE):int(0.8 * RATE)]
        frequencies = np.fft.rfftfreq(audio.size, 1.0 / RATE)
        magnitudes = spectrum(audio)
        def peak_at(frequency):
            return np.max(magnitudes[np.abs(frequencies - frequency) < 5.0])
        return peak_at

    dry = render_color(colorfx_mix=0)
    tuned = render_color()
    assert tuned(293.66) > dry(278) * 0.55, (tuned(293.66), dry(278))
    assert tuned(466.16) > dry(446) * 0.55, (tuned(466.16), dry(446))
    assert tuned(278) < tuned(293.66) * 0.55 and tuned(446) < tuned(466.16) * 0.55
    limited = render_color(colorfx_high=365)
    assert limited(293.66) > dry(278) * 0.55
    assert limited(446) > dry(446) * 0.8 and limited(466.16) < limited(446) * 0.2
    blended = render_color(colorfx_mix=0.5)
    assert blended(278) > dry(278) * 0.3 and blended(293.66) > tuned(293.66) * 0.3
    strong = render_color(colorfx_mix=3)
    assert 2.5 < strong(293.66) / tuned(293.66) < 3.5
    assert strong(278) < tuned(293.66) * 0.55
    assert 2.4 < strong(392) / tuned(392) < 3.6
    maximum = render_color(colorfx_mix=10)
    assert 8.5 < maximum(293.66) / tuned(293.66) < 11.5
    assert 8.0 < maximum(392) / tuned(392) < 12.0
    assert maximum(278) < maximum(293.66) * 0.12
    maximum_limited = render_color(colorfx_mix=10, colorfx_high=365)
    assert abs(maximum_limited(446) / limited(446) - 1) < 0.1
    assert abs(maximum_limited(392) / limited(392) - 1) < 0.1
    fine = render_color(colorfx_fine=50)
    assert fine(269.29) > dry(278) * 0.4
    custom = render_color(colorfx_scale=17, colorfx_keys=1)
    assert custom(261.63) > dry(278) * 0.5
    print("Color retuning, 1000% gain on tuned frequencies, range limits, Fine, and custom keys passed.")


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


def check_color_stereo(plugin, folder):
    t = np.arange(RATE) / RATE
    stereo = 1800 * np.sin(2 * np.pi * t[:, np.newaxis] * [278, 446])
    with wave.open(str(folder / "detuned-stereo.wav"), "wb") as output:
        output.setparams((2, 2, RATE, RATE, "NONE", "not compressed"))
        output.writeframes(stereo.astype("<i2").tobytes())
    mapping = folder / "detuned-stereo.sfz"
    mapping.write_text("<region> key=60 sample=detuned-stereo.wav\n", encoding="ascii")
    for block_size in (97, 256):
        load_sfz(plugin, mapping, soundfont_destination=3, effect_slot_0=74, colorfx_on=1,
                 colorfx_mix=10, colorfx_note=0, colorfx_scale=1, effect_chain_mix=1,
                 effect_chain_bypass=0, voice_stereo=0)
        audio = plugin([([0x90, 60, 112], 0.0)], duration=0.8, sample_rate=RATE,
                       num_channels=2, buffer_size=block_size)[:, RATE // 3:]
        assert np.isfinite(audio).all(), block_size
        bins = np.fft.rfftfreq(audio.shape[1], 1 / RATE)
        for channel, wanted in zip(audio, (293.66, 466.16)):
            magnitudes = spectrum(channel)
            heard = bins[np.argmax(magnitudes)]
            assert abs(heard - wanted) < 4.0, (block_size, heard, wanted)
    print("COLOR kept stereo channels separate at 1000% with two host block sizes.")


def check_limiter(plugin, folder):
    tone(folder / "in-tune.wav", 392)
    mapping = folder / "limiter.sfz"
    mapping.write_text("<region> key=60 sample=in-tune.wav\n", encoding="ascii")
    common = dict(soundfont_destination=3, effect_slot_0=74, colorfx_on=1, colorfx_mix=10,
                  colorfx_note=0, colorfx_scale=1, colorfx_low=20, colorfx_high=20000, colorfx_fine=0,
                  effect_chain_mix=1, effect_chain_bypass=0, voice_stereo=0, volume=5473.0404)
    load_sfz(plugin, mapping, **common)
    dry = render(plugin, duration=0.8, release=0.72)
    load_sfz(plugin, mapping, **common, effect_slot_1=105, limitfx_on=1,
             limitfx_input=0, limitfx_ceiling=-12, limitfx_release=80)
    limited = render(plugin, duration=0.8, release=0.72)
    region = slice(int(0.35 * RATE), int(0.67 * RATE))
    dry_peak = np.abs(dry[:, region]).max()
    limited_peak = np.abs(limited[:, region]).max()
    assert dry_peak > 0.35, dry_peak
    assert 0.015 < limited_peak < min(0.31, 0.72 * dry_peak), (limited_peak, dry_peak)
    print(f"Limiter reduced COLOR peaks from {dry_peak:.3f} to {limited_peak:.3f}.")


def check_spatial_effects(plugin, mapping):
    def rack(slot=0, **controls):
        load_sfz(plugin, mapping, soundfont_destination=3, effect_slot_0=slot, effect_chain_mix=1,
                 effect_chain_bypass=0, voice_stereo=0, **controls)
        return render(plugin, duration=1.25, release=0.30)

    dry = rack()
    granular = rack(113, grainfx_on=1, grainfx_mix=1, grainfx_rate=4, grainfx_grain=130,
                    grainfx_spray=0.55, grainfx_scatter=0.80)
    assert rms(granular) > 0.002 and rms(granular - dry) > 0.01, "Granular rack did not process the note"

    reverse = rack(121, reversefx_on=1, reversefx_mix=1, reversefx_reverse=0.80,
                   reversefx_reverb=0.70, reversefx_size=0.84)
    tail = slice(int(0.55 * RATE), RATE)
    assert rms(reverse[:, tail]) > max(0.0001, rms(dry[:, tail]) * 2), "Reverse Reverb lost its tail"

    unfiltered = rack(129, allpassfx_on=1, allpassfx_mix=1, allpassfx_intensity=0)
    np.testing.assert_allclose(unfiltered, dry, rtol=0, atol=0.00005)
    dispersed = rack(129, allpassfx_on=1, allpassfx_mix=1, allpassfx_frequency=700,
                     allpassfx_intensity=18)
    assert rms(dispersed - dry) > 0.003, "Allpass Phase did not disperse the note"
    saved = bytes(plugin.raw_state)
    rack()
    plugin.raw_state = saved
    resumed = render(plugin, duration=1.25, release=0.30)
    np.testing.assert_allclose(resumed, dispersed, rtol=0, atol=0.0001)
    print("Granular, Reverse Reverb, Allpass Phase, and saved rack state passed.")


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
        check_color_notes(plugin, root)
        check_color_stereo(plugin, root)
        check_limiter(plugin, root)
        check_spatial_effects(plugin, flat)
        check_scan(plugin, fading)
    print("The rack effects, legacy slot mapping, and SoundFont hold/release passed.")


if __name__ == "__main__":
    main()
