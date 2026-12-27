"""Exercise native VST3 rack loading, order, direct output and bypass via a real host."""
import json
from pathlib import Path
import sys

import numpy as np
from pedalboard import load_plugin

from desktop_reaper_state import get_component, restore


def run(bundle):
    plugin = load_plugin(str(Path(bundle).resolve()))
    base, sep, trailer = get_component(plugin).partition(b"\0")
    doc = json.loads(base)
    doc["settings"].update(
        osc_1_on=1, osc_1_random_phase=0, osc_1_level=0.5, gainfx_on=1,
        gainfx_gain=-6.0, gainfx_2_on=1, gainfx_2_gain=-12.0,
        effect_slot_0=75, effect_slot_1=79, effect_chain_mix=1,
    )

    def render(dest, bypass=0, mix=1, size=257):
        doc["settings"].update(osc_1_destination=dest, effect_chain_bypass=bypass,
                               effect_chain_mix=mix)
        saved = restore(plugin, json.dumps(doc).encode() + sep + trailer)
        patch = json.loads(saved.partition(b"\0")[0])["settings"]
        assert patch["effect_slot_1"] == 79
        audio = plugin([([144, 60, 108], 0.01), ([128, 60, 0], 0.18)],
                       sample_rate=48000, duration=0.25, num_channels=2,
                       buffer_size=size)
        assert np.isfinite(audio).all()
        return audio

    dry = render(4)
    assert np.max(np.abs(dry)) > 0.01
    np.testing.assert_allclose(render(3, bypass=1), dry, atol=1e-6)
    wet = render(3)
    # The released pan law uses fast_sin(3/8) * sqrt(2) at center.
    # Each Gain / Pan instance applies its own pan law.
    center = 0.75 * (0.776 + 0.224 * 0.75) * np.sqrt(2)
    np.testing.assert_allclose(wet, dry * center**2 * 10 ** (-18 / 20), atol=1e-6)
    np.testing.assert_allclose(render(3, mix=0.5, size=64), (wet + dry) / 2, atol=1e-6)
    print("Two gain stages, Direct Out, bypass and mix passed")


if __name__ == "__main__":
    run(sys.argv[1])
