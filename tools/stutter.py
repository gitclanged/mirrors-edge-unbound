"""One matched pair of 60 s story runs, on the lab turn already held by the caller.

Use two test builds, the same DXVK and an isolated lab profile with advanced
physics. Supply the map and checkpoint separately. Optionally place the pawn
(x y z yaw) and fix the camera (x y z pitch yaw roll). Repeat with --reverse
and a fresh output directory to change which build warms the caches.
"""
import argparse
import csv
import math
import os
import re
import shutil
import sys
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def script(pawn, speed):
    lines = []
    if pawn:
        lines.append('0 place ' + ' '.join(map(str, pawn)))
    # Offline story practice cycles normal -> half -> quarter. Script
    # time is undilated with Harness.Step=0. No desktop key injection.
    for i in range({1: 0, .5: 1, .25: 2}[speed]):
        lines.extend([f'{1+i} down F9', f'{1.1+i} up F9'])
    return '\n'.join(lines + ['120 end', ''])


def intervals(rows, start, speed):
    # CounterLog uses QPC seconds immediately before Present. Keep the
    # whole interval across the end of the window, even if it's very long.
    frames = []
    for row in rows:
        at, game = float(row['at']), float(row['game'])
        if at < start:
            continue
        if frames and (at <= frames[-1][0] or game < frames[-1][1]):
            raise RuntimeError('clock moved backwards')
        frames.append((at, game))
        if at - frames[0][0] >= 60:
            break
    if len(frames) < 2 or frames[-1][0] - frames[0][0] < 60:
        raise RuntimeError('short capture')
    elapsed = frames[-1][0] - frames[0][0]
    rate = (frames[-1][1] - frames[0][1]) / elapsed
    if not math.isclose(rate, speed, rel_tol=.02):
        raise RuntimeError(f'measured game speed {rate:.3f}, expected {speed}')
    return [(b[0], (b[0] - a[0]) * 1000) for a, b in zip(frames, frames[1:])]


def measure(lab, args, tag, dll, source):
    folder = args.out / tag
    mod = folder / 'mod'
    mod.mkdir(parents=True)
    # Share no saves, settings or log between builds.
    shutil.copytree(source, Path(lab.engine_ini(tag)).parent)
    shutil.copyfile(ROOT / 'unbound.ini', mod / 'unbound.ini')
    play, tour, log = folder / 'play.txt', folder / 'camera.txt', mod / 'unbound.log'
    play.write_text(script(args.pawn, args.speed), encoding='ascii')
    frames = folder / 'present.csv'
    env = dict(UNBOUND_Harness_Play=play, UNBOUND_Harness_Out=folder / 'pawn.csv',
               UNBOUND_Harness_Step=0, UNBOUND_Harness_CounterLog=frames,
               UNBOUND_Practice_Enabled=int(args.speed != 1), UNBOUND_Practice_SlowKey='F9',
               UNBOUND_Render_DxvkPath=args.renderer, UNBOUND_Rate_Limit=args.limit, UNBOUND_Rate_LateInput=1,
               UNBOUND_Rate_CameraMotion=25, UNBOUND_Physics_EffectsRate=0,
               UNBOUND_Physics_DebrisLies=300, UNBOUND_Physics_DebrisMax=8000,
               UNBOUND_Graphics_FieldOfView=100, UNBOUND_Graphics_SceneryDistance=2,
               UNBOUND_Graphics_CharacterDetail=2, UNBOUND_Graphics_CharacterShadows=1,
               UNBOUND_Graphics_GlassReflections=3, UNBOUND_Graphics_EdgeSmoothing=3,
               UNBOUND_Graphics_FloorReflections=1, UNBOUND_Graphics_Reflections=2,
               UNBOUND_Graphics_AmbientOcclusionStrength=.6, UNBOUND_Graphics_MotionBlur=0,
               UNBOUND_Graphics_DepthOfField=0, UNBOUND_UI_SharpHUD=1,
               UNBOUND_Overlay_FrameRate=1, UNBOUND_Overlay_Detail=0, DXVK_LOG_PATH=folder)
    if args.city:
        env['UNBOUND_Graphics_CityFolder'] = args.city
    if args.delay:
        # Measure separately. The harness sends alternating in-game strafe
        # keys and checks GPU completion. Both can affect frame times.
        env.update(UNBOUND_Harness_Delay=folder / 'delay.csv', UNBOUND_Harness_DelayKey=1,
                   UNBOUND_Harness_DelayQpc=1, UNBOUND_Harness_DelayFrom=15, UNBOUND_Harness_DelayTo=45)
    if args.view:
        tour.write_text('4 @view ' + ' '.join(map(str, args.view)) + '\n', encoding='ascii')
        env['UNBOUND_Harness_Tour'] = tour
    # Explicit mode invokes Start from the menu and enables the full ready check.
    url = f'{args.map}?Game=TdGame.TdSPStoryGame?Loadcheckpoint={args.checkpoint}'
    if lab.pids() or (Path(lab.GAME) / 'unbound_dev.env').exists():
        raise RuntimeError('another game or launcher is active')
    p = lab.launch(tag, url, dll=str(dll), env=env, fullscreen=True,
                   ini={('SystemSettings', 'PhysXEnhanced'): 'True'})
    try:
        print(lab.ready(p, tag, 45), flush=True)
        proc = lab.Proc(p.pid)
        time.sleep(6)
        text = log.read_text(errors='replace')
        if ('play: started' not in text or 'ERROR play:' in text or 'renderer: DXVK (' not in text or
                (args.view and '@view ' not in text) or (args.pawn and 'play: placed at' not in text)):
            raise RuntimeError('setup failed, see ' + str(log))
        if args.near:
            spawns = re.findall(r'play: player found at ([-.0-9]+) ([-.0-9]+) ([-.0-9]+)', text)
            if not spawns or math.dist(tuple(map(float, spawns[-1])), args.near) > 250:
                raise RuntimeError('wrong checkpoint spawn')
        if args.speed != 1 and f', {int(100*args.speed)}%, pos' not in text:
            raise RuntimeError('practice speed was not applied')
        parts = [name for name, _, _, visible in lab.streams(proc) if visible]
        print(tag, 'visible parts', parts, flush=True)
        if not parts or (args.part and args.part.lower() not in {s.lower() for s in parts}):
            raise RuntimeError('required level part missing')
        start = time.perf_counter()
        while time.perf_counter() - start < 60.5:
            if (lab.paths.LAB / 'turn/OWNER').exists():
                raise RuntimeError('owner needs the game')
            if p.poll() is not None or p.lost or lab.foreground() != p.pid:
                raise RuntimeError('process stopped or lost focus')
            world = lab.world(proc)
            if not world or world['map'].lower() != args.map.lower():
                raise RuntimeError('wrong map')
            time.sleep(.25)
    finally:
        lab.stop(p)
    text = log.read_text(errors='replace')
    if 'play: died' in text or 'restart: waited' in text or 'ERROR play:' in text:
        raise RuntimeError('restart or play failure, see ' + str(log))
    if args.delay:
        summary = re.search(r'delay: \d+ of \d+ movements, .*', text)
        if not summary or not (folder / 'delay.csv').is_file():
            raise RuntimeError('missing input delay measurement')
        print(tag, summary[0], flush=True)
    with frames.open(newline='') as f:
        data = intervals(csv.DictReader(f), start, args.speed)
    with (folder / 'intervals.csv').open('w', newline='') as f:
        out = csv.writer(f)
        out.writerow(('qpc_s', 'interval_ms'))
        out.writerows(data)
    ordered = sorted(ms for _, ms in data)
    n, k = len(ordered), max(1, len(ordered) // 100)
    mean = sum(ordered) / n
    print(f'{tag} {n} frames, {1000/mean:.1f} fps, 1% low {1000*k/sum(ordered[-k:]):.1f}, '
          f'mean {mean:.3f} ms, max {ordered[-1]:.2f} ms, {sum(t > 25 for t in ordered)} over 25 ms', flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('map')
    parser.add_argument('checkpoint')
    parser.add_argument('--part', help='required visible part')
    parser.add_argument('--near', nargs=3, type=int, help='expected checkpoint spawn, within 250 units')
    parser.add_argument('--pawn', nargs=4, type=int)
    parser.add_argument('--view', nargs=6, type=int)
    parser.add_argument('--speed', type=float, choices=(1, .5, .25), default=1)
    parser.add_argument('--limit', type=float, required=True)
    parser.add_argument('--renderer', type=Path, required=True)
    parser.add_argument('--city', type=Path)
    parser.add_argument('--before', type=Path, required=True, help='test build folder')
    parser.add_argument('--after', type=Path, required=True, help='test build folder')
    parser.add_argument('--out', type=Path, required=True, help='new directory')
    parser.add_argument('--reverse', action='store_true')
    parser.add_argument('--delay', action='store_true', help='separate normal-speed pair with synthetic strafe input')
    args = parser.parse_args()
    if args.delay and args.speed != 1:
        parser.error('measure delay at normal speed')
    if os.environ.get('BESIDE_OWNER') == '1':
        parser.error('offline work only while the owner plays')
    import unbound_paths as paths
    if (paths.LAB / 'turn/OWNER').exists():
        parser.error('game unavailable')
    scripts = paths.LAB / 'scripts'
    marker = None
    if (scripts / 'turn.py').is_file():
        sys.path.insert(0, str(scripts))
        import turn
        sys.path.pop(0)
        reason = turn.may(os.environ.get('GAME_TURN', ''))
        if reason:
            parser.error(reason)
        marker = paths.LAB / 'MEASURING'
    import lab
    source = Path(lab.engine_ini('dev')).parent
    if not (source / 'TdEngine.ini').is_file():
        parser.error('missing dev profile')
    args.renderer = args.renderer.resolve(strict=True)
    if args.city:
        args.city = args.city.resolve(strict=True)
    builds = [('before', args.before), ('after', args.after)]
    for _, folder in builds:
        if (folder / 'obj/mode.txt').read_text().strip() != 'test' or not (folder / 'dinput8.dll').is_file():
            parser.error('need two test builds')
    if args.before.resolve() == args.after.resolve():
        parser.error('choose different builds')
    args.out = args.out.resolve()
    args.out.mkdir(parents=True)
    lab.LAB = str(args.out)
    if args.reverse:
        builds.reverse()
    if marker:
        marker.touch(exist_ok=False)
    try:
        for tag, folder in builds:
            measure(lab, args, tag, (folder / 'dinput8.dll').resolve(), source)
    finally:
        if marker:
            marker.unlink(missing_ok=True)


if __name__ == '__main__':
    main()
