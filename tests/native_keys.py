"""Exercise MIDI mapping and timing through the native VST3 entry point."""
import json
from pathlib import Path
import sys

import numpy as np
from pedalboard import load_plugin

from desktop_reaper_state import get_component, restore


def run(bundle):
    plugin = load_plugin(str(Path(bundle).resolve()))
    state, sep, trailer = get_component(plugin).partition(b"\0")
    doc = json.loads(state)
    doc["settings"].update(osc_1_on=1, osc_1_random_phase=0, osc_1_level=0.35,
                           osc_1_unison_voices=1, osc_1_destination=4,
                           env_1_attack=0, env_1_release=0, env_1_sustain=1,
                           arp_1_sync=0, arp_1_rate=0.05, arp_1_gate=0.5)

    def render(key, block=257, **controls):
        patch = dict(doc, settings=dict(doc["settings"], **controls))
        restore(plugin, json.dumps(patch).encode() + sep + trailer)
        audio = plugin([([144, key, 100], 0), ([128, key, 0], 0.2)],
                       sample_rate=48000, duration=0.3, num_channels=2, buffer_size=block)
        assert np.isfinite(audio).all() and np.max(np.abs(audio)) > 0.001
        assert np.max(np.abs(audio[:, -2048:])) < 1e-6
        return audio

    c = render(60)
    np.testing.assert_allclose(render(61, scale_1_on=1, scale_1_root=0, scale_1_type=1),
                               c, atol=1e-5)
    chord = render(60, chord_1_on=1)
    np.testing.assert_allclose(chord, c + render(64) + render(67), atol=2e-5)
    for mode in (0, 1):
        arp = render(60, arp_1_on=1, oversampling=mode)
        other = render(60, block=64, arp_1_on=1, oversampling=mode)
        np.testing.assert_allclose(other, arp, atol=2e-5)
        for i in range(4):
            part = arp[:, 2400*i:2400*(i+1)]
            assert np.max(np.abs(part[:, 100:1100])) > 0.001
            # At 1x there is no residual halfband state. At 2x check both
            # the short IIR tail and sustained silence before the next gate.
            if mode == 0:
                assert np.max(np.abs(part[:, 1300:2300])) < 1e-6
            else:
                assert np.max(np.abs(part[:, 1300:2300])) < 0.00025
                assert np.max(np.abs(part[:, 1600:2300])) < 1e-6
    print("Scale, chord, gate timing, block boundaries and note release passed")


if __name__ == "__main__":
    run(sys.argv[1])
