import json
d=open('official_firmware/S5___V29.bin','rb').read(); n=len(d)
prov=open('third_part_information/program.bin','rb').read()
E=json.load(open('analysis/partitions.json'))
by={e['name']:e for e in E}
# program at table offset 0x80000
for pname,poff in [('program@0x80000',0x80000),('program@0x100000',0x100000),('program@0x2000',0x2000),('program@0x46800',0x46800),('program@0x18800',0x18800)]:
    if poff+len(prov)>n: continue
    ks=bytes(a^b for a,b in zip(d[poff:poff+len(prov)],prov))
    print('\n===',pname,'keystream first',ks[:16].hex())
    for name in ['loader1','loader2','loader3','music','osdover','osddata','dtb','zimage','rootfs1','rootfs2','postboot1','postboot3','hm_c_ddr']:
        e=by[name]; off=e['off']; c=d[off:off+16]
        x=bytes(a^b for a,b in zip(c,ks[:16]))
        asc=''.join(chr(v) if 32<=v<127 else '.' for v in x)
        print(f'  {name:10s} off={off:#09x} xor={x.hex()} ascii={asc}')
