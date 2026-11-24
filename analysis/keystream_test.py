import json,hashlib
d=open('official_firmware/S5___V29.bin','rb').read()
prov=open('third_part_information/program.bin','rb').read()
E=json.load(open('analysis/partitions.json'))
enc=d[0x16a00:0x16a00+len(prov)]
ks=bytes(a^b for a,b in zip(enc,prov))
open('analysis/program_keystream.bin','wb').write(ks)
# cumulative offsets
cum=0x200; offs={}
for e in E:
    offs[e['name']]=(cum,e['size']); cum+=e['size']
tests=['loader1','loader2','loader3','music','osdover','osddata','dtb','zimage','rootfs1','rootfs2','zboot','postboot1','postboot2','postboot3','hm_c_ddr','hm_d_nw','hr_c_ddr']
for name in tests:
    off,sz=offs[name]
    c=d[off:off+32]
    x=bytes(a^b for a,b in zip(c,ks[:32]))
    print(f'{name:12s} off={off:#09x}')
    print('  cipher',c.hex(' '))
    print('  xor   ',x.hex(' '), ' ', ''.join(chr(v) if 32<=v<127 else '.' for v in x))
    print('  ascii ', ''.join(chr(v) if 32<=v<127 else '.' for v in c))
# also test if program keystream starts with common AES-CTR block patterns? no
print('\nkeystream first 32',ks[:32].hex())
print('keystream len',len(ks))
