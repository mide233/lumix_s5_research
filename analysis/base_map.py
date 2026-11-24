import struct,re,collections
d=open('third_part_information/program.bin','rb').read()
strs=[m.start() for m in re.finditer(rb'[\x20-\x7e]{8,}',d)]
by_low=collections.defaultdict(list)
for s in strs: by_low[s&0xffff].append(s)
CH=0x10000
def best_base(a,b):
    cnt=collections.Counter()
    for i in range(a,b-3,4):
        w=struct.unpack_from('<I',d,i)[0]
        if w<0x03000000 or w>0x0a000000: continue
        for s in by_low.get(w&0xffff,()):
            bb=w-s
            if 0x03000000<=bb<=0x0a000000 and (bb&0xffff)==0:
                cnt[bb]+=1
    return cnt.most_common(3)
for a in range(0,len(d),CH*4):
    row=[]
    for c in range(a,min(a+CH*4,len(d)),CH):
        bb=best_base(c,c+CH)
        row.append(','.join(f'{x[1]}:{x[0]}' for x in bb[:2]) if bb and bb[0][1]>=2 else '-')
    print(f'{a//CH:04x}M  '+' | '.join(f'{x:>18}' for x in row))
