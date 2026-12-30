"""Side-by-side video of two exact62 runs that replayed the same recorded inputs. Never launches the game.

  python tools/tas_video.py make LEFT_RUN RIGHT_RUN OUT.mp4 [--speed 8] [--size 1920x1080]
A run folder holds frames.raw, trace.txt and input.txt from tools/harness/exact62/run.py --frames N.
  python tools/tas_video.py synth TAPE OUT.raw [--every N] [--hue 0.6]
writes coloured test pictures with the step number drawn in them, in the same format.
"""
import argparse
import bisect
import colorsys
from fractions import Fraction
import math
import os
from pathlib import Path
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import exact62

HEADER = struct.Struct('<8s4I8x')
MAGIC = b'UBFRAME1'
PW, PH = 1280, 720
FW, FH = 2560, 1440
TOP = 110
KEYS = {'Q': 'Q', 'W': 'W', 'E': 'E', 'A': 'A', 'S': 'S', 'D': 'D', 'LeftShift': 'Shift',
        'LeftControl': 'Ctrl', 'SpaceBar': 'Space', 'LeftMouseButton': 'LMB', 'RightMouseButton': 'RMB'}


def bgr(rgb):
    return bytes((rgb & 255, rgb >> 8 & 255, rgb >> 16))


BG, CAP, LINE = bgr(0x141418), bgr(0x2A2A31), bgr(0x24242A)
WHITE, GREY, RED = bgr(0xFFFFFF), bgr(0x8C8C96), bgr(0xD7262E)


# ---- tape and traces

def dispatch_step(t):
    """First step whose time reaches t, compared exactly as Send() in capture.cpp does."""
    s = max(0, math.ceil((t - 1e-9) * 62))
    while s > 0 and not t > (s - 1) / 62 + 1e-9:
        s -= 1
    while t > s / 62 + 1e-9:
        s += 1
    return s


def inputs(tape):
    """Per step: keys held after its events, keys down at any moment of it, mouse counts (x, y)."""
    by_step = [[] for _ in range(tape.steps)]
    for e in tape.events:
        by_step[dispatch_step(e[0])].append(e)
    held, touched, mouse, other = [], [], [], set()
    state = set()
    for events in by_step:
        hit, dx, dy = set(), 0.0, 0.0
        for _, name, kind, value, _, pad in events:
            if pad or kind != 'axis' and name not in KEYS:
                other.add(name)
            elif kind == 'axis':
                if name == 'MouseX':
                    dx += value
                elif name == 'MouseY':
                    dy += value
                else:
                    other.add(name)
            elif kind in ('down', 'double'):
                state.add(name)
                hit.add(name)
            elif kind == 'up':
                state.discard(name)
        held.append(frozenset(state))
        touched.append(frozenset(state | hit))
        mouse.append((dx, dy))
    return dict(held=held, touched=touched, mouse=mouse, other=sorted(other))


def player(path):
    """Position, speed and view per step (None without a player) and the step of every sent event."""
    rows, sent = [], {}
    with open(path) as f:
        for line in f:
            c = line[0]
            if c == '#':
                if int(line[1:].split(None, 1)[0]) != len(rows):
                    raise ValueError(f'{path}: steps out of order')
                rows.append(None)
            elif c == 'P':
                v = line.split()
                rows[-1] = tuple(v[1:7]) + tuple(v[11:14])
            elif c == '@':
                k, _, s = line.split()
                sent[int(k[1:])] = int(s)
    return rows, sent


def check_sent(tape, sent, name):
    expected = {k: dispatch_step(e[0]) for k, e in enumerate(tape.events, 1)}
    if sent != expected:
        k = min(k for k in expected.keys() | sent.keys() if sent.get(k) != expected.get(k))
        raise ValueError(f'{name}: event {k} sent at step {sent.get(k)}, tape says {expected.get(k)}')


def agreement(left, right):
    """Running count of steps whose player position, speed and view are identical, and the first difference."""
    same, n, first = [], 0, None
    for i, (a, b) in enumerate(zip(left, right)):
        ok = a is not None and a == b
        n += ok
        if not ok and first is None:
            first = i
        same.append(n)
    return same, first


def video_frames(steps, speed, fps=60, hold=(30, 90)):
    """Step shown by every video frame: the start held, then steps*fps/(62*speed) frames, then the end held."""
    rate = Fraction(speed).limit_denominator(1000) * 62 / fps
    main = int((steps - 1) / rate) + 1
    return [0] * hold[0] + [min(steps - 1, int(f * rate)) for f in range(main)] + [steps - 1] * hold[1]


class Frames:
    """Pictures from UNBOUND_Harness_Frames: the latest one at or before a step."""

    def __init__(self, path):
        self.f = open(path, 'rb')
        magic, w, h, self.every, self.flags = HEADER.unpack(self.f.read(HEADER.size))
        if magic != MAGIC or (w, h) != (PW, PH):
            raise ValueError(f'{path}: not a 1280x720 picture file')
        self.size = 4 + PW * PH * 3
        self.steps = []
        for i in range((os.path.getsize(path) - HEADER.size) // self.size):
            self.f.seek(HEADER.size + i * self.size)
            self.steps.append(struct.unpack('<i', self.f.read(4))[0])
        if not self.steps or any(b <= a for a, b in zip(self.steps, self.steps[1:])):
            raise ValueError(f'{path}: no pictures or steps not increasing')
        self.cached = None, None

    def at(self, step):
        i = bisect.bisect_right(self.steps, step) - 1
        if i < 0:
            return None
        if self.cached[0] != i:
            self.f.seek(HEADER.size + i * self.size + 4)
            self.cached = i, self.f.read(self.size - 4)
        return self.cached[1]


# ---- drawing into packed BGR rows

class Sprite:
    def __init__(self, w, h, data, advance=None):
        self.w, self.h, self.data, self.advance = w, h, data, advance if advance is not None else w


def fill(frame, x, y, w, h, color, stride=FW):
    row = color * w
    for j in range(y, y + h):
        o = (j * stride + x) * 3
        frame[o:o + 3 * w] = row


def paste(frame, x, y, s, stride=FW):
    n = 3 * s.w
    for j in range(s.h):
        o = ((y + j) * stride + x) * 3
        frame[o:o + n] = s.data[j * n:(j + 1) * n]


def find_ffmpeg(given=None):
    for c in (given, os.environ.get('FFMPEG'), shutil.which('ffmpeg')):
        if c:
            return c
    tools = Path(os.environ.get('UNBOUND_LAB', '.')) / 'tools'
    for pattern in ('ffmpeg.exe', '*/ffmpeg.exe', '*/bin/ffmpeg.exe', '*/*/bin/ffmpeg.exe'):
        for p in sorted(tools.glob(pattern)) if tools.is_dir() else []:
            return str(p)
    raise SystemExit('ffmpeg not found: put ffmpeg.exe on PATH, set FFMPEG or pass --ffmpeg PATH')


class Text:
    """Renders all text once with ffmpeg's drawtext, each piece in its own row on its own background."""

    def __init__(self, ffmpeg):
        self.ffmpeg, self.items = ffmpeg, []

    def add(self, text, size, fg=WHITE, bg=BG, bold=False):
        self.items.append((text, size, fg, bg, bold))
        return len(self.items) - 1

    def glyphs(self, chars, size, fg=WHITE, bg=BG):
        """Single characters with their advance, measured from 'c' against 'cc'."""
        return {c: (self.add(c if c != ' ' else '0', size, fg, bg), self.add(c * 2 if c != ' ' else '0 0', size, fg, bg),
                    self.add('00', size, fg, bg) if c == ' ' else None) for c in chars}

    def render(self):
        fonts = Path(os.environ.get('WINDIR', r'C:\Windows')) / 'Fonts'
        heights = [math.ceil(size * 1.5) for _, size, *_ in self.items]
        width = 2400
        with tempfile.TemporaryDirectory() as tmp:
            for i, name in enumerate(('segoeui.ttf', 'segoeuib.ttf')):
                shutil.copyfile(fonts / name, Path(tmp) / f'f{i}.ttf')
            chain, y = ['format=bgr24'], 0
            for i, ((text, size, fg, bg, bold), h) in enumerate(zip(self.items, heights)):
                Path(tmp, f't{i}.txt').write_text(text, encoding='utf8')
                chain.append(f'drawbox=x=0:y={y}:w={width}:h={h}:color=0x{bg[::-1].hex()}:t=fill')
                chain.append(f'drawtext=fontfile=f{int(bold)}.ttf:textfile=t{i}.txt:expansion=none:fontsize={size}'
                             f':fontcolor=0x{fg[::-1].hex()}:x=16:y={y + round(size * 1.15)}:y_align=baseline')
                y += h
            graph = Path(tmp, 'graph.txt')
            graph.write_text(','.join(chain), encoding='utf8')
            raw = subprocess.run([self.ffmpeg, '-hide_banner', '-loglevel', 'error', '-f', 'lavfi', '-i',
                                  f'color=c=black:s={width}x{y}', '-/vf', 'graph.txt', '-frames:v', '1',
                                  '-f', 'rawvideo', '-pix_fmt', 'bgr24', '-'],
                                 cwd=tmp, capture_output=True, check=True).stdout
        if len(raw) != width * y * 3:
            raise RuntimeError('ffmpeg drawtext returned the wrong size')
        self.cells, y = [], 0
        for (_, _, _, bg, _), h in zip(self.items, heights):
            rows = [raw[(y + j) * width * 3:(y + j + 1) * width * 3] for j in range(h)]
            plain, first, last = int.from_bytes(bg * width), width * 3, -1
            for r in rows:
                d = int.from_bytes(r) ^ plain
                if d:
                    # Big-endian: the highest set bit is in the first differing byte.
                    first = min(first, width * 3 - 1 - (d.bit_length() - 1) // 8)
                    last = max(last, width * 3 - 1 - ((d & -d).bit_length() - 1) // 8)
            ink = last >= 0
            self.cells.append((rows, first // 3 if ink else 16, last // 3 + 1 if ink else 16))
            y += h

    def sprite(self, i, x0=None, x1=None):
        rows, left, right = self.cells[i]
        x0, x1 = left if x0 is None else x0, right if x1 is None else x1
        return Sprite(x1 - x0, len(rows), b''.join(r[3 * x0:3 * x1] for r in rows))

    def font(self, glyphs):
        out = {}
        for c, (one, two, zero) in glyphs.items():
            advance = self.cells[two][2] - self.cells[zero if c == ' ' else one][2]
            out[c] = Sprite(0, 0, b'', advance) if c == ' ' else self.sprite(one, 16, 16 + advance)
        return out


def write(frame, x, y, text, font):
    """Left-aligned at x; y is the top of the text cell. Returns the end."""
    for c in text:
        g = font[c]
        if g.w:
            paste(frame, x, y, g)
        x += g.advance
    return x


def cap(w, h, color, label):
    data = bytearray(color * (w * h))
    paste(data, (w - label.w) // 2, (h - label.h) // 2, label, stride=w)
    return Sprite(w, h, bytes(data))


# ---- the video

KEY_PLACES = {'Q': (80, 0, 104), 'W': (198, 0, 104), 'E': (316, 0, 104),
              'A': (80, 118, 104), 'S': (198, 118, 104), 'D': (316, 118, 104),
              'LeftShift': (80, 236, 163), 'LeftControl': (257, 236, 163), 'SpaceBar': (80, 354, 340),
              'LeftMouseButton': (520, 0, 184), 'RightMouseButton': (716, 0, 184)}
Y0 = TOP + PH + 70
PAD = (520, Y0 + 118, 380, 336)
INFO = 1010


def compose(args):
    ffmpeg = find_ffmpeg(args.ffmpeg)
    left_run, right_run = Path(args.left), Path(args.right)
    tape = exact62.recording(args.tape or left_run / 'input.txt')
    if not args.tape and (right_run / 'input.txt').read_bytes() != (left_run / 'input.txt').read_bytes():
        raise SystemExit('the two runs used different tapes')
    pictures = [Frames(args.left_frames or left_run / 'frames.raw'), Frames(args.right_frames or right_run / 'frames.raw')]
    traces = []
    for name, path in (('left', args.left_trace or left_run / 'trace.txt'), ('right', args.right_trace or right_run / 'trace.txt')):
        rows, sent = player(path)
        if len(rows) != tape.steps:
            raise SystemExit(f'{name} trace has {len(rows)} steps, the tape {tape.steps}')
        check_sent(tape, sent, name)
        traces.append(rows)
    same, first = agreement(*traces)
    keys = inputs(tape)
    if keys['other']:
        print('not shown on the panel:', ', '.join(keys['other']))
    shown = video_frames(tape.steps, args.speed, args.fps)

    text = Text(ffmpeg)
    labels = [text.add('Original game', 40, bold=True), text.add('Unbound, Original (62 Hz)', 40, bold=True)]
    speed = text.add(f'{args.speed:g}x', 44, RED, bold=True)
    small = {k: text.add(v, 28 if len(v) > 1 else 40, WHITE, CAP, bold=True) for k, v in KEYS.items()}
    lit = {k: text.add(v, 28 if len(v) > 1 else 40, WHITE, RED, bold=True) for k, v in KEYS.items()}
    static = dict(step=text.add('STEP', 24, GREY, bold=True), time=text.add('TAPE TIME', 24, GREY, bold=True),
                  total=text.add(f'/ {tape.steps - 1:,}', 40, GREY), seconds=text.add('s', 40, GREY),
                  check=text.add('Player position, view and speed', 34),
                  of=text.add('of', 34), identical=text.add('steps identical', 34),
                  mouse=text.add('Mouse', 24, GREY, bold=True),
                  note=text.add('Same recorded inputs on both sides. Enemies, random draws and the on-screen timer are not compared and can differ.', 24, GREY))
    if first is not None:
        static['first'] = text.add(f'first difference at step {first:,}', 24, GREY)
    big, medium = text.glyphs('0123456789,.', 88), text.glyphs('0123456789, ', 34)
    text.render()
    big, medium = text.font(big), text.font(medium)
    sprite = {k: text.sprite(v) for k, v in static.items()}

    background = bytearray(BG * (FW * FH))
    for i, label in enumerate(labels):
        paste(background, 24 + i * PW, 18, text.sprite(label))
    s = text.sprite(speed)
    paste(background, FW - 32 - s.w, 16, s)
    fill(background, 0, TOP, FW, PH, b'\0\0\0')
    caps, lit_caps = {}, {}
    for k, (x, y, w) in KEY_PLACES.items():
        h = 110 if 'Mouse' in k else 104
        caps[k] = cap(w, h, CAP, text.sprite(small[k]))
        lit_caps[k] = cap(w, h, RED, text.sprite(lit[k]))
        paste(background, x, Y0 + y, caps[k])
    px, py, pw, ph = PAD
    fill(background, px, py, pw, ph, LINE)
    fill(background, px + 2, py + 2, pw - 4, ph - 4, BG)
    fill(background, px + pw // 2, py + 12, 1, ph - 24, LINE)
    fill(background, px + 12, py + ph // 2, pw - 24, 1, LINE)
    paste(background, px + 14, py + 8, sprite['mouse'])
    paste(background, INFO, Y0 - 16, sprite['step'])
    paste(background, INFO + 620, Y0 - 16, sprite['time'])
    fill(background, INFO, Y0 + 186, 6, 110, RED)
    paste(background, INFO + 26, Y0 + 180, sprite['check'])
    paste(background, INFO, Y0 + 330, sprite['note'])

    size = args.size.lower().split('x')
    scale = [] if [int(v) for v in size] == [FW, FH] else ['-vf', f'scale={size[0]}:{size[1]}:flags=lanczos']
    encoder = subprocess.run([ffmpeg, '-hide_banner', '-encoders'], capture_output=True, text=True).stdout
    codec = ['-c:v', 'libx264', '-preset', 'medium', '-crf', '17'] if 'libx264' in encoder else ['-c:v', 'mpeg4', '-q:v', '2']
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    encode = subprocess.Popen([ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-f', 'rawvideo', '-pix_fmt', 'bgr24',
                               '-s', f'{FW}x{FH}', '-r', str(args.fps), '-i', '-', *scale, *codec, '-pix_fmt', 'yuv420p',
                               '-colorspace', 'bt709', '-color_primaries', 'bt709', '-color_trc', 'bt709',
                               '-movflags', '+faststart', str(out)], stdin=subprocess.PIPE)
    window = max(8, round(0.4 * args.speed * 62))
    track = [(0.0, 0.0)]
    for dx, dy in keys['mouse']:
        track.append((track[-1][0] + dx, track[-1][1] - dy))
    previous = None
    for n, step in enumerate(shown):
        frame = bytearray(background)
        for i, p in enumerate(pictures):
            pic = p.at(step)
            if pic:
                for j in range(PH):
                    o = ((TOP + j) * FW + i * PW) * 3
                    frame[o:o + PW * 3] = pic[j * PW * 3:(j + 1) * PW * 3]
        fill(frame, PW - 1, TOP, 2, PH, BG)
        span = range(step if previous is None or previous >= step else previous + 1, step + 1)
        for k, (x, y, _) in KEY_PLACES.items():
            if any(k in keys['touched'][s] for s in span):
                paste(frame, x, Y0 + y, lit_caps[k])
        trail(frame, track, step, window, any(keys['mouse'][s] != (0.0, 0.0) for s in span))
        end = write(frame, INFO, Y0 + 24, f'{step:,}', big)
        paste(frame, end + 14, Y0 + 79, sprite['total'])
        end = write(frame, INFO + 620, Y0 + 24, f'{step / 62:.2f}', big)
        paste(frame, end + 10, Y0 + 79, sprite['seconds'])
        end = write(frame, INFO + 26, Y0 + 236, f'{same[step]:,} ', medium)
        paste(frame, end, Y0 + 236, sprite['of'])
        end = write(frame, end + sprite['of'].w, Y0 + 236, f' {step + 1:,} ', medium)
        paste(frame, end, Y0 + 236, sprite['identical'])
        if first is not None and step >= first:
            paste(frame, INFO + 26, Y0 + 292, sprite['first'])
        encode.stdin.write(frame)
        previous = step
        if n % 300 == 0:
            print(f'{n}/{len(shown)} frames', flush=True)
    encode.stdin.close()
    if encode.wait():
        raise SystemExit('ffmpeg failed')
    for step in args.stills:
        n = max(i for i, s in enumerate(shown) if s <= step)
        still = out.with_name(f'{out.stem}_step{step}.png')
        subprocess.run([ffmpeg, '-hide_banner', '-loglevel', 'error', '-y', '-i', str(out), '-vf', f'select=eq(n\\,{n})',
                        '-frames:v', '1', str(still)], check=True)
        print(f'{still}: video frame {n}, step {shown[n]}')
    print(f'{out}: {len(shown)} frames at {args.fps} per second, {args.speed:g}x, '
          f'player identical on {same[-1]} of {tape.steps} steps')


def trail(frame, track, step, window, moved):
    """The mouse path of the last window steps, newest at the centre, distance compressed to fit."""
    px, py, pw, ph = PAD
    cx, cy, radius = px + pw // 2, py + ph // 2, min(pw, ph) // 2 - 22
    ox, oy = track[step + 1]

    def place(p):
        dx, dy = p[0] - ox, p[1] - oy
        d = math.hypot(dx, dy)
        f = radius * (1 - math.exp(-d / 500)) / d if d else 0
        return cx + dx * f, cy + dy * f
    points = [place(p) for p in track[max(0, step + 1 - window):step + 2]]
    for i, (a, b) in enumerate(zip(points, points[1:])):
        level = 70 + 185 * (i + 1) // len(points)
        color = bytes((level, level, level))
        n = max(1, int(math.hypot(b[0] - a[0], b[1] - a[1]) / 2))
        for t in range(n + 1):
            fill(frame, int(a[0] + (b[0] - a[0]) * t / n) - 2, int(a[1] + (b[1] - a[1]) * t / n) - 2, 5, 5, color)
    fill(frame, cx - 6, cy - 6, 12, 12, RED if moved else GREY)


# ---- test pictures

SEGMENTS = {'0': 'abcdef', '1': 'bc', '2': 'abdeg', '3': 'abcdg', '4': 'bcfg', '5': 'acdfg', '6': 'acdefg',
            '7': 'abc', '8': 'abcdefg', '9': 'abcdfg'}


def seven(frame, x, y, digits, h=260, color=WHITE):
    w, t = h // 2, h // 10
    boxes = dict(a=(0, 0, w, t), b=(w - t, 0, t, h // 2), c=(w - t, h // 2, t, h // 2), d=(0, h - t, w, t),
                 e=(0, h // 2, t, h // 2), f=(0, 0, t, h // 2), g=(0, (h - t) // 2, w, t))
    for i, digit in enumerate(digits):
        for seg in SEGMENTS[digit]:
            bx, by, bw, bh = boxes[seg]
            fill(frame, x + i * (w + t * 2) + bx, y + by, bw, bh, color, stride=PW)


def synth(args):
    tape = exact62.recording(args.tape)
    steps = sorted(set(range(0, tape.steps, args.every)) | {tape.steps - 1})
    with open(args.out, 'wb') as f:
        f.write(HEADER.pack(MAGIC, PW, PH, args.every, 0))
        for s in steps:
            r, g, b = colorsys.hsv_to_rgb((args.hue + s / tape.steps * .25) % 1, .55, .45)
            frame = bytearray(bytes((int(b * 255), int(g * 255), int(r * 255))) * (PW * PH))
            digits = str(s)
            seven(frame, (PW - len(digits) * 182) // 2, 200, digits)
            fill(frame, 0, PH - 40, PW * s // max(1, tape.steps - 1), 40, WHITE, stride=PW)
            fill(frame, 40 + (s % 62) * 19, 60, 40, 40, RED, stride=PW)
            f.write(struct.pack('<i', s))
            f.write(frame)
    print(f'{args.out}: {len(steps)} pictures')


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest='action', required=True)
    make = sub.add_parser('make')
    make.add_argument('left', help='run folder of the original game (reference)')
    make.add_argument('right', help='run folder of Unbound (engine62)')
    make.add_argument('out')
    make.add_argument('--speed', type=float, default=8)
    make.add_argument('--fps', type=int, default=60)
    make.add_argument('--size', default=f'{FW}x{FH}', choices=[f'{FW}x{FH}', '1920x1080'])
    make.add_argument('--ffmpeg')
    make.add_argument('--stills', type=int, nargs='*', default=[], metavar='STEP')
    for name in ('tape', 'left_frames', 'right_frames', 'left_trace', 'right_trace'):
        make.add_argument('--' + name.replace('_', '-'), help='instead of the file in the run folder')
    test = sub.add_parser('synth')
    test.add_argument('tape')
    test.add_argument('out')
    test.add_argument('--every', type=int, default=1)
    test.add_argument('--hue', type=float, default=.6)
    args = parser.parse_args()
    if args.action == 'make' and not (0 < args.speed <= 1000 and 1 <= args.fps <= 240):
        parser.error('speed or fps out of range')
    (compose if args.action == 'make' else synth)(args)


if __name__ == '__main__':
    main()
