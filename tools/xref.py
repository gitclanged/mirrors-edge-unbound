import sys,re,struct
d=open(sys.argv[1],'rb').read(); B=0x400000
for a in sys.argv[2:]:
    v=int(a,16); p=struct.pack('<I',v)
    print(a,[hex(B+m.start()) for m in re.finditer(re.escape(p),d[:0x168b000])][:40])
