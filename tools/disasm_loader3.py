from capstone import *
from capstone.arm import *
import struct
d=open('output/s5_loader3_ram.bin','rb').read()
md=Cs(CS_ARCH_ARM,CS_MODE_ARM); md.detail=True; md.skipdata=True
out=[]; lits={}
for ins in md.disasm(d,0x80000000):
    out.append(f'{ins.address:08x}: {ins.mnemonic:8s} {ins.op_str}')
    if ins.mnemonic.startswith('ldr') and '[pc' in ins.op_str:
        for op in ins.operands:
            if op.type==CS_OP_MEM and op.mem.base==ARM_REG_PC:
                addr=(ins.address+8+op.mem.disp)&0xffffffff
                if 0<=addr-0x80000000<len(d):
                    val=struct.unpack_from('<I',d,addr-0x80000000)[0]
                    lits.setdefault(val,[]).append(ins.address)
open('analysis/loader3_arm.txt','w').write('\n'.join(out)+'\n')
print('instructions',len(out))
for val,addrs in sorted(lits.items()):
    print(f'{val:#010x} x{len(addrs)} at '+','.join(hex(a) for a in addrs[:8]))
