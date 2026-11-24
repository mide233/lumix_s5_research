from capstone import *
for p,start,ln in [('output/s5_program_ram.bin',0x4f2b60,0x220),('third_part_information/program.bin',0x4f2d28,0x220)]:
    d=open(p,'rb').read(); md=Cs(CS_ARCH_ARM,CS_MODE_THUMB)
    print('====',p,'start',hex(start))
    for i in md.disasm(d[start:start+ln],start):
        print(f'{i.address:#08x}: {i.mnemonic:8s} {i.op_str}')
