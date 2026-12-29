"""Prepare the same checked credits and licence texts for Setup and the ZIP."""
from pathlib import Path
import sys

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


if __name__ == '__main__':
    try:
        Path(sys.argv[1]).write_bytes(licence_text(licence_files()))
    except (ValueError, OSError) as error:
        sys.exit(f'Cannot build notices: {error}')
