# -*- coding: utf-8 -*-
# 02_region_profile.py — program.bin 无函数区内容画像（熵/非零/串数/填充态/指针密度）
# 用途：判明 head 区(0x0..0x130000) 与数据区(0x680000..0xFE7000) 的内容性质
import re, math, collections, struct

d = open('/work/output/decrypted/program.bin', 'rb').read()
BASE = 0x06280000
N = len(d)

def entropy(b):
    if not b: return 0.0
    c = collections.Counter(b)
    n = len(b)
    return -sum((v / n) * math.log2(v / n) for v in c.values())

CH = 0x10000
print('file_off     VA          熵    非零%  串8+  入镜像指针  填充态')
for i in range(0, N, CH):
    seg = d[i:i + CH]
    e = entropy(seg)
    nz = sum(1 for x in seg if x) / len(seg) * 100
    sc = len(re.findall(rb'[\x20-\x7e]{8,}', seg))
    ptrs = sum(1 for j in range(0, len(seg) - 3, 4)
               if BASE <= struct.unpack_from('<I', seg, j)[0] < BASE + N)
    if seg.count(0) == len(seg):
        fill = 'ZERO'
    elif seg.count(0xff) == len(seg):
        fill = 'FF'
    else:
        fill = 'MIX'
    print(f'0x{i:08x}  0x{BASE+i:08x}  {e:5.2f}  {nz:5.1f}  {sc:4d}  {ptrs:6d}      {fill}')
