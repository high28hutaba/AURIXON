"""Run only in a clean macOS CI account with an isolated test resource directory."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import wave


def main(binary):
    assert sys.platform == "darwin" and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
    root = Path(tempfile.mkdtemp(dir=os.environ["RUNNER_TEMP"]))
    config = root / "reaper.ini"
    config.write_text("[reaper]\naudiowarn=0\nnewprojdo=0\nrenderclosewhendone=4\n"
                      "vstpath64=" + str(Path.home() / "Library/Audio/Plug-Ins/VST3") + "\n")
    env = dict(os.environ, AURIXON_MAC_CHECK=str(root))
    def run(*args):
        return subprocess.run([binary, "-newinst", "-nosplash", "-cfgfile", str(config), *args],
                              env=env, timeout=110, check=True)
    log = root / "session.log"
    failures = []
    try:
        run(str(Path(__file__).with_name("mac_session.lua").resolve()))
    except (subprocess.SubprocessError, OSError) as exc:
        failures.append(f"DAW session: {exc}")
    session = log.read_text() if log.is_file() else "REAPER never reached the test script"
    print(session, flush=True)
    for cache in root.glob("reaper-*plugins*.ini"):
        for line in cache.read_text(errors="replace").splitlines():
            if "aurixon" in line.lower():
                print(cache.name, line[:200])

    def render(fmt):
        run("-renderproject", str(root / (fmt + ".rpp")))
        with wave.open(str(root / (fmt + ".wav"))) as wav:
            rate, channels, width = wav.getframerate(), wav.getnchannels(), wav.getsampwidth()
            assert channels == 2 and width == 3 and rate == 48000
            assert wav.getnframes() >= 2 * rate - 1
            data = wav.readframes(wav.getnframes())
            for ch in range(channels):
                x = [abs(int.from_bytes(data[i:i+width], "little", signed=True)) / 8388608
                     for i in range(ch * width, len(data), width * channels)]
                peak, tail = max(x[rate//10:rate//2]), max(x[-rate//4:])
                print(fmt, ch, "peak", peak, "release", tail, flush=True)
                assert 0.0001 < peak < 1 and tail < 0.0001

    # A scan or render failure in one format must not hide the other's result.
    for fmt in ("VST3", "AU"):
        if fmt + " reopened" not in session:
            failures.append(f"{fmt} did not reopen")
            continue
        try:
            render(fmt)
        except (AssertionError, subprocess.SubprocessError, wave.Error, OSError, EOFError) as exc:
            failures.append(f"{fmt}: {exc!r}")
    if failures:
        raise RuntimeError("; ".join(failures))


if __name__ == "__main__":
    main(sys.argv[1])
