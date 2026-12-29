"""Run isolated Mirror's Edge test instances and measure them. Only stops processes it started itself."""
import ctypes as C, ctypes.wintypes as W, os, re, shutil, struct, subprocess, sys, threading, time
from pathlib import Path
if __package__:
    from . import unbound_paths as paths
else:
    sys.path.insert(0, str(Path(__file__).resolve().parent))
    import unbound_paths as paths
LAB = str(paths.LAB / 'inst')
REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
FLYBY = 'escape_p?Loadcheckpoint=ChaseFlyby?Causeevent=startflyby'
k = C.WinDLL('kernel32', use_last_error=True); u = C.WinDLL('user32')
k.OpenProcess.restype = W.HANDLE; k.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.c_void_p]
k.SetThreadAffinityMask.argtypes = [W.HANDLE, C.c_size_t]; k.GetCurrentThread.restype = W.HANDLE
GFRAME, GTICK = 0x20186D0, 0x1FFD1B0

def ini_set(path, changes):
    """changes: {(section, key): value}. Edits the first match, adds the key when missing."""
    raw = open(path, 'rb').read(); enc = 'utf-16' if raw[:2] in (b'\xff\xfe', b'\xfe\xff') else 'latin1'
    lines = raw.decode(enc).splitlines(); left = dict(changes); sec = None; out = []
    def flush():
        for (s, key), v in list(left.items()):
            if sec and s.lower() == sec.lower(): out.append(f'{key}={v}'); left.pop((s, key))
    for l in lines:
        m = re.match(r'\[(.+)\]\s*$', l)
        if m: flush(); sec = m.group(1)
        else:
            q = re.match(r'([^=;]+)=', l)
            if q and sec:
                for (s, key) in list(left):
                    if s.lower() == sec.lower() and key.lower() == q.group(1).strip().lower(): l = f'{key}={left.pop((s, key))}'
        out.append(l)
    flush()
    for (s, key), v in left.items(): out += [f'[{s}]', f'{key}={v}']
    open(path, 'wb').write('\r\n'.join(out + ['']).encode(enc))

def engine_ini(inst): return os.path.join(LAB, inst, 'user', "EA Games", "Mirror's Edge", 'TdGame', 'Config', 'TdEngine.ini')

_game = paths.game_exe()
GAME = str(_game.parent) if _game else ''
def launch(inst, level='TdMainMenu', res=(2560, 1440), fullscreen=False, dll=True, env=None, ini=None, affinity=0xFF):
    """Start the installed game with the instance's own saves/settings. dll: True = this repo's build, a path, or None = no mod."""
    scripts = paths.LAB / 'scripts'
    if (scripts / 'turn.py').is_file() or os.environ.get('GAME_TURN'):
        sys.path.insert(0, str(scripts))
        import turn
        no = turn.may(os.environ.get('GAME_TURN', ''))
        if no:
            raise RuntimeError('not your turn: ' + no)
    if not GAME or not STEAM or not (Path(GAME) / 'MirrorsEdge.exe').is_file():
        raise FileNotFoundError('Need Steam and the installed game. Check UNBOUND_GAME.')
    env = dict(env or {}); level = trial(level)
    if '?game=' in level.lower(): env['UNBOUND_Harness_Start'] = level; level = 'TdMainMenu'     # the game ignores the mode of a level that comes from its settings file
    ch = {('URL', 'Map'): level, ('URL', 'LocalMap'): level, ('SystemSettings', 'Fullscreen'): str(fullscreen), ('SystemSettings', 'ResX'): res[0], ('SystemSettings', 'ResY'): res[1],
          ('SystemSettings', 'UseVsync'): 'False', ('Engine.GameEngine', 'bSmoothFrameRate'): 'FALSE'}
    ch.update(ini or {}); ini_set(engine_ini(inst), ch)
    e = {'UNBOUND_USERDIR': os.path.join(LAB, inst, 'user'), 'UNBOUND_Overlay_FrameRate': '1'}
    if dll:
        # the game runs a copy, so the build folder is never locked
        run = os.path.join(LAB, inst, 'mod'); os.makedirs(run, exist_ok=True); src = os.path.join(REPO, 'build') if dll is True else os.path.dirname(dll)
        if not os.path.exists(os.path.join(src, 'dinput8.dll')): raise FileNotFoundError('no such build: ' + src)   # else the previous build would run
        for f in ('dinput8.dll', 'dinput8.pdb'):
            if os.path.exists(os.path.join(src, f)): shutil.copy2(os.path.join(src, f), run)
        e['UNBOUND_DLL'] = os.path.join(run, 'dinput8.dll')
    e.update({a: str(v) for a, v in (env or {}).items()})
    before = pids(); assert not before, f'the game is already running: {before}'
    envf = os.path.join(GAME, 'unbound_dev.env'); open(envf, 'wb').write('\r\n'.join(f'{a}={v}' for a, v in e.items()).encode('utf-16'))
    subprocess.Popen([STEAM, '-applaunch', '17410'])
    try:
        t = time.time(); pid = None
        while time.time() - t < 40 and not pid: time.sleep(.25); pid = next(iter(pids()), None)
        if not pid: raise RuntimeError('Steam did not start the game')
        time.sleep(3)
    finally: os.remove(envf)
    p = Game(pid)
    if affinity:
        h = k.OpenProcess(0x0600, False, pid); k.SetProcessAffinityMask.argtypes = [W.HANDLE, C.c_size_t]; k.SetProcessAffinityMask(h, affinity)
    p.front = p.lost = False; threading.Thread(target=_watch_front, args=(p,), daemon=True).start()
    return p

def trial(level):
    """URL of a time trial map as the menu starts it. Without the game mode it runs as a story level: no race, wrong light, parts missing."""
    return f'{level}?Game=TdGame.TdSPTimeTrialGame?Stretch=ETTS_{level[3:-2].replace("Scraper", "Skyscraper")}' if level.lower().startswith('tt_') and '?' not in level else level

def ready(p, inst='dev', secs=60):
    """Waits until the level is complete, the game mode is right and the player may move. A run without this line in the log does not count."""
    t = time.time(); log = os.path.join(LAB, inst, 'mod', 'unbound.log')
    while time.time() - t < secs and p.poll() is None:
        lines = [l for l in open(log, errors='replace') if ' start: ready, ' in l] if os.path.exists(log) else []
        if lines: return lines[-1].strip()
        time.sleep(.2)
    raise RuntimeError(f'the level did not get ready within {secs} s: {world(Proc(p.pid))}')

def _watch_front(p):
    """Bring the game to the front once, then only note when it loses the front (p.lost): such a run does not count."""
    while p.poll() is None:
        if foreground() == p.pid: p.front = True
        elif p.front and not p.lost: p.lost = _who(u.GetForegroundWindow())
        elif (h := window(p.pid)): focus(h)
        time.sleep(.1)

def _who(h):
    """Title, class and process id of a window: what took the front."""
    t, c, d = C.create_unicode_buffer(120), C.create_unicode_buffer(80), W.DWORD(); u.GetWindowTextW(h, t, 120); u.GetClassNameW(h, c, 80); u.GetWindowThreadProcessId(h, C.byref(d))
    return f'{c.value!r} pid {d.value}' + (f' title of {len(t.value)} letters' if t.value else ' no title')

def focus(h):
    """Windows lets only the program in front hand over the front, so borrow the input state of its thread for the call."""
    me = k.GetCurrentThreadId(); other = u.GetWindowThreadProcessId(u.GetForegroundWindow(), None)
    a = other and other != me and u.AttachThreadInput(me, other, True)
    try: u.BringWindowToTop(h); u.SetForegroundWindow(h)
    finally:
        if a: u.AttachThreadInput(me, other, False)

STEAM = next((str(p / 'steam.exe') for p in paths.steam_roots() if (p / 'steam.exe').is_file()), '')
def pids():
    o = subprocess.run(['tasklist', '/fi', 'imagename eq MirrorsEdge.exe', '/fo', 'csv', '/nh'], capture_output=True, text=True).stdout
    return [int(l.split('","')[1]) for l in o.splitlines() if l.startswith('"MirrorsEdge')]
class Game:
    """A game process started by launch()."""
    def __init__(s, pid): s.pid = pid; k.OpenProcess.argtypes = [W.DWORD, W.BOOL, W.DWORD]; s.h = k.OpenProcess(0x100001, False, pid); k.TerminateProcess.argtypes = [W.HANDLE, W.UINT]; k.WaitForSingleObject.argtypes = [W.HANDLE, W.DWORD]
    def poll(s): return None if k.WaitForSingleObject(s.h, 0) == 0x102 else 0
    def terminate(s): k.TerminateProcess(s.h, 0)
    def wait(s, t=None): k.WaitForSingleObject(s.h, int((t or 60) * 1000))

class Proc:
    def __init__(s, pid): s.h = k.OpenProcess(0x0410, False, pid); s.g = C.c_size_t(); s.b = (C.c_uint32 * 1)(); s.pid = pid
    def u32(s, a): return s.b[0] if k.ReadProcessMemory(s.h, a, s.b, 4, C.byref(s.g)) else None
    def rd(s, a, n):
        b = C.create_string_buffer(n); return b.raw if k.ReadProcessMemory(s.h, a, b, n, C.byref(s.g)) else None

def record(pid, secs, stop_when_gone=True):
    """Frame times from the engine's own frame counter, polled from a core the game does not use."""
    k.SetThreadAffinityMask(k.GetCurrentThread(), 0xFF00)
    p = Proc(pid); t0 = time.perf_counter(); last = None; fr = []
    while (t := time.perf_counter() - t0) < secs:
        v = p.u32(GFRAME)
        if v is None: break
        if v != last: fr.append((t, v)); last = v
    return fr

def stats(fr):
    dt = [(b[0] - a[0]) * 1000 for a, b in zip(fr, fr[1:]) if b[1] - a[1] == 1]
    if len(dt) < 30: return None
    s = sorted(dt); n = len(s); w = max(1, n // 100); w2 = max(1, n // 1000)
    return dict(frames=n, avg=1000 * n / sum(s), median_ms=s[n // 2], p99_ms=s[int(n * .99)], low1=1000 * w / sum(s[-w:]), low01=1000 * w2 / sum(s[-w2:]), max_ms=s[-1])
def show(name, st): print(f"{name:26}" + ("  no data" if not st else f" avg {st['avg']:6.1f} | 1% low {st['low1']:6.1f} | 0.1% low {st['low01']:6.1f} | median {st['median_ms']:.2f} ms | p99 {st['p99_ms']:.2f} | max {st['max_ms']:.1f} | {st['frames']} frames"), flush=True)
def stop(p):
    if p.poll() is None: p.terminate(); p.wait(10)

# ---- proof of what is being measured
def fname(p, idx):
    data = p.u32(0x204E7D8); e = p.u32(data + 4 * idx) if data else None
    raw = p.rd(e + 0x10, 128) if e else None
    return raw.decode('utf-16', 'replace').split('\0')[0] if raw else '?'
def world(p):
    """Loaded map name, game clock, real clock and player view point, straight from the engine."""
    w = p.u32(0x1FFBCA4)
    if not w: return None
    try:
        info = p.u32(p.u32(p.u32(w + 0x50) + 0x3C)); o = w
        while p.u32(o + 0x28): o = p.u32(o + 0x28)
        t, real = struct.unpack('<ff', p.rd(info + 0xC34, 8))
        return dict(map=fname(p, p.u32(o + 0x2C)), time=t, real=real, fg=foreground() == p.pid)
    except TypeError: return None
def streams(p):
    """Parts of the level: name, wanted, wanted visible, visible."""
    info = p.u32(p.u32(p.u32(p.u32(0x1FFBCA4) + 0x50) + 0x3C)); a, n = p.u32(info + 0xBEC), p.u32(info + 0xBF0); r = []
    for i in range(n):
        o = p.u32(a + 4 * i)
        if o: f = p.u32(o + 0x60); r.append((fname(p, p.u32(o + 0x3C)), bool(f & 0x80), bool(f & 0x100), bool(f & 1)))
    return r
def foreground():
    d = W.DWORD(); u.GetWindowThreadProcessId(u.GetForegroundWindow(), C.byref(d)); return d.value
def window(pid):
    r = []; P = C.WINFUNCTYPE(W.BOOL, W.HWND, W.LPARAM)
    def cb(h, l):
        d = W.DWORD(); u.GetWindowThreadProcessId(h, C.byref(d)); c = C.create_unicode_buffer(64); u.GetClassNameW(h, c, 64)
        if d.value == pid and c.value.startswith('LaunchUnreal'): r.append(h)
        return True
    u.EnumWindows(P(cb), 0); return r[0] if r else None
def shot(pid, path, scale=2):
    """Picture of the game window area. Taken from the screen, so only while the game is in front."""
    if foreground() != pid: return None
    import zlib
    g = C.WinDLL('gdi32'); h = window(pid); rc = W.RECT(); u.GetClientRect(h, C.byref(rc)); w, hh = rc.right, rc.bottom
    for f in (u.GetDC, g.CreateCompatibleDC, g.CreateCompatibleBitmap, g.SelectObject): f.restype = C.c_void_p
    u.GetDC.argtypes = [W.HWND]; pt = W.POINT(0, 0); u.ClientToScreen(h, C.byref(pt)); g.CreateCompatibleDC.argtypes = [C.c_void_p]; g.CreateCompatibleBitmap.argtypes = [C.c_void_p, C.c_int, C.c_int]; g.SelectObject.argtypes = [C.c_void_p, C.c_void_p]
    dc = u.GetDC(None); m = g.CreateCompatibleDC(dc); b = g.CreateCompatibleBitmap(dc, w, hh); g.SelectObject(m, b)
    g.BitBlt.argtypes = [C.c_void_p] + [C.c_int] * 4 + [C.c_void_p, C.c_int, C.c_int, W.DWORD]; g.BitBlt(m, 0, 0, w, hh, dc, pt.x, pt.y, 0x00CC0020)
    hdr = struct.pack('<IiiHHIIiiII', 40, w, -hh, 1, 32, 0, 0, 0, 0, 0, 0); buf = C.create_string_buffer(w * hh * 4)
    g.GetDIBits.argtypes = [C.c_void_p, C.c_void_p, W.UINT, W.UINT, C.c_void_p, C.c_char_p, W.UINT]; g.GetDIBits(m, b, 0, hh, buf, C.create_string_buffer(hdr, 44), 0)
    g.DeleteObject.argtypes = g.DeleteDC.argtypes = [C.c_void_p]; g.DeleteDC(m); g.DeleteObject(b); u.ReleaseDC.argtypes = [W.HWND, C.c_void_p]; u.ReleaseDC(None, dc)
    raw = buf.raw; rows = []; lum = 0
    for y in range(0, hh - scale + 1, scale):
        r = raw[y * w * 4:(y + 1) * w * 4]; n = w // scale; px = bytearray(n * 3)
        for c in range(3): px[c::3] = r[2 - c::4 * scale][:n]
        lum += sum(px[1::3]) / n; rows.append(b'\0' + bytes(px))
    ch = lambda t, d: struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
    open(path, 'wb').write(b'\x89PNG\r\n\x1a\n' + ch(b'IHDR', struct.pack('>IIBBBBB', w // scale, len(rows), 8, 2, 0, 0, 0)) + ch(b'IDAT', zlib.compress(b''.join(rows), 6)) + ch(b'IEND', b''))
    return w, hh, round(lum / len(rows), 1)

def gameshot(pid, folder, n):
    """Ask the mod for a picture straight from the renderer (needs UNBOUND_Harness_Shots). Returns the file."""
    k.OpenEventW.restype = W.HANDLE; h = k.OpenEventW(2, False, f'unbound_shot_{pid}'); f = os.path.join(folder, f'shot{n}.bmp')
    if os.path.exists(f): os.remove(f)
    k.SetEvent.argtypes = [W.HANDLE]; k.SetEvent(h); t = time.time()
    while time.time() - t < 5 and not (os.path.exists(f) and os.path.getsize(f) > 1000): time.sleep(.05)
    time.sleep(.3); return f
