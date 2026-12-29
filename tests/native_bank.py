"""Render one test note per factory preset via the packaged VST3.

Pass a second VST3 path to report reference levels as well. This is a
silence/finite-output check. It cannot establish perceptual equivalence.
"""
from pathlib import Path
import struct
import sys
from xml.etree import ElementTree

import numpy as np
from pedalboard import load_plugin
from desktop_reaper_state import check, get_component, parameters
from desktop_sfz_smoke import ALPHABET, encode_juce_state


def pack(data):
    # The host wrapper stores little-endian six-bit groups, not MIME Base64.
    bits = np.unpackbits(np.frombuffer(data, dtype=np.uint8), bitorder="little")
    bits = np.pad(bits, (0, -len(bits) % 6))
    indices = np.packbits(bits.reshape(-1, 6), axis=1, bitorder="little").ravel()
    alphabet = np.frombuffer(ALPHABET.encode(), dtype=np.uint8)
    return str(len(data)) + "." + alphabet[indices].tobytes().decode()


class Instrument:
    def __init__(self, path):
        self.plugin = load_plugin(str(Path(path).resolve()))
        self.xml = ElementTree.fromstring(bytes(self.plugin.raw_state)[8:-1])
        self.trailer = get_component(self.plugin).partition(b"\0")[2]

    def play(self, patch, *, keys=(60,), velocity=100, rate=48000, block=128):
        self.xml.find("IComponent").text = pack(patch + b"\0" + self.trailer)
        data = ElementTree.tostring(self.xml, encoding="utf-8")
        self.plugin.raw_state = b"VC2!" + struct.pack("<I", len(data)) + data + b"\0"
        audio = self.plugin(
            [([status, key, strength], time)
             for status, strength, time in ((144, velocity, 0.05), (128, 0, 0.60))
             for key in keys],
            sample_rate=rate, duration=1.0, num_channels=2, buffer_size=block,
        )
        assert audio.shape == (2, rate) and np.isfinite(audio).all()
        return float(np.sqrt(np.mean(audio**2))), float(np.max(np.abs(audio)))


def main(candidate, reference=None):
    for n in range(1, 26):
        raw = bytes(range(n))
        assert pack(raw) == encode_juce_state(raw)
    hosts = [Instrument(p) for p in [candidate, reference] if p]
    files = sorted((Path(__file__).resolve().parents[1] / "factory/Presets").glob("*.aurixon"))
    assert len(files) >= 14
    for path in files:
        patch = path.read_bytes()
        levels = [host.play(patch) for host in hosts]
        print(path.stem, *[f"RMS {rms:.6f} peak {peak:.6f}" for rms, peak in levels], flush=True)
        assert levels[0][1] > 0.0001, f"Silent preset: {path.name}"
        if reference:
            current, original = [parameters(get_component(h.plugin)) for h in hosts]
            check(original, current)
            print(f"{path.stem} restored {len(original)} reference settings", flush=True)


if __name__ == "__main__":
    main(*sys.argv[1:])
