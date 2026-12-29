import ctypes as C, ctypes.wintypes as W, sys
pid=int(sys.argv[1]); k=C.WinDLL('kernel32'); k.OpenProcess.restype=W.HANDLE
k.ReadProcessMemory.argtypes=[W.HANDLE,C.c_void_p,C.c_void_p,C.c_size_t,C.c_void_p]
h=k.OpenProcess(0x410,False,pid); base=0x400000; size=0x1F73000; out=bytearray(size); g=C.c_size_t(); b=(C.c_ubyte*4096)()
for o in range(0,size,4096):
    if k.ReadProcessMemory(h,base+o,b,4096,C.byref(g)): out[o:o+4096]=bytes(b)
open(sys.argv[2],'wb').write(out); print(len(out))
