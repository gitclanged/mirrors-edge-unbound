r"""Build, test and assemble local Windows release files. Never uploads anything.

python tools/release.py path\to\d3d9.dll [--game-exe path\to\MirrorsEdge.exe]
Prepare the OpenAL Soft and FidelityFX inputs in docs/BUILDING.md. Run in a clean checkout.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import struct
import subprocess
import sys
import tempfile
from zipfile import ZipFile, ZIP_DEFLATED

if __package__:
    from .parts_check import c_drive_pattern
    from .notices import licence_files, licence_text, sound_payload, fsr4_libraries, release_helper, FSR4_DLLS
else:
    from parts_check import c_drive_pattern
    from notices import licence_files, licence_text, sound_payload, fsr4_libraries, release_helper, FSR4_DLLS

ROOT = Path(__file__).resolve().parents[1]
VERSION = re.search(r'^#define UB_VERSION "(\d+\.\d+\.\d+)"$',
                    (ROOT / 'src/core/version.h').read_text(), re.M)[1]
README = f"""Mirror's Edge Unbound {VERSION}
Manual installation for the Steam executable version 1.0.1.0

1. Close the game. Find Binaries next to the game's TdGame folder.
2. Back up any files listed below that already exist. Move another dinput8
   mod and its framerate-mod.ini outside Binaries. Keep the backups.
3. Copy dinput8.dll and unbound.ini into Binaries beside MirrorsEdge.exe.
   Copy the unbound folder too. Put city.exe beside dinput8.dll.
4. All six parts start enabled. To leave one out, set its switch in
   [Parts] to 0 before starting the game. Keep unbound\\d3d9.dll unless
   you omit Frame rate, Performance, Graphics and Interface.
   Graphics includes city.exe. For FSR 4 keep upscale64.exe,
   amd_fidelityfx_loader_vk.dll and amd_fidelityfx_upscaler_vk.dll
   together in unbound.
   Only Sound needs unbound\\OpenAL32.dll
   and unbound\\sound.conf. Never replace the game's own OpenAL32.dll.
5. Start normally. Look for Unbound {VERSION} and the parts in unbound.log.

To remove, close the game, save your settings and remove only the files
you copied. Restore your backups to their old names. Keep any other files.
If you installed with Setup, use its Uninstall button instead.
See docs/INSTALL.md and docs/PARTS.md in the project for details.
""".replace('\n', '\r\n').encode('utf-8')


def private_words():
    path = os.environ.get('UNBOUND_PRIVATE_WORDS')
    if not path:
        return []
    return [s.strip() for s in Path(path).read_text(encoding='utf-8-sig').splitlines()
            if s.strip() and not s.lstrip().startswith('#')]


def inspect(name, data, embedded=None):
    """Inspect uncompressed members, including embedded installer resources."""
    if not data:
        raise ValueError(f'{name}: empty file')
    lower = data.lower()
    # A drive prefix alone also occurs in binary floating point tables.
    # Check C: roots and UTF-16 paths at either byte alignment.
    # AMD's signed DLLs match the generic path pattern. Exempt only those
    # exact bytes from the generic drive check. Keep all private-word checks.
    scan = lower
    vendor = name.removeprefix('unbound/')
    if vendor in FSR4_DLLS:
        if hashlib.sha256(data).hexdigest() != FSR4_DLLS[vendor]:
            raise ValueError(f'{name}: unexpected AMD library')
        scan = b''
    if embedded:
        checked = data
        for dll, blob in embedded.items():
            if dll not in FSR4_DLLS or hashlib.sha256(blob).hexdigest() != FSR4_DLLS[dll]:
                raise ValueError(f'{name}: unexpected AMD payload')
            checked = checked.replace(blob, b'\0', 1)
        scan = checked.lower()
    for pattern in (c_drive_pattern(data), rb'[a-z]:[\\/][a-z0-9_.][a-z0-9_.\\/~ ()-]',
                    rb'[a-z]\0:\0[\\/]\0(?!/\0)'):
        if re.search(pattern, scan):
            raise ValueError(f'{name}: absolute drive path (ASCII or UTF-16)')
    for word in [str(ROOT), str(Path.home()), *private_words()]:
        for encoding in ('utf-8', 'utf-16-le'):
            if word.encode(encoding).lower() in lower:
                raise ValueError(f'{name}: private path or word')
    if name.lower().endswith(('.dll', '.exe', '.pdb')):
        for word in ('UNBOUND_Harness_', 'UNBOUND_TEST_PAUSE', 'UNBOUND_USERDIR', 'UNBOUND_%s_%s', 'CITY_TELL'):
            if any(word.encode(enc) in data for enc in ('ascii', 'utf-16-le')):
                raise ValueError(f'{name}: test switch {word}')


def renderer_bytes(path):
    data = path.read_bytes()
    inspect('unbound/d3d9.dll', data)
    if data[:2] != b'MZ' or len(data) < 64:
        raise ValueError('expected the 32-bit renderer DLL')
    pe = struct.unpack_from('<I', data, 60)[0]
    if (data[pe:pe+6] != b'PE\0\0\x4c\x01' or b'Direct3DCreate9\0' not in data
            or b'DxvkAntiLagInput\0' not in data or b'upscale64: GPU medians us n=' not in data):
        raise ValueError('expected x86 DXVK d3d9.dll built with the current 0013 bridge')
    return data


def archive(path, contents):
    with ZipFile(path, 'x', compression=ZIP_DEFLATED, compresslevel=9) as z:
        for name, data in contents.items():
            inspect('ZIP member name', name.encode('utf-8'))
            inspect(name, data)
            z.writestr(name, data)
    with ZipFile(path) as z:
        if z.namelist() != list(contents) or any(z.read(n) != data for n, data in contents.items()):
            raise ValueError(f'{path.name}: ZIP contents differ from the checked payload')


def public_pdb(data, identity):
    """MSVC /PDBSTRIPPED still writes absolute module paths and stale pages.
    Copy the MSF 7 streams, replacing only the two names per DBI module.
    Preserve byte offsets, symbol records, GUID and age. Leave full PDBs alone.
    """
    if not data.startswith(b'Microsoft C/C++ MSF 7.00'):
        raise ValueError('expected an MSF 7 public PDB')
    page, _, total, size, _, root = struct.unpack_from('<6I', data, 32)
    if page != 4096 or len(data) != page * total or total >= page or size > page * page // 4:
        raise ValueError('unsupported public PDB layout')
    result = bytearray(len(data))
    result[:3*page] = data[:3*page]  # superblock and free page maps
    result[root*page:(root+1)*page] = data[root*page:(root+1)*page]

    def blocks(index, at, length):
        return struct.unpack_from(f'<{(length+page-1)//page}I', index, at)

    def copy(ids, length, content):
        for i, block in enumerate(ids):
            if block >= total:
                raise ValueError('invalid public PDB block')
            chunk = content[i*page:min(length, (i+1)*page)]
            result[block*page:block*page+len(chunk)] = chunk

    def read(ids, length):
        return bytearray(b''.join(data[k*page:(k+1)*page] for k in ids)[:length])

    pages = blocks(data, root*page, size)
    index = read(pages, size)
    copy(pages, size, index)
    count, = struct.unpack_from('<I', index)
    lengths = struct.unpack_from(f'<{count}I', index, 4)
    pos = 4 + 4*count
    if count < 4 or any(lengths[i] in (0, 0xffffffff) for i in (1, 3)):
        raise ValueError('missing PDB or DBI stream')
    for stream, length in enumerate(lengths):
        if length in (0, 0xffffffff):
            continue
        ids = blocks(index, pos, length)
        pos += 4 * len(ids)
        content = read(ids, length)
        if stream == 1 and content[12:28] + content[8:12] != identity:
            raise ValueError('public symbols do not match the linked image')
        if stream == 3:
            if not content[56] & 2:
                raise ValueError('expected stripped symbols')
            end = 64 + struct.unpack_from('<I', content, 24)[0]
            at = 64
            while at < end:
                at += 64  # fixed-size ModInfo header
                for _ in range(2):
                    zero = content.index(0, at, end)
                    name = content[at:zero].replace(b'/', b'\\')
                    prefix = name.rfind(b'\\') + 1
                    content[at:at+prefix] = b'_' * prefix
                    at = zero + 1
                at = (at + 3) & ~3
            if at != end:
                raise ValueError('invalid DBI module list')
        copy(ids, length, content)
    if pos != size:
        raise ValueError('unexpected PDB directory size')
    return bytes(result)


def symbols(binary):
    # Keep the full private PDB in the build tree. Only the public PDB from
    # the same link can go in the ZIP. Its GUID must match the image.
    name = binary.with_suffix('.pdb').name
    image = binary.read_bytes()
    match = re.search(rb'RSDS(.{20})' + re.escape(name.encode()) + rb'\0', image, re.S)
    data = (binary.parent / 'symbols' / name).read_bytes()
    if not match:
        raise ValueError(f'{name}: missing filename-only symbol reference')
    return name, public_pdb(data, match[1])


def package(work, out, renderer, licences):
    proxy, city, setup = work/'dinput8.dll', work/'city.exe', work/'UnboundSetup.exe'
    manual = {'dinput8.dll': proxy.read_bytes(), 'unbound.ini': (ROOT/'unbound.ini').read_bytes(),
              'unbound/d3d9.dll': renderer, 'city.exe': city.read_bytes(), 'README.txt': README, **licences}
    installer = setup.read_bytes()
    # Check notices before reading any external build inputs.
    if licence_text(licences) not in installer:
        raise ValueError('installer credits or licence texts are missing or out of date')
    libraries = fsr4_libraries()
    inspect(setup.name, installer, libraries)
    graphics = {**libraries, 'upscale64.exe': release_helper(work/'_obj/upscale64.exe')}
    manual.update({'unbound/' + name: data for name, data in graphics.items()})
    checked = licence_files()
    manual['unbound/OpenAL32.dll'] = sound_payload(checked)
    manual['unbound/sound.conf'] = (ROOT / 'installer/sound.conf').read_bytes()
    if checked != licences:
        raise ValueError('OpenAL licence texts are missing or out of date')
    for name in ('dinput8.dll', 'unbound.ini', 'unbound/d3d9.dll', 'city.exe',
                 'unbound/OpenAL32.dll', 'unbound/sound.conf', *('unbound/' + x for x in graphics)):
        if manual[name] not in installer:
            raise ValueError(f'installer payload differs for {name}')
    pdbs = dict(symbols(file) for file in (proxy, city, setup))
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as temp:
        stage = Path(temp) / 'release'
        stage.mkdir()
        (stage/setup.name).write_bytes(installer)
        archive(stage/f'Unbound-{VERSION}-manual.zip', manual)
        archive(stage/f'Unbound-{VERSION}-symbols.zip', pdbs)
        sums = ''.join(f'{hashlib.sha256(p.read_bytes()).hexdigest()}  {p.name}\n'
                       for p in sorted(stage.iterdir())).encode('ascii')
        inspect('SHA256SUMS.txt', sums)
        (stage/'SHA256SUMS.txt').write_bytes(sums)
        stage.rename(out)
    print(f'Checked release files in {out}')


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('renderer', type=Path, help='patched 32-bit d3d9.dll')
    parser.add_argument('--game-exe', type=Path, help='verified MirrorsEdge.exe for offline tests')
    parser.add_argument('--output', type=Path, default=ROOT / 'build' / f'Unbound-{VERSION}')
    args = parser.parse_args()
    out = args.output.resolve()
    if out.exists():
        raise ValueError('output already exists. Choose a new folder with --output')
    renderer = renderer_bytes(args.renderer)
    licences = licence_files()
    fsr4_libraries()
    sound_payload(licences)
    env = os.environ.copy()
    if args.game_exe:
        exe = args.game_exe.resolve(strict=True)
        env['UNBOUND_EXE'] = str(exe)
        if exe.parent.name.lower() == 'binaries':
            env['UNBOUND_GAME'] = str(exe.parent.parent)
    env['UNBOUND_PYTHON'] = sys.executable
    # test.bat expects the compiled shader headers in build/shaders.
    work = ROOT / 'build'
    env['UNBOUND_BUILD'] = str(work)
    work.mkdir(exist_ok=True)
    # Keep the renderer away from the executable search path of test programs.
    (work/'release-input').mkdir(exist_ok=True)
    (work/'release-input/d3d9.dll').write_bytes(renderer)
    def run(*cmd):
        print('Running', *cmd, flush=True)
        subprocess.run(cmd, cwd=ROOT, env=env, check=True)
    run('cmd', '/c', r'.\build.bat', 'build', 'release')
    run('cmd', '/c', r'installer\build.bat', r'build\dinput8.dll', r'build\release-input\d3d9.dll', 'unbound.ini',
        r'build\UnboundSetup.exe')
    run('cmd', '/c', r'.\test.bat')
    run(sys.executable, 'tests/installer_test.py')
    run('cmd', '/c', r'tools\devstub\build.bat', 'test', r'build\dinput8.dll')
    if (ROOT/'tools/public_check.py').is_file():
        run(sys.executable, 'tools/public_check.py')
    package(work, out, renderer, licences)


if __name__ == '__main__':
    try:
        main()
    except (ValueError, OSError, subprocess.CalledProcessError) as error:
        sys.exit(f'Release stopped: {error}')
