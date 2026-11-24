from capstone import *
d=open('output/s5_program_ram.bin','rb').read()
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.detail=False
for start,ln in [(0x59E900,0x180),(0x59EB60,0x140),(0x5E73E0,0x100),(0x6437A0,0x100),(0x647000,0x100)]:
    print(f'--- file {start:#x} virt {start+0x6280000:#x} ---')
    for i in md.disasm(d[start:start+ln],start+0x6280000):
        print(f'{i.address:#010x}: {i.mnemonic:8s} {i.op_str}')
