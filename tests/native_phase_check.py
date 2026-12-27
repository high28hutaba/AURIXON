"""Measure a fixed-phase test note using the same legacy project in two VST3s.
Only reports audio differences. Never use this metric as proof of sound parity.
"""
from base64 import b64decode
import json
from pathlib import Path
import sys

import numpy as np
from pedalboard import load_plugin

from desktop_reaper_state import restore


def measure(plugin, raw):
    restored = restore(plugin, raw)
    settings = json.loads(restored.partition(b"\0")[0])["settings"]
    assert settings["osc_1_random_phase"] == 0 and settings["osc_1_transpose"] == 6
    frames = plugin([([144, 54, 105], 0.05), ([128, 54, 0], 0.75)],
                    sample_rate=48000, duration=1.0, num_channels=2, buffer_size=128)
    assert frames.shape == (2, 48000) and np.isfinite(frames).all()
    signal = frames[0, 4800:33600].astype(np.float64)
    rms = np.sqrt(np.mean(signal**2))
    assert 0.0001 < rms < 2.1
    spectrum = np.abs(np.fft.rfft(signal * np.hanning(len(signal)), 96000))
    peak = np.argmax(spectrum) * 0.5
    print(f"RMS {rms:.6f}, dominant frequency {peak:.1f} Hz")
    return signal, rms


def main(baseline, candidate, chunk):
    raw = b64decode(Path(chunk).read_text().strip(), validate=True)
    document, sep, tail = raw[8:8 + int.from_bytes(raw[:4], 'little')].partition(b"\0")
    doc = json.loads(document)
    doc["settings"].update(osc_1_random_phase=0, osc_1_phase=0.5, osc_1_unison_voices=1)
    data = json.dumps(doc).encode() + sep + tail
    before, after = (load_plugin(str(Path(p).resolve())) for p in [baseline, candidate])
    a, ar = measure(before, data)
    b, br = measure(after, data)
    print(f"Level difference {20 * np.log10(br / ar):+.4f} dB")
    print(f"Zero-lag correlation {np.corrcoef(a, b)[0, 1]:.5f}")


if __name__ == "__main__":
    main(*sys.argv[1:])
