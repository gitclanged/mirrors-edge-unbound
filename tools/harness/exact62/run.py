"""Run one tape using lab.launch. Run only inside your own turn, with UNBOUND_LAB set."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import sys
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / 'tools'))
import exact62
import lab

BASE = ROOT / 'build/exact62'


def fingerprint(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()


def preset(name):
    table = (ROOT / 'src/ui/menu.cpp').read_text(encoding='utf8').split('constexpr Pair values[] = {')[1].split('};')[0]
    env = {}
    for key, frames, ultra in re.findall(r'\{"(\w+)",\s*"(\d+)",\s*"(\d+)"\}', table):
        if key == 'AntiAliasing':
            continue
        section = ('Rate' if key == 'SmoothAnimation' else
                   'Physics' if key in ('DebrisMax','DebrisLies','EffectsRate') else 'Graphics')
        env[f'UNBOUND_{section}_{key}'] = frames if name == 'frames' else ultra
    if not env:
        raise ValueError('cannot find preset links')
    return env


def run(tag, tape, mode, level='TT_EdgeA01_p', limit=0, quality='frames', pictures=False,
        renderer=None, city=None, timeout=55, mouse='default', game_smoothing=None,
        loading_rate=0, settle_steps=63, overrides=None, frames=0):
    if not os.environ.get('UNBOUND_LAB') or not os.environ.get('GAME_TURN'):
        raise RuntimeError('set UNBOUND_LAB and obtain a game turn first')
    if not re.fullmatch(r'[A-Za-z0-9_-]+', tag):
        raise ValueError('unsafe run name')
    if mode not in ('reference','legacy','engine62') or quality not in ('frames','ultra'):
        raise ValueError('unknown configuration')
    if mouse not in ('default','smooth','stock','off') or mode == 'reference' and mouse != 'default':
        raise ValueError('invalid mouse control')
    if frames and (pictures or not 1 <= frames <= 62):
        raise ValueError('frames needs step dispatch and 1 to 62 steps per picture')
    if '?' not in lab.trial(level):
        raise ValueError('use a trial or a chapter with checkpoint and game mode')
    dll = BASE / ('reference' if mode == 'reference' else 'candidate') / 'dinput8.dll'
    folder = BASE / 'runs' / tag
    folder.mkdir(parents=True)
    lab.LAB = str(BASE / 'inst')
    instance = 'test'
    src = Path(os.environ['UNBOUND_LAB']) / "inst/dev/user/EA Games/Mirror's Edge/TdGame"
    dst = Path(lab.engine_ini(instance)).parent.parent
    for f in ('Config/TdEngine.ini','Config/TdInput.ini','Savefiles/micro.dat'):
        (dst/f).parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(src/f,dst/f)
    if game_smoothing is not None:
        lab.ini_set(str(dst/'Config/TdInput.ini'),{('Engine.PlayerInput','bEnableMouseSmoothing'):str(game_smoothing)})
    mod = Path(lab.LAB) / instance / 'mod'
    mod.mkdir(parents=True, exist_ok=True)
    log = mod / 'unbound.log'
    log.unlink(missing_ok=True)
    (mod/'unbound.ini').write_bytes(b'')
    profile = {'tag':tag, 'level':level, 'quality':quality, 'mode':mode, 'limit':limit, 'pictures':pictures, 'mouse':mouse,
               'dll':fingerprint(dll), 'steps':tape and tape.steps, 'metadata':tape and tape.metadata}
    if tape:
        tape.save(folder/'input.txt')
    env = dict(UNBOUND_Harness_Out=folder/'trace.txt',
               UNBOUND_Harness_LoadingRate=loading_rate, UNBOUND_Harness_SettleSteps=settle_steps,
               UNBOUND_Harness_PlayPictures=int(pictures), UNBOUND_Overlay_FrameRate=0,
               UNBOUND_Rate_EngineRate=62 if mode == 'engine62' else 0, UNBOUND_Rate_Limit=limit,
               DXVK_LOG_PATH=folder, DXVK_SHADER_CACHE_PATH=BASE, DXVK_STATE_CACHE_PATH=BASE)
    if frames:
        # A floating point back buffer cannot be read as SDR. Both sides then show the same tone mapping.
        env.update(UNBOUND_Harness_Frames=folder/'frames.raw', UNBOUND_Harness_FramesEvery=frames,
                   UNBOUND_Graphics_HDR='off')
    # Without a tape the DLL records real play from the tape's first step into input.txt.
    env['UNBOUND_Harness_Play' if tape else 'UNBOUND_Harness_Record'] = folder/'input.txt'
    if game_smoothing is not None:
        env['UNBOUND_Harness_GameSmoothing'] = int(str(game_smoothing).lower() == 'true')
    if mode != 'reference':
        env.update(preset(quality))
        if mouse == 'smooth':
            env['UNBOUND_Input_MouseSmoothing'] = 1
        if mouse == 'off':
            env['UNBOUND_Input_MouseSmoothing'] = 0
        if mouse == 'stock':
            env['UNBOUND_Modules_MouseTurn'] = 0
        if city:
            env['UNBOUND_Graphics_CityFolder'] = city
        if renderer:
            profile['renderer'] = fingerprint(Path(renderer))
            target = mod/'unbound/d3d9.dll'
            target.parent.mkdir(exist_ok=True)
            shutil.copyfile(renderer, target)
            env['UNBOUND_Render_DxvkPath'] = renderer
    profile['game_smoothing'] = game_smoothing
    if frames and mode != 'reference':
        env['UNBOUND_Graphics_HighPrecision'] = 0   # its back buffer holds floating point values
    env.update(overrides or {})
    profile['env'] = {k:str(v) for k,v in env.items()}
    ini = {('SystemSettings','MaxMultisamples'):4 if quality == 'ultra' else 1,
           ('SystemSettings','bDisablePhysXHardware'):'False'}
    if (Path(lab.GAME)/'unbound_dev.env').exists() or lab.pids():
        raise RuntimeError('instance in use')
    begin = time.monotonic()
    p = lab.launch(instance,level,dll=str(dll),env=env,ini=ini)
    try:
        profile['foreground'] = []
        previous = None
        profile['pid'] = p.pid
        if fingerprint(mod/'dinput8.dll') != profile['dll']:
            raise RuntimeError('DLL hash mismatch')
        while p.poll() is None and time.monotonic() - begin < timeout:
            text = log.read_text(errors='replace') if log.exists() else ''
            state = ('done' if 'exact62: done,' in text else 'playing' if 'exact62: begin,' in text
                     else 'ready' if ' start: ready, ' in text else 'loading')
            current = state, lab.foreground() == p.pid
            if current != previous:
                profile['foreground'].append([round(time.monotonic()-begin,3), *current])
                previous = current
            if 'ERROR exact62' in text or 'module Play: NOT INSTALLED' in text:
                raise RuntimeError('recorder rejected run')
            if 'exact62: done,' in text and (not frames or 'exact62 frames: done,' in text):
                if (f'exact62: {mode},' not in text or ' start: ready, ' not in text
                        or 'module Play: on' not in text or not text.startswith('Unbound ')
                        or mode == 'engine62' and 'Engine62: 62 world steps per second' not in text):
                    raise RuntimeError('wrong mode or level not ready')
                profile['ready'] = lab.ready(p,instance,secs=1)
                profile['complete'] = True
                if not tape:
                    profile['steps'] = exact62.recording(folder/'input.txt').steps
                break
            time.sleep(.1)
        else:
            raise RuntimeError('game exited or timeout')
    finally:
        lab.stop(p)
        profile.update(seconds=round(time.monotonic()-begin,2), lost_focus=p.lost)
        if log.exists():
            shutil.copyfile(log,folder/'unbound.log')
        (folder/'run.json').write_text(json.dumps(profile,indent=2))
        for path in folder.glob('*.log'):
            for line in path.read_text(errors='replace').splitlines():
                if 'GPU likely hung' in line:
                    raise RuntimeError(f'{time.strftime("%H:%M:%S")} {path.name} {line}')
    return profile


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('tag')
    parser.add_argument('mode',choices=['reference','legacy','engine62'])
    parser.add_argument('--level',default='TT_EdgeA01_p')
    parser.add_argument('--quality',default='frames',choices=['frames','ultra'])
    parser.add_argument('--limit',type=int,default=0)
    parser.add_argument('--pictures',action='store_true')
    parser.add_argument('--mouse',choices=['default','smooth','stock','off'],default='default',
                        help='smooth forces smoothing, off disables it, stock omits MouseTurn')
    parser.add_argument('--game-smoothing',choices=['true','false'])
    parser.add_argument('--loading-rate',type=int,default=0)
    parser.add_argument('--settle-steps',type=int,default=63)
    parser.add_argument('--renderer')
    parser.add_argument('--city')
    parser.add_argument('--route',default='edge')
    parser.add_argument('--input',type=Path,help='tape, MTAS demo or memenu JSON instead of --route')
    parser.add_argument('--record',action='store_true',help='no tape: record real play into input.txt (raise --timeout)')
    parser.add_argument('--hz',type=float,default=62,help='source rate of MTAS demo')
    parser.add_argument('--steps',type=int,default=620)
    parser.add_argument('--seed',type=int,default=1)
    parser.add_argument('--timeout',type=int,default=55)
    parser.add_argument('--frames',type=int,default=0,metavar='N',
                        help='save a 1280x720 picture every N steps to frames.raw (tools/tas_video.py)')
    options = vars(parser.parse_args())
    path, hz = options.pop('input'), options.pop('hz')
    spec = options.pop('route'), options.pop('steps'), options.pop('seed')
    record = options.pop('record')
    tape = None if record else exact62.recording(path,hz) if path else exact62.route(*spec)
    print(run(tape=tape, **options)['ready'])
