import struct
P='output/s5_postboot_ram.bin'
BASE=0x87267000
VIRT=0x07267000
data=open(P,'rb').read()
def off(v): return v-BASE
def dump(v,n=256):
    o=off(v)
    print(f'--- {v:#010x} (file {o:#08x}) ---')
    for i in range(0,n,16):
        chunk=data[o+i:o+i+16]
        if not chunk: break
        hx=' '.join(f'{b:02x}' for b in chunk)
        asc=''.join(chr(b) if 32<=b<127 else '.' for b in chunk)
        print(f'{v+i:#010x}: {hx:<47} {asc}')
for v in (0x878955D4,0x879176D4,0x879176DC,0x879176E4,0x879176EC):
    dump(v,128)
print('\n--- occurrences of table/string pointers in postboot ---')
for needle,name in [(0x878955D4,'tbl1'),(0x879176D4,'tbl2'),(0x879176DC,'lit_dc'),(0x879176E4,'lit_e4'),(0x879176EC,'lit_ec'),(0x0631C040,'S5__str')]:
    b=struct.pack('<I',needle)
    hits=[]; start=0
    while True:
        i=data.find(b,start)
        if i<0: break
        hits.append(i); start=i+1
    print(f'{name} {needle:#010x}: {len(hits)} hits')
    for i in hits[:20]: print(f'   file {i:#08x} virt {BASE+i:#010x}')
