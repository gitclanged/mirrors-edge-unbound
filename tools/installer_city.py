"""Render Setup's skyline from boxes. Run with Python and NumPy."""
from pathlib import Path
import random
import struct
import zlib

import numpy as np

rng = random.Random(48)
scale = 4
w, h = 960 * scale, 600 * scale
x = ((np.arange(w, dtype=np.float32) + .5) / scale - 612) / 640
y = (300 - (np.arange(h, dtype=np.float32) + .5) / scale) / 640
depth = np.full((h, w), 3000, np.float32)
# The sun is to the right, low over the river.
light = 190 + 56 * np.exp(-7 * abs(y[:, None])) + 15 * x
accent = np.zeros((h, w), bool)


def box(left, front, width, length, top, style='', bottom=0):
    right, back = left + width, front + length
    u = [p / z for z in (front, back) for p in (left, right)]
    v = [(p - 56) / z for z in (front, back) for p in (bottom, top)]
    i, j = np.searchsorted(x, [min(u), max(u)])
    a, b = np.searchsorted(-y, [-max(v), -min(v)])
    if i == j or a == b:
        return
    dx, dy = x[None, i:j], y[a:b, None]
    # Intersect the three camera-facing planes and keep the nearest box.
    side = np.where(dx < 0, right, left) / dx
    roof = np.where(dy < 0, top - 56, bottom - 56) / dy
    z = np.maximum(np.maximum(front, side), roof)
    px, py = dx * z, dy * z + 56
    region = np.s_[a:b, i:j]
    visible = ((z < depth[region]) & (z <= back) & (px >= left - .001) &
               (px <= right + .001) & (py <= top + .001) & (py >= bottom - .001))
    if not visible.any():
        return
    across = np.where(z == side, z - front, px - left)
    dist = top - py
    sun = (z == side) & (dx < 0)
    shade = np.where(z == side, np.where(sun, 263., 126.), 205. + 50 * dx)
    shade += 17 * np.minimum(1, py / 45) - 16 * np.exp(-.08 * (py - bottom))
    if style == 'glass':
        shade -= 52 + 18 * np.cos(.24 * across)
        shade += 75 * np.exp(-.07 * abs(py - 56))
        shade += np.where((across % 6 < .14) | (dist % 12 < .12), 98, 0)
        shade += np.where((across % 2 < .06) | (dist % 3 < .06), 31, 0)
    elif style in ('flats', 'strip'):
        windows = ((dist > 2) & (dist % 3.4 > 1.25) &
                   (across % 2.5 > (.55 if style == 'flats' else .09)))
        shade -= windows * (44 + 13 * np.cos(np.floor(across / 2.5) * 7))
        shade += 35 * (dist % 3.4 < .18)
    elif style == 'white':
        shade += 55
    elif style == 'metal':
        shade -= 36
    shade = np.where(z == roof, 260 - 14 * np.exp(-.3 * across), shade)
    shade += 42 * ((across < .18) | (dist < .15))
    fog = np.exp(-.0036 * z)
    light[region][visible] = (shade * fog + 251 * (1 - fog))[visible]
    depth[region][visible] = z[visible]
    accent[region][visible] = (style == 'orange') & (z != roof)[visible]


def block(p, z, width, length, height, style):
    box(p, z, width, length, height, style)
    box(p - .11, z - .11, width + .22, length + .22, height + .38, 'white', height)
    for _ in range(int(width / 5)):
        bx = p + rng.uniform(1, width - 5)
        bz = z + rng.uniform(1, length - 6)
        box(bx, bz, 3, 5, height + rng.uniform(.6, 2.4), 'metal', height)
    box(p + 2, z + 4, width * .28, length * .35, height + 4, '', height)
    if rng.randrange(3) == 0:
        box(p + 3, z + 5, .16, .16, height + 11, 'metal', height + 4)


for d in range(1050, 125, -36):
    for k in range(-int(d / 32) - 1, int(.6 * d / 32) + 1):
        if k in (-1, 0):
            continue
        high = rng.uniform(12, 68) + (rng.uniform(12, 55) if d > 340 and rng.random() < .2 else 0)
        block(k * 32 + 2, d, rng.uniform(16, 29), 29, high, rng.choice(['glass', 'strip', 'flats']))

# River, quay walls and the elevated tracks leading into town.
box(-32, 40, 64, 1600, 1, 'white')
for s in (-1, 1):
    box(s * 25 - 6, 45, 12, 1000, 6)
    for off in (-5, -2, 2, 5):
        box(s * 25 + off, 45, .35, 1000, 6.6, 'metal', 6)
for p in range(-31, 31, 11):
    block(p, 591, 10, 32, rng.uniform(56, 103), 'glass')
for d in (165, 280, 379):
    box(-35, d, 70, 9, 11, 'metal', 9)
    for p in (-16, 14):
        box(p, d, 2, 9, 9)
    for off in (0, 8):
        box(-35, d + off, 70, .4, 12, 'white', 11)
block(-91, 91, 30, 27, 110, 'glass')
block(-67, 85, 24, 30, 70, 'glass')
block(-69, 65, 30, 17, 49, 'strip')
block(-42, 86, 16, 29, 39, 'flats')
block(33, 106, 30, 41, 42, 'strip')
block(28, 72, 24, 29, 36, 'flats')
box(27.9, 71.9, 24.2, 29.2, 36, 'orange', 32)
block(-61, 46, 39, 16, 43, '')
for t in range(24):
    box(-22.6, 46 + t * .66, .06, .06, 44.6, 'white', 43)
for level in (43.9, 44.6):
    box(-22.6, 46, .07, 16, level, 'white', level - .08)


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


# Two samples per output axis. Keep the palette small for the embedded PNG.
def reduce2(a):
    return a.reshape(h // 2, 2, w // 2, 2).mean(axis=(1, 3))


tone = reduce2(light)
pixels = np.where(reduce2(accent) > .5, 192 + np.clip((tone - 110) / 2.4, 0, 63),
                  np.clip(tone - 64, 0, 191)).astype('u1')
palette = np.array([(t, min(255, t + (255 - t) * .20), min(255, t + 67))
                    for t in range(64, 256)] + [(255, 60 + t * 2, t // 2) for t in range(64)], 'u1')
rows = b''.join(b'\0' + row.tobytes() for row in pixels)
png = (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', w // 2, h // 2, 8, 3, 0, 0, 0))
       + chunk(b'PLTE', palette.tobytes()) + chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))
target = Path(__file__).resolve().parents[1] / 'installer/skyline.png'
target.write_bytes(png)
print(len(png), 'bytes')
