from capstone import *
from capstone.arm import *
import struct
p='output/s5_postboot_ram.bin'; base=0x07267000
d=open(p,'rb').read()
targets={0x073afe48:'before update current',0x0772d088:'Version Error',0x0777d3e4:'UpdateBuffer',0x077957ac:'MML_MEMORY_TYPE_UPDATE_BACKUP',0x07734668:'restore.bin',0x07284e28:'init sdcard'}
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.detail=True; md.skipdata=True
for t,name in targets.items():
    print('==',hex(t),name)
    lo=max(base,t-0x20000); hi=min(base+len(d),t+0x20000)
    data=d[lo-base:hi-base]
    hits=0
    for ins in md.disasm(data,lo):
        if ins.mnemonic.startswith('adr'):
            # capstone operand imm absolute
            for op in ins.operands:
                if op.type==CS_OP_IMM:
                    v=op.imm & 0xffffffff
                    if abs(v-t)<0x100:
                        print(f'  {ins.address:#010x}: {ins.mnemonic} {ins.op_str} -> {v:#x}')
                        hits+=1
        elif ins.mnemonic.startswith('ldr') and 'pc' in ins.op_str:
            for op in ins.operands:
                if op.type==CS_OP_MEM and op.mem.base==ARM_REG_PC:
                    a=((ins.address+4)&~3)+op.mem.disp
                    if 0<=a-base<len(d):
                        v=struct.unpack_from('<I',d,a-base)[0]
                        if abs(v-t)<0x100:
                            print(f'  {ins.address:#010x}: {ins.mnemonic} {ins.op_str} [lit {a:#x}] -> {v:#x}')
                            hits+=1
    print(' hits',hits)
