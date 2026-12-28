"""Exercise converted SFZ mappings through the packaged VST3."""

import json
from pathlib import Path
import struct
import sys
from tempfile import TemporaryDirectory
import wave
from xml.etree import ElementTree

import numpy as np
from pedalboard import load_plugin


ALPHABET = ".ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+"
RATE = 48000


def decode_juce_state(encoded):
    size, _, payload = encoded.partition(".")
    value = width = 0
    data = bytearray()
    for char in payload:
        value |= ALPHABET.index(char) << width
        width += 6
        if width >= 8:
            data.append(value & 255)
            value >>= 8
            width -= 8
    return bytes(data[:int(size)])


def encode_juce_state(data):
    value = width = 0
    chars = []
    for byte in data:
        value |= byte << width
        width += 8
        while width >= 6:
            chars.append(ALPHABET[value & 63])
            value >>= 6
            width -= 6
    if width:
        chars.append(ALPHABET[value & 63])
    return f"{len(data)}.{''.join(chars)}"


def load_sfz(plugin, path, **overrides):
    raw_state = bytes(plugin.raw_state)
    xml = ElementTree.fromstring(raw_state[8:-1])
    component = xml.find("IComponent")
    encoded, _, suffix = decode_juce_state(component.text).partition(b"\0")
    state = json.loads(encoded)
    settings = state["settings"]
    for key in settings:
        if key.endswith("_on"):
            settings[key] = 0.0
    settings.update(
        voice_rack_slots=0, modulations=[], soundfont_present=1, soundfont_on=1,
        soundfont=dict(path=str(path), library=False), soundfont_destination=4,
        soundfont_level=0.8, soundfont_auto_level=0, soundfont_program=0, soundfont_fixed_key=-1,
        voice_transpose=0, env_1_attack=0.01, env_1_sustain=1,
    )
    settings.update(overrides)
    component.text = encode_juce_state(json.dumps(state).encode() + b"\0" + suffix)
    body = ElementTree.tostring(xml, encoding="utf-8")
    plugin.raw_state = b"VC2!" + struct.pack("<I", len(body)) + body + b"\0"


def play(plugin, note):
    audio = plugin(
        [([0x90, note, 112], 0.01), ([0x80, note, 0], 0.25)],
        duration=0.32, sample_rate=RATE, num_channels=2, buffer_size=256,
    )
    assert np.isfinite(audio).all(), f"Non-finite audio for MIDI note {note}"
    return audio[0, int(0.05 * RATE):int(0.22 * RATE)]


def tone(path, frequency):
    samples = 12000 * np.sin(2 * np.pi * frequency * np.arange(RATE) / RATE)
    with wave.open(str(path), "wb") as output:
        output.setparams((1, 2, RATE, RATE, "NONE", "not compressed"))
        output.writeframes(samples.astype("<i2").tobytes())


def check_conversion(plugin):
    with TemporaryDirectory(prefix="aurixon-sfz-") as temp:
        root = Path(temp)
        folder = root / "QA Samples"
        folder.mkdir()
        tone(folder / "Shared Tone.wav", 440)
        tone(folder / "Override=Tone.wav", 660)
        fragments = root / ".ext"
        fragments.mkdir()
        (fragments / "notes.ext").write_text(
            '#include ".ext/another layer.ext"\n<region> key=69\n', encoding="utf-8-sig",
        )
        (fragments / "another layer.ext").write_text("<region> key=71\n", encoding="utf-8")
        map_file = root / "Converted.sfz"
        lines = [
            "/** Export metadata, not instrument settings",
            "     <region> sample=not-an-instrument.wav",
            "*/ <control> default_path=QA Samples/ // relative sample folder",
            "<global> sample=Shared Tone.wav",
            "<master> volume=-12 key=64",
            "<group> key=60",
            "<region>",
            '<region> key = 62 sample="Override=Tone.wav" /* inline */',
            "<curve> curve_index=7 key=12 sample=ignore-me.wav",
            "<master> key=64",
            "<region>",
            "<global> sample=Shared Tone.wav key = 67",
            "<region>",
            '/* #include "ignored.ext" */',
            '#include ".ext/notes.ext"',
        ]
        map_file.write_bytes("\r\n".join(lines).encode("utf-8-sig"))
        load_sfz(plugin, map_file)
        peaks = {}
        for note, expected in ((60, 440), (62, 660), (64, 440), (67, 440), (69, 440), (71, 440)):
            audio = play(plugin, note)
            peaks[note] = np.max(np.abs(audio))
            assert peaks[note] > 0.001, f"The converted mapping did not produce audio for MIDI note {note}"
            spectrum = np.abs(np.fft.rfft(audio * np.hanning(len(audio))))
            frequency = spectrum.argmax() * RATE / len(audio)
            assert abs(frequency - expected) < 8, (note, frequency, expected)
        assert peaks[60] < 0.4 * peaks[64], peaks
        assert np.max(np.abs(play(plugin, 12))) < 0.0001, "The curve header leaked into the instrument"
        print(f"Converted SFZ mappings rendered notes {list(peaks)}.")


def check_note_modules(plugin, first_step=0.125):
    with TemporaryDirectory(prefix="aurixon-notes-") as temp:
        root = Path(temp)
        slots = ((60, 440), (64, 660), (67, 810))
        for key, frequency in slots:
            tone(root / f"{key}.wav", frequency)
        mapping = root / "Notes.sfz"
        mapping.write_text("".join(f"<region> key={key} sample={key}.wav\n" for key, _ in slots), encoding="ascii")

        def magnitude(audio, frequency):
            time = np.arange(len(audio)) / RATE
            return abs(np.dot(audio * np.hanning(len(audio)), np.exp(-2j * np.pi * frequency * time)))

        load_sfz(plugin, mapping, scale_1_on=1, scale_1_type=1, scale_1_root=0)
        scale = play(plugin, 61)
        assert magnitude(scale, 440) > 0.1, "SCALE did not snap C# down to C"

        chord_keys = {f"chord_1_note_{i}": int(i in (0, 4, 7)) for i in range(12)}
        load_sfz(plugin, mapping, chord_1_on=1, **chord_keys)
        chord = play(plugin, 60)
        assert all(magnitude(chord, frequency) > 0.1 for _, frequency in slots), "CHORD lost a note"

        arp_keys = {f"arp_1_note_{i}": int(i in (0, 4, 7)) for i in range(12)}
        load_sfz(plugin, mapping, arp_1_on=1, arp_1_sync=0, arp_1_rate=0.125,
                 arp_1_shape=0, arp_1_octaves=0, arp_1_gate=0.8, **arp_keys)
        arp = plugin([([0x90, 60, 112], 0.0)], duration=0.52, sample_rate=RATE, num_channels=2, buffer_size=97)[0]
        for index, (_, expected) in enumerate(slots):
            start = first_step + 0.025 + 0.125 * index
            segment = arp[int(start * RATE):int((start + 0.05) * RATE)]
            magnitudes = [magnitude(segment, frequency) for _, frequency in slots]
            assert np.argmax(magnitudes) == index and max(magnitudes) > 0.1, (expected, magnitudes)
        print("SCALE, CHORD, and ARP produced the expected notes through the VST3.")


if __name__ == "__main__":
    immediate = "--immediate-arp" in sys.argv
    if immediate:
        sys.argv.remove("--immediate-arp")
    instrument = load_plugin(str(Path(sys.argv[1]).resolve()))
    if len(sys.argv) > 2:
        original = Path(sys.argv[2]).resolve()
        load_sfz(instrument, original)
        peak = np.max(np.abs(play(instrument, 60)))
        assert peak > 0.001, f"{original.name} did not produce audio ({peak:.6f})"
        print(f"{original.name}: MIDI 60 rendered with peak {peak:.4f}.")
    check_conversion(instrument)
    check_note_modules(instrument, 0.0 if immediate else 0.125)
