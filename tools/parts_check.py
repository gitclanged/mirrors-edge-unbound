"""Part ownership, module order and the MSVC x86 COFF border audit for check.py."""
from collections import defaultdict
from itertools import combinations
from pathlib import Path
import os
import re
import struct
import sys

PARTS = {'Core', 'Rate', 'Speed', 'Graphics', 'Glass', 'Interface', 'Sound', 'Harness'}


def prepare(folder):
    """Build just the two callers with direct developer-only dependencies
    from private copies. No harness includes, even for the trace declarations.
    Keep line numbers intact for the crash symbols. Fail on source drift.
    """
    for name in ('rate/engine62.cpp', 'rate/engine62_scene.cpp'):
        source = Path('src') / name
        code = source.read_text(encoding='utf-8')
        # SharedState::traceSteps is a compile-time false in release.
        changes = [('#include "../harness/step_trace.h"',
                    'namespace step_trace { void Picture(...); void Component(...); }')]
        for old, new in changes:
            if code.count(old) != 1:
                raise ValueError(f'{source}: review release build of {old}')
            code = code.replace(old, new)
        target = Path(folder) / 'release-src' / name
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(f'#line 1 "{source.as_posix()}"\n' + code, encoding='utf-8')


def c_drive_pattern(data):
    # PE relocations 0x3A43 and 0x3A5C spell C:\: in little endian.
    # A colon cannot start a filename. Still check C:\ itself and UTF-16.
    return rb'c:\\(?!:)' if data[:2].lower() == b'mz' else rb'c:\\'


def check_release(dll, obj, objects):
    errors = []
    # The link response is rebuilt from source names, so an old development
    # object in a reused folder cannot silently get into the player build.
    root = Path(__file__).resolve().parents[1]
    linked = [(root/line.strip('"')).resolve() for line in (obj/'proxy.rsp').read_text().splitlines()]
    expected = [(obj/Path(path[4:]).with_suffix('.obj')).resolve() for path, part in objects.items()
                if part != 'Harness' and path.endswith('.cpp')]
    if sorted(linked) != sorted([*expected, (obj/'dinput8.res').resolve()]):
        errors.append('release link list must contain exactly the non-harness objects and version resource')
    data = dll.read_bytes()
    lower = data.lower()
    settings = lower.replace(b'dxvk_unbound_fsr31\0', b'') # how the proxy asks our renderer for FSR, no test switch
    for marker in ('UNBOUND_', 'HarnessDelay', 'PlayPictures', 'HarnessWaitLog', 'StepTrace'):
        if any(marker.lower().encode(enc) in settings for enc in ('ascii', 'utf-16-le')):
            errors.append(f'{dll.name} contains forbidden path or test marker {marker!r}')
    if not re.search(rb'RSDS.{20}dinput8\.pdb\0', data, re.S):
        errors.append('expected a filename-only PDB reference in dinput8.dll')
    city = (dll.parent/'city.exe').read_bytes().lower()
    for name, binary in ((dll.name, lower), ('city.exe', city)):
        if re.search(c_drive_pattern(binary), binary) or b'c\0:\0\\\0' in binary:
            errors.append(f'{name} contains forbidden drive path')
    for marker in ('unbound_harness_', 'city_tell'):
        if any(marker.encode(enc) in city for enc in ('ascii', 'utf-16-le')):
            errors.append(f'city.exe contains forbidden path or test marker {marker!r}')
    print(f'Release audit: {len(expected)} player objects, {len(errors)} errors')
    return errors


def symbols(data):
    """IMAGE_FILE_HEADER, then IMAGE_SYMBOL records and their trailing string table.
    Keep external data even in COMDATs. LINK silently folds inline variables today.
    """
    machine, _, _, start, count = struct.unpack_from('<HHIII', data)
    strings = start + count * 18
    if machine != 0x14c or not start or not count or strings + 4 > len(data):
        raise ValueError('expected a regular x86 COFF object with symbols')
    pos = start
    while pos < strings:
        name, value, section, kind, storage, aux = struct.unpack_from('<8sIhHBB', data, pos)
        pos += (1 + aux) * 18
        if storage not in (2, 105) or section < 0:  # External or WeakExternal
            continue
        if not name[:4].strip(b'\0'):
            offset = strings + struct.unpack_from('<I', name, 4)[0]
            name = data[offset:data.index(b'\0', offset)]
        symbol = name.rstrip(b'\0').decode('ascii')
        # Compiler literals, RTTI and vtables have no module-owned state.
        if symbol.startswith(('??_C@', '??_R', '??_7', '??_8', '__real@', '__xmm@', '__ymm@')):
            continue
        # MSVC exception descriptors, interface IDs and the static CRT's own
        # CPU/stdio controls are emitted independently of our namespace data.
        if symbol.startswith(('__CT??_R0', '__CTA', '__TI3?', '__GUID_', '?_OptionsStorage@?1??__local_stdio_')):
            continue
        if symbol in ('__Avx2WmemEnabledWeakValue', '___isa_available_default'):
            continue
        yield symbol, bool(section or value), bool(kind & 0x20)
    if pos != strings:
        raise ValueError('bad auxiliary record count')


def borders(objects):
    defs = defaultdict(lambda: defaultdict(list))
    refs = defaultdict(lambda: defaultdict(list))
    variables = set()
    for part, path, data in objects:
        for name, defined, function in symbols(data):
            (defs if defined else refs)[name][part].append(path)
            if defined and not function:
                variables.add(name)
    for name, writers in defs.items():
        for src, files in refs[name].items():
            if src not in writers:
                for dst, targets in writers.items():
                    yield ('link', src, dst, name), files, targets
        if name in variables:
            for a, b in combinations(sorted(writers), 2):
                yield ('double', a, b, name), writers[a], writers[b]


def audit(objects, allowed, report=print, check_subsets=False):
    bad = 0
    # Even an allowed symbol must never require a player part that can be
    # left out. Optional services and shared callbacks live in Core.
    players = ('Rate', 'Speed', 'Graphics', 'Glass', 'Interface', 'Sound')
    subsets = [{'Core'} | {name for bit, name in enumerate(players) if mask & (1 << bit)}
               for mask in range(1 << len(players))] if check_subsets else []
    for key, left, right in sorted(borders(objects)):
        known = key in allowed
        report(('' if known else 'NEW ') + ' '.join(key) + '  ' +
               ','.join(left) + ' -> ' + ','.join(right))
        bad += not known
        kind, src, dst, name = key
        if kind == 'link' and 'Harness' not in (src, dst):
            missing = [mask for mask, parts in enumerate(subsets) if src in parts and dst not in parts]
            if missing:
                report(f'{src} requires absent {dst} via {name} for selections {missing}')
                bad += 1
    if subsets:
        report(f'Checked required links across {len(subsets)} player selections')
    return bad


def self_test():
    # Two actual COFF symbol tables, including a long decorated name in the
    # string table. A new call and an inline variable must each fail the audit.
    def planted(section):
        strings = b'?planted@probe@@3HA\0'
        return (struct.pack('<HHIIIHH', 0x14c, 0, 0, 20, 2, 0, 0) +
                struct.pack('<8sIhHBB', b'_call', 0, section, 0x20, 2, 0) +
                struct.pack('<IIIhHBB', 0, 4, 0, 1, 0, 2, 0) +
                struct.pack('<I', len(strings)+4) + strings)
    pair = [('Rate', 'a', planted(0)), ('Glass', 'b', planted(1))]
    call = ('link', 'Rate', 'Glass', '_call')
    data = ('double', 'Glass', 'Rate', '?planted@probe@@3HA')
    for known, expected in [(set(), 2), ({call}, 1), ({data}, 1), ({data, call}, 0)]:
        if audit(pair, known, lambda _: None) != expected:
            raise ValueError('COFF self-test failed to distinguish a new link and a doubled variable')


def check_phases(text, path, errors):
    # In addition to the runtime guard, check actual call sites even for
    # modules that the tests never run. Resolve direct module callbacks.
    hooks = re.findall(r'\bUB_MODULE\(\s*\w+,\s*"\w+",\s*([\w:]+),\s*([\w:]+),\s*([\w:]+),\s*([\w:]+)', text)
    for site in re.finditer(r'\bub::(Offer|Want)\s*\(|\.(wantsShots|wantsCounter|drawCounter|saveShot|newDevice)\s*=(?!=)', text):
        name = site[1] or site[2]
        ready = name == 'Want'
        callbacks = [fn for group in hooks for fn in (group[1:] if ready else group[:1])]
        for fn in callbacks:
            callback = fn.split('::')[-1]
            body = re.search(r'^(?:static\s+)?(?:bool|void)\s+' + callback + r'\s*\([^)]*\)\s*\{.*?^\}', text, re.M | re.S)
            if body and body.start() < site.start() < body.end():
                break
        else:
            errors.append(f'{path}: {name} must be in ' + ('engineReady or later' if ready else 'Early'))


def check(root, patches):
    self_test()
    root = Path(root)
    errors = []
    owners = {}
    for line in (root/'parts.txt').read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        path, part = line.split()
        if path in owners or part not in PARTS:
            errors.append('bad or duplicate part: ' + line)
        owners[path] = part
    sources = {p.relative_to(root).as_posix() for p in (root/'src').rglob('*') if p.is_file()}
    for path in sorted(sources ^ owners.keys()):
        errors.append('missing file or part: ' + path)
    order = (root/'src/core/order.h').read_text()
    names = {}
    for name, part in re.findall(r'\{\s*"(\w+)",\s*(\w+),', order):
        if name in names:
            errors.append('duplicate order entry: ' + name)
        names[name] = part
    # Public core headers plus the handful of type definitions still needed
    # by the menu and developer captures. Audit the actual symbols separately.
    includes = {
        'Core': {'src/render/city_api.h', 'src/render/city_status.h'},
        'Harness': {'src/rate/pace.h', 'src/rate/engine62_pose.h', 'src/render/character_light.h'},
        'Rate': {'src/harness/step_trace.h'},
    }
    modules = {}
    menu_rows, listeners = {}, defaultdict(set)
    hashes = []
    dependencies = defaultdict(set)
    for path in sorted(sources):
        if not path.endswith(('.cpp', '.h')):
            continue
        text = re.sub(r'//[^\n]*', '', (root/path).read_text(encoding='utf-8'))
        if path == 'src/ui/menu.cpp':
            rows = text.split('constexpr Setting settings[] = {', 1)[1].split('};', 1)[0]
            for row in re.findall(r'\{([^{}]*)\}', rows):
                owner = re.search(r',\s*"(\w+)"\s*$', row)
                if not owner or owner[1] not in names:
                    errors.append('menu row needs a registered module: ' + row[:64])
                key = re.match(r'\s*(\w+),\s*"(\w+)",\s*"(\w+)"', row)
                if owner and key and key[1] != 'PresetOnly':
                    menu_rows[key[2], key[3]] = owner[1], bool(re.search(r',\s*Restart,', row))
        check_phases(text, path, errors)
        for inc in re.findall(r'^\s*#include\s*"([^"]+)"', text, re.M):
            target = Path(os.path.normpath(Path(path).parent/inc)).as_posix()
            if target.startswith('src/render/shaders/') and target.endswith('.h'):
                target = target[:-2] + '.hlsl'
            part = owners.get(path)
            if target in sources:
                dependencies[path].add(target)
            if target in owners and owners[target] not in (part, 'Core') and target not in includes.get(part, set()):
                errors.append(f'unlisted include: {path} -> {target}')
        for name in re.findall(r'\bUB_MODULE\(\s*\w+,\s*"(\w+)"|\bub::Module\s+\w+\s*=\s*\{\s*"(\w+)"', text):
            name = ''.join(name)
            if name in modules or names.get(name) != owners.get(path):
                errors.append(f'duplicate, unknown or wrong part: {path} {name}')
            modules[name] = path
        for key in re.findall(r'\bRegisterMenuSetting\(\s*"(\w+)",\s*"(\w+)"', text):
            listeners[key].add(path)
        for address, size in re.findall(r'\bMatches\((0x[\dA-Fa-f]+),\s*(0x[\dA-Fa-f]+|\d+),\s*0x', text):
            hashes.append((path, int(address, 16), int(size, 0)))
    for missing in names.keys() - modules.keys():
        errors.append('unregistered order entry: ' + missing)
    # A live row appears only while its module is there, so it has to name the one that listens. A wrong name shows up in partial installations only.
    for key, (module, restart) in menu_rows.items():
        if not restart and modules.get(module) not in listeners[key]:
            errors.append(f'menu row {key} names {module}, but its listener is in {sorted(listeners[key]) or "no file"}')
    for key in listeners.keys() - menu_rows.keys() - {('Graphics', 'CityMirrors')}:
        errors.append(f'listener without a menu row: {key}')
    # A whole-function hash must run before any other module writes inside it.
    positions = {p: i for i, n in enumerate(names) if (p := modules.get(n))}
    for path, address, size in hashes:
        for lo, hi, other, _ in patches:
            if path != other and address < hi and lo < address + size:
                print(f'hash before patch: {path} {address:X} -> {other} {lo:X}')
                if positions.get(path, len(names)) >= positions.get(other, -1):
                    errors.append(f'patch precedes hash: {path} and {other}')

    allowed = set()
    for line in (root/'tools/part_links.txt').read_text().splitlines():
        if not line or line.startswith('#'):
            continue
        entry, _, reason = line.partition('#')
        key = tuple(entry.split())
        if len(key) != 4 or not reason.strip() or key in allowed:
            errors.append('invalid, duplicate or unexplained link: ' + line)
        allowed.add(key)
    # build.bat allows an alternate output folder. Use UNBOUND_BUILD to select
    # one explicitly, otherwise inspect the most recently linked local build.
    folder = os.environ.get('UNBOUND_BUILD')
    if not folder:
        latest = max(root.glob('build*/dinput8.dll'), key=lambda f: f.stat().st_mtime_ns, default=root/'build/dinput8.dll')
        folder = latest.parent
    obj = root/folder/'obj'
    mode = obj/'mode.txt'
    release = mode.is_file() and mode.read_text().strip() == 'release'
    if release:
        errors.extend(check_release(obj.parent/'dinput8.dll', obj, owners))
    modified = {p: (root/p).stat().st_mtime_ns for p in sources}

    def newest(path):
        seen = set()
        todo = [path]
        while todo:
            item = todo.pop()
            seen.add(item)
            todo.extend(dependencies[item] - seen)
        return max(seen, key=modified.get)

    def inputs():
        for path in sorted(sources & owners.keys()):
            if not path.endswith('.cpp') or (release and owners[path] == 'Harness'):
                continue
            file = obj/Path(path[4:]).with_suffix('.obj')
            if not file.is_file():
                errors.append(f'missing object: {file} (run build.bat or set UNBOUND_BUILD)')
                continue
            source = newest(path)
            if file.stat().st_mtime_ns < modified[source]:
                errors.append(f'{file} older than {source} (rebuild)')
            yield owners[path], path[4:-4], file.read_bytes()
    print(f'COFF self-test passed. Checking {obj}')
    bad = audit(inputs(), allowed, check_subsets=True)
    for error in errors:
        print('PARTS', error)
    return bad + len(errors)


if __name__ == '__main__':
    if len(sys.argv) != 3 or sys.argv[1] != '--prepare':
        sys.exit('usage: parts_check.py --prepare <build folder>')
    prepare(sys.argv[2])
