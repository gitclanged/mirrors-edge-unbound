"""Check the files that would go into a public source tree. No build or game needed."""
from pathlib import Path
import hashlib
import os
import re
import struct
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
NOTICES = {
    'LICENSE': 'MIT License',
    'LICENSES/Archivo.txt': 'Copyright 2020 The Archivo Project Authors',
    'LICENSES/MinHook.txt': 'Hacker Disassembler Engine 32',
    'LICENSES/Opus.txt': 'Xiph.Org',
    'LICENSES/SDL.txt': 'Copyright (C) 1997-2026 Sam Lantinga <slouken' '@libsdl.org>',
    'LICENSES/G7InputBridge.txt': 'Copyright (c) 2026 broroeror',
    'LICENSES/DXVK.txt': 'zlib/libpng license',
    'LICENSES/dxbc-spirv.txt': 'Philip Rebohle',
    'LICENSES/FidelityFX-FSR4.txt': 'No reverse engineering, decompilation, or disassembly',
    'LICENSES/FidelityFX.txt': 'Advanced Micro Devices, Inc.',
    'LICENSES/libdisplay-info.txt': 'libdisplay-info Contributors',
    'LICENSES/OpenVR.txt': 'Valve Corporation',
    'LICENSES/SHA1.txt': '100% Public Domain',
    'LICENSES/SourceCodePro.txt': 'SIL OPEN FONT LICENSE Version 1.1',
    'LICENSES/SPIRV-Headers.txt': 'Khronos Group',
    'LICENSES/Vulkan-Headers.txt': 'Khronos Group',
    'LICENSES/UnhobbleX.txt': 'UnhobbleX authors',
}
SETUP_ASSETS = {
    'installer/fonts/Archivo-Bold.ttf': '951a0ebab63b1bb0d90a26c27625bda803d570dace3851fa2f1eea65852d8983',
    'installer/fonts/Archivo-Regular.ttf': '59fbfd8a9bb41301bfe950e7b097fd42d52af224a07761e2c1b2c959a4c9cf9a',
    'installer/fonts/ArchivoExpanded-BoldItalic.ttf': '7005888b988fc07b60f735769263d556da45f8caf9ac1a1445302931603ba575',
    'installer/fonts/ArchivoExpanded-LightItalic.ttf': '458464d3bf4dfd60f55568fa52876323364e2bf11d6df317e8df957a80a406fe',
    'installer/skyline.png': '14bc6b4b2038d2152c7950e7aedcc8f349f5570fb9ebe27a0437283cca9b9cd0',
    'installer/setup.ico': 'd6dbaa8b4cd1b82d2262a874198f5bea69cc5ca22d6c792b7c8d47ed4d20d751',
}
FORBIDDEN = re.compile(
    r'\.(?:exe|dll|pdb|obj|lib|exp|sys|bin|zip|7z|rar|iso|dmp|pyc|'
    r'upk|u|uc|me1|tfc|umap|udk|bik|sav|pack|ini\.bak)$', re.I)
# Include escaped paths in patches and JSON, and paths in Git Bash notation.
PRIVATE = re.compile(
    r'(?:\b[a-z]:|/mnt/[a-z]|/[a-z])[/\\]+(?:users|documents and settings)[/\\]+'
    r'|/(?:home|Users)/[^/\s]+/'
    r'|[\w.+-]+@[\w.-]+\.[a-z]{2,}\b', re.I)


def plain_png(data):
    if not data.startswith(b'\x89PNG\r\n\x1a\n') or data[12:16] != b'IHDR':
        return False
    pos = 8
    while pos + 12 <= len(data):
        size, tag = struct.unpack_from('>I4s', data, pos)
        pos += size + 12
        if tag == b'IEND':
            return size == 0 and pos == len(data)
        if tag not in (b'IHDR', b'PLTE', b'IDAT'):
            return False
    return False


def plain_icon(data):
    # Each frame is a complete PNG. Reject gaps, trailing bytes and metadata in any frame.
    sizes = (16, 20, 24, 32, 48, 64, 0)
    pos = 6 + 16 * len(sizes)
    if len(data) < pos or data[:6] != struct.pack('<3H', 0, 1, len(sizes)):
        return False
    for i, size in enumerate(sizes):
        w, h, length, offset = struct.unpack_from('<BB6xII', data, 6 + 16*i)
        if w != size or h != size or offset != pos or not plain_png(data[pos:pos+length]):
            return False
        pos += length
    return pos == len(data)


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

    def sensitive(text, public_credit=False):
        return (not public_credit and PRIVATE.search(text)) or any(w in text.casefold() for w in words)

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
        if name in SETUP_ASSETS:
            if hashlib.sha256(data).hexdigest() != SETUP_ASSETS[name]:
                errors.append(f'{name}: unexpected SHA-256')
            if name.endswith('.png') and not plain_png(data):
                errors.append(f'{name}: not a plain PNG')
            if name.endswith('.ico') and not plain_icon(data):
                errors.append(f'{name}: expected seven plain PNG frames')
            continue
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
            # SDL requires the original copyright line, including its public address.
            credit = name == 'LICENSES/SDL.txt' and number == 1 and line == NOTICES[name]
            if sensitive(line, credit):
                errors.append(f'{name}:{number}: private path, address or term')
        if name in NOTICES and (NOTICES[name] not in text or
                                (name != 'LICENSES/SHA1.txt' and len(text) < 750)):
            errors.append(f'{name}: incomplete licence text')
    for name in NOTICES.keys() - files:
        errors.append(f'{name}: missing licence text')
    for name in SETUP_ASSETS.keys() - files:
        errors.append(f'{name}: missing Setup resource')
    for problem in errors:
        print(problem)
    print(f'{len(files)} files checked, {len(errors)} problems')
    return int(bool(errors))


if __name__ == '__main__':
    sys.exit(main())
