import os
import struct
import sys
import zlib

from factory_manifest import FACTORY_ROOT, factory_files, serialize_manifest

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, 'build')
REL = os.path.join(HERE, '..', 'plugin', 'builds', 'vs17', 'x64', 'Release')

dev = len(sys.argv) > 1 and sys.argv[1] == 'dev'
src = os.path.join(BUILD, 'dev_setup.exe' if dev else 'setup.exe')
dest = os.path.join(HERE, 'build',
                    'dev_packed.exe' if dev else 'AURIXON Setup 2.6.0.exe')

# name, path, installed?
SOURCES = [
    ('AURIXON.exe', os.path.join(REL, 'Standalone Plugin', 'AURIXON.exe'), True),
    ('AURIXON.vst3\\Contents\\x86_64-win\\AURIXON.vst3', os.path.join(REL, 'VST3', 'AURIXON.vst3'), True),
    ('AURIXON Uninstall.exe', os.path.join(BUILD, 'AURIXON Uninstall.exe'), True),
    ('Licenses\\SFZero.txt', os.path.join(HERE, '..', 'third_party', 'SFZero', 'LICENSE'), True),
    ('bgm.wav', os.path.join(HERE, 'assets', 'bgm.wav'), False),
]

theme_folder = os.path.join(HERE, '..', 'factory', 'skins')
for theme in sorted(os.listdir(theme_folder)):
    if theme.endswith('.aurixonskin'):
        SOURCES.append(('Skins\\' + theme, os.path.join(theme_folder, theme), False))

factory_manifest = FACTORY_ROOT / 'manifest.json'
if factory_manifest.read_text(encoding='utf-8') != serialize_manifest():
    sys.exit('Factory content changed. Regenerate its inventory with python factory_manifest.py.')
for relative, path in factory_files():
    SOURCES.append(('Factory\\' + '\\'.join(relative.parts), path, False))

# Entry record: name bytes, name, raw size, packed size, packed data.
# Data is raw deflate (RFC 1951), no zlib wrapper -- setup.cpp inflates it.
def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()

raw_total = 0
packed_total = 0
with open(src, 'rb') as setup, open(dest, 'wb') as output:
    output.write(setup.read())
    offset = output.tell()
    output.write(struct.pack('<II', 0x58525541, len(SOURCES)))
    for name, path, installed in SOURCES:
        if not os.path.isfile(path):
            sys.exit('missing: ' + str(path))
        with open(path, 'rb') as source:
            data = source.read()
        packed = deflate(data)
        nb = name.encode('utf-16-le')
        output.write(struct.pack('<I', len(nb)) + nb)
        output.write(struct.pack('<II', len(data), len(packed)))
        output.write(packed)
        raw_total += len(data)
        packed_total += len(packed)
    output.write(struct.pack('<Q', offset) + b'AURXPAY1')
    print('setup   %d bytes -> %s' % (output.tell(), dest))
print('payload %d -> %d bytes in %d files' % (raw_total, packed_total, len(SOURCES)))
