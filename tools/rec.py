# Passive recorder: polls frame + sim counters (~20 kHz), logs XInput slots, WASD key state, threading flags. No writes to the game.
import ctypes as C, ctypes.wintypes as W, sys, struct, time, pickle, collections
pid,secs,out=int(sys.argv[1]),float(sys.argv[2]),sys.argv[3]
k=C.WinDLL('kernel32'); u=C.WinDLL('user32'); x=C.WinDLL('xinput1_4'); k.OpenProcess.restype=W.HANDLE
k.ReadProcessMemory.argtypes=[W.HANDLE,C.c_void_p,C.c_void_p,C.c_size_t,C.c_void_p]; u.GetForegroundWindow.restype=W.HWND
h=k.OpenProcess(0x410,False,pid); g=C.c_size_t(); b1=(C.c_uint32*1)(); b2=(C.c_uint32*1)(); b3=(C.c_uint32*2)()
def fg():
    p=W.DWORD(); u.GetWindowThreadProcessId(u.GetForegroundWindow(),C.byref(p)); return p.value==pid
class ST(C.Structure): _fields_=[('pkt',W.DWORD),('b',W.WORD),('lt',C.c_ubyte),('rt',C.c_ubyte),('lx',C.c_short),('ly',C.c_short),('rx',C.c_short),('ry',C.c_short)]
pc=time.perf_counter; t0=pc(); frames=[]; misc=[]; last=None; nextm=0; f=0
while (t:=pc()-t0)<secs:
    k.ReadProcessMemory(h,0x20186D0,b1,4,C.byref(g))
    if b1[0]!=last:
        k.ReadProcessMemory(h,0x1FFD1B0,b2,4,C.byref(g)); frames.append((t,b1[0],b2[0],f)); last=b1[0]
    if t>=nextm:
        nextm=t+0.02; f=fg(); k.ReadProcessMemory(h,0x1FFA628,b3,8,C.byref(g)); xs=[]
        for i in range(4):
            s=ST(); r=x.XInputGetState(i,C.byref(s)); xs.append((s.pkt,s.b,s.lx,s.ly,s.rx,s.ry) if r==0 else None)
        misc.append((t,f,b3[0],b3[1],''.join(c for c in 'WASD' if f and u.GetAsyncKeyState(ord(c))&0x8000),xs))
pickle.dump((frames,misc),open(out,'wb'))
fr=[a for a in frames if a[3]]; print('frames',len(frames),'foreground',len(fr))
def stat(a):
    dt=sorted((a[i+1][0]-a[i][0])*1000 for i in range(len(a)-1) if a[i+1][1]-a[i][1]==1)
    if len(dt)<50: return
    n=len(dt); w=max(1,n//100); print(f'avg {1000/(sum(dt)/n):.0f} fps  median {dt[n//2]:.2f} ms  1% low {1000/(sum(dt[-w:])/w):.0f} fps  p99 {dt[int(n*.99)]:.2f} ms  max {dt[-1]:.1f} ms')
stat(fr if len(fr)>50 else frames); print('threaded flags',collections.Counter((m[2],m[3]) for m in misc)); print('WASD',collections.Counter(m[4] for m in misc if m[1])); print('slots seen',[sum(1 for m in misc if m[5][i]) for i in range(4)],'of',len(misc))
