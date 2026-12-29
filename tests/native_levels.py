"""Measure RMS and peaks in two actual VST3 hosts, without saving user audio.

Optional --fixed-phase overrides random playback/oscillator starts in memory.
Use --limit-db to fail when the absolute RMS difference exceeds a chosen limit.
"""
import argparse
import json
from math import isfinite, log10
from pathlib import Path
from statistics import median

from native_bank import Instrument


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("reference")
    parser.add_argument("candidate")
    parser.add_argument("--fixed-phase", action="store_true")
    parser.add_argument("--triad", action="store_true",
                        help="Play MIDI 60, 64 and 67 simultaneously")
    parser.add_argument("--rate", type=int, default=48000, choices=(44100, 48000, 88200, 96000))
    parser.add_argument("--block", type=int, default=128)
    parser.add_argument("--velocity", type=int, default=100)
    parser.add_argument("--limit-db", type=float)
    parser.add_argument("--repeats", type=int, default=1)
    args = parser.parse_args()
    if not 1 <= args.velocity <= 127 or not 1 <= args.block <= 8192:
        parser.error("Expected velocity 1-127 and block size 1-8192")
    keys = (60, 64, 67) if args.triad else (60,)
    if args.repeats < 1 or (args.limit_db is not None and
                           (not isfinite(args.limit_db) or args.limit_db < 0)):
        parser.error("Expected a positive repeat count and non-negative tolerance")
    ref, new = Instrument(args.reference), Instrument(args.candidate)
    errors = []
    root = Path(__file__).resolve().parents[1] / "factory" / "Presets"
    print("Preset\tReference RMS\tCandidate RMS\tDelta dB\tRef peak\tCandidate peak")
    for file in sorted(root.glob("*.aurixon")):
        data = file.read_bytes()
        if args.fixed_phase:
            patch = json.loads(data)
            settings = patch["settings"]
            for key in settings:
                if key.endswith("_random_phase"):
                    settings[key] = 0
            data = json.dumps(patch).encode()
        def measure(host):
            results = [host.play(data, keys=keys, velocity=args.velocity,
                                 rate=args.rate, block=args.block)
                       for _ in range(args.repeats)]
            return median(r for r, _ in results), max(p for _, p in results)

        a, ap = measure(ref)
        b, bp = measure(new)
        if min(a, b) <= 0:
            raise ValueError(f"Silent preset {file.name}: {a}, {b}")
        delta = 20 * log10(b / a)
        errors.append(abs(delta))
        print(f"{file.stem}\t{a:.6f}\t{b:.6f}\t{delta:+.3f}\t{ap:.6f}\t{bp:.6f}", flush=True)

    if not errors:
        raise ValueError("No presets found")
    print(f"Median absolute delta {median(errors):.3f} dB, maximum {max(errors):.3f} dB")
    if args.limit_db is not None and max(errors) > args.limit_db:
        raise SystemExit("Audio levels exceed tolerance")


if __name__ == "__main__":
    main()
