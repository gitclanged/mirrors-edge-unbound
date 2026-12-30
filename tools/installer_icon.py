"""Draw Setup's icon with Windows GDI and NumPy. No installed font required."""
import ctypes as C
from pathlib import Path
import struct
import zlib

import numpy as np

folder = Path(__file__).resolve().parents[1] / 'installer'


def letter():
    gdi = C.windll.gdi32
    font = str(folder / 'fonts/ArchivoExpanded-BoldItalic.ttf')
    if not gdi.AddFontResourceExW(font, 0x10, None):  # FR_PRIVATE
        raise RuntimeError('Could not load Archivo')
    gdi.CreateFontW.restype = gdi.CreateCompatibleDC.restype = gdi.SelectObject.restype = C.c_void_p
    dc = C.c_void_p(gdi.CreateCompatibleDC(None))
    face = C.c_void_p(gdi.CreateFontW(-2048, 0, 0, 0, 700, 1, 0, 0, 1, 0, 0, 4, 0, 'Archivo Expanded'))
    previous = C.c_void_p(gdi.SelectObject(dc, face))
    try:
        # GGO_GRAY8_BITMAP gives a top-down mask with coverage from 0 to 64.
        metrics = (C.c_uint32 * 5)()
        identity = (C.c_int32 * 4)(65536, 0, 0, 65536)
        size = gdi.GetGlyphOutlineW(dc, ord('U'), 6, metrics, 0, None, identity)
        if size <= 0:
            raise RuntimeError('Missing U')
        data = C.create_string_buffer(size)
        gdi.GetGlyphOutlineW(dc, ord('U'), 6, metrics, size, data, identity)
        return np.frombuffer(data, np.uint8).reshape(metrics[1], -1)[:, :metrics[0]]
    finally:
        gdi.SelectObject(dc, previous)
        gdi.DeleteObject(face)
        gdi.DeleteDC(dc)
        gdi.RemoveFontResourceExW(font, 0x10, None)


def chunk(tag, data):
    return struct.pack('>I', len(data)) + tag + data + struct.pack('>I', zlib.crc32(tag + data))


def image(mask, size):
    samples = 16 if size < 64 else 6
    axis = (np.arange(size * samples) + .5) / (size * samples)
    x, y = axis[None, :], axis[:, None]
    # Keep a full red edge at small sizes. A sliver of a pixel disappears on a bright taskbar.
    shape = ((x >= .008 + .012*y) & (x < 1 - .017*y) & (y >= .022*(1-x)) & (y < 1 - .025*x))
    if size <= 20:
        shape[:] = True
    width, height = (.80, .625) if size <= 20 else (.76, .59)
    u = ((x - .5) / width + .5) * mask.shape[1]
    v = ((y - .5) / height + .5) * mask.shape[0]
    inside = (u >= 0) & (u < mask.shape[1]) & (v >= 0) & (v < mask.shape[0])
    coverage = mask[v.astype(int) % mask.shape[0], u.astype(int) % mask.shape[1]] * inside

    def reduce(a):
        return a.reshape(size, samples, size, samples).mean(axis=(1, 3))

    white = reduce(coverage) / 64
    rgba = np.stack([230 + 25*white, 255*white, 255*white, 255*reduce(shape)], axis=2)
    rows = b''.join(b'\0' + row.tobytes() for row in rgba.round().astype('u1'))
    header = struct.pack('>2I5B', size, size, 8, 6, 0, 0, 0)
    return (b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', header) +
            chunk(b'IDAT', zlib.compress(rows, 9)) + chunk(b'IEND', b''))


if __name__ == '__main__':
    mask = letter()
    sizes = (16, 20, 24, 32, 48, 64, 256)
    directory = struct.pack('<3H', 0, 1, len(sizes))
    images = b''
    for size in sizes:
        png = image(mask, size)
        offset = 6 + 16 * len(sizes) + len(images)
        directory += struct.pack('<4B2H2I', size % 256, size % 256, 0, 0, 1, 32, len(png), offset)
        images += png
    (folder / 'setup.ico').write_bytes(directory + images)
