import struct, hashlib, json, os
p='official_firmware/S5___V29.bin'
d=open(p,'rb').read(); n=len(d)
print('file',n,hex(n))
print('magic',d[:4], 'block',struct.unpack_from('<I',d,4)[0],struct.unpack_from('<I',d,8)[0])
print('model',d[0x0c:0x0c+16].split(b'\0')[0])
print('u32@0x3c',hex(struct.unpack_from('<I',d,0x3c)[0]),'crc',hex(struct.unpack_from('<I',d,0x40)[0]))
print('panasonic',d[0x200:0x209])
base=0x2EC
stride=92
entries=[]
for i in range(64):
    b=base+i*stride
    if b+stride>n: break
    name=d[b:b+13].split(b'\0')[0].decode('latin1')
    if not name or not all(32<=ord(c)<127 for c in name):
        print('stop at',i,'base',hex(b),'namebytes',d[b:b+13]); break
    tag24=int.from_bytes(d[b+0x0d:b+0x10],'little')
    tag32=struct.unpack_from('<I',d,b+0x0c)[0]
    size=struct.unpack_from('<I',d,b+0x10)[0]
    off=struct.unpack_from('<I',d,b+0x14)[0]
    flags=struct.unpack_from('<I',d,b+0x18)[0]
    sha=d[b+0x1c:b+0x3c]
    nonce=d[b+0x3c:b+0x48]
    entries.append(dict(i=i,name=name,tag24=tag24,tag32=tag32,size=size,off=off,flags=flags,sha=sha.hex(),nonce=nonce.hex()))
print('entries',len(entries))
for e in entries:
    print(f"{e['i']:02d} {e['name']:13s} tag24={e['tag24']:#08x} tag32={e['tag32']:#010x} size={e['size']:#09x} off={e['off']:#09x} flags={e['flags']} sha={e['sha'][:16]} nonce={e['nonce']}")
json.dump(entries,open('analysis/partitions.json','w'),indent=1)
# hash payloads
print('\n--- payload hash checks ---')
provided=hashlib.sha256(open('third_part_information/program.bin','rb').read()).hexdigest()
print('provided program sha',provided)
for e in entries:
    off=e['off']+0x200
    if off+e['size']>n:
        print(e['name'],'OUT OF RANGE'); continue
    hp=hashlib.sha256(d[off:off+e['size']]).hexdigest()
    h0=hashlib.sha256(d[e['off']:e['off']+e['size']]).hexdigest()
    match='PLAIN' if hp==e['sha'] else ('CIPH0' if h0==e['sha'] else 'no')
    if e['name'] in ('program','loader1','loader2','loader3','music','osddata','osdover','postboot1','rootfs1','rootfs2','zimage','dtb','ninsho_db','eep_act_a','eep_act_b') or match!='no':
        print(f"{e['name']:13s} off+200={off:#x} sha={hp[:16]} match={match}")
