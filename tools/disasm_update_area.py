from capstone import *
P='output/s5_program_ram.bin'; BASE=0x06280000
data=open(P,'rb').read()
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB)
start=0x068C5F00; end=0x068C6E40
code=data[start-BASE:end-BASE]
for ins in md.disasm(code,start):
    ann=''
    if ins.mnemonic in ('adr','add','add.w') and 'pc' in ins.op_str:
        try:
            # capstone adr prints target directly; add pc,#imm prints [pc,#..]? handle both
            pass
        except: pass
    if ins.mnemonic.startswith('bl'):
        ann='  <-- CALL'
    print(f'{ins.address:#010x}: {ins.mnemonic:8s} {ins.op_str}{ann}')
