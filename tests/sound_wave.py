"""Run after test.bat with the corrected OpenAL Soft build (tools/openal).
No sound is played on the computer. Use the same seeded noise in every mix.
"""
from array import array
from pathlib import Path
from math import log10, sqrt
import os
import struct
import subprocess
import sys

root = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(root / 'tools'))
from notices import sound_payload


def read(path):
    b = path.read_bytes()
    assert b[:4] == b'RIFF'
    channels, hz = struct.unpack_from('<HI', b, 22)
    assert hz == 48000 and struct.unpack_from('<H', b, 34)[0] == 32
    data = array('f', b[b.index(b'data') + 8:])
    return [data[i::channels] for i in range(channels)]


def power(x):
    return sum(a*a for a in x)


def measure(path, expected):
    tracks = read(path)
    assert len(tracks) == expected
    overload = next(i for i, row in enumerate(zip(*tracks)) if max(map(abs, row)) > .5)
    stress = max(max(map(abs, x[overload:])) for x in tracks)
    print(f'63 concurrent sources, limited peak {stress:.6f}')
    assert .5 < stress <= 1.00001
    tracks = [x[:overload-4800] for x in tracks]
    peak = max(max(map(abs, x)) for x in tracks)
    rms = sqrt(sum(map(power, tracks)) / len(tracks) / len(tracks[0]))
    print(f'{path.stem} {len(tracks)} ch, RMS {20*log10(rms):.2f} dBFS, peak {peak:.4f}')
    assert 0 < peak < 1
    # Trigger on the dry signal to allow for scheduling and mixer periods.
    starts = []
    for i, row in enumerate(zip(*tracks)):
        if starts and i < starts[-1] + 6500:
            continue
        if max(map(abs, row)) > .005:
            starts.append(i)
            if len(starts) == 6:
                break
    # A delayed producer can extend the silence between bursts.
    assert len(starts) == 6 and all(b-a > 7500 for a, b in zip(starts, starts[1:])), starts
    energies = [[power(t[i:i+3200]) for t in tracks] for i in starts]
    assert energies[0][0] > energies[0][1] and energies[1][1] > energies[1][0]
    if expected == 12:
        assert max(energies[2][:3]) > max(energies[2][4:])
        assert max(energies[3][4:8]) > max(energies[3][:3])
        assert max(energies[4][8:]) > max(energies[4][:8])
    tail = lambda i: sum(power(t[i+3800:i+6300]) for t in tracks)
    dry, wet = tail(starts[2]), tail(starts[-1])
    print('6/6 starts, reverb tail energy', wet, 'dry', dry)
    assert wet > max(dry * 4, 1e-6)
    # A normalized frequency comparison is insensitive to sample alignment.
    def spectrum(i):
        samples = tracks[0][i:i+3200]
        return [sum(a*b for a,b in zip(samples,samples[k:])) / power(samples) for k in range(1,33)]
    front, back, up = [spectrum(i) for i in starts[2:5]]
    return [sqrt(sum((a-b)**2 for a,b in zip(front, v))) for v in (back, up)]


if __name__ == '__main__':
    folder = root / 'build' / 'sound-wave'
    folder.mkdir(exist_ok=True)
    dll = folder / 'OpenAL32.dll'
    dll.write_bytes(sound_payload({}))
    for name, mode, channels in [('stereo', 0x19AE, 2), ('hrtf', 0x19B2, 2), ('height', 1, 12)]:
        wave = folder / (name + '.wav')
        cfg = folder / (name + '.conf')
        base = (root / 'installer/sound.conf').read_text()
        cfg.write_text(base.replace('[general]', '[general]\nfrequency=48000\nsample-type=float32') +
                       f'\n[wave]\nfile={wave.as_posix()}\n', encoding='utf-8')
        env = dict(os.environ, ALSOFT_DRIVERS='wave')
        env.pop('ALSOFT_CONF', None)
        subprocess.run([root/'build/tests/sound_test.exe', dll, cfg, str(mode)], check=True, timeout=15, env=env)
        diff = measure(wave, channels)
        if channels == 2:
            print('front/back and front/up spectral differences', diff)
            assert min(diff) > .05 if name == 'hrtf' else max(diff) < .05
