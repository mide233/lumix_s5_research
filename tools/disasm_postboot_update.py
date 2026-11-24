from capstone import *
P='output/s5_postboot_ram.bin'
BASE=0x87267000
data=open(P,'rb').read()
def off(v): return v-BASE
md=Cs(CS_ARCH_ARM,CS_MODE_THUMB); md.detail=False
for start,end in [(0x879176D4,0x87917980),(0x87916C80,0x87916DC0),(0x8794E600,0x8794E740)]:
    print(f'===== {start:#010x}..{end:#010x} =====')
    code=data[off(start):off(end)]
    for ins in md.disasm(code,start):
        note=''
        # annotate pc-relative literal loads
        if ins.mnemonic in ('ldr','ldr.w') and 'pc' in ins.op_str:
            try:
                imm=int(ins.op_str.split('#')[-1].rstrip(']'),0)
                # capstone prints [pc, #0x..]
                lit=(ins.address+4)&~3
                lit+=imm
                if 0<=off(lit)<len(data)-4:
                    val=int.from_bytes(data[off(lit):off(lit)+4],'little')
                    note=f'  ; [{lit:#x}]={val:#x}'
            except Exception: pass
        print(f'{ins.address:#010x}: {ins.mnemonic:8s} {ins.op_str}{note}')
