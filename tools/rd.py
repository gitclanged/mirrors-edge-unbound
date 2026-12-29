import ctypes as C, ctypes.wintypes as W, sys, struct
pid=int(sys.argv[1]); k=C.WinDLL('kernel32'); k.OpenProcess.restype=W.HANDLE
k.ReadProcessMemory.argtypes=[W.HANDLE,C.c_void_p,C.c_void_p,C.c_size_t,C.c_void_p]
h=k.OpenProcess(0x410,False,pid)
def r(a,n):
    b=(C.c_ubyte*n)(); g=C.c_size_t(); return bytes(b) if k.ReadProcessMemory(h,a,b,n,C.byref(g)) else None
if __name__=='__main__':
    for a in sys.argv[2:]:
        nm,a=a.split('=') if '=' in a else ('',a); x=r(int(a,16),4); print(f"{nm:28} {a}: {struct.unpack('<I',x)[0] if x else None}")
