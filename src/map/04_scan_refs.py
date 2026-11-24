# -*- coding: utf-8 -*-
# 04_scan_refs.py — 代码区引用全扫（ADR/LDR字面量/MOVW-MOVT 三种编码）
#
# 背景（实证）：S5 program 是 armcc/RVDS Thumb 代码，字符串/数据地址的装载
# 有三种形态，只扫 u32 池会漏掉绝大多数（USBCHARGE@0x06867734 实测
# 全文件无 u32 指针，仅由 0686741c 的 16 位 ADR 引用）：
#   a) 16 位 ADR    (hw&0xF800)==0xA000(加)/0xA800(减)，目标=align4(pc+4)±imm8*4
#   b) 16 位 LDR-lit (hw&0xF800)==0x4800，目标=align4(pc+4)+imm8*4（池字=串VA）
#   c) 32 位 LDR.W-lit 按 notes/VERIFIED_FACTS §0.1.x 判据 (hw&0xFF7F)==0xF85F，
#      U 位( hw bit7)=1 加法形，目标=align4(pc+4)+(hw2&0xFFF)
#   d) MOVW+MOVT 相邻对（同 Rd，movw 先、movt 后），拼 32 位立即数
# 扫描域：代码区 file 0x130000..0x680000（其余为数据/填充，单独处理）。
# 归属：指令偏移 → 最大函数入口 <= 偏移（_index.csv 24162 项）。
import bisect, csv, json, os, re, struct, collections
import numpy as np

BIN = '/work/output/decrypted/program.bin'
DEC = '/work/output/decompiled/program'
BASE = 0x06280000
CODE_LO, CODE_HI = 0x130000, 0x680000   # 函数直方图实证的代码区
OUT = '/work/src/map/refs_dump.json'

d = open(BIN, 'rb').read()
N = len(d)

# ---------- 函数入口表 ----------
entries = []
with open(os.path.join(DEC, '_index.csv'), newline='') as f:
    for row in csv.DictReader(f):
        entries.append(int(row['address'], 16))
entries.sort()
print('函数入口:', len(entries))

def owner_of(off):
    va = BASE + off
    i = bisect.bisect_right(entries, va) - 1
    return entries[i] if i >= 0 else None

# ---------- 字符串表（ASCII>=6）----------
strs = {}
for m in re.finditer(rb'[\x20-\x7e]{6,}', d):
    strs[BASE + m.start()] = m.group().decode('ascii', 'replace')
print('串数:', len(strs))
str_set = set(strs)

# ---------- 半字扫描 ----------
hw = np.frombuffer(d, dtype='<u2', count=N // 2)
hits = []   # (指令off, 目标VA, 机制)
ALIGN4 = lambda x: x & ~3

for off in range(CODE_LO, CODE_HI - 4, 2):
    h = int(hw[off // 2])
    # a) 16 位 ADR
    if (h & 0xF800) == 0xA000:
        t = BASE + ALIGN4(off + 4) + (h & 0xFF) * 4
        hits.append((off, t, 'ADR'))
        continue
    if (h & 0xF800) == 0xA800:
        t = BASE + ALIGN4(off + 4) - (h & 0xFF) * 4
        hits.append((off, t, 'ADR-'))
        continue
    # b) 16 位 LDR 字面量
    if (h & 0xF800) == 0x4800:
        t = BASE + ALIGN4(off + 4) + (h & 0xFF) * 4
        hits.append((off, t, 'LDR16'))
        continue
    # c) 32 位 LDR.W 字面量（notes 判据）
    if (h & 0xFF7F) == 0xF85F:
        h2 = int(hw[off // 2 + 1])
        if h & 0x80:      # U=1 加法形（0xF8DF 族）
            t = BASE + ALIGN4(off + 4) + (h2 & 0xFFF)
        else:
            t = BASE + ALIGN4(off + 4) - (h2 & 0xFFF)
        hits.append((off, t, 'LDRW'))
        continue
    # d) MOVW → 找同 Rd 的 MOVT（修正版解码）
    #    MOVW T3: hw1=11110 i 10 0100 imm4, hw2=0 imm3 Rd imm8 → Rd=hw2[11:8]
    #    imm16 = imm4:i:imm3:imm8（MOVW 取低 16 位，MOVT 取高 16 位）
    if (h & 0xFBF0) == 0xF240:
        h2w = int(hw[off // 2 + 1])          # MOVW 的第二半字（含 imm3/Rd/imm8）
        imm4_1 = h & 0xF
        i1 = (h >> 10) & 1
        imm8_1 = h2w & 0xFF                  # imm8 在 hw2 低 8 位（实证 40f24017→r7,#0x140）
        for k in range(1, 9):
            j = off // 2 + k
            if j * 2 >= CODE_HI:
                break
            h2 = int(hw[j])
            if (h2 & 0xFBF0) == 0xF2C0:
                rd2 = (h2 >> 8) & 0xF
                # 需要同一 Rd：MOVW 的 Rd 在其自身 hw2[11:8]
                rdw = (h2w >> 8) & 0xF
                if rd2 == rdw:
                    imm4_2 = h2 & 0xF
                    i2 = (h2 >> 10) & 1
                    imm3_2 = (h2 >> 12) & 7
                    imm8_2 = h2 & 0xFF
                    imm3_1 = (h2w >> 12) & 7
                    lo16 = (imm4_1 << 12) | (i1 << 11) | (imm3_1 << 8) | imm8_1
                    hi16 = (imm4_2 << 12) | (i2 << 11) | (imm3_2 << 8) | imm8_2
                    t = (hi16 << 16) | lo16
                    hits.append((off, t, 'MOVW'))
                    break
print('引用指令命中(全目标):', len(hits))

# ---------- 过滤目标 ----------
in_img = lambda t: BASE <= t < BASE + N
str_ref = []       # 字符串引用
img_ref = []       # 镜像内任意目标（供表/锚点用）
for off, t, mech in hits:
    if not in_img(t):
        continue
    img_ref.append((off, t, mech))
    if t in str_set:
        str_ref.append((off, t, mech))
print('镜像内目标引用:', len(img_ref), ' 其中字符串引用:', len(str_ref))

# ---------- 归属 ----------
func_strs = collections.defaultdict(collections.Counter)
for off, t, mech in str_ref:
    o = owner_of(off)
    if o is not None:
        func_strs[o][t] += 1
print('带字符串证据的函数:', len(func_strs))

# ---------- 64KB 聚合 ----------
CH = 0x10000
bins = collections.defaultdict(collections.Counter)
for fva, cnt in func_strs.items():
    b = (fva - BASE) // CH
    for sva, c in cnt.items():
        bins[b][sva] += c

out = {
    'base': BASE, 'chunk': CH,
    'strings': {hex(k): v for k, v in strs.items()},
    'func_strs': {hex(f): {hex(s): c for s, c in cnt.items()} for f, cnt in func_strs.items()},
    'bins': {hex(b): {hex(s): c for s, c in cnt.items()} for b, cnt in bins.items()},
    'img_ref_count': len(img_ref),
    'str_ref_count': len(str_ref),
    'mech_count': collections.Counter(m for _, _, m in str_ref),
}
with open(OUT, 'w') as f:
    json.dump(out, f)
print('机制分布:', dict(out['mech_count']))
print('落盘', OUT)

# 快速 sanity：已知锚点检查
# 0x06479e5e 音效表读取函数应引用 0x06E35100 附近表基（notes: DAT_06479eec）
anchor_checks = {
    0x06479e5e: '音效表读取函数',
    0x0686740e: 'USBCHARGE 判定（更新器）',
}
for fva, name in anchor_checks.items():
    cnt = func_strs.get(fva)
    print(f'sanity {name} 0x{fva:08x}: 串引用数={len(cnt) if cnt else 0}',
          [strs[s][:20] for s in list(cnt)[:5]] if cnt else '')
