# -*- coding: utf-8 -*-
# 06_callgraph.py — BL 调用边扫描：给"零字符串证据"区找交互对象
# 16 位 BL: 0xF000..0xF7FF (hw1 高11位=11110) + hw2 低11位=11100/11101
# 32 位 BL: hw1&0xF800==0xF000 且 hw2&0xF800==0xF800; off = sign11(h1)<<12 | sign?(h2)<<1
import bisect, csv, collections, struct
import numpy as np

BIN = '/work/output/decrypted/program.bin'
BASE = 0x06280000
CODE_LO, CODE_HI = 0x130000, 0x680000
DEC = '/work/output/decompiled/program'

d = open(BIN, 'rb').read()
entries = []
with open(DEC + '/_index.csv', newline='') as f:
    for row in csv.DictReader(f):
        entries.append(int(row['address'], 16))
entries.sort()

def owner_of(va):
    i = bisect.bisect_right(entries, va) - 1
    return entries[i] if i >= 0 else None

hw = np.frombuffer(d, dtype='<u2', count=len(d) // 2)
edges = collections.Counter()   # (caller_bin, callee_bin) 计数
call_out = collections.defaultdict(collections.Counter)  # bin -> callee VA counter
call_in = collections.defaultdict(collections.Counter)   # bin -> caller VA counter

n_bl = 0
for off in range(CODE_LO, CODE_HI - 2, 2):
    h = int(hw[off // 2])
    if (h & 0xF800) != 0xF000:
        continue
    h2 = int(hw[off // 2 + 1])
    if (h2 & 0xF800) != 0xF800:
        continue
    # BL 编码: imm11(h)+imm11(h2), <<1, 符号扩展 23 位
    imm = ((h & 0x7FF) << 12) | ((h2 & 0x7FF) << 1)
    if imm & 0x400000:
        imm -= 0x800000
    tgt = BASE + off + 4 + imm
    if not (BASE <= tgt < BASE + len(d)):
        continue
    n_bl += 1
    caller = owner_of(BASE + off)
    if caller is None:
        continue
    cb = (caller - BASE) // 0x10000
    edges[(cb, (tgt - BASE) // 0x10000)] += 1
    call_out[cb][tgt] += 1
    call_in[(tgt - BASE) // 0x10000][caller] += 1

print('BL 指令数:', n_bl)
# 未知区：与外界的最强调用关系
UNKNOWN = [0x15, 0x16, 0x17, 0x2c, 0x32, 0x36, 0x37,
           0x38, 0x39, 0x3c, 0x41, 0x42, 0x43, 0x54,
           0x5b, 0x5d, 0x5f, 0x67, 0x63]
for b in UNKNOWN:
    print(f'\n## bin file 0x{b*0x10000:x} (VA 0x{BASE+b*0x10000:08x})')
    ce = [(o, c) for (i, o), c in edges.items() if i == b and o != b]
    ci = [(i, c) for (i, o), c in edges.items() if o == b and i != b]
    ce.sort(key=lambda t: -t[1]); ci.sort(key=lambda t: -t[1])
    print('   调出 top:', ' '.join(f'0x{o:x}:{c}' for o, c in ce[:6]))
    print('   被调 top:', ' '.join(f'0x{i:x}:{c}' for i, c in ci[:6]))
    # 被调的最具体函数
    inc = call_in[b].most_common(5)
    print('   高频被调函数:', ' '.join(f'0x{f-BASE:x}({hex(f)}):{c}' for f, c in inc))
