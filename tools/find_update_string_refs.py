import struct
P='output/s5_postboot_ram.bin'; BASE=0x87267000
data=open(P,'rb').read()
strs={
0x873AFE48:'before update',
0x8772D088:'Version Error',
0x8777D3E4:'UpdateBuffer',
0x877957AC:'MML_UPDATE_BACKUP',
0x87734668:'restore.bin',
0x87284E28:'init sdcard',
0x879176D4:'update struct',
0x878955D4:'EEPROM table',
0x0631C040:'S5___ str',
}
for v,name in strs.items():
    print(f'--- {name} {v:#010x} ---')
    for width,fmt in [(4,'<I'),(2,'<H')]:
        b=struct.pack(fmt,v & ((1<<(width*8))-1))
        hits=[]; st=0
        while True:
            i=data.find(b,st)
            if i<0: break
            hits.append(i); st=i+1
        print(f'  {width*8}-bit exact: {len(hits)}')
        for i in hits[:10]: print(f'    file {i:#08x} phys {BASE+i:#010x}')
