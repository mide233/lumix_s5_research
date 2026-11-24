import struct, hashlib, json
d=open('official_firmware/S5___V29.bin','rb').read(); n=len(d)
E=json.load(open('analysis/partitions.json'))
prov=open('third_part_information/program.bin','rb').read()
print('file',hex(n))
cum=0x200
for e in E:
    sz=e['size']; off=cum
    h=hashlib.sha256(d[off:off+sz]).hexdigest() if off+sz<=n else 'OOR'
    m=d[off:off+16]
    print(f"{e['name']:12s} cum={off:#09x} size={sz:#09x} flags={e['flags']} stored={e['sha'][:16]} calc={h[:16]} match={h==e['sha']} magic={m.hex(' ')}")
    cum+=sz
print('cum end',hex(cum),'file',hex(n))
print('\nprogram at 0x16a00 sha',hashlib.sha256(d[0x16a00:0x16a00+len(prov)]).hexdigest())
print('provided sha           ',hashlib.sha256(prov).hexdigest())
print('equal bytes?',d[0x16a00:0x16a00+len(prov)]==prov)
# XOR if encrypted
enc=d[0x16a00:0x16a00+len(prov)]
ks=bytes(a^b for a,b in zip(enc,prov))
print('xor first 64',ks[:64].hex())
