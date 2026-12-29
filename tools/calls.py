# find direct call/jmp rel32 to targets
import sys,struct
d=open(sys.argv[1],'rb').read(); B=0x400000; T={int(a,16):[] for a in sys.argv[2:]}
for i in range(0x1000,0x168a000):
    if d[i] in (0xE8,0xE9):
        t=(B+i+5+struct.unpack_from('<i',d,i+1)[0])&0xffffffff
        if t in T: T[t].append(hex(B+i))
for t,v in T.items(): print(hex(t),len(v),v[:60])
