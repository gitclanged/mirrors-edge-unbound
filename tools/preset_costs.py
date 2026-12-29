"""Lab-only comparison with Unbound Frames. See docs/dev/PRESETS.md. Never touches a player's profile."""
import argparse
import collections
import contextlib
import csv
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import threading
import time

import lab

ROOT = Path(__file__).resolve().parents[1]
LAB = lab.paths.LAB
SCRIPTS = LAB / 'scripts'
CLOCK = time.perf_counter
TURN = 'presets'
ROOF = 'Edge_p?Loadcheckpoint=SWAT_Response?Game=TdGame.TdSPStoryGame'
CAMERA = '-28500 2220 7280 -2350 6350'
REFERENCE = 'FRAMES'
RESTART = ('AntiAliasing', 'ContactShadows', 'ShadowQuality', 'HighPrecision')
# The city takes 0.2 to 0.7 s to load after every switch, so it gets launches of its own with the value set from the start.
CITY = ('GlassReflections', '3')
CITY_MAPS = ('escape', 'edge')
EXTRA = (('GlassReflections', '2'), ('SceneryDistance', '1'), ('SceneryDistance', '2'))
TURN_SECONDS = 575
LIMIT = 3 * TURN_SECONDS + 300
KEYS = ('avg_fps', 'low1_fps', 'frame_ms', 'gpu_ms', 'render_ms')


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def read_table():
    source = (ROOT / 'src/ui/menu.cpp').read_text(encoding='utf-8-sig')
    raw = source.split('constexpr Pair values[] = {')[1].split('};')[0]
    table = re.findall(r'\{\s*"(\w+)",\s*"(\d+)",\s*"(\d+)"\s*\}', raw)
    require(len(table) == raw.count('{') and len(table) >= 18, 'check the preset table')
    sections = {k: section for section,k in re.findall(
        r'\{(?:Game|Video|PresetOnly),\s*"(\w+)",\s*"(\w+)"', source)}
    frames = {k: a for k, a, _ in table}
    require(len(frames) == len(table), 'a setting stands twice in the preset table')
    # The counterpart of a setting already at its best in Frames is Original.
    other = {k: b if a != b else '0' for k, a, b in table}
    require(set(frames)-set(sections) == {'AntiAliasing'}, 'check setting sections')
    return sections, frames, other


def own_value(job):
    return CITY[1] if job == CITY[0] else OTHER[job]


def plan(other, repeat):
    # Compare the same part of a reference flight. Change which third each live
    # key visits so a moving scene is not sampled at just one point on the route.
    require(set(RESTART) <= set(other), 'a setting with its own launch is not in the preset table')
    live = [(k, v) for k, v in other.items() if k not in RESTART and (k, v) != CITY]
    live += [x for x in EXTRA if x not in live]
    whole = [(k, other[k]) for k in RESTART] + [CITY]
    groups = []
    for i in range(2):
        items = live[i::2]
        start = round(repeat * len(items) / 3)
        groups.append((f'live{i}', items[start:] + items[:start]))
    planned = collections.Counter(whole + [x for _, items in groups for x in items])
    twice = [f'{k}={v}' for (k, v), n in planned.items() if n > 1]
    require(not twice, 'twice in the plan: ' + ', '.join(twice))
    jobs = [(k, []) for k, _ in whole] + groups
    if repeat == 1:
        jobs.reverse()
    jobs.insert((0, len(jobs), len(jobs) // 2)[repeat], (REFERENCE, []))
    return jobs


def expected_seconds(items):
    # Start 12, flight 20, change of level 5, writing and closing 3. Then the roof.
    return 40 + (len(items) * 3 if items else 10)


def slots(items):
    for i, (key, value) in enumerate(items):
        yield key, value, 11 + i * 9 / len(items), 11 + (i+1) * 9 / len(items)


def digest(path):
    with path.open('rb') as f:
        return hashlib.file_digest(f, 'sha256').hexdigest()


def control(*args):
    timeout = 12 if args[0] == 'done' else max(1, DEADLINE - CLOCK())
    subprocess.run([lab.paths.PYTHON, '-B', str(SCRIPTS / 'turn.py'), *args], check=True, timeout=timeout)


@contextlib.contextmanager
def turn():
    # Line up with the other workers. Waiting does not count against the time of the test.
    global DEADLINE
    if not (SCRIPTS / 'turn.py').is_file():
        require(not lab.pids(), 'screen busy, run later')
        yield min(DEADLINE, CLOCK() + TURN_SECONDS)
        return
    sys.path.insert(0, str(SCRIPTS))
    import turn as queue
    since = CLOCK()
    marker = LAB / 'MEASURING'
    try:
        while (code := subprocess.run([lab.paths.PYTHON, '-B', str(SCRIPTS/'turn.py'), 'take', TURN, '10']).returncode) == 3:
            pass
        require(code == 0, 'no turn, run later')
        DEADLINE += CLOCK() - since
        require(not marker.exists() and not lab.pids(), 'screen busy, run later')
        os.environ['GAME_TURN'] = TURN
        marker.touch(exist_ok=False)
        try:
            yield min(DEADLINE, CLOCK() + TURN_SECONDS)
        finally:
            marker.unlink(missing_ok=True)
    finally:
        # A place left in the queue after a failed take would block everybody's next run.
        (Path(queue.D) / f'q_{TURN}.json').unlink(missing_ok=True)
        control('done', TURN)


def check(p):
    require(p.poll() is None and lab.foreground() == p.pid and not p.lost, 'game interrupted or lost focus')


def watch(p, until):
    while p.poll() is None:
        if CLOCK() > until or (LAB / 'turn/OWNER').exists() or any(
                lab.u.GetAsyncKeyState(k) & 0x8000 for k in (1, 2, 4, 13, 27, 32, *range(37, 41), *range(48, 91))):
            print('Stopping the test for timeout, owner or input.', flush=True)
            lab.stop(p)
            return
        time.sleep(.04)


def wait_for(p, predicate, seconds, what):
    last = CLOCK() + seconds
    while CLOCK() < last:
        check(p)
        if predicate():
            return
        time.sleep(.025)
    raise RuntimeError('timeout waiting for ' + what)


def event(pid, name):
    lab.k.OpenEventW.restype = lab.W.HANDLE
    lab.k.SetEvent.argtypes = lab.k.CloseHandle.argtypes = [lab.W.HANDLE]
    handle = lab.k.OpenEventW(2, False, f'unbound_{name}_{pid}')
    require(handle, 'missing event ' + name)
    try:
        require(lab.k.SetEvent(handle), 'failed event ' + name)
    finally:
        lab.k.CloseHandle(handle)


def profile(root, source):
    lab.LAB = str(root)
    user = root / 'dev/user'
    mod = root / 'dev/mod'
    mod.mkdir(parents=True, exist_ok=True)
    shutil.copytree(source, user, dirs_exist_ok=True)
    shutil.copyfile(ROOT / 'unbound.ini', mod / 'unbound.ini')
    raw = Path(lab.engine_ini('dev')).read_bytes()
    ini = raw.decode('utf-16' if raw.startswith((b'\xff\xfe', b'\xfe\xff')) else 'latin1').lower().splitlines()
    for key in ('detailmode=3', 'maxanisotropy=16', 'qualitybloom=true', 'shadowfilterqualitybias=2',
                'enablehighpolychars=true', 'physxenhanced=true'):
        require(key in ini, 'need a lab profile saved with HIGHEST and PhysX on, missing ' + key)
    return mod


def check_city(folder):
    source = (ROOT / 'src/render/city_file.h').read_text(encoding='utf-8-sig')
    version = re.search(r'kFileVersion = (\d+)', source)
    require(version, 'check the version of the prepared files')
    for name in CITY_MAPS:
        path = folder / (name + '.pack')
        require(path.is_file(), f'no prepared city: {path}')
        with path.open('rb') as f:
            head = f.read(32)
        require(len(head) == 32 and head[:8] == b'MECPACK\0', f'not a prepared city: {path}')
        found, = struct.unpack_from('<I', head, 8)
        size, = struct.unpack_from('<Q', head, 24)
        require(found == int(version[1]), f'{path} has version {found}, this build reads {version[1]}')
        require(size == path.stat().st_size, f'incomplete file: {path}')


def city_shown(log, name):
    """True once all buildings of this map are there. Anything that brings back the still picture ends the run."""
    bad = re.search(r'GlassReflections: (all buildings (not possible|off)|preparing the city|no prepared city for ('
                    + '|'.join(CITY_MAPS) + r')\b).*', log)
    require(not bad, 'the city is not shown: ' + (bad[0].strip() if bad else ''))
    return f'GlassReflections: all buildings of {name} after ' in log


def capture(args, repeat, job, items, deadline):
    prefix = f'{repeat+1}-{job}'
    print(prefix, flush=True)
    folder = args.out / prefix
    folder.mkdir()
    mod = profile(args.out / 'instance', args.profile)
    log = mod / 'unbound.log'
    log.unlink(missing_ok=True)
    commands = folder / 'input.txt'
    data = dict(FRAMES)
    city = job == CITY[0]
    if job in RESTART or city:
        data[job] = own_value(job)
    samples = int(data.pop('AntiAliasing')) or 1
    config = {f'UNBOUND_{SECTION[k]}_{k}': v for k, v in data.items()}
    config.update(UNBOUND_Render_Backend='dxvk', UNBOUND_Render_DxvkPath=args.renderer,
                  UNBOUND_Graphics_CityFolder=args.city,
                  UNBOUND_Overlay_FrameRate=0, UNBOUND_Harness_Gpu=folder / 'gpu.csv',
                  UNBOUND_Harness_GpuFrom=0, UNBOUND_Harness_GpuTo=1200, UNBOUND_Harness_MirrorOnly=1,
                  UNBOUND_Harness_TourControl=commands, DXVK_LOG_PATH=folder,
                  DXVK_SHADER_CACHE_PATH=args.out, DXVK_STATE_CACHE_PATH=args.out)
    require(not lab.pids() and not (Path(lab.GAME) / 'unbound_dev.env').exists(), 'another game or launcher')
    require(not any(k.lower().startswith(('unbound_graphics_', 'unbound_physics_', 'unbound_rate_',
                'unbound_modules_', 'unbound_harness_')) for k in os.environ), 'clear inherited UNBOUND_* overrides')
    p = lab.launch('dev', lab.FLYBY, dll=str(args.dll), env=config, res=(2560, 1440),
                   ini={('SystemSettings', 'MaxMultisamples'): samples})
    try:
        threading.Thread(target=watch, args=(p, min(deadline, CLOCK()+95)), daemon=True).start()
        proc = lab.Proc(p.pid)
        text = lambda: log.read_text(errors='replace') if log.exists() else ''
        require(digest(mod / 'dinput8.dll') == args.hash, 'wrong DLL')
        end = CLOCK() + 35
        while CLOCK() < end and p.poll() is None:
            w = lab.world(proc)
            if w and w['map'].lower() == 'escape_p' and .3 < w['time'] < 7 and w['fg']:
                break
            time.sleep(.05)
        else:
            raise RuntimeError('ChaseFlyby not loaded')
        if p.lost:
            # Only the launcher has run. Restart the focus check before collecting any window.
            match = re.search(r'pid (\d+)', str(p.lost))
            task = subprocess.check_output(['tasklist','/fi','pid eq '+match[1],'/fo','csv','/nh'],
                                           text=True,errors='ignore') if match else ''
            allowed = {'explorer.exe', os.environ.get('UNBOUND_LAUNCHER', '').lower()}
            require(task.split('"')[1].lower() in allowed if '"' in task else False, 'unexpected foreground change')
            p.lost = False
            time.sleep(.6)
        check(p)
        header = text()
        needed = ['module Menu: on', 'module HarnessGpu: on', 'Menu: ready', '2560x1440', str(args.renderer)]
        for line in needed + ['module CityMirrors: on'] * city:
            require(line.lower() in header.lower(), 'missing in log: ' + line)

        def command(line):
            commands.write_text(line, encoding='ascii')
            previous = text().count(line+' |')
            event(p.pid, 'tour')
            wait_for(p, lambda: text().count(line+' |') > previous, 1, 'command '+line)

        def fly_to(t):
            while True:
                check(p)
                world = lab.world(proc)
                require(world and world['map'].lower() == 'escape_p', 'flight ended early')
                if world['time'] >= t:
                    return world['time']
                time.sleep(.004)

        fly_to(9)
        require(any(s[3] for s in lab.streams(proc)), 'no visible level in flight')
        windows = []
        shown = {}
        if city:
            t = fly_to(10.7)
            require(city_shown(text(), 'escape'), 'all buildings of escape not there before the flight window')
            shown['escape'] = t
        label = job if items or job == REFERENCE else f'{job}={own_value(job)}'
        for k, value, start, stop in slots(items):
            require(fly_to(start) < start+.06, 'missed flight window')
            command(f'@preview {k} {value}')
            windows.append(['flight', f'{k}={value}', start+.16, stop-.08])
            fly_to(stop-.07)
            command(f'@preview {k} {FRAMES[k]}')
        if not items:
            windows.append(['flight', label, 11, 20])
        fly_to(20.10)
        cut = CLOCK()
        # The change of level can block while loading, so wait for the map itself.
        commands.write_text('open '+ROOF,encoding='ascii')
        event(p.pid, 'tour')
        wait_for(p, lambda: (lab.world(proc) or {}).get('map','').lower() == 'edge_p', 23, 'roof')
        time.sleep(.85)
        command('@ready')
        wait_for(p, lambda: 'tour: level ready after travel' in text(), 22, 'roof readiness')
        command('@hold')
        command('@view '+CAMERA)
        time.sleep(.75)
        if city:
            wait_for(p, lambda: city_shown(text(), 'edge'), 10, 'all buildings of edge')
            shown['edge'] = CLOCK()
            time.sleep(.22)
        for k, value in items or [(None, None)]:
            if k:
                command(f'@preview {k} {value}')
                time.sleep(.22)
            check(p)
            start = CLOCK()
            time.sleep(2.65 if k else 10.12)
            check(p)
            windows.append(['roof', f'{k}={value}' if k else label, start, CLOCK()])
            if k:
                command(f'@preview {k} {FRAMES[k]}')
        event(p.pid, 'gpu_stop')
        wait_for(p, lambda: 'frames written to' in text(), 10, 'GPU samples')
        if city:
            city_shown(text(), 'edge')
        (folder / 'windows.json').write_text(json.dumps(dict(cut=cut, windows=windows, city=shown, dll=args.hash)))
    finally:
        if p.poll() is None:
            lab.stop(p)
        if log.exists():
            shutil.copyfile(log, folder / 'unbound.log')


def stats(data, cut, scene, start, stop):
    import numpy as np
    t, frame, gpu, end, render = data
    x = t if scene == 'flight' else end
    where = (end < cut) if scene == 'flight' else (end > cut)
    ids = np.flatnonzero(where & (x >= start) & (x < stop))
    require(len(ids) > 100 and np.all(np.diff(frame[ids]) == 1), 'short sample or missing frame')
    dt = np.diff(end[ids]) * 1000
    require(dt.min() > 0 and dt.sum() >= 960 * (stop - start), 'incomplete time span')
    return [1000/dt.mean(), 1000/np.sort(dt)[-max(1,len(dt)//100):].mean(), dt.mean(),
            gpu[ids[1:]].mean()/1000, render[ids[1:]].mean()/1000]


def load(folder):
    import numpy as np
    w = json.loads((folder/'windows.json').read_text())
    log = (folder/'unbound.log').read_text(errors='replace')
    missing = set()
    last = None
    for line in log.splitlines():
        if '@preview ' in line:
            last = '='.join(line.split('@preview ')[1].split()[:2])
        if 'unknown live setting or value for ' in line:
            require(last, 'unmatched preview')
            missing.add(last)
    a = np.loadtxt(folder/'gpu.csv', skiprows=1, delimiter=',', usecols=(0,1,2,16,17)).T
    return a, w, missing


def check_city_capture(folder, w):
    """The windows count only while the city is in the glass."""
    log = (folder/'unbound.log').read_text(errors='replace')
    require(all(city_shown(log, name) for name in CITY_MAPS), f'{folder.name}: the city was not shown in both levels')
    order = [log.find(x) for x in ('all buildings of escape after ', ': open '+ROOF, 'all buildings of edge after ')]
    require(-1 not in order and order == sorted(order), f'{folder.name}: the city came in the wrong level')
    for scene, label, start, _ in w['windows']:
        seen = w.get('city', {}).get('escape' if scene == 'flight' else 'edge')
        require(seen is not None and seen <= start, f'{folder.name}: {scene} sampled before the city was there')


def analyze(root):
    import numpy as np
    results = [root/'windows.csv', root/'costs.csv']
    for path in results:
        path.unlink(missing_ok=True)
    table = collections.defaultdict(list)
    missed = collections.Counter()
    samples = []
    for i in range(3):
        reference, base, _ = load(root/f'{i+1}-{REFERENCE}')
        roof = next(w[2:] for w in base['windows'] if w[0] == 'roof')
        for job, items in plan(OTHER, i):
            folder = root/f'{i+1}-{job}'
            data, w, missing = load(folder)
            require(w['dll'] == base['dll'], 'mixed DLLs')
            labels = [f'{k}={v}' for k, v in items] or [job if job == REFERENCE else f'{job}={own_value(job)}']
            require([x[:2] for x in w['windows']] == [[scene, x] for scene in ('flight', 'roof') for x in labels],
                    f'{folder.name}: windows do not match the plan')
            if job == CITY[0]:
                check_city_capture(folder, w)
            for scene, label, a, b in w['windows']:
                if label in missing:
                    print('unavailable', i+1, scene, label)
                    missed[scene,label] += 1
                    continue
                try:
                    values = stats(data, w['cut'], scene, a, b)
                    control_window = [a,b] if scene == 'flight' else roof
                    ref = stats(reference, base['cut'], scene, *control_window)
                except RuntimeError as e:
                    raise RuntimeError(f'{folder.name} {scene} {label}: {e}') from e
                samples.append([i+1,scene,label,a,b,*values,*ref])
                table[scene,label].append(values+ref)
    costs = []
    for (scene,label), rows in sorted(table.items()):
        require(len(rows)==3, 'incomplete repeats for '+label)
        mean = np.mean(rows, axis=0)
        costs.append([scene,label,3,*mean,*(mean[2:5]-mean[7:10])])
    require(all(n == 3 for n in missed.values()), 'a setting was available in some repeats only')
    require(np.isfinite([r[3:] for r in costs]).all(), 'a cost is not a number')
    # Everything is checked. Only now may a file appear that looks like a result.
    reference_keys = ['reference_'+k for k in KEYS]
    heads = [['repeat','place','setting','start','stop',*KEYS,*reference_keys],
             ['place','setting','runs',*KEYS,*reference_keys,'extra_frame_ms','extra_gpu_ms','extra_render_ms']]
    for path, head, rows in zip(results, heads, (samples, costs)):
        draft = path.with_suffix('.tmp')
        with draft.open('w', newline='') as out:
            csv.writer(out).writerows([head, *rows])
        os.replace(draft, path)
    print(root/'costs.csv')


def main():
    global DEADLINE, SECTION, FRAMES, OTHER
    DEADLINE = CLOCK()+LIMIT
    SECTION, FRAMES, OTHER = read_table()
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--dll', type=Path, default=ROOT/'build/dinput8.dll')
    p.add_argument('--renderer', type=Path, help='the d3d9.dll to measure, required for a run')
    p.add_argument('--city', type=Path, help='folder with the prepared escape.pack and edge.pack, required for a run')
    p.add_argument('--profile', type=Path, help='isolated lab user directory saved at HIGHEST')
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--analyze', action='store_true', help='recompute the CSV files offline')
    args = p.parse_args()
    args.out = args.out.resolve()
    if args.analyze:
        settings = json.loads((args.out/'settings.json').read_text())
        FRAMES, OTHER = settings['frames'], settings['other']
        analyze(args.out)
        return
    for name in ('renderer', 'city', 'profile'):
        if not getattr(args, name):
            p.error(f'--{name} is required')
    jobs = [plan(OTHER, i) for i in range(3)]
    args.city = args.city.resolve(strict=True)
    check_city(args.city)
    args.dll = args.dll.resolve(strict=True)
    args.renderer = args.renderer.resolve(strict=True)
    args.profile = args.profile.resolve(strict=True)
    require(args.dll.name.lower() == 'dinput8.dll', 'specify the DLL of the mod')
    require('obs64.exe' not in subprocess.check_output(['tasklist','/fi','imagename eq obs64.exe'],
                                                      text=True, errors='replace').lower(), 'OBS is running')
    args.hash = digest(args.dll)
    this = json.loads(json.dumps(dict(frames=FRAMES,other=OTHER,dll=args.hash,
        renderer=digest(args.renderer),city=str(args.city),camera=CAMERA)))
    if args.out.exists():       # go on with a run that was stopped, whole rounds only
        require(json.loads((args.out/'settings.json').read_text()) == this, 'the output folder belongs to another build or plan')
    else:
        args.out.mkdir(parents=True)
        (args.out/'settings.json').write_text(json.dumps(this,indent=2))
    done = [all((args.out/f'{i+1}-{job}'/'windows.json').exists() for job, _ in jobs[i]) for i in range(3)]
    for i in range(3):
        require(done[i] or not list(args.out.glob(f'{i+1}-*')), f'round {i+1} is incomplete, delete its folders {i+1}-* first')
    print('about %.0f minutes' % (sum(expected_seconds(x) for i, turns in enumerate(jobs) if not done[i] for _, x in turns) / 60), flush=True)
    for i in range(3):
        if done[i]:
            continue
        with turn() as deadline:
            for job, items in jobs[i]:
                require(deadline-CLOCK() > expected_seconds(items)+10, 'out of time, partial logs retained')
                capture(args, i, job, items, deadline)
    # The screen is free again. Cooperate with the next worker during analysis.
    if (SCRIPTS / 'turn.py').is_file():
        control('build')
    time_left = DEADLINE - CLOCK()
    require(time_left > 2, 'out of time, use --analyze on the saved logs')
    cmd = [lab.paths.PYTHON, '-B', __file__, '--analyze', '--out', str(args.out)]
    if (SCRIPTS / 'quietrun.py').is_file():
        cmd[:0] = [lab.paths.PYTHON, '-B', str(SCRIPTS/'quietrun.py'), str(int(time_left))]
    subprocess.run(cmd, timeout=time_left, check=True)


if __name__ == '__main__':
    main()
