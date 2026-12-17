"""Generate the Factory inventory from the files included in the installer."""

import hashlib
import json
from pathlib import Path


FACTORY_ROOT = Path(__file__).resolve().parent.parent / 'factory'
FACTORY_TYPES = {
    'Init': {'.aurixon'},
    'LFOs': {'.aurixonlfo'},
    'Presets': {'.aurixon'},
    'Samples': {'.wav'},
    'Wavetables': {'.aurixontable'},
}


def factory_files():
    for category, extensions in FACTORY_TYPES.items():
        for path in sorted((FACTORY_ROOT / category).rglob('*')):
            if not path.is_file() or path.suffix.lower() not in extensions:
                continue
            relative = path.relative_to(FACTORY_ROOT)
            if category == 'Presets' and path.name.casefold() == 'default.aurixon':
                raise ValueError(f'{relative} belongs in Init, outside the preset browser')
            yield relative, path


def serialize_manifest():
    entries = []
    for relative, path in factory_files():
        contents = path.read_bytes()
        entries.append({'path': relative.as_posix(), 'bytes': len(contents),
                        'sha256': hashlib.sha256(contents).hexdigest()})
    return json.dumps({'files': entries}, ensure_ascii=False, indent=2) + '\n'


if __name__ == '__main__':
    (FACTORY_ROOT / 'manifest.json').write_text(serialize_manifest(), encoding='utf-8', newline='\n')
