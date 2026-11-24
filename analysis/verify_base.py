import struct, sys
p='third_part_information/program.bin'
d=open(p,'rb').read()
n=len(d)
print('len',hex(n))

def is_str(off, minlen=6, maxlen=160):
    if off<0 or off>=n: return False
    end=off
    while end<n and end-off<maxlen and d[end]!=0:
        c=d[end]
        if not (32<=c<127 or c in (9,10,13)): return False
        end+=1
    if end>=n or end==off: return False
    return (end-off)>=minlen

bases=[0x08000000,0x08100000,0x08400000,0x08800000,0x08A00000,0x08F00000,0x07000000,0x06000000]
for B in bases:
    hits=0; strhits=0; examples=[]
    for off in range(0,n-3,4):
        W=struct.unpack_from('<I',d,off)[0]
        if B<=W<B+n:
            hits+=1
            t=W-B
            if is_str(t):
                strhits+=1
                if len(examples)<8: examples.append((hex(off),hex(W),hex(t),d[t:t+40].split(b'\0')[0]))
    print(f'base {B:#x}: inrange={hits} strhits={strhits}')
    for e in examples: print('   ',e)

print('\n--- words equal 0x08A94B7C ---')
pat=struct.pack('<I',0x08A94B7C)
i=0
while True:
    j=d.find(pat,i)
    if j<0: break
    print(hex(j), 'context:', d[max(0,j-16):j+16].hex())
    i=j+1

print('\n--- dump at 0x0A94B7C (base 0x08000000) ---')
off=0x0A94B7C
for k in range(0,0x100,16):
    chunk=d[off+k:off+k+16]
    print(f'{off+k:08x}  {chunk.hex(" ")}  {"".join(chr(c) if 32<=c<127 else "." for c in chunk)}')
