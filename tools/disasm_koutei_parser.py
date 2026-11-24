from capstone import *
p='output/s5_program_ram.bin'; d=open(p,'rb').read()
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB)
for start,ln in [(0x540cf8,0x300),(0x540ed4,0x300),(0x4f2b6c,0x60),(0x10911f8,0x80)]:
    print(f'==== {start:#x}')
    for i in md.disasm(d[start:start+ln],start):
        print(f'{i.address:#08x}: {i.mnemonic:8s} {i.op_str}')
