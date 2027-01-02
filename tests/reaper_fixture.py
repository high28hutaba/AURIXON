"""Build an offline REAPER project using only the repository's sine test patch."""
from base64 import b64encode
import json
from pathlib import Path
import struct
import wave


def write_project(directory):
    doc = json.loads((Path(__file__).resolve().parents[1] / "factory/Presets/BASIC/Sine.aurixon").read_bytes())
    doc["settings"].update(osc_1_transpose=12, osc_1_random_phase=0, env_1_release=0.1)
    # REAPER 7.86 stereo instrument block, followed by 3.x component state
    # and an empty VST3 controller. Do not copy personal RPPs into CI.
    raw = json.dumps(doc).encode() + bytes(18) + b"JUCEPrivateData"
    chunk = struct.pack("<II", len(raw), 1) + raw + bytes(8)
    header = struct.pack("<11I", 214833165, 4276969198, 0, 2, 1, 0, 2, 0, len(chunk), 1, 65535)
    encoded = b64encode(chunk).decode()
    lines = "\n".join("        " + encoded[i:i+128] for i in range(0, len(encoded), 128))
    project = directory / "Fixture.rpp"
    project.write_text(f'''<REAPER_PROJECT 0.1 "7.86"
  TEMPO 120 4 4
  RENDER_FILE "{directory}"
  RENDER_PATTERN "Fixture"
  RENDER_FMT 0 2 0
  RENDER_RANGE 1 0 0 18 1000
  RENDER_1X 0 0
  SAMPLERATE 48000 1 0
  <RENDER_CFG
    ZXZhdxgAAQ==
  >
  <TRACK
    NAME AURIXON
    MAINSEND 1 0
    <FXCHAIN
      SHOW 0
      LASTSEL 0
      DOCKED 0
      BYPASS 0 0 0
      <VST "VST3i: AURIXON (AURIXON)" AURIXON.vst3 0 "" 214833165{{ABCDEF019182FAEB4175727841757278}} ""
        {b64encode(header).decode()}
{lines}
        AAAAAAAA
      >
      WAK 0 0
    >
    <ITEM
      POSITION 0
      LENGTH 2
      LOOP 0
      <SOURCE MIDI
        HASDATA 1 960 QN
        E 192 90 45 5a
        E 1056 80 45 00
        E 2592 b0 7b 00
      >
    >
  >
>
''', encoding="utf-8")
    return project


def check_render(path, pitch=None):
    with wave.open(str(path)) as wav:
        rate, channels, width = wav.getframerate(), wav.getnchannels(), wav.getsampwidth()
        assert channels == 2 and width == 3 and rate == 48000, wav.getparams()
        assert wav.getnframes() >= 2 * rate - 1
        data = wav.readframes(wav.getnframes())
        for ch in range(channels):
            x = [int.from_bytes(data[i:i+width], "little", signed=True) / 8388608
                 for i in range(ch * width, len(data), width * channels)]
            peak = max(map(abs, x[rate//10:rate//2]))
            tail = max(map(abs, x[-rate//4:]))
            print(path.stem, ch, "peak", peak, "release", tail, flush=True)
            assert 0.0001 < peak < 1 and tail < 0.0001
            if pitch is not None:
                import numpy as np
                signal = x[rate//5:rate//2]
                spectrum = np.fft.rfft(np.hanning(len(signal)) * signal, rate)
                frequency = np.argmax(np.abs(spectrum))
                print("Restored 3.x transpose, measured Hz", frequency, flush=True)
                assert abs(frequency - pitch) <= 1, frequency
