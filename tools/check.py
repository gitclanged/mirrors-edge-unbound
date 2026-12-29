"""Offline checks: every patch in src must match the original game file, and the repo must not hold things it may not hold.
usage: python tools/check.py [path to the original MirrorsEdge.exe]   (or set UNBOUND_GAME)
Run build.bat first. Set UNBOUND_BUILD to audit a specific build folder."""
import os, re, struct, subprocess, sys
import parts_check
from unbound_paths import reference, SKIP
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE = sys.argv[1] if len(sys.argv) > 1 else reference()
have_game = bool(EXE and os.path.isfile(EXE))
secs = []
if have_game:
    with open(EXE, 'rb') as game:
        d = game.read()
    pe = struct.unpack_from('<I', d, 0x3C)[0]
    n = struct.unpack_from('<H', d, pe + 6)[0]
    opt = struct.unpack_from('<H', d, pe + 20)[0]
    secs = [struct.unpack_from('<IIII', d, pe + 24 + opt + 40 * i + 8) for i in range(n)]
def at(va, size):
    r = va - 0x400000
    for vs, v, rs, rp in secs:
        if v <= r < v + rs: return d[rp + r - v:rp + r - v + size]
lit = r'((?:"(?:\\x[0-9A-Fa-f]{2})+"\s*)+)'
unhex = lambda s: bytes(int(x, 16) for x in re.findall(r'\\x([0-9A-Fa-f]{2})', s))
ok = bad = 0; claimed = []
written = {}; undo = []        # what a verified patch writes; patches that expect those bytes put the game's own back
for dirpath, _, files in os.walk(os.path.join(ROOT, 'src')):
    for f in sorted(files):
        if not f.endswith('.cpp'): continue
        s = open(os.path.join(dirpath, f), encoding='utf-8').read(); s = re.sub(r'//[^\n]*', '', s)
        path = os.path.relpath(os.path.join(dirpath, f), ROOT).replace(os.sep, '/')
        reversible = set()
        for name, val in re.findall(r'\bchar\s+(\w+)\[\]\s*=\s*' + lit + r'\s*;', s): s = re.sub(r'(?<=,)\s*' + name + r'\s*(?=,)', lambda _: ' ' + val, s)
        for m in re.finditer(r'\b(HookFn|PatchBytes|CallAt)\(\s*(0x[0-9A-Fa-f]+)\s*,(.*?)\)\s*(?:;|&&|\|\||\)|\{)', s, re.S):
            kind, va, args = m.group(1), int(m.group(2), 16), m.group(3); q = re.findall(lit + r'\s*,\s*(\d+)', args)
            if not q: print(f'NO EXPECTED BYTES  {f} {kind} {va:X}'); bad += 1; continue
            e = unhex(q[-1][0]); size = int(q[-1][1]); real = at(va, size)
            if len(e) < size: print(f'LENGTH  {f} {kind} {va:X}: {len(e)} bytes given, {size} claimed'); bad += 1
            elif not have_game:
                # Count the two directions of an exact byte swap as one site.
                # Only a real executable can tell us which direction restores it.
                if kind == 'PatchBytes' and len(q) == 1 and args.count('"\\x') == 2:
                    new = unhex(re.search(lit, args).group(1))[:size]
                    if (va, new, e[:size]) in reversible:
                        reversible.remove((va, new, e[:size]))
                        continue
                    reversible.add((va, e[:size], new))
            elif real != e[:size] and kind == 'PatchBytes' and len(q) == 1 and args.count('"\\x') == 2: undo.append((f, va, e[:size], unhex(re.search(lit, args).group(1))[:size], real)); continue
            elif real != e[:size]: print(f'MISMATCH  {f} {kind} {va:X}: game has {real.hex(" ") if real else None}'); bad += 1
            else:
                ok += 1
                if kind == 'PatchBytes' and args.count('"\\x') == 2: written.setdefault((f, va), []).append(unhex(re.search(lit, args).group(1))[:size])
            claimed.append((va, va + size, path, kind))
        for m in re.finditer(r'\bPatchCall\(\s*(0x[0-9A-Fa-f]+)\s*,\s*(0x[0-9A-Fa-f]+)', s):
            va, want = int(m.group(1), 16), int(m.group(2), 16)
            claimed.append((va, va + 5, path, 'PatchCall'))
            if not have_game: continue
            b = at(va, 5)
            if not b or len(b) != 5:
                print(f'MISMATCH  {f} PatchCall {va:X} outside game file')
                bad += 1
                continue
            got = va + 5 + struct.unpack('<i', b[1:])[0]
            if b[0] in (0xE8, 0xE9) and got == want: ok += 1
            else: print(f'MISMATCH  {f} PatchCall {va:X} goes to {got:X}, not {want:X}'); bad += 1
        if f == 'engine62.cpp':
            # Reversible game-thread sites, checked as a set before a live switch.
            sites = s.split('const Site sites[]={', 1)[1].split('};', 1)[0]
            targets = re.findall(r'\{\s*(0x[\da-fA-F]+),\s*(0x[\da-fA-F]+),\s*\(void\*\)\w+,\s*(true|false)\s*\}', sites)
            if not targets or len(targets) != sites.count('{'):
                print('UNRECOGNIZED Engine62 site')
                bad += 1
            for address, target, call in targets:
                va, want = int(address, 16), int(target, 16)
                claimed.append((va, va + 5 if call == 'true' else va + 4, path, 'Engine62'))
                if not have_game: continue
                original = b'\xe8' + struct.pack('<i', want - va - 5) if call == 'true' else struct.pack('<I', want)
                if at(va, len(original)) != original:
                    print(f'MISMATCH  {f} site {va:X} expected {original.hex(" ")}')
                    bad += 1
                else: ok += 1
for f, va, expect, back, real in undo:
    if expect in written.get((f, va), []) and back == real: ok += 1
    else: print(f'MISMATCH  {f} PatchBytes {va:X}: game has {real.hex(" ") if real else None}, and no patch here writes the expected bytes'); bad += 1
bad += parts_check.check(ROOT, claimed)
claimed.sort()
for a, b in zip(claimed, claimed[1:]):
    if a[1] > b[0]: print(f'OVERLAP  {a[2]} {a[0]:X} and {b[2]} {b[0]:X}'); bad += 1
t = subprocess.run(['git', '-C', ROOT, 'ls-files', '-co', '--exclude-standard'], capture_output=True, text=True).stdout.split('\n')
for f in t:
    if re.search(r'\.(uc|upk|exe|dll|me1|u|ini\.bak)$', f, re.I): print('NOT ALLOWED IN THE REPO ', f); bad += 1
if not have_game:
    print(f'{bad} structural problems. Patch comparison skipped, no game file')
    sys.exit(1 if bad else SKIP)
print(f'{ok} patches match the game, {bad} problems'); sys.exit(bad > 0)
