"""One isolated before/after pair per screen turn. Requires test builds, the lab and an authorized GAME_TURN."""
import argparse
import csv
import ctypes
import json
import os
from pathlib import Path
import re
import struct
import sys
import time

import numpy as np

ROOT = Path(__file__).resolve().parents[1]
LEVEL = 'Stormdrain_p?Loadcheckpoint=Gate1?Game=TdGame.TdSPStoryGame'
PART = 'stormdrain_std-stdp_slc'
PROFILE = 'groundfog_high_movement'
BURST = 'PX_Impact_Glass_Heli_01'
FAR = 600  # Unreal units, 12 m horizontally


def require(ok, why):
    if not ok:
        raise RuntimeError(why)


def qpc():
    # The Present recorder stores QueryPerformanceCounter seconds.
    value, frequency = ctypes.c_longlong(), ctypes.c_longlong()
    ctypes.windll.kernel32.QueryPerformanceFrequency(ctypes.byref(frequency))
    ctypes.windll.kernel32.QueryPerformanceCounter(ctypes.byref(value))
    return value.value / frequency.value


def sample(p, fname):
    read = p.u32
    world = read(0x1FFBCA4)
    manager = read(read(world + 0x160) + 0x74)
    controller = read(read(read(read(0x1FF8B20) + 0x2BC)) + 0x40)
    pawn = read(controller + 0x1C0)
    require(pawn and read(pawn) == 0x1D29130, 'no local player')
    x, y, z = struct.unpack('<3f', p.rd(pawn + 0xE8, 12))
    systems = read(manager + 0x14)
    for i in range(read(manager + 0x18)):
        obj = read(systems + i * 4)
        if not obj or fname(p, read(obj + 0x2C)).lower() != PROFILE:
            continue
        system = read(obj + 0x90)
        if not system:
            continue
        n, base = read(system + 0x30), read(system + 8)
        if not base or not n or not 6000 <= n <= 10000 or read(system + 0x78) != 4:
            continue
        # FPhysXParticleSystem writeback, metres and metres/s. Ignore ID and padding.
        buf = p.rd(base, 32 * n)
        if not buf or n != read(system + 0x30) or base != read(system + 8):
            continue
        points = np.frombuffer(buf, '<f4').reshape(n, 8)[:, :6] * 50
        far = points[(points[:, 0] - x)**2 + (points[:, 1] - y)**2 > FAR**2]
        require(len(far) > 1000 and np.isfinite(far).all(), 'insufficient far fog')
        speed = np.hypot(far[:, 3], far[:, 4])
        # Visibility can interrupt a burst for seconds. Use the youngest particle
        # across all four groups to align the runs, even after a gap in spawning.
        ages = []
        for j in range(4):
            group = read(read(system + 0x74) + j * 4)
            if not group or read(group) != 0x1CC1D40 or read(group + 4) != 32:
                break
            size = read(group + 0x10)
            if not size or size > n:
                break
            raw = p.rd(read(group + 8), size * 32)
            if not raw or size != read(group + 0x10):
                break
            entries = np.frombuffer(raw, '<f4').reshape(size, 8)
            if np.all(np.abs(entries[:, 2] - .005) < .00001):
                ages.append(entries[:, 3] / entries[:, 2])
        if len(ages) == 4 and sum(map(len, ages)) == n:
            return dict(age=min(float(a.min()) for a in ages), count=n, far=len(far), speed=float(speed.mean()),
                        x=x, y=y, z=z, height=float(far[:, 2].mean()))
    return None


def summary(rows, samples, log, start, end, local_start, glass):
    times = [float(row['at']) for row in rows if start <= float(row['at']) <= end]
    require(len(times) > 30 and times[-1] - times[0] > 19.8, 'missing Present data')
    ms = sorted(1000 * (b - a) for a, b in zip(times, times[1:]))
    one = max(1, len(ms) // 100)
    # Use complete intervals from the existing effects log, excluding loading.
    last = None
    intervals = steps = seconds = 0
    for h, m, s, count in re.findall(r'^(\d+):(\d+):([\d.]+) physics: (\d+) steps,', log, re.M):
        t = (3600 * int(h) + 60 * int(m) + float(s) - local_start + 43200) % 86400 - 43200
        if last is not None and 0 <= last < t <= end - start:
            steps += int(count)
            seconds += t - last
            intervals += 1
        last = t
    require(intervals >= 2, 'missing complete physics log intervals')
    out = dict(frames=len(ms), avg_fps=1000 * len(ms) / sum(ms), low1_fps=1000 * one / sum(ms[-one:]),
               mean_ms=sum(ms) / len(ms), max_ms=ms[-1], effects_submissions_s=steps / seconds,
               effects_log_seconds=seconds)
    if glass:
        bursts = re.findall(r'^(\d+):(\d+):([\d.]+) glass: dropped at', log, re.M)
        require(len(bursts) == 1 and BURST in log, 'expected exactly one glass burst')
        h, m, s = bursts[0]
        t = (3600 * int(h) + 60 * int(m) + float(s) - local_start + 43200) % 86400 - 43200
        require(.25 < t < 5, 'burst outside the start of the trace')
        pieces = [(float(r['at']) - start - t, int(r['pieces'])) for r in rows]
        out['before_pieces'] = max(n for dt, n in pieces if -.25 <= dt < 0)
        out['peak_pieces'] = max(n for dt, n in pieces if 0 <= dt < 1)
        require(out['peak_pieces'] > out['before_pieces'] >= 0, 'no additional pieces recorded')
    else:
        require(len(samples) >= 300 and samples[-1]['at'] - samples[0]['at'] >= 19.8, 'short fog trace')
        pairs = list(zip(samples, samples[1:]))
        require(max(b['at'] - a['at'] for a, b in pairs) < .25, 'gap in fog measurements')
        integral = sum((a['speed'] + b['speed']) * .5 * (b['at'] - a['at']) for a, b in pairs)
        out.update(mean_far_uu_s=integral / (samples[-1]['at'] - samples[0]['at']),
                   min_far=min(r['far'] for r in samples), first_age=samples[0]['age'], last_age=samples[-1]['age'])
    return {k: round(v, 6) for k, v in out.items()}


def run(lab, dll, out, limit, glass, delay, renderer):
    out.mkdir(parents=True)
    log = Path(lab.LAB) / 'dev/mod/unbound.log'
    ini = Path(lab.engine_ini('dev'))
    original = ini.read_bytes()
    frames = out / 'present.csv'
    env = dict(Rate_Limit=limit, Rate_EngineRate=0, Physics_EffectsRate=0, Physics_EffectsOffGameThread=1,
               Render_Backend='dxvk', Render_DxvkPath=renderer, Render_AntiLag=1,
               Physics_NeverWaitForEffects=1, Physics_SmoothDebris=1, Overlay_FrameRate=0, Harness_CounterLog=frames)
    if glass:
        env.update(Harness_Glass='1,0.3', Harness_GlassAhead=150, Harness_GlassKind=BURST)
    if delay:
        env.update(Harness_Delay=out / 'delay.csv', Harness_DelayFrom=11, Harness_DelayTo=18)
    game = None
    samples = []
    try:
        # The menu command gives story mode the same complete-level check as trials.
        # Stormdrain_All_SPT has a glass impact effect, so both tests include fog.
        game = lab.launch('dev', LEVEL, dll=str(dll),
                          affinity=0xFF, env={'UNBOUND_' + k: str(v) for k, v in env.items()},
                          ini={('SystemSettings', 'bDisablePhysXHardware'): 'False'})
        ready = lab.ready(game, secs=50)
        p = lab.Proc(game.pid)
        expected = 'stormdrain_p'
        require(lab.world(p)['map'].lower() == expected, 'wrong level')
        require('TdSPStoryGame' in ready, ready)
        parts = lab.streams(p)
        require(not any(want and not visible for _, _, want, visible in parts), 'level still loading')
        require(any(name.lower() == PART and visible for name, _, _, visible in parts), 'missing Gate1 fog')
        game.lost = False
        shot = lab.shot(game.pid, str(out / 'ready.png'))
        require(shot and shot[:2] == (2560, 1440), 'wrong display or missing picture')
        if not glass:
            deadline = time.monotonic() + 12
            while True:
                first = sample(p, lab.fname)
                if first and first['age'] >= 2:
                    break
                require(time.monotonic() < deadline, 'fog burst did not complete')
                time.sleep(.04)
            require(first['age'] < 2.3 and abs(first['z'] - first['height']) < 250, 'wrong fog age or checkpoint')
        start = qpc()
        wall = time.time()
        clock = time.localtime(wall)
        local_start = clock.tm_hour * 3600 + clock.tm_min * 60 + clock.tm_sec + wall % 1
        end = start + 20
        while (at := qpc()) < end:
            require(game.poll() is None and not game.lost and lab.foreground() == game.pid, 'lost game or focus')
            if not glass:
                row = sample(p, lab.fname)
                if row:
                    samples.append(dict(at=at, **row))
            time.sleep(max(0, .05 - (qpc() - at)))
        time.sleep(.6)  # allow the asynchronous recorder to flush outside the measurement
        require(lab.world(p)['map'].lower() == expected and not game.lost, 'scene changed')
        if glass:
            fog = sample(p, lab.fname)
            require(fog and abs(fog['z'] - fog['height']) < 250, 'glass test missing Gate1 fog')
        lab.shot(game.pid, str(out / 'end.png'))
    finally:
        if game:
            lab.stop(game)
        ini.write_bytes(original)
        if log.exists():
            (out / 'unbound.log').write_bytes(log.read_bytes())
        if samples:
            with (out / 'fog.csv').open('w', newline='') as f:
                writer = csv.DictWriter(f, fieldnames=samples[0].keys())
                writer.writeheader()
                writer.writerows(samples)
    text = (out / 'unbound.log').read_text(errors='replace')
    require('device: 2560x1440' in text and ' start: ready, ' in text, 'invalid level')
    require('renderer: DXVK' in text and 'effects computed beside the game thread, effects at 0 Hz' in text,
            'unexpected renderer or effects settings')
    if out.name == 'after':
        require('physics: ground fog at 62 Hz' in text and 'ground fog creation failed' not in text, 'fog not routed')
    with frames.open() as f:
        result = summary(list(csv.DictReader(f)), samples, text, start, end, local_start, glass)
    if delay:
        require('sent to picture finished' in text, 'delay probe did not finish')
    (out / 'result.json').write_text(json.dumps(result, indent=2))
    print(out.name, result, flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('test', choices=['62', '144', '500', 'uncapped', 'glass'])
    parser.add_argument('--before', type=Path, default=ROOT / 'build/f1/before')
    parser.add_argument('--after', type=Path, default=ROOT / 'build')
    parser.add_argument('--renderer', type=Path, help='lab DXVK build for both runs')
    parser.add_argument('--delay', action='store_true', help='separate input delay run with the lab mouse probe')
    args = parser.parse_args()
    from unbound_paths import LAB
    sys.path.insert(0, str(LAB / 'scripts'))
    import turn
    reason = turn.may(os.environ.get('GAME_TURN', ''))
    require(not reason, reason)
    import lab
    renderer = (args.renderer or LAB / 'rend/all_r3.dll').resolve()
    require(renderer.is_file(), 'supply the lab DXVK build with --renderer')
    builds = [args.before.resolve() / 'dinput8.dll', args.after.resolve() / 'dinput8.dll']
    require(all(dll.is_file() for dll in builds) and builds[0] != builds[1], 'two distinct test builds required')
    out = ROOT / 'build/f1' / time.strftime('%Y%m%d-%H%M%S-{}'.format(args.test))
    limit = {'uncapped': 0, 'glass': 500}.get(args.test, args.test)
    busy = LAB / 'MEASURING'
    busy.touch(exist_ok=False)
    try:
        for name, dll in zip(('before', 'after'), builds):
            run(lab, dll, out / name, limit, args.test == 'glass', args.delay, renderer)
    finally:
        busy.unlink(missing_ok=True)


if __name__ == '__main__':
    main()
