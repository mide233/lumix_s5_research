import sys, capstone
path=sys.argv[1]; off=int(sys.argv[2],0); size=int(sys.argv[3],0); mode=sys.argv[4] if len(sys.argv)>4 else 'thumb'
data=open(path,'rb').read()[off:off+size]
md=capstone.Cs(capstone.CS_ARCH_ARM, capstone.CS_MODE_THUMB if mode=='thumb' else capstone.CS_MODE_ARM)
md.detail=False
for ins in md.disasm(data, off):
    print(f"{ins.address:08x}: {ins.bytes.hex():<10} {ins.mnemonic:<8} {ins.op_str}")
