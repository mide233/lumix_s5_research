import struct
d=open('third_part_information/program.bin','rb').read()
bases=[0x3bf0000,0x4cf0000,0x88d0000,0x6280000,0x8910000,0x4ce0000,0x8ba0000,0x5020000,0x5010000,0x4d00000,0x7ff0000,0x61c0000,0x7ec0000,0x3ec0000,0x5940000,0x06000000]
for b in bases:
    pat=struct.pack('<I',b)
    offs=[]; i=0
    while True:
        i=d.find(pat,i)
        if i<0: break
        offs.append(i); i+=1
    print(hex(b),len(offs),[hex(x) for x in offs[:12]])
