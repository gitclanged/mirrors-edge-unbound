"""Import TAS inputs and compare complete exact62 traces. Does not launch the game."""
import argparse
from dataclasses import dataclass
import itertools
import json
import math
from pathlib import Path
import random
import re
import struct

EVENTS = ('down', 'up', 'repeat', 'double', 'axis')
STEP = 1 / 62


@dataclass(frozen=True)
class Tape:
    steps: int
    events: list
    metadata: dict

    def save(self, path):
        if not 0 < self.steps <= 2**31 - 1:
            raise ValueError('invalid tape length')
        rows = [str(self.steps)]
        for t, name, kind, value, delta, pad in sorted(self.events, key=lambda e: e[0]):
            if not (0 <= t < self.steps * STEP and re.fullmatch(r'[A-Za-z0-9_]{1,63}', name)
                    and math.isfinite(value) and math.isfinite(delta) and pad in (0, 1)):
                raise ValueError(f'invalid event at {t!r}')
            rows.append(f'{t:.17g} {name} {EVENTS.index(kind)} {value:.9g} {delta:.9g} {int(pad)}')
        Path(path).write_text('\n'.join(rows) + '\n', encoding='ascii')


def wide(raw):
    return raw.decode('utf-16-le', errors='surrogatepass').partition('\0')[0]


def mtas(f, hz=62):
    """MSVC x86 alignment. The writer reserves an extra frame in the header size."""
    def read(n):
        b = f.read(n)
        if len(b) != n:
            raise ValueError('truncated demo')
        return b

    version, = struct.unpack('<I', read(4))
    if version not in (1, 2) or not math.isfinite(hz) or hz <= 0:
        raise ValueError('unsupported demo version or rate')
    meta = dict(version=version, command=wide(read(510)), hz=hz)
    read(2)
    if version == 2:
        meta['position'] = struct.unpack('<5f', read(20))
    frames, = struct.unpack('<I', read(4))
    stride = 16 * 8 + 100 * 66
    events = []
    for i in range(frames):
        row = read(stride)
        for code, alias in struct.iter_unpack('<h64s', row[128:]):
            if not code:
                break
            events.append((i/hz, wide(alias), 'down' if code > 0 else 'up', 1, 0, 0))
        for value, delta in struct.iter_unpack('<ff', row[:128]):
            if not delta:
                break
            events.append((i/hz, 'MouseX' if delta > 0 else 'MouseY', 'axis', value, delta, 0))
    if not frames or len(f.read(stride+1)) not in (0, stride):
        raise ValueError('inconsistent demo length')
    return Tape(math.ceil(frames * 62 / hz), events, meta)


def memenu(j):
    """Read the JSON export. Retain start metadata as data, never execute commands."""
    if j.get('version', 1) != 1 or j.get('camera'):
        raise ValueError('unsupported version or camera keyframes')
    inputs = j['inputs']
    n = j.get('frames', max((e['frame'] for e in inputs), default=-1) + 1)
    hz = j.get('framerate', 60)
    dt = j.get('frameTimes')
    if (type(n) is not int or n < 1 or not math.isfinite(hz)
            or (dt is None and hz <= 0) or (dt is not None and
            (len(dt) != n or any(not math.isfinite(t) or t <= 0 for t in dt)))):
        raise ValueError('invalid frame times')
    start = list(itertools.accumulate(dt, initial=0)) if dt is not None else None
    events = []
    for e in inputs:
        i, kind = e['frame'], e.get('event', 'down')
        if type(i) is not int or not 0 <= i < n or kind not in EVENTS:
            raise ValueError('invalid input')
        delta = e.get('deltaTime', 1/hz if hz > 0 else dt[i]) if kind == 'axis' else 0
        events.append((start[i] if start else i/hz, e['key'], kind,
                       e.get('value', int(kind == 'down')), delta, e.get('gamepad', False)))
    return Tape(math.ceil(start[-1]*62 if start else n*62/hz), events,
                dict(start=j.get('start'), seed=j.get('seed'), hz=hz))


def recording(path, hz=62):
    with open(path, 'rb') as f:
        if str(path).lower().endswith('.demo'):
            return mtas(f, hz)
        if str(path).lower().endswith('.json'):
            return memenu(json.load(f))
        steps = int(f.readline())
        events = []
        for line in f:
            t, name, kind, value, dt, pad = line.decode('ascii').split()
            if not 0 <= int(kind) < len(EVENTS):
                raise ValueError('bad event kind')
            events.append((float(t), name, EVENTS[int(kind)], float(value), float(dt), int(pad)))
        return Tape(steps, events, {})


def route(name, steps=620, seed=1):
    """Times in seconds. A tap between two steps counts on the following step."""
    events = []

    def hold(key, t, duration):
        events.extend([(t, key, 'down', 1, 0, 0), (t+duration, key, 'up', 1, 0, 0)])

    def axis(t, x, y=0):
        for key, value in [('MouseX', x), ('MouseY', y)]:
            if value:
                events.append((t, key, 'axis', value, 0, 0))

    if name == 'edge':
        steps = 341
        hold('W', .5, 4.5)
        for t in (1.3, 3):
            hold('SpaceBar', t, .1)
        for i in range(136, 162):
            axis(i/62, 1400 * (min((i+1)/62, 2.6) - max(i/62, 2.2)))
    elif name == 'office':
        # TT_CranesD01_p. Lab route through the first checkpoint and the glass.
        # Each press is 0.32 step before the intended poll. The last two are 52 polls apart.
        steps = 1824
        for key, spans in {
            'W': [(496,1082), (1108,1233), (1255,1492), (1657,1806)],
            'S': [(1544,1639)],
            'SpaceBar': [(651,657), (759,764), (823,830), (929,938), (1023,1038),
                         (1126,1140), (1157,1176), (1198,1209), (1272,1280),
                         (1738,1741), (1797,1801)],
            'LeftMouseButton': [(1519,1526), (1745,1748)],
        }.items():
            for first, last in spans:
                hold(key, (first-.32)/62, (last-first)/62)
        for i, x in [(620,-297), (668,-320), (712,63), (921,365), (1012,-431), (1242,1238), (1658,-83)]:
            axis((i-.32)/62, x)
    elif name == 'mouse':
        steps = 202
        for i in range(150):
            axis(.25 + i*.012, 1+i%3, i%3-1)
        axis(2.2,384,20)
        axis(2.25,260,-12)
        axis(2.35,-134,9)
    elif name == 'random':
        rng = random.Random(seed)
        hold('W', 0, (steps-1)/62)
        for key in ('A','D','SpaceBar','LeftShift','LeftMouseButton','Q','E','R'):
            t = rng.random()
            while t < steps/62:
                length = rng.uniform(.02,.4)
                hold(key, t, length)
                t += length + rng.uniform(.04, 1.7)
        for i in range(0, steps-1, 3):
            axis((i+rng.random())/62, rng.randrange(-90,91), rng.randrange(-12,13))
    elif name == 'chain':
        hold('A', .1, .063)
        hold('SpaceBar', .1, .07)
        for i in range(12):
            axis(.12+i*.015, -87)
        hold('W', .16, 9.5)
        for t in (1.2, 2.6, 2.68, 4.2, 5.4, 6.8, 8.3):
            hold('SpaceBar', t, .05)
        hold('LeftShift', 1.46, .29)
        hold('LeftMouseButton', 2.86, .04)
        hold('SpaceBar', 2.86+52/62, .04)
        hold('Q', 4.64, .08)
        hold('LeftShift', 6.1, .24)
        hold('E', 7.3, .12)
    elif name != 'idle':
        raise ValueError(name)
    return Tape(steps, [e for e in events if e[0] <= (steps-1)/62], dict(route=name, seed=seed))


PAWN = 'x y z vx vy vz physics move timer health'
FIELDS = {
    '#': 'dt inputs',
    'P': PAWN + ' pitch yaw roll reaction energy weapon ammo state',
    'B': PAWN + ' state controller',
    'T': 'elapsed total passed timed lastTime endTime last next',
    'M': 'x y z pitch yaw roll hidden collides state',
    '!': 'world start last end',
}
FIELDS['F'] = FIELDS['M']
FIELDS['G'] = FIELDS['M'] + ' breakStep'


def rows(f):
    row = {}
    number = 0
    for line in f:
        if line.startswith('@'):
            continue  # Exact event delivery time is diagnostic. Compare count consumed each step.
        key, *values = line.split()
        if key.startswith('#'):
            if row or int(key[1:]) != number:
                raise ValueError(f'bad step {number}')
            key = '#'
        elif '#' not in row:
            raise ValueError(f'missing step {number}')
        if key in row or (key != 'R' and len(values) != len(FIELDS[key[0]].split())):
            raise ValueError(f'bad fields for {key} at step {number}')
        row[key] = values
        if key == 'R':
            yield row
            number += 1
            row = {}
    if row or not number:
        raise ValueError('empty or incomplete trace')


def compare(a, b, steps=None):
    """No tolerance. Keep the first discrepancy in each group, even after RNG diverges."""
    equal = same_player = total = 0
    first, different = {}, {}
    for i, (left, right) in enumerate(itertools.zip_longest(rows(a), rows(b))):
        if left is None or right is None:
            raise ValueError(f'length differs at step {i}')
        total += 1
        groups = set()
        for key in sorted(left.keys() | right.keys()):
            l, r = left.get(key), right.get(key)
            if l == r:
                continue
            group = key[0]
            groups.add(group)
            if group in first:
                continue
            idx = next((k for k, (x,y) in enumerate(itertools.zip_longest(l or [], r or []))
                        if x != y), 0)
            field = f'draw[{idx}]' if group == 'R' else FIELDS[group].split()[idx]
            first[group] = dict(step=i, object=key, field=field,
                                left=l[idx] if l and idx < len(l) else None,
                                right=r[idx] if r and idx < len(r) else None)
        for g in groups:
            different[g] = different.get(g, 0) + 1
        equal += not (groups - {'!'})
        same_player += 'P' in left and 'P' not in groups
    if steps is not None and total != steps:
        raise ValueError(f'expected {steps} steps, got {total}')
    return dict(steps=total, equal=equal, player=same_player, different=different, first=first)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest='action', required=True)
    for name in ('compare', 'import', 'route'):
        p = sub.add_parser(name)
        p.add_argument('source')
        p.add_argument('other', type=Path)
        if name == 'route':
            p.add_argument('--seed', type=int, default=1)
        if name == 'import':
            p.add_argument('--hz', type=float, default=62)
        else:
            p.add_argument('--steps', type=int)
    args = parser.parse_args()
    if args.action == 'compare':
        paths = [Path(f).with_name('input.txt') for f in (args.source, args.other)]
        if all(p.is_file() for p in paths):
            if paths[0].read_bytes() != paths[1].read_bytes():
                parser.error('different input tapes')
            with paths[0].open() as f:
                expected = int(f.readline())
            if args.steps is not None and expected != args.steps:
                parser.error('step count disagrees with the tape')
            args.steps = expected
        with open(args.source) as a, args.other.open() as b:
            result = compare(a, b, args.steps)
        print(json.dumps(result, indent=2))
        return int(result['equal'] != result['steps'])
    if args.action == 'route':
        tape = route(args.source, args.steps or 620, args.seed)
    else:
        tape = recording(args.source, args.hz)
    tape.save(args.other)
    print(json.dumps(dict(steps=tape.steps, metadata=tape.metadata)))


if __name__ == '__main__':
    raise SystemExit(main())
