"""Driver only. Six matching views with glass off, old 3 and new 3, at most 120 seconds.
Use --list without a game. See docs/dev/GLASS.md for preparation and limitations.
"""
import argparse
import csv
import os
from pathlib import Path
import shutil
import struct
import sys
import threading
from time import monotonic, sleep

ROOT = Path(__file__).resolve().parents[2]
LEVEL = 'Edge_p?Loadcheckpoint=SWAT_Response?Game=TdGame.TdSPStoryGame'
CAMERAS = (
    ('01-front', '@view -28500 2220 7280 -2350 6350'),
    ('02-bevel', '@view -27646 1135 7100 -1850 12400'),
    ('03-terrace', '@view 32208 -4811 15261 0 0'),
    ('04-tower', '@view 76935 -23381 30400 1900 24576'),
    ('05-flats', '@view 21990 17366 7026 0 32768'),
    ('06-oblique', '@view 23290 20600 7724 -1500 -23250'),
    ('07-shops', '@view -32687 11659 -3062 0 24576'),
    ('08-mid', '@view -33850 2440 7100 1000 28960'),
    ('09-vista', '@view -10600 183840 18641 0 25550'),
    ('10-far', '@view -11295 -1929 6624 0 49152'),
)
# Cover the five problem crops and the windows below the billboard.
VIEWS = tuple(CAMERAS[k] for k in (1, 2, 4, 5, 7, 8))


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def check_pack(path, version):
    with path.open('rb') as f:
        data = f.read(32)
    require(len(data) == 32 and data[:8] == b'MECPACK\0' and struct.unpack_from('<I', data, 8)[0] == version
            and struct.unpack_from('<Q', data, 24)[0] == path.stat().st_size, f'need complete v{version} {path}')


def event(lab, pid, name):
    lab.k.OpenEventW.restype = lab.W.HANDLE
    lab.k.SetEvent.argtypes = lab.k.CloseHandle.argtypes = [lab.W.HANDLE]
    handle = lab.k.OpenEventW(2, False, f'unbound_{name}_{pid}')
    require(handle, 'missing ' + name)
    try:
        require(lab.k.SetEvent(handle), 'cannot signal ' + name)
    finally:
        lab.k.CloseHandle(handle)


def capture(lab, folder, files, mode, deadline, record):
    dll, renderer, city = files
    mod = folder / 'instance/dev/mod'
    log, control = mod / 'unbound.log', folder / 'input.txt'
    lab.LAB = str(folder / 'instance')
    env = dict(UNBOUND_Render_Backend='dxvk', UNBOUND_Render_DxvkPath=renderer,
               UNBOUND_Graphics_CityFolder=city, UNBOUND_Graphics_GlassReflections=mode,
               UNBOUND_Overlay_FrameRate=0, UNBOUND_Harness_TourControl=control, UNBOUND_Harness_Shots=folder,
               DXVK_LOG_PATH=folder, DXVK_SHADER_CACHE_PATH=folder, DXVK_STATE_CACHE_PATH=folder)
    owner = lab.paths.LAB / 'turn/OWNER'
    require(not owner.exists() and not lab.pids() and not (Path(lab.GAME) / 'unbound_dev.env').exists(),
            'owner, game or launcher active')
    # lab.launch can itself take 43 seconds if Steam fails to start.
    require(monotonic() + 44 < deadline, 'no time for another launch')
    p = lab.launch('dev', LEVEL, dll=str(dll), env=env)

    def watch():
        while p.poll() is None:
            if monotonic() >= deadline or owner.exists() or any(
                    lab.u.GetAsyncKeyState(k) & 0x8000 for k in (1, 2, 4, 13, 27, 32, *range(37, 41), *range(48, 91))):
                p.terminate()
                return
            sleep(.05)

    def check():
        require(monotonic() < deadline and p.poll() is None and not p.lost and lab.foreground() == p.pid,
                'timed out, interrupted or lost focus')

    def wait(test, seconds, what):
        end = min(monotonic() + seconds, deadline)
        while monotonic() < end:
            check()
            if test():
                return
            sleep(.025)
        raise RuntimeError('timeout waiting for ' + what)

    def text():
        return log.read_text(errors='replace')

    def command(line):
        control.write_text(line, encoding='ascii')
        prior = text().count(line + ' |')
        event(lab, p.pid, 'tour')
        wait(lambda: text().count(line + ' |') > prior, 1.5, line)

    def shown():
        messages = text()
        require(not any('GlassReflections: ' + s in messages for s in
                        ('all buildings off', 'all buildings not possible', 'no prepared city for edge')),
                'renderer or prepared map unavailable')
        return 'GlassReflections: all buildings of edge after ' in messages

    try:
        threading.Thread(target=watch, daemon=True).start()
        lab.ready(p, secs=min(27, deadline - monotonic()))
        proc = lab.Proc(p.pid)
        require((lab.world(proc) or {}).get('map', '').lower() == 'edge_p', 'wrong map')
        command('@hold')
        if mode == 3:
            wait(shown, 10, 'the prepared city')
        for i, (name, view) in enumerate(VIEWS):
            command(view)
            sleep(.35)
            check()
            stats = lab.stats(lab.record(p.pid, 1.25))
            check()
            require(stats and (mode != 3 or shown()), 'no valid frame sample or lost city')
            # Read back after timing. The directory is new, so every shot is new.
            shot = folder / f'shot{i}.bmp'
            event(lab, p.pid, 'shot')
            wait(lambda: shot.is_file() and shot.stat().st_size == 54 + 2560 * 1440 * 4, 2, str(shot))
            check()
            record([folder.name, name, view, shot.name, stats['frames'], stats['avg'], stats['low1'],
                    1000 / stats['avg'], stats['p99_ms']])
    finally:
        lab.stop(p)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--list', action='store_true')
    parser.add_argument('--before-version', type=int, choices=(2, 4), default=4, help='pack version of the reference build')
    parser.add_argument('--profile', type=Path, help='isolated lab user directory')
    parser.add_argument('--out', type=Path, help='a new directory')
    for key in ('before', 'after'):
        parser.add_argument('--' + key, nargs=3, type=Path, metavar=('DINPUT8', 'D3D9', 'CITY_FOLDER'))
    args = parser.parse_args()
    if args.list:
        print(LEVEL)
        for name, line in VIEWS:
            print(name, line)
        return
    if not all((args.out, args.profile, args.before, args.after)):
        parser.error('supply --out, --profile, --before and --after or use --list')
    deadline = monotonic() + 108  # lab.stop may take 10 s, plus a final sample
    sys.path.insert(0, str(ROOT / 'tools'))
    import lab
    require(not any(k.lower().startswith(('unbound_graphics_', 'unbound_physics_', 'unbound_rate_',
                'unbound_modules_', 'unbound_harness_')) for k in os.environ), 'clear inherited UNBOUND overrides')
    runs = []
    for label, files, version, mode in [('off', args.after, 5, 0),
                                        ('before', args.before, args.before_version, 3),
                                        ('after', args.after, 5, 3)]:
        dll, renderer, city = [path.resolve() for path in files]
        require(dll.name.lower() == 'dinput8.dll' and dll.is_file() and renderer.is_file(), 'missing build')
        if mode == 3:
            check_pack(city / 'edge.pack', version)
        runs.append((args.out.resolve() / label, (dll, renderer, city), mode))
    require(not args.out.resolve().is_relative_to(args.profile.resolve()), 'keep output outside the profile')
    args.out.mkdir(parents=True)
    for folder, _, _ in runs:
        mod = folder / 'instance/dev/mod'
        mod.mkdir(parents=True)
        shutil.copytree(args.profile, mod.parent / 'user')
        shutil.copyfile(ROOT / 'unbound.ini', mod / 'unbound.ini')
    with (args.out / 'frames.csv').open('w', newline='') as out:
        def record(row):
            csv.writer(out).writerow(row)
            out.flush()
        record(['run', 'name', 'view', 'image', 'frames', 'avg_fps', 'low1_fps', 'avg_ms', 'p99_ms'])
        for folder, files, mode in runs:
            capture(lab, folder, files, mode, deadline, record)


if __name__ == '__main__':
    main()
