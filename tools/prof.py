"""Sampling profiler for the running game: where does each busy thread spend its time?
usage: prof.py <pid> <seconds> [threads=5]
"self" is where the thread was executing. "within" counts samples whose stack holds a verified return address into that function;
old values left on the stack can inflate it slightly."""
import bisect, collections, ctypes as C, ctypes.wintypes as W, os, sys, time
import lab
FUNCS = os.environ.get('UNBOUND_FUNCS', lab.paths.LAB / 're/functions.tsv')
k = C.WinDLL('kernel32'); nt = C.WinDLL('ntdll'); ps = C.WinDLL('psapi')
k.OpenProcess.restype = k.OpenThread.restype = k.CreateToolhelp32Snapshot.restype = W.HANDLE
k.ReadProcessMemory.argtypes = [W.HANDLE, C.c_void_p, C.c_void_p, C.c_size_t, C.c_void_p]
class CTX(C.Structure): _fields_ = [('Flags', W.DWORD), ('pad', C.c_ubyte * 176), ('Ebp', W.DWORD), ('Eip', W.DWORD), ('Cs', W.DWORD), ('Ef', W.DWORD), ('Esp', W.DWORD), ('Ss', W.DWORD), ('Ext', C.c_ubyte * 512)]
class TE(C.Structure): _fields_ = [('s', W.DWORD), ('u', W.DWORD), ('tid', W.DWORD), ('pid', W.DWORD), ('b', C.c_long), ('d', C.c_long), ('f', W.DWORD)]
class MI(C.Structure): _fields_ = [('b', C.c_void_p), ('s', W.DWORD), ('e', C.c_void_p)]
k.Wow64GetThreadContext.argtypes = [W.HANDLE, C.POINTER(CTX)]
for f in (k.Wow64SuspendThread, k.ResumeThread): f.argtypes = [W.HANDLE]
k.Thread32First.argtypes = k.Thread32Next.argtypes = [W.HANDLE, C.POINTER(TE)]
k.GetThreadTimes.argtypes = [W.HANDLE] + [C.c_void_p] * 4
nt.NtQueryInformationThread.argtypes = [W.HANDLE, C.c_int, C.c_void_p, W.ULONG, C.c_void_p]
ps.EnumProcessModulesEx.argtypes = [W.HANDLE, C.c_void_p, W.DWORD, C.c_void_p, W.DWORD]
ps.GetModuleBaseNameW.argtypes = [W.HANDLE, C.c_void_p, C.c_wchar_p, W.DWORD]; ps.GetModuleInformation.argtypes = [W.HANDLE, C.c_void_p, C.POINTER(MI), W.DWORD]

def modules(h):
    arr = (C.c_void_p * 1024)(); need = W.DWORD(); ps.EnumProcessModulesEx(h, arr, C.sizeof(arr), C.byref(need), 1); r = []
    for i in range(need.value // C.sizeof(C.c_void_p)):
        n = C.create_unicode_buffer(300); m = MI(); ps.GetModuleBaseNameW(h, arr[i], n, 300); ps.GetModuleInformation(h, arr[i], C.byref(m), C.sizeof(m)); r.append((m.b, m.b + m.s, n.value))
    return sorted(r)
def cpu(x):
    a = [C.c_uint64() for _ in range(4)]; k.GetThreadTimes(x, *[C.byref(z) for z in a]); return a[2].value + a[3].value

def run(pid, secs, top=5, quiet=False):
    k.SetThreadAffinityMask.argtypes = [W.HANDLE, C.c_size_t]; k.SetThreadAffinityMask(k.GetCurrentThread(), 0xFF00)
    h = k.OpenProcess(0x0410, False, pid); g = C.c_size_t(); mods = modules(h); mb = [m[0] for m in mods]
    funcs = []
    if os.path.isfile(FUNCS):
        with open(FUNCS) as symbols:
            funcs = sorted((int(a, 16), int(n), s) for a, n, s in (l.rstrip('\n').split('\t') for l in symbols))
    fa = [f[0] for f in funcs]
    exe = next(m for m in mods if m[2].lower() == 'mirrorsedge.exe'); text = C.create_string_buffer(0x168A000); k.ReadProcessMemory(h, 0x401000, text, len(text), C.byref(g)); text = text.raw
    def mod(a): i = bisect.bisect_right(mb, a) - 1; return mods[i][2] if i >= 0 and a < mods[i][1] else '?'
    def func(a): i = bisect.bisect_right(fa, a) - 1; return funcs[i][2] if i >= 0 and a < funcs[i][0] + max(funcs[i][1], 16) + 4096 and a < 0x1A8B000 else None
    def isret(a):                                                 # is there a call instruction right before this address?
        o = a - 0x401000
        if not 8 < o < len(text): return False
        return text[o - 5] == 0xE8 or any(text[o - n] == 0xFF and (text[o - n + 1] >> 3) & 7 == 2 for n in (2, 3, 4, 6, 7))
    sn = k.CreateToolhelp32Snapshot(4, 0); te = TE(); te.s = C.sizeof(te); T = {}; ok = k.Thread32First(sn, C.byref(te))
    while ok:
        if te.pid == pid:
            x = k.OpenThread(0x4A, False, te.tid); s = C.c_uint64(); nt.NtQueryInformationThread(x, 9, C.byref(s), 8, None); T[te.tid] = (x, s.value)
        ok = k.Thread32Next(sn, C.byref(te))
    c0 = {t: cpu(v[0]) for t, v in T.items()}; time.sleep(.4); c1 = {t: cpu(v[0]) - c0[t] for t, v in T.items()}
    busy = sorted((t for t in T if c1[t] > 0), key=c1.get, reverse=True)[:top]
    S = {t: [] for t in busy}; ctx = CTX(); buf = (C.c_ubyte * 6144)(); f0 = lab.Proc(pid).u32(lab.GFRAME); C.WinDLL('winmm').timeBeginPeriod(1)
    b0 = {t: cpu(T[t][0]) for t in busy}; t0 = time.perf_counter(); end = t0 + secs; i = 0
    while time.perf_counter() < end and busy:
        t = busy[i % len(busy)]; i += 1; x = T[t][0]
        if k.Wow64SuspendThread(x) == 0xFFFFFFFF: break
        ctx.Flags = 0x10007; q = k.Wow64GetThreadContext(x, C.byref(ctx)); st = b''
        if q and k.ReadProcessMemory(h, ctx.Esp, buf, 6144, C.byref(g)): st = bytes(buf)
        k.ResumeThread(x)
        if q: S[t].append((ctx.Eip, st))
        z = time.perf_counter() + 0.0003
        while time.perf_counter() < z: pass
    el = time.perf_counter() - t0; fps = (lab.Proc(pid).u32(lab.GFRAME) - f0) / el; out = dict(fps=fps, threads=[])
    print(f'{fps:.0f} FPS during {el:.1f} s of sampling')
    for t in busy:
        n = len(S[t]) or 1; spots = collections.Counter(); self_m = collections.Counter(); self_f = collections.Counter(); inc = collections.Counter(); incm = collections.Counter()
        for eip, st in S[t]:
            m = mod(eip); self_m[m] += 1
            if m == exe[2]: self_f[func(eip) or hex(eip)] += 1
            if m == 'PhysXCore.dll': spots[(eip - next(x[0] for x in mods if x[2] == m)) & ~0x1FF] += 1
            seen = set(); sm = {m}
            for a in memoryview(st).cast('I') if st else ():
                if exe[0] <= a < 0x1A8B000:
                    if isret(a): seen.add(func(a))
                elif a > 0x10000:
                    mm = mod(a)
                    if mm != '?': sm.add(mm)
            inc.update(s for s in seen if s); incm.update(sm)
        pct = (cpu(T[t][0]) - b0[t]) / 1e5 / el; sa = T[t][1]
        print(f'\nthread {t}  {pct:.0f} % of a core, {n} samples, starts in {mod(sa)}+{sa:X}')
        print('  self by module:', ', '.join(f'{m} {100 * c / n:.0f}%' for m, c in self_m.most_common(8)))
        if self_f: print('  self in engine:', ', '.join(f'{m} {100 * c / n:.1f}%' for m, c in self_f.most_common(12)))
        if spots: print('  self in PhysXCore, 512-byte blocks:', ', '.join(f'+{a:X} {100 * c / n:.1f}%' for a, c in spots.most_common(24)))
        if inc: print('  within:', ', '.join(f'{m} {100 * c / n:.0f}%' for m, c in inc.most_common(34)))
        px = sum(c for m, c in incm.items() if re_px(m)); print('  PhysX modules on the stack:', {m: f'{100 * c / n:.1f}%' for m, c in incm.items() if re_px(m)} or 'none')
    return out
def re_px(m): return m.lower().startswith(('physx', 'nx')) or 'cuda' in m.lower()
if __name__ == '__main__': run(int(sys.argv[1]), float(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 5)
