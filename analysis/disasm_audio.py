import capstone
d=open('third_part_information/program.bin','rb').read()
def show(off,end,mode='thumb'):
    md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_ARM if mode=='arm' else capstone.CS_MODE_THUMB)
    print(f'--- {off:#x}-{end:#x} {mode} ---')
    for i in md.disasm(d[off:end], off):
        print(f'{i.address:08x}: {i.bytes.hex():20s} {i.mnemonic:8s} {i.op_str}')
show(0x1f82e0,0x1f8430,'thumb')
show(0x1f8d00,0x1f8e00,'thumb')
show(0x1f9ad0,0x1f9b80,'thumb')
show(0x21d420,0x21d4d0,'thumb')
show(0xbb4500,0xbb4800,'thumb')
print('--- hex 0xbb48e0-0xbb4940 ---')
for k in range(0xbb48e0,0xbb4940,16):
    c=d[k:k+16]; print(f'{k:08x}  {c.hex(" ")}  {"".join(chr(x) if 32<=x<127 else "." for x in c)}')
