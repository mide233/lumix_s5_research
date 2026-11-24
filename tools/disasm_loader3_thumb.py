from capstone import *
from capstone.arm import *
import struct
d=open('output/s5_loader3_ram.bin','rb').read()
start=0x10e8; end=0xa000
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.detail=True; md.skipdata=True
out=[]; lits={}
for ins in md.disasm(d[start:end],0x80000000+start):
    out.append(f'{ins.address:08x}: {ins.mnemonic:8s} {ins.op_str}')
    if ins.mnemonic.startswith('ldr') and 'pc' in ins.op_str:
        for op in ins.operands:
            if op.type==CS_OP_MEM and op.mem.base==ARM_REG_PC:
                # Thumb literal: align(pc,4)+disp
                base=(ins.address+4)&~3
                addr=(base+op.mem.disp)&0xffffffff
                if 0<=addr-0x80000000<len(d):
                    val=struct.unpack_from('<I',d,addr-0x80000000)[0]
                    lits.setdefault(val,[]).append(ins.address)
open('analysis/loader3_thumb.txt','w').write('\n'.join(out)+'\n')
print('instructions',len(out))
for val,addrs in sorted(lits.items()):
    if val>=0x70000000 or val>=0x80000000 or val<0x100000:
        print(f'{val:#010x} x{len(addrs)} at '+','.join(hex(a) for a in addrs[:8]))
