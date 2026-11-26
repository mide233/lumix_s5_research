import struct, subprocess, sys

TCB_SZ=0x144; STACK_BASE=0x09600000
tcb=open('/tmp/basew_tcb','rb').read()
stacks=open('/tmp/basew_stacks','rb').read()
def u32(b,o): return struct.unpack_from('<I',b,o)[0]

targets=[int(x) for x in sys.argv[1:]] or [7,8,11,12,13,17,19,20,21,28]

def fn(va):
    try:
        out=subprocess.run(['python3','/tmp/fnlookup.py','%#x'%(va&~1),'n'],capture_output=True,text=True,timeout=10).stdout.strip()
        return out.split(' -> ',1)[1] if ' -> ' in out else 'UNKNOWN'
    except Exception:
        return 'ERR'

def looks_code(v):
    return 0x06280000 <= (v & ~1) < 0x07260000

for k in targets:
    o=k*TCB_SZ
    sp=u32(tcb,o+8); b0=u32(tcb,o+0xc); b1=u32(tcb,o+0x10)
    print('=== TCB#%03d SP=%#x bounds %#x..%#x ===' % (k,sp,b0,b1))
    frames=[]
    for a in range(sp-STACK_BASE, b1-STACK_BASE, 4):
        v=u32(stacks,a)
        if looks_code(v):
            frames.append((STACK_BASE+a,v))
    # annotate innermost 8 frames
    for sa,v in frames[:8]:
        print('  [%#x] %#010x  %s' % (sa,v,fn(v)))
    if len(frames)>8: print('   ... %d more code frames' % (len(frames)-8))
    print()
