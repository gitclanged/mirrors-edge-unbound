"""Prepare the same checked credits and licence texts for Setup and the ZIP."""
from pathlib import Path
import sys
import os
import hashlib
import struct

if __package__:
    from .public_check import NOTICES
else:
    from public_check import NOTICES


def licence_files(root=Path(__file__).resolve().parents[1]):
    folder = root / 'LICENSES'
    files = {}
    for path in [root / 'LICENSE', root / 'CREDITS.md', *sorted(folder.rglob('*'))]:
        name = path.relative_to(root).as_posix()
        if path.is_symlink():
            raise ValueError(f'unexpected link in {name}')
        if path.is_dir() and path.parent != root:
            continue
        data = path.read_bytes()
        text = data.decode('utf-8-sig')
        if not text.strip() or '\0' in text or NOTICES.get(name, '') not in text:
            raise ValueError(f'incomplete licence or credits file {name}')
        files[name] = data
    missing = NOTICES.keys() - files.keys()
    if missing:
        raise ValueError('missing licence files: ' + ', '.join(sorted(missing)))
    # Keep the established manual ZIP name for the project licence.
    if 'LICENSES/Unbound.txt' in files:
        raise ValueError('LICENSES/Unbound.txt is reserved for LICENSE')
    return {'LICENSES/Unbound.txt': files.pop('LICENSE'), **files}


def licence_text(files):
    sections = []
    for name, data in files.items():
        title = 'LICENSE' if name == 'LICENSES/Unbound.txt' else name
        sections.append(f'===== {title} =====\n\n'.encode('utf-8') + data)
    return b'\n\n'.join(sections)


def sound_payload(files):
    """Stage the fixed x86 build and its corresponding source notices."""
    root = Path(__file__).resolve().parents[1]
    path = Path(os.environ.get('UNBOUND_OPENAL') or root / 'build/openal-win32/OpenAL32.dll')
    source = Path(os.environ.get('UNBOUND_OPENAL_SOURCE') or root / 'build/openal-soft')
    data = path.read_bytes()
    digest = hashlib.sha256(data).hexdigest()
    # Local MSVC builds vary. Accept the verified reference or the exact
    # output recorded by build_win32.bat. Never ship the crashing stock build.
    reference = '7af7cd4f5446b1487851ecdaedbefd042a4cc293760107a55f75dbde27189296'
    upstream = '606cf8b4c22c7ae00813585279ac045115907bc66d1483eb26355907021ea4b0'
    stamp = path.with_suffix('.sha256')
    pe = struct.unpack_from('<I', data, 60)[0] if len(data) >= 64 else 0
    if (data[:2] != b'MZ' or data[pe:pe+6] != b'PE\0\0\x4c\x01' or b'alcOpenDevice\0' not in data
            or digest == upstream or (digest != reference and
                (not stamp.is_file() or stamp.read_text().strip().lower() != digest))):
        raise ValueError('Build the corrected Win32 OpenAL Soft with tools/openal/build_win32.bat')
    for name, expected in (
        ('COPYING', 'd808ce217e5b611854da622b57ec29fe545584c48bc5352fae72a4b6e5074a15'),
        ('LICENSE-pffft', '64056328b3e7bc104e24ef96accc1a7abead156f0c02d1b87c97e3f3a28030de'),
    ):
        notice = (source / name).read_bytes()
        if hashlib.sha256(notice.replace(b'\r\n', b'\n')).hexdigest() != expected:
            raise ValueError(f'Check OpenAL Soft notice {name}')
        files['LICENSES/OpenAL-Soft/' + name] = notice
    for name in ('README.md', 'openal-soft-1.25.2-spatial-crash.patch', 'build_win32.bat'):
        files['LICENSES/OpenAL-Soft/' + name] = (root / 'tools/openal' / name).read_bytes()
    return data


if __name__ == '__main__':
    try:
        target = Path(sys.argv[1])
        files = licence_files()
        dll = b'test audio' if sys.argv[2:] == ['test'] else sound_payload(files)
        target.with_name('OpenAL32.dll').write_bytes(dll)
        target.write_bytes(licence_text(files))
    except (ValueError, OSError) as error:
        sys.exit(f'Cannot build notices: {error}')
