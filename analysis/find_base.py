import struct,re,collections,sys
d=open(sys.argv[1] if len(sys.argv)>1 else 'third_part_information/program.bin','rb').read()
strs=[m.start() for m in re.finditer(rb'[\x20-\x7e]{8,}',d)]
by_low=collections.defaultdict(list)
for s in strs: by_low[s&0xffff].append(s)
words=struct.unpack_from('<%dI'%(len(d)//4),d,0)
cnt=collections.Counter()
for i,w in enumerate(words):
    if w<0x03000000 or w>0x0a000000: continue
    for s in by_low.get(w&0xffff,()):
        b=w-s
        if 0x03000000<=b<=0x0a000000 and (b&0xffff)==0:
            cnt[b]+=1
for b,c in cnt.most_common(15):
    print(hex(b),c)
