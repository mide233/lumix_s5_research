from capstone import *
d=open('output/s5_program_ram.bin','rb').read(); md=Cs(CS_ARCH_ARM,CS_MODE_THUMB)
for start,ln in [(0x53e100,0x280),(0x53e300,0x180),(0x4b0e80,0x120)]:
    print(f'==== {start:#x}')
    for i in md.disasm(d[start:start+ln],start):
        print(f'{i.address:#08x}: {i.mnemonic:8s} {i.op_str}')
