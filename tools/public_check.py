"""Check the files that would go into a public source tree. No build or game needed."""
from pathlib import Path
import os
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
NOTICES = {
    'LICENSE': 'MIT License',
    'LICENSES/MinHook.txt': 'Hacker Disassembler Engine 32',
    'LICENSES/DXVK.txt': 'zlib/libpng license',
    'LICENSES/dxbc-spirv.txt': 'Philip Rebohle',
    'LICENSES/libdisplay-info.txt': 'libdisplay-info Contributors',
    'LICENSES/OpenVR.txt': 'Valve Corporation',
    'LICENSES/SHA1.txt': '100% Public Domain',
    'LICENSES/SourceCodePro.txt': 'SIL OPEN FONT LICENSE Version 1.1',
    'LICENSES/SPIRV-Headers.txt': 'Khronos Group',
    'LICENSES/Vulkan-Headers.txt': 'Khronos Group',
    'LICENSES/UnhobbleX.txt': 'UnhobbleX authors',
}
FORBIDDEN = re.compile(
    r'\.(?:exe|dll|pdb|obj|lib|exp|sys|bin|zip|7z|rar|iso|dmp|pyc|'
    r'upk|u|uc|me1|tfc|umap|udk|bik|sav|pack|ini\.bak)$', re.I)
# Include escaped paths in patches and JSON, and paths in Git Bash notation.
PRIVATE = re.compile(
    r'(?:\b[a-z]:|/mnt/[a-z]|/[a-z])[/\\]+(?:users|documents and settings)[/\\]+'
    r'|/(?:home|Users)/[^/\s]+/'
    r'|[\w.+-]+@[\w.-]+\.[a-z]{2,}\b', re.I)


def main():
    paths = subprocess.check_output(
        ['git', 'ls-files', '-z', '--cached', '--others', '--exclude-standard'], cwd=ROOT
    ).decode('utf-8').split('\0')
    files = set(filter(None, paths))
    errors = []

    words = []
    private = os.environ.get('UNBOUND_PRIVATE_WORDS')
    if private:
        p = Path(private).resolve()
        if p in {(ROOT / f).resolve() for f in files}:
            sys.exit('Keep the private word list outside the public files')
        words = [line.strip().casefold() for line in p.read_text(encoding='utf-8-sig').splitlines()
                 if line.strip() and not line.lstrip().startswith('#')]
        if not words:
            sys.exit('Private word list is empty')
    else:
        print('UNBOUND_PRIVATE_WORDS unset. Checking built-in patterns only.')

    def sensitive(text):
        return PRIVATE.search(text) or any(w in text.casefold() for w in words)

    for name in sorted(files):
        path = ROOT / name
        if sensitive(name):
            errors.append('Private term in a filename (redacted)')
            continue
        if FORBIDDEN.search(name):
            errors.append(f'{name}: binary or game file')
            continue
        if not path.is_file() or path.is_symlink():
            errors.append(f'{name}: missing or not a regular file')
            continue
        if path.stat().st_size > 1_000_000:
            errors.append(f'{name}: exceeds 1 MB')
            continue
        data = path.read_bytes()
        # Pictures of the documents: JPEG only, without camera or editor data (EXIF, XMP, comments).
        if re.fullmatch(r'docs/images/[\w-]+\.jpg', name):
            if data[:3] != b'\xff\xd8\xff' or any(x in data for x in (b'Exif\0', b'http://ns.adobe.com', b'Photoshop')) or b'\xff\xfe' in data[:64]:
                errors.append(f'{name}: not a plain JPEG')
            continue
        try:
            text = data.decode('utf-8-sig')
        except UnicodeDecodeError:
            errors.append(f'{name}: binary or invalid UTF-8')
            continue
        if re.search(r'[\x00-\x08\x0b\x0e-\x1f]', text):
            errors.append(f'{name}: binary control characters')
        for number, line in enumerate(text.splitlines(), 1):
            if sensitive(line):
                errors.append(f'{name}:{number}: private path, address or term')
        if name in NOTICES and (NOTICES[name] not in text or
                                (name != 'LICENSES/SHA1.txt' and len(text) < 750)):
            errors.append(f'{name}: incomplete licence text')
    for name in NOTICES.keys() - files:
        errors.append(f'{name}: missing licence text')
    for problem in errors:
        print(problem)
    print(f'{len(files)} files checked, {len(errors)} problems')
    return int(bool(errors))


if __name__ == '__main__':
    sys.exit(main())
