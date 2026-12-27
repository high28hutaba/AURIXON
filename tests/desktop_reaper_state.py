"""Check a REAPER VST3i project saved by the released build in a second VST3 host.

Use a project with one AURIXON instance and a non-default oscillator 1 transpose.
No project data is written unless a new output file for the component is supplied.
"""

from base64 import b64decode, b64encode
import json
from pathlib import Path
import struct
import sys
from xml.etree import ElementTree

from pedalboard import load_plugin
from desktop_sfz_smoke import decode_juce_state, encode_juce_state


def get_component(plugin):
    xml = ElementTree.fromstring(bytes(plugin.raw_state)[8:-1])
    return decode_juce_state(xml.find("IComponent").text)


def restore(plugin, component):
    xml = ElementTree.fromstring(bytes(plugin.raw_state)[8:-1])
    xml.find("IComponent").text = encode_juce_state(component)
    body = ElementTree.tostring(xml, encoding="utf-8")
    plugin.raw_state = b"VC2!" + struct.pack("<I", len(body)) + body + b"\0"
    return get_component(plugin)


def parameters(component):
    settings = json.loads(component.partition(b"\0")[0])["settings"]
    return {k: v for k, v in settings.items() if isinstance(v, (float, int))}


def check(expected, actual):
    changed = {k: (v, actual.get(k)) for k, v in expected.items()
               if k not in actual or not abs(v - actual[k]) < 0.00001}
    assert not changed, (len(changed), list(changed.items())[:15])


def main(stock, candidate, project, chunk, output=None):
    lines = Path(project).read_text(encoding="utf-8").splitlines()
    start, = [i for i, line in enumerate(lines)
              if line.strip().startswith('<VST "VST3i: AURIXON ')]
    end = next(i for i in range(start, len(lines)) if lines[i].strip() == ">")
    encoded = Path(chunk).read_text(encoding="ascii").strip()
    assert "".join(line.strip() for line in lines[start+2:end]).startswith(encoded)
    raw = b64decode(encoded, validate=True)
    size, flags = struct.unpack_from("<II", raw)
    assert flags == 1 and size > 0 and size + 16 <= len(raw)
    original = raw[8:8+size]
    print("Loading released VST3", flush=True)
    before = load_plugin(str(Path(stock).resolve()))
    print("Loading candidate VST3", flush=True)
    after = load_plugin(str(Path(candidate).resolve()))
    print("Restoring original state", flush=True)
    expected = parameters(restore(before, original))
    assert expected["osc_1_transpose"] == 6
    print("Restoring in candidate", flush=True)
    new_data = restore(after, original)
    current = parameters(new_data)
    print(f"Released {len(expected)} settings, candidate {len(current)}")
    check(expected, current)
    check(expected, parameters(restore(before, new_data)))
    if output:
        migrated = struct.pack("<II", len(new_data), flags) + new_data + raw[8+size:]
        with Path(output).open("xb") as out:
            out.write(b64encode(migrated))
    print("REAPER state migration and backwards read passed")


if __name__ == "__main__":
    main(*sys.argv[1:])
