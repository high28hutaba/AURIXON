"""Compare native shelf and bell responses to a fixed-phase 3.6.0 render."""
from pathlib import Path
import json
import math
import sys

from native_bank import Instrument


# Sine, MIDI 69, 48 kHz, default resonance. Use a dry baseline to cancel
# the gain of the oscillator, VCA, master volume and downsampling filter.
REFERENCE = {
    ("low", 0): 0.0085839108,
    ("low", 12): 0.021624107,
    ("low", -12): 0.0054294444,
    ("high", 12): 0.021610262,
    ("high", -12): 0.005432931,
    ("band", 12): 0.034167778,
    ("band", -12): 0.0021616423,
}


def main(plugin):
    host = Instrument(plugin)
    folder = Path(__file__).resolve().parents[1] / "factory" / "Presets"
    doc = json.loads((folder / "Sine.aurixon").read_bytes())
    settings = doc["settings"]
    settings.update(osc_1_destination=3, osc_1_level=0.18, osc_1_random_phase=0,
                    effect_chain_bypass=0, effect_chain_mix=1, eq_on=1, effect_slot_0=5)
    baseline = None
    for (band, gain), reference in REFERENCE.items():
        for name in ("low", "band", "high"):
            settings[f"eq_{name}_cutoff"] = 69
            settings[f"eq_{name}_mode"] = 0
            settings[f"eq_{name}_gain"] = gain if name == band else 0
        rms, peak = host.play(json.dumps(doc).encode(), keys=(69,), rate=48000)
        assert rms > 0 and peak < 1, (band, gain, rms, peak)
        delta = 20 * math.log10(rms / reference)
        if gain == 0:
            baseline = delta
            assert abs(delta) < 0.1, delta
        response = delta - baseline
        print(f"{band} {gain:+} dB, output delta {delta:+.4f} dB, response delta {response:+.4f} dB")
        assert abs(response) < 0.05, (band, gain, response)


if __name__ == "__main__":
    main(sys.argv[1])
