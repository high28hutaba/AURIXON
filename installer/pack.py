import os
import struct
import sys
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, 'build')
REL = os.path.join(HERE, '..', 'plugin', 'builds', 'vs17', 'x64', 'Release')

dev = len(sys.argv) > 1 and sys.argv[1] == 'dev'
src = os.path.join(BUILD, 'dev_setup.exe' if dev else 'setup.exe')
dest = os.path.join(HERE, 'build',
                    'dev_packed.exe' if dev else 'AURIXON Setup 2.3.0.exe')

# name, path, installed?
SOURCES = [
    ('AURIXON.exe', os.path.join(REL, 'Standalone Plugin', 'AURIXON.exe'), True),
    ('AURIXON.vst3\\Contents\\x86_64-win\\AURIXON.vst3', os.path.join(REL, 'VST3', 'AURIXON.vst3'), True),
    ('AURIXON Uninstall.exe', os.path.join(BUILD, 'AURIXON Uninstall.exe'), True),
    ('bgm.wav', os.path.join(HERE, 'assets', 'bgm.wav'), False),
]

theme_folder = os.path.join(HERE, '..', 'factory', 'skins')
for theme in sorted(os.listdir(theme_folder)):
    if theme.endswith('.aurixonskin'):
        SOURCES.append(('Skins\\' + theme, os.path.join(theme_folder, theme), False))

# Entry record: name bytes, name, raw size, packed size, packed data.
# Data is raw deflate (RFC 1951), no zlib wrapper -- setup.cpp inflates it.
def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()

image = open(src, 'rb').read()
entries = []
raw_total = 0
packed_total = 0
for name, path, installed in SOURCES:
    if not os.path.exists(path):
        sys.exit('missing: ' + path)
    data = open(path, 'rb').read()
    packed = deflate(data)
    entries.append((name, data, packed))
    raw_total += len(data)
    packed_total += len(packed)

body = struct.pack('<II', 0x58525541, len(entries))
for name, data, packed in entries:
    nb = name.encode('utf-16-le')
    body += struct.pack('<I', len(nb)) + nb
    body += struct.pack('<II', len(data), len(packed)) + packed

offset = len(image)
out = image + body + struct.pack('<Q', offset) + b'AURXPAY1'
open(dest, 'wb').write(out)
print('payload %d -> %d bytes in %d files' % (raw_total, packed_total, len(entries)))
print('setup   %d bytes -> %s' % (len(out), dest))
