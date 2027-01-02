"""Round-trip the Randomizer panel in a VST3 project, then load a state without the panel."""
import json
from pathlib import Path
import struct
import sys
from xml.etree import ElementTree
import zlib

from pedalboard import load_plugin
from desktop_sfz_smoke import decode_juce_state, encode_juce_state


def unpack(plugin):
    doc = ElementTree.fromstring(bytes(plugin.raw_state)[8:-1])
    data = decode_juce_state(doc.find("IComponent").text)
    state, _, tail = data.partition(b"\0")
    return doc, json.loads(state), tail


def main(path):
    plugin = load_plugin(str(Path(path).resolve()))
    doc, state, tail = unpack(plugin)
    original = bytes(plugin.raw_state)
    assert "aurixon_randomizer" not in state
    candidate = encode_juce_state(zlib.compress(json.dumps(state).encode()))
    session = dict(style=2, scale=1, drum=1, seed="1234", axes=[0.5] * 6,
                   locks=[True] + [False] * 6, drums=[], scales=[],
                   kept=[candidate], history=[candidate], cursor=0)
    state["aurixon_randomizer"] = session
    doc.find("IComponent").text = encode_juce_state(json.dumps(state).encode() + b"\0" + tail)
    body = ElementTree.tostring(doc, encoding="utf-8")
    plugin.raw_state = b"VC2!" + struct.pack("<I", len(body)) + body + b"\0"
    saved = bytes(plugin.raw_state)
    plugin.raw_state = original
    assert "aurixon_randomizer" not in unpack(plugin)[1]
    plugin.raw_state = saved
    restored = unpack(plugin)[1]["aurixon_randomizer"]
    assert session == restored
    assert zlib.decompress(decode_juce_state(restored["kept"][0])) == zlib.decompress(decode_juce_state(candidate))
    print("Randomizer session, kept state and clean project reset passed.")


if __name__ == "__main__":
    main(sys.argv[1])
