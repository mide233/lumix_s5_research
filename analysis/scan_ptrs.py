import struct,re,sys,collections
d=open('third_part_information/program.bin','rb').read()
strs=[(m.start(),m.group()) for m in re.finditer(rb'[\x20-\x7e]{8,}',d)]
words={}
for i in range(0,len(d)-3,4):
    w=struct.unpack_from('<I',d,i)[0]
    words[i]=w
inv=collections.defaultdict(list)
for i,w in words.items(): inv[w].append(i)
bases=[0x3bf0000,0x4cf0000,0x88d0000,0x6280000,0x8910000,0x4ce0000,0x8ba0000,0x5020000,0x5010000,0x4d00000,0x7ff0000,0x61c0000,0x7ec0000,0x3ec0000,0x5940000,0x06000000]
for b in bases:
    hits=[]
    for s,st in strs:
        w=b+s
        if w in inv:
            for pos in inv[w]:
                hits.append((s,pos,st[:40]))
    print(hex(b),'hits',len(hits))
    for h in hits[:5]: print('   ',hex(h[0]),hex(h[1]),h[2])
