"""Run only in a clean macOS CI account with an isolated test resource directory."""
import os
from pathlib import Path
import subprocess
import sys
import wave

from reaper_fixture import check_render, write_project


def main(binary):
    assert sys.platform == "darwin" and os.environ.get("RUNNER_ENVIRONMENT") == "github-hosted"
    # Native arm64 portable mode asks a blocking question about scanning
    # system paths. Use the brand-new hosted account's normal plug-in scan.
    root = Path(binary).resolve().parents[3]
    assert root == Path(os.environ["RUNNER_TEMP"]).resolve()
    profile = root
    if os.uname().machine == "arm64":
        profile = Path.home() / "Library/Application Support/REAPER"
        profile.mkdir(parents=True, exist_ok=True)
        assert not (root / "reaper.ini").exists()
    config = profile / "reaper.ini"
    assert not config.exists()
    config.write_text("[reaper]\naudiowarn=0\nnewprojdo=0\nrenderclosewhendone=4\n"
                      # Offline rendering on a VM has no physical audio device.
                      "audiocfgopen=0\ncoreaudioindevnew=<none>\ncoreaudiooutdevnew=<none>\n"
                      "coreaudiobs=512\ncoreaudiosrate=48000\nloadlastproj=0\n"
                      "vstpath64=" + str(Path.home() / "Library/Audio/Plug-Ins/VST3") + "\n"
                      "vstpath_arm64=" + str(Path.home() / "Library/Audio/Plug-Ins/VST3") + "\n")

    class FirstRunAudioPrompt(Exception):
        pass

    def run(*args, session=False, first_launch=False):
        env = dict(os.environ)
        if session:
            env["AURIXON_MAC_CHECK"] = str(root)
        print("REAPER", args, flush=True)
        arch = os.uname().machine
        print("REAPER native architecture", arch, flush=True)
        with subprocess.Popen(["/usr/bin/arch", "-" + arch, binary, "-newinst", "-nosplash", *args],
                              env=env, cwd=root) as process:
            try:
                if process.wait(timeout=65):
                    raise subprocess.CalledProcessError(process.returncode, process.args)
            except subprocess.TimeoutExpired:
                # This account is an ephemeral GitHub VM running only the test DAW.
                subprocess.run(["screencapture","-x",str(root / f"reaper-prompt{process.pid}.png")],
                               check=False, timeout=8)
                # Only sample the disposable test process, never a user's DAW.
                try:
                    trace = subprocess.run(["sample", str(process.pid), "1", "10"],
                                           capture_output=True, text=True, timeout=10)
                    frames = trace.stdout.partition("Call graph:")[2][:12000]
                    if first_launch and "Init_Audio()" in frames and "MessageBox(" in frames:
                        raise FirstRunAudioPrompt
                    print(frames, flush=True)
                finally:
                    process.kill()
                raise

    log = root / "session.log"
    failures = []
    # Check plug-in loading and state even if interactive project creation fails.
    try:
        project = write_project(root)
        try:
            run("-renderproject", str(project), first_launch=True)
        except FirstRunAudioPrompt:
            # The hosted VM has no selected audio device. REAPER saves
            # first-run preferences before asking for one. Retry once with
            # those preferences, keeping the same project and all assertions.
            if (root / "Fixture.wav").exists():
                raise
            print("First launch stopped in audio setup. Retrying offline render.", flush=True)
            run("-renderproject", str(project))
        check_render(root / "Fixture.wav", pitch=880)
    except (AssertionError, subprocess.SubprocessError, wave.Error, OSError, EOFError) as exc:
        failures.append(f"VST3 fixture: {exc!r}")

    scripts = profile / "Scripts"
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
        try:
            run(session=True,first_launch=True)
        except FirstRunAudioPrompt:
            if log.exists():
                raise
            print("Retry first interactive launch after audio setup",flush=True)
            run(session=True)
    except (subprocess.SubprocessError, OSError) as exc:
        failures.append(f"DAW session: {exc}")
    finally:
        startup.unlink()
    session = log.read_text() if log.is_file() else "REAPER never reached the test script"
    print(session, flush=True)
    for cache in profile.glob("reaper-*plugins*.ini"):
        for line in cache.read_text(errors="replace").splitlines():
            if "aurixon" in line.lower():
                print(cache.name, line[:200])

    def render(fmt):
        try:
            run("-renderproject", str(root / (fmt + ".rpp")), first_launch=True)
        except FirstRunAudioPrompt:
            if (root / (fmt + ".wav")).exists():
                raise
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
