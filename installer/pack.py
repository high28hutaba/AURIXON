import os
import struct
import sys
from tempfile import NamedTemporaryFile
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
BUILD = os.path.join(HERE, 'build')
REL = os.path.join(HERE, '..', 'plugin', 'builds', 'vs17', 'x64', 'Release')

dev = len(sys.argv) > 1 and sys.argv[1] == 'dev'
src = os.path.join(BUILD, 'dev_setup.exe' if dev else 'setup.exe')
dest = os.path.join(HERE, 'build',
                    'dev_packed.exe' if dev else 'AURIXON Setup 4.1.0.exe')

# name, path, installed?
SOURCES = [
    ('AURIXON.exe', os.path.join(REL, 'Standalone Plugin', 'AURIXON.exe'), True),
    ('AURIXON.vst3\\Contents\\x86_64-win\\AURIXON.vst3', os.path.join(REL, 'VST3', 'AURIXON.vst3'), True),
    ('AURIXON Uninstall.exe', os.path.join(BUILD, 'AURIXON Uninstall.exe'), True),
    ('Licenses\\AURIXON.txt', os.path.join(HERE, '..', 'LICENSE'), True),
    ('Licenses\\Rust-DSP.txt', os.path.join(HERE, '..', 'rust', 'dsp', 'THIRD-PARTY-MIT.txt'), True),
    ('Licenses\\SFZero.txt', os.path.join(HERE, '..', 'third_party', 'SFZero', 'LICENSE'), True),
    ('bgm.wav', os.path.join(HERE, 'assets', 'bgm.wav'), False),
]

# Entry record: name bytes, name, raw size, packed size, packed data.
# Data is raw deflate (RFC 1951), no zlib wrapper -- setup.cpp inflates it.
def deflate(data):
    c = zlib.compressobj(9, zlib.DEFLATED, -15)
    return c.compress(data) + c.flush()

raw_total = 0
packed_total = 0
temporary = NamedTemporaryFile(mode='wb', dir=BUILD, suffix='.part', delete=False)
try:
    with open(src, 'rb') as setup, temporary as output:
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
    os.replace(temporary.name, dest)
finally:
    temporary.close()
    if os.path.exists(temporary.name):
        os.unlink(temporary.name)
print('payload %d -> %d bytes in %d files' % (raw_total, packed_total, len(SOURCES)))
