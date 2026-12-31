"""Apply the Unbound series to a clean, recursive DXVK checkout and build x86 D3D9."""
from pathlib import Path
import argparse
import os
import shutil
import subprocess
import sys

BASE = '83247ae03db742faee609d31619a86dcdbfe0a3e'
PATCHES = Path(__file__).resolve().parents[1] / 'third_party' / 'dxvk'
# A virtual source root of the same length as the reference build's root.
# This preserves the layout of the embedded strings and addresses in .text.
VIRTUAL_ROOT = r'.\third_party\dxvk-3.2.1\source'


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('source', type=Path, help='dedicated checkout of DXVK 3.2.1')
    args = parser.parse_args()
    src = args.source.resolve(strict=True)

    def git(*args):
        return subprocess.check_output(['git', *args], cwd=src, text=True)

    if git('rev-parse', 'HEAD').strip() != BASE or git('rev-parse', '--show-prefix').strip():
        parser.error(f'expected the root of DXVK at {BASE}')
    if git('status', '--porcelain', '--ignore-submodules=none') or (src / 'build-x86').exists():
        parser.error('use a fresh DXVK checkout')
    modules = git('submodule', 'status', '--recursive').splitlines()
    if len(modules) != 6 or any(line[0] != ' ' for line in modules):
        parser.error('initialize all submodules recursively at their pinned revisions')
    series = sorted(PATCHES.glob('*.patch'))
    if [p.name[:5] for p in series] != [f'{n:04}-' for n in range(1, 15)]:
        parser.error('expected patches 0001 through 0014')
    for patch in series:
        print('Applying', patch.name, flush=True)
        git('apply', '--index', '--whitespace=nowarn', patch)
    fsr = src / 'src/fsr3'
    shutil.copytree(PATCHES.parent / 'fsr3', fsr)
    subprocess.run([sys.executable, Path(__file__).with_name('fsr3_shaders.py'),
                    fsr / 'fsr3_shaders.h'], check=True)
    # The bridge to upscale64.exe shares one protocol header with the helper.
    shutil.copyfile(Path(__file__).with_name('upscale') / 'protocol.h', src / 'src/d3d9/upscale_protocol.h')
    shutil.copyfile(Path(__file__).with_name('upscale') / 'upscale_api.h', src / 'src/d3d9/d3d9_upscale_api.h')
    build(src)


def build(src):
    # Assertions in dxbc-spirv embed __FILE__ as UTF-16. Keep assertions enabled.
    os.environ['CL'] = f'/experimental:deterministic /pathmap:"{src}={VIRTUAL_ROOT}"'
    os.environ['LINK'] = rf'/Brepro /PDBALTPATH:{VIRTUAL_ROOT}\build-x86\src\d3d9\d3d9.pdb'
    subprocess.run(['meson', 'setup', 'build-x86', '--wrap-mode=nodownload',
                    '--buildtype=release', '-Db_vscrt=static_from_buildtype',
                    '-Denable_dxgi=false', '-Denable_d3d8=false', '-Denable_d3d9=true',
                    '-Denable_d3d10=false', '-Denable_d3d11=false', '-Dbuild_id=false',
                    '-Ddxbc-spirv:enable_tests=false', '-Ddxbc-spirv:enable_tools=false',
                    '-Dlibdisplay-info:tools=disabled'], cwd=src, check=True)
    subprocess.run(['ninja', '-C', 'build-x86', '-j8', 'src/d3d9/d3d9.dll'], cwd=src, check=True)
    dll = src / 'build-x86/src/d3d9/d3d9.dll'
    image = dll.read_bytes().lower()
    for root in (str(src), src.as_posix()):
        for encoding in ('utf-8', 'utf-16-le'):
            if root.encode(encoding).lower() in image:
                sys.exit('Renderer contains its build path. Check MSVC /pathmap and /PDBALTPATH.')
    print('Built', dll)


if __name__ == '__main__':
    main()
