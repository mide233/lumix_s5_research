import struct, hashlib, json, collections, math
d=open('official_firmware/S5___V29.bin','rb').read(); n=len(d)
E=json.load(open('analysis/partitions.json'))
prov=open('third_part_information/program.bin','rb').read()
print('file',hex(n),'provided',len(prov),hex(len(prov)))
print('\n--- flags=2 (plaintext expected) ---')
for e in E:
    if e['flags']==2:
        off=e['off']; sz=e['size']
        h1=hashlib.sha256(d[off:off+sz]).hexdigest() if off+sz<=n else 'OOR'
        h2=hashlib.sha256(d[off+0x200:off+0x200+sz]).hexdigest() if off+0x200+sz<=n else 'OOR'
        print(f"{e['name']:12s} off={off:#x} size={sz:#x} stored={e['sha'][:16]} atoff={h1[:16]} atoff+200={h2[:16]}")
print('\n--- magic at off+0x200 ---')
for e in E:
    off=e['off']+0x200; sz=e['size']
    if off>=n: print(f"{e['name']:12s} OOR"); continue
    m=d[off:off+16]
    print(f"{e['name']:12s} {off:#09x} {m.hex(' ')}  {''.join(chr(c) if 32<=c<127 else '.' for c in m)}")
print('\n--- cumulative compact sizes ---')
cum=0x200
for e in E:
    print(f"{e['name']:12s} table_off={e['off']:#09x} cum={cum:#09x} delta={cum-(e['off']+0x200):+#x} size={e['size']:#x}")
    cum+=e['size']
print('cum end',hex(cum),'file',hex(n),'delta',hex(n-cum))
print('\n--- program XOR ---')
enc=d[0x80200:0x80200+len(prov)]
ks=bytes(a^b for a,b in zip(enc,prov))
open('analysis/program_keystream.bin','wb').write(ks)
print('keystream len',len(ks))
for i in range(0,min(len(ks),0x100),16):
    print(f'{i:04x} {ks[i:i+16].hex()}')
# entropy
def ent(b):
    c=collections.Counter(b); N=len(b)
    return -sum((v/N)*math.log2(v/N) for v in c.values())
print('keystream entropy',ent(ks))
print('first 16 blocks unique',len(set(ks[i:i+16] for i in range(0,min(len(ks),0x1000),16))))
