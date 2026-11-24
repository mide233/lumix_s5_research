import capstone
d=open('third_part_information/program.bin','rb').read()
def show(off,count=30,mode='arm'):
    md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM if mode=='arm' else capstone.CS_MODE_THUMB)
    print(f'--- {off:#x} {mode} ---')
    for i in md.disasm(d[off:off+count*4], off):
        print(f'{i.address:08x}: {i.bytes.hex():20s} {i.mnemonic:8s} {i.op_str}')
for off in (0xf8ee4,0xf8ee0,0xf8f00,0xf9000,0x1f8ee4):
    print('\n=== hex',hex(off),'===')
    print(d[off:off+64].hex(' '))
    show(off,20,'arm')
    show(off,20,'thumb')
