import capstone
d=open('third_part_information/program.bin','rb').read()
def show(off,count=40,mode='arm'):
    md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM if mode=='arm' else capstone.CS_MODE_THUMB)
    print(f'--- {off:#x} {mode} ---')
    for i in md.disasm(d[off:off+count*4], off):
        print(f'{i.address:08x}: {i.bytes.hex():20s} {i.mnemonic:8s} {i.op_str}')
show(0x678f00,40,'arm')
show(0x678f00,40,'thumb')
show(0x679100,40,'arm')
show(0x679100,40,'thumb')
print('--- hex 0x00-0x100 ---')
for k in range(0,0x100,16):
    c=d[k:k+16]
    print(f'{k:04x}  {c.hex(" ")}  {"".join(chr(x) if 32<=x<127 else "." for x in c)}')
print('--- hex 0x8f8ee0 ---')
for k in range(0x8f8ee0,0x8f8f20,16):
    c=d[k:k+16]; print(f'{k:08x}  {c.hex(" ")}')
