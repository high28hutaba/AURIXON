import hashlib
from pathlib import Path
import struct
import sys
import zlib


checkout = Path(sys.argv[1])
image = (checkout / 'installer/build/AURIXON Setup 4.1.0.exe').read_bytes()
assert len(image) <= 128 * 1024 * 1024, 'Too large for the updater in 2.2.0'
pe = struct.unpack_from('<I', image, 0x3C)[0]
optional = pe + 24
assert struct.unpack_from('<H', image, optional)[0] == 0x20B
certificate, certificate_size = struct.unpack_from('<II', image, optional + 112 + 4 * 8)
assert certificate_size > 0
footer = image.rindex(b'AURXPAY1', certificate - 32, certificate)
payload = struct.unpack_from('<Q', image, footer - 8)[0]
magic, count = struct.unpack_from('<II', image, payload)
assert magic == 0x58525541
cursor = payload + 8
assets = {}
for _ in range(count):
    width = struct.unpack_from('<I', image, cursor)[0]
    cursor += 4
    name = image[cursor:cursor + width].decode('utf-16-le').replace('\\', '/')
    cursor += width
    raw_size, packed_size = struct.unpack_from('<II', image, cursor)
    cursor += 8
    contents = zlib.decompress(image[cursor:cursor + packed_size], -15)
    cursor += packed_size
    assert len(contents) == raw_size and name not in assets
    assets[name] = (raw_size, hashlib.sha256(contents).hexdigest())
assert cursor == footer - 8

release = checkout / 'plugin/builds/vs17/x64/Release'
expected_binaries = {
    'AURIXON.exe': release / 'Standalone Plugin/AURIXON.exe',
    'AURIXON.vst3/Contents/x86_64-win/AURIXON.vst3': release / 'VST3/AURIXON.vst3',
    'AURIXON Uninstall.exe': checkout / 'installer/build/AURIXON Uninstall.exe',
    'Licenses/AURIXON.txt': checkout / 'LICENSE',
    'Licenses/Rust-DSP.txt': checkout / 'rust/dsp/THIRD-PARTY-MIT.txt',
    'Licenses/SFZero.txt': checkout / 'third_party/SFZero/LICENSE',
    'bgm.wav': checkout / 'installer/assets/bgm.wav',
}
assert set(expected_binaries) == assets.keys(), 'Setup should only carry the app and its support files'
for name, path in expected_binaries.items():
    data = path.read_bytes()
    assert assets[name] == (len(data), hashlib.sha256(data).hexdigest()), name
    if name == "AURIXON.exe" or name.endswith(".vst3"):
        assert b"Thankyou. Ale\xe6\xb0\x8f, 70r4n4" in data, name
print(f'Verified {count} installer entries. Size: {len(image):,} bytes')
