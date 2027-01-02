"""Run only in a clean macOS CI account with an isolated test resource directory."""
import os
from pathlib import Path
import subprocess
import sys
import wave

from reaper_fixture import check_render, write_project


def main(binary):
    assert sys.platform == "darwin" and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
    # Portable mode keeps preferences next to this disposable REAPER.app.
    root = Path(binary).resolve().parents[3]
    assert root == Path(os.environ["RUNNER_TEMP"]).resolve()
    config = root / "reaper.ini"
    config.write_text("[reaper]\naudiowarn=0\nnewprojdo=0\nrenderclosewhendone=4\n"
                      "vstpath64=" + str(Path.home() / "Library/Audio/Plug-Ins/VST3") + "\n")

    def run(*args, session=False):
        env = dict(os.environ)
        if session:
            env["AURIXON_MAC_CHECK"] = str(root)
        print("REAPER", args, flush=True)
        with subprocess.Popen([binary, "-newinst", "-nosplash", *args],
                              env=env, cwd=root) as process:
            try:
                if process.wait(timeout=65):
                    raise subprocess.CalledProcessError(process.returncode, process.args)
            except subprocess.TimeoutExpired:
                # Report titles from this test instance to identify first-run dialogs.
                subprocess.run(["osascript", "-l", "JavaScript", "-e",
                    'ObjC.import("CoreGraphics");JSON.stringify(ObjC.deepUnwrap(ObjC.wrap('
                    '$.CGWindowListCopyWindowInfo(1,0))).filter(w=>w.kCGWindowOwnerPID==='
                    + str(process.pid) + ').map(w=>[w.kCGWindowName,w.kCGWindowBounds]))'],
                    timeout=8, check=False)
                # Only sample the disposable test process, never a user's DAW.
                try:
                    trace = subprocess.run(["sample", str(process.pid), "1", "10"],
                                           capture_output=True, text=True, timeout=10)
                    print(trace.stdout.partition("Call graph:")[2][:12000], flush=True)
                finally:
                    process.kill()
                raise

    log = root / "session.log"
    failures = []
    # Check plug-in loading and state even if interactive project creation fails.
    try:
        run("-renderproject", str(write_project(root)))
        check_render(root / "Fixture.wav", pitch=880)
    except (AssertionError, subprocess.SubprocessError, wave.Error, OSError, EOFError) as exc:
        failures.append(f"VST3 fixture: {exc!r}")

    scripts = root / "Scripts"
    scripts.mkdir(exist_ok=True)
    startup = scripts / "__startup.lua"
    script = Path(__file__).with_name("mac_session.lua").read_text()
    # Install a one-session ReaScript only in the temporary profile. Later
    # -renderproject processes must never execute the project creation code.
    with startup.open("x", encoding="utf8") as f:
        f.write('if not os.getenv("AURIXON_MAC_CHECK") then return end\n')
        f.write('reaper.defer(function()\n')
        f.write(script)
        f.write('\nend)\n')
    try:
        run(session=True)
    except (subprocess.SubprocessError, OSError) as exc:
        failures.append(f"DAW session: {exc}")
    finally:
        startup.unlink()
    session = log.read_text() if log.is_file() else "REAPER never reached the test script"
    print(session, flush=True)
    for cache in root.glob("reaper-*plugins*.ini"):
        for line in cache.read_text(errors="replace").splitlines():
            if "aurixon" in line.lower():
                print(cache.name, line[:200])

    def render(fmt):
        run("-renderproject", str(root / (fmt + ".rpp")))
        check_render(root / (fmt + ".wav"))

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
