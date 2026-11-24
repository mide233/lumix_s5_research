import capstone, sys
d=open('third_part_information/program.bin','rb').read()
def show(off,count=24,mode='arm',arch=capstone.CS_ARCH_ARM):
    md=capstone.Cs(arch, capstone.CS_MODE_ARM if mode=='arm' else capstone.CS_MODE_THUMB)
    md.detail=False
    print(f'--- {off:#x} {mode} ---')
    for i in md.disasm(d[off:off+count*4], off):
        print(f'{i.address:08x}: {i.mnemonic:8s} {i.op_str}')
show(0x00,20,'arm')
show(0x60,16,'arm')
show(0x70,12,'arm')
show(0x8f8ee4,30,'arm')
show(0x8f8ee4,30,'thumb')
show(0x67916c,30,'arm')
show(0x67916c,30,'thumb')
show(0x1f8330,50,'thumb')
show(0x1f83d0,30,'thumb')
show(0x1f8450,70,'thumb')
show(0xbb48c0,80,'thumb')
show(0xbb48c0,80,'arm')
