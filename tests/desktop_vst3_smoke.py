"""Load the packaged VST3 in a host and render a single MIDI note."""

from pathlib import Path
import sys

import numpy as np
from pedalboard import load_plugin


fmt = "AU" if sys.argv[1].endswith(".component") else "VST3"
plugin = load_plugin(str(Path(sys.argv[1]).resolve()))
assert plugin.name == "AURIXON", plugin.name
assert plugin.is_instrument, "The VST3 did not register as an instrument"

audio = plugin(
    [([0x90, 60, 100], 0.03), ([0x80, 60, 0], 0.32)],
    sample_rate=48000,
    duration=0.5,
    num_channels=2,
    buffer_size=256,
)
assert audio.shape == (2, 24000), audio.shape
assert np.isfinite(audio).all(), "The VST3 rendered invalid samples"
peak = float(np.max(np.abs(audio[:, 3000:12000])))
assert peak > 0.0001, f"The MIDI note did not produce audio (peak {peak:.5f})"
print(f"{plugin.name}: {fmt} MIDI rendering passed (peak {peak:.4f})")
