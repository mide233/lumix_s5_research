import capstone
d=open('third_part_information/program.bin','rb').read()
def show(off,count=40,mode='arm'):
    md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM if mode=='arm' else capstone.CS_MODE_THUMB)
    print(f'--- {off:#x} {mode} ---')
    for i in md.disasm(d[off:off+count*4], off):
        print(f'{i.address:08x}: {i.bytes.hex():20s} {i.mnemonic:8s} {i.op_str}')
for off in (0x878ee4,0x878ee0,0x878f00,0x879000,0x8f0ee4,0x8f8ee4):
    print('\n=== hex',hex(off),'===')
    c=d[off:off+64]; print(c.hex(' '))
    show(off,16,'arm')
