"""Measure a TemporalDump pair. NumPy only. No game files required.

python tests/temporal_pairs.py <pair.bin> [--reference <grid.bin> --single <unshifted.bin>]
"""
import argparse
from pathlib import Path
import struct
import zlib

import numpy as np


class Pair:
    def __init__(self, path):
        self.path = Path(path)
        with self.path.open('rb') as f:
            w, h, self.index, self.frame = struct.unpack('<4I', f.read(16))
            self.jitter = np.fromfile(f, '<f4', 4).reshape(2, 2)
            self.times = np.fromfile(f, '<f4', 2)
            cameras = np.fromfile(f, '<f4', 70).reshape(2, 35).astype('f8')
        if not (w and h and self.path.stat().st_size in (320+w*h*32, 320+w*h*37)):
            raise ValueError('incomplete capture')
        self.extended = self.path.stat().st_size == 320+w*h*37
        self.p = cameras[:, :16].reshape(2, 4, 4)
        self.v = cameras[:, 16:32].reshape(2, 4, 4)
        self.eye = cameras[:, 32:]
        self.size = (w, h)
        self.before, self.now, self.motion, self.depth, self.history = [
            np.memmap(self.path, dtype, 'r', offset=320+w*h*start, shape=(h, w, channels))
            for start, dtype, channels in [(0, '<f2', 4), (8, '<f2', 4), (16, '<f2', 2),
                                           (20, '<f4', 1), (24, '<f2', 4)]]
        self.mask = np.zeros((h, w), 'u1')
        self.camera = self.motion
        if self.extended:
            self.mask = np.memmap(self.path, 'u1', 'r', offset=320+w*h*32, shape=(h, w))
            self.camera = np.memmap(self.path, '<f2', 'r', offset=320+w*h*33, shape=(h, w, 2))
        for array in (cameras, self.motion, self.camera, self.depth, self.jitter):
            if not np.isfinite(array).all():
                raise ValueError('nonfinite input')
        if self.depth.min() < 0 or self.depth.max() > 1:
            raise ValueError('device depth outside [0,1]')

    def check_motion(self):
        # Double precision inverse of full V*P. Use homogeneous directions
        # for the clear depth. Test actual pixels, including far geometry.
        w, h = self.size
        y, x = np.mgrid[:h:7, :w:7]
        dx, dy = self.jitter[1]
        d = self.depth[y, x, 0]
        far = 1 if self.extended else self.p[1, 2, 2]
        sky = d >= far
        if self.extended:
            d = d*self.p[1, 2, 2]
        # Undo the 0.999 UE3 depth bias before reconstructing a direction.
        # Using 1.0 and merely zeroing W afterwards retains eye translation.
        z = np.where(sky, self.p[1, 2, 2], d)
        ndc = np.stack((2*(x-dx)/w-1, 1-2*(y-dy)/h, z, np.ones_like(d)), axis=-1)
        world = ndc @ np.linalg.inv(self.v[1] @ self.p[1])
        world[sky, 3] = 0
        prev = world @ self.v[0] @ self.p[0]
        ok = prev[:, :, 3] > 1e-5
        if self.extended:
            # Foreground can also replace depth. This inverse check applies
            # to pixels where the camera motion survived unchanged.
            ok &= (self.motion[y, x] == self.camera[y, x]).all(axis=2) & (self.mask[y, x] == 0)
        expected = (prev[ok, :2]/prev[ok, 3:4] - ndc[ok, :2]) * (w/2, -h/2)
        actual = self.camera[y, x][ok]
        residual = np.linalg.norm(actual - expected, axis=1)
        if len(expected):
            print('velocity vs inverse V*P (px) n, mean, p99, max', len(expected),
                  residual.mean(), np.percentile(residual, 99), residual.max())
        else:
            print('no unchanged camera samples for the inverse V*P check')
        print('depth min, median, max, far fraction', d.min(), np.median(d), d.max(), sky.mean())
        return residual

    def warp(self, motion):
        # Both inputs are raw jittered rasters. Game motion excludes jitter.
        # Bilinear gather in linear light. Count all in-bounds pixels,
        # including disocclusion, foreground, animated and transparent pixels.
        w, h = self.size
        dx, dy = self.jitter[0] - self.jitter[1]
        warped = np.empty((h, w, 3), np.float32)
        valid = np.empty((h, w), bool)
        for start in range(0, h, 128):
            rows = slice(start, min(h, start+128))
            m = motion[rows].astype('f4')
            x = np.arange(w, dtype='f4') + dx + m[:, :, 0]
            y = np.arange(start, rows.stop, dtype='f4')[:, None] + dy + m[:, :, 1]
            valid[rows] = (x >= 0) & (x <= w-1) & (y >= 0) & (y <= h-1)
            x, y = x.clip(0, w-1), y.clip(0, h-1)
            i, k = x.astype('i4'), y.astype('i4')
            j, l = (i+1).clip(max=w-1), (k+1).clip(max=h-1)
            u, v = (x-i)[:, :, None], (y-k)[:, :, None]
            a = self.before[:, :, :3]
            warped[rows] = ((1-v)*((1-u)*a[k, i]+u*a[k, j]) + v*((1-u)*a[l, i]+u*a[l, j]))
        warped[~valid] = 0
        return display(warped), valid

    def compare(self, region=None):
        w, h = self.size
        moved, valid = self.warp(self.motion)
        camera = moved
        if self.extended:
            camera, in_frame = self.warp(self.camera)
            valid &= in_frame
            png(self.path.with_name('camera.png'), camera)
            png(self.path.with_name('mask.png'), np.repeat(self.mask[:, :, None], 3, axis=2))
        now = display(self.now)
        print('in bounds', valid.mean(), 'mean absolute RGB, display scale 0..255')
        print('raw', error(display(self.before), now, valid))
        print('camera only', error(camera, now, valid))
        print('reprojected', error(moved, now, valid))
        if region:
            left, top, right, bottom = region
            if not (0 <= left < right <= w and 0 <= top < bottom <= h):
                raise ValueError('invalid pixel bounds')
            box = np.s_[top:bottom, left:right]
            print('region', region, 'in bounds', valid[box].mean())
            print('region raw', error(display(self.before[box]), now[box], valid[box]))
            print('region camera only', error(camera[box], now[box], valid[box]))
            print('region reprojected', error(moved[box], now[box], valid[box]))
            print('region masked', (self.mask[box] != 0).mean(), 'motion replaced',
                  np.any(self.camera[box] != self.motion[box], axis=2).mean())
            if self.extended:
                misses = valid[box] & (np.abs(moved[box]-now[box]).mean(axis=2) > 8)
                if misses.any():
                    mask = self.mask[box][misses]
                    print('above 8 error', mask.size, 'nonzero mask', (mask > 0).mean(),
                          'mean response', mask.mean()/255)
                extra = self.motion[box].astype('f4') - self.camera[box].astype('f4')
                print('motion difference p50/p95 px',
                      np.percentile(np.linalg.norm(extra[valid[box]], axis=1), [50, 95]))
                for subset, keep in [('accepted', self.mask[box] == 0),
                                     ('replaced', np.any(self.motion[box] != self.camera[box], axis=2))]:
                    keep &= valid[box]
                    if keep.any():
                        print(subset, keep.sum(), 'camera only', error(camera[box], now[box], keep),
                              'reprojected', error(moved[box], now[box], keep))
                row = np.hstack
                png(self.path.with_name('region.png'), np.vstack([
                    row([display(self.before[box]), now[box]]),
                    row([camera[box], moved[box]]),
                    row([4*np.abs(v[box]-now[box])*valid[box][:, :, None] for v in [camera, moved]])]))
        for name, data in [('current', now), ('previous', display(self.before)), ('warped', moved),
                           ('error', 4*np.abs(moved-now)*valid[:, :, None]), ('history', display(self.history))]:
            png(self.path.with_name(name+'.png'), data)

    def inputs(self):
        # Black at infinity, white at near. One octave per 1/16 of the ramp.
        d = self.depth[:, :, 0]
        inverse = np.maximum(1 - d/(1 if self.extended else self.p[1, 2, 2]), 2.**-16)
        gray = 255*(1 + np.log2(inverse)/16)
        png(self.path.with_name('depth.png'), np.repeat(gray[:, :, None], 3, axis=2))
        # Neutral gray at rest. Red and green are signed X and Y in pixels.
        # Compress large motion so both walking and fast turns are legible.
        v = self.motion.astype('f4')
        rgb = np.full((*v.shape[:2], 3), 128, dtype='f4')
        rgb[:, :, :2] += np.sign(v)*np.log2(1+np.abs(v))*16
        png(self.path.with_name('motion.png'), rgb)

    def still(self, grid, single):
        for item in [self, grid, single]:
            if self.size != item.size or not (np.array_equal(item.v, np.broadcast_to(self.v[1], item.v.shape))
                                               and np.array_equal(item.p, np.broadcast_to(self.p[1], item.p.shape))):
                raise ValueError('still comparison needs identical camera and projection')
            if item.index % 16 != 15:
                raise ValueError('incomplete jitter cycle')
        if grid.jitter[1].tolist() != [.375, .375] or single.jitter.any():
            raise ValueError('expected 4x4 grid and zero jitter')
        target = display(grid.history)
        for which, src in [('single', single.now), ('Halton', self.history)]:
            data = display(src)
            print(which, 'vs 4x4 grid, mean absolute, RMS', np.abs(target-data).mean(),
                  np.sqrt(np.mean((target-data)**2)))
            png(self.path.with_name(which+'.png'), data)
        png(self.path.with_name('grid.png'), target)


def display(data):
    rgb = data[:, :, :3].astype('f4')
    if not np.isfinite(rgb).all():
        raise ValueError('nonfinite scene colour')
    np.maximum(rgb, 0, out=rgb)
    return 255*np.sqrt(rgb/(1+rgb))


def error(a, b, mask):
    e = np.abs(a-b).mean(axis=2)[mask]
    if not len(e):
        raise ValueError('no valid samples')
    return dict(mean=float(e.mean()), p95=float(np.percentile(e, 95)), above8=float(np.mean(e > 8)))


def png(path, image):
    def chunk(kind, data):
        return struct.pack('>I', len(data)) + kind + data + struct.pack('>I', zlib.crc32(kind+data))
    h, w, _ = image.shape
    pixels = np.rint(image.clip(0, 255)).astype('u1')
    raw = b''.join(b'\x00'+r.tobytes() for r in pixels)
    path.write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>2I5B', w, h, 8, 2, 0, 0, 0))
                     + chunk(b'IDAT', zlib.compress(raw, 1)) + chunk(b'IEND', b''))


if __name__ == '__main__':
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument('pair', type=Path)
    args.add_argument('--reference', type=Path)
    args.add_argument('--single', type=Path)
    args.add_argument('--region', type=int, nargs=4, metavar=('LEFT', 'TOP', 'RIGHT', 'BOTTOM'))
    options = args.parse_args()
    pair = Pair(options.pair)
    print(pair.path, pair.size, 'level time', pair.times, 'phase', pair.jitter)
    pair.check_motion()
    pair.compare(options.region)
    pair.inputs()
    if options.reference or options.single:
        if not options.reference or not options.single:
            args.error('supply both --reference and --single')
        pair.still(Pair(options.reference), Pair(options.single))
