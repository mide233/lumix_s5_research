import struct, sys
from collections import defaultdict
P='output/s5_program_ram.bin'
BASE=0x06280000
data=open(P,'rb').read()
targets={
 0x068C044A:'aes_key_expand',
 0x068C04D4:'aes_cbc_decrypt',
 0x068C05B2:'aes_cbc_key_schedule_dec',
 0x068C0612:'aes_cbc_key_schedule_enc',
 0x068C0734:'aes_dispatch_enc',
 0x068C0762:'aes_dispatch_dec',
 0x068C0586:'aes_set_rounds',
 0x068C06FE:'aes_sbox_byte',
 0x068C550D4:'aes_vtable_set_iv',
 0x068C550EC:'aes_vtable_set_key',
 0x068C551A4:'aes_vtable_decrypt',
 0x068C6DFA:'updater',
 0x068C32FA:'sha_compress',
 0x068C08C6:'ecdsa_wrapper',
}
def sxt(v,bits):
    m=1<<(bits-1)
    return (v ^ m) - m
hits=defaultdict(list)
n=len(data)
# Thumb BL / BLX
for off in range(0,n-4,2):
    hw1=struct.unpack_from('<H',data,off)[0]
    if (hw1 & 0xF800)!=0xF000: continue
    hw2=struct.unpack_from('<H',data,off+2)[0]
    op=hw2 & 0xD000
    if op not in (0xD000,0xC000): continue
    S=(hw1>>10)&1; imm10=hw1&0x3FF
    J1=(hw2>>13)&1; J2=(hw2>>11)&1; imm11=hw2&0x7FF
    I1=1-(J1^S); I2=1-(J2^S)
    imm=(S<<24)|(I1<<23)|(I2<<22)|(imm10<<12)|(imm11<<1)
    imm=sxt(imm,25)
    pc=BASE+off
    if op==0xD000:
        tgt=pc+4+imm
        kind='BL'
    else:
        tgt=(pc+4)&~3
        tgt=tgt+imm
        kind='BLX'
    tgt&=0xFFFFFFFF
    if tgt in targets:
        hits[tgt].append((off,kind,pc))
# ARM BL
for off in range(0,n-4,4):
    w=struct.unpack_from('<I',data,off)[0]
    if (w & 0x0F000000)!=0x0B000000: continue
    imm=sxt(w&0xFFFFFF,24)<<2
    pc=BASE+off
    tgt=(pc+8+imm)&0xFFFFFFFF
    if tgt in targets:
        hits[tgt].append((off,'ARM_BL',pc))
for t,name in targets.items():
    hs=hits.get(t,[])
    print(f'{name:28s} {t:#010x}  {len(hs)} call(s)')
    for off,kind,pc in hs[:40]:
        print(f'   file {off:#08x}  {kind:6s} at {pc:#010x}')
    if len(hs)>40: print(f'   ... {len(hs)-40} more')
