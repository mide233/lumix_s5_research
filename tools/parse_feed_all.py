import struct, sys, collections

path = sys.argv[1] if len(sys.argv) > 1 else '/tmp/feed_all.bin'
d = open(path, 'rb').read()
N = len(d) // 4
vals = list(struct.unpack_from('<%dI' % N, d, 0))
print('entries', N)

tab = {}
errs = []
nomarks = []
for i, v in enumerate(vals):
    B = 142 + i          # scan block
    P = B + 4            # physical block whose page 0 holds the marker
    if v == 0xFFFFFFFE:
        errs.append(P)
    elif v == 0xFFFF:
        nomarks.append(P)
    elif v <= 0xFEFF:
        if v in tab:
            print('DUP L', v, 'blocks', tab[v], P)
        tab[v] = P
    else:
        print('odd value', hex(v), 'at', P)

print('mapped', len(tab), 'nomarks', len(nomarks), 'errors', errs)
need = list(range(0, 109))
miss = [l for l in need if l not in tab]
print('L0..108 covered', 109 - len(miss), 'missing', miss)

for l in range(0, 165):
    if l in tab:
        print(l, tab[l])

# pairs required for L0..108
pairs = sorted({(tab[l], tab[l] + 1) for l in need if l in tab})
print('pairs needed:', len(pairs))
print('first pair', pairs[0] if pairs else None, 'last pair', pairs[-1] if pairs else None)
