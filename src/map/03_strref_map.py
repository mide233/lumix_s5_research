# -*- coding: utf-8 -*-
# 03_strref_map.py — 字符串→字面量池→引用函数 全链归属（子系统聚类的主数据源）
#
# 方法（与 notes/RE_PROGRAM.md §1 方法论一致）：
#   1) 从 program.bin 抽 ASCII>=6 特征串，登记 VA（file off + 0x06280000）
#   2) 全文件 4 对齐扫 u32==串VA → 字面量池位置（只收 4 对齐，天然排除
#      notes 记录过的"高熵数据流 misaligned 偶现误判"）
#   3) 池 VA → 引用函数：优先用 Ghidra 反编译文本里的 DAT_<池VA> 标签
#      （权威，代表 Ghidra 证明了该函数引用此池），否则回退到
#      "最大函数入口 <= 池VA" 的池主启发（NOTE(推测)）
#   4) 函数 → 64KB 区间聚合，输出每区间的证据串
import csv, json, os, re, struct, sys, collections
import numpy as np

BIN = '/work/output/decrypted/program.bin'
DEC = '/work/output/decompiled/program'
BASE = 0x06280000
OUT = '/work/src/map/strref_dump.json'

d = open(BIN, 'rb').read()
N = len(d)
print(f'program.bin {N} B')

# ---------- 1) 函数入口表 ----------
entries = []
with open(os.path.join(DEC, '_index.csv'), newline='') as f:
    for row in csv.DictReader(f):
        entries.append((int(row['address'], 16), row['name'], row['body_file']))
entries.sort()
eaddrs = [e[0] for e in entries]
import bisect
def owner_of(va):
    """池主启发：最大函数入口 <= va"""
    i = bisect.bisect_right(eaddrs, va) - 1
    return entries[i][0] if i >= 0 else None

# ---------- 2) 字符串抽取 ----------
STR_RE = re.compile(rb'[\x20-\x7e]{6,}')
strs = {}
for m in STR_RE.finditer(d):
    va = BASE + m.start()
    strs[va] = m.group().decode('ascii', 'replace')
print(f'ASCII>=6 串数: {len(strs)}')
str_vas = np.array(sorted(strs), dtype=np.uint64)

# ---------- 3) u32 全扫（4 对齐）找字面量池 ----------
u32 = np.frombuffer(d, dtype='<u4', count=N // 4)
# 池位置：值 == 串VA（串VA 全部 >= 0x06280000）
cand = np.isin(u32, str_vas)
hit_off = np.nonzero(cand)[0] * 4
print(f'4 对齐 u32==串VA 池命中: {len(hit_off)}')

# ---------- 4) DAT 标签索引（一遍扫 24k .c） ----------
# Ghidra DAT 标签 = 证明该函数引用了该地址；DAT_ 后 8 位小写 hex
DAT_RE = re.compile(rb'DAT_([0-9a-f]{8})')
dat_owner = collections.defaultdict(set)   # DAT VA(hex字符串) -> 函数入口集合
dat_hit = 0
for va, name, body in entries:
    try:
        with open(os.path.join(DEC, body), 'rb') as f:
            txt = f.read()
    except OSError:
        continue
    for m in DAT_RE.finditer(txt):
        dat_owner[int(m.group(1), 16)].add(va)
        dat_hit += 1
print(f'DAT 标签总数: {dat_hit}, 唯一 DAT VA: {len(dat_owner)}')

# ---------- 5) 归属 ----------
# hits: pool_off -> set(string VA)
pool_hits = collections.defaultdict(list)
for off in hit_off:
    w = int(u32[off // 4])
    pool_hits[off].append(w)

func_strs = collections.defaultdict(collections.Counter)   # 函数VA -> Counter(串VA)
pool_rows = []           # (pool_off, pool_va, sva, attr_type, func_va)
for off, svas in pool_hits.items():
    pva = BASE + off
    funcs = dat_owner.get(pva, set())
    if funcs:
        for fva in funcs:
            for sva in svas:
                func_strs[fva][sva] += 1
                pool_rows.append((off, pva, sva, 'DAT', fva))
    else:
        owa = owner_of(pva)
        if owa is None:
            continue
        for sva in svas:
            func_strs[owa][sva] += 1
            pool_rows.append((off, pva, sva, 'OWNER', owa))

n_dat = sum(1 for r in pool_rows if r[3] == 'DAT')
print(f'池→函数归属行: {len(pool_rows)}（DAT 权威 {n_dat} / OWNER 启发 {len(pool_rows)-n_dat}）')

# ---------- 6) 64KB 聚合 + 落盘 ----------
CH = 0x10000
bins = collections.defaultdict(collections.Counter)
for fva, cnt in func_strs.items():
    b = (fva - BASE) // CH
    for sva, c in cnt.items():
        bins[b][sva] += c
out = {
    'base': BASE,
    'chunk': CH,
    'strings': {hex(k): v for k, v in strs.items()},
    'func_strs': {hex(f): {hex(s): c for s, c in cnt.items()} for f, cnt in func_strs.items()},
    'bins': {hex(b): {hex(s): c for s, c in cnt.items()} for b, cnt in bins.items()},
    'pool_rows': [[hex(r[0]), hex(r[1]), hex(r[2]), r[3], hex(r[4])] for r in pool_rows],
}
with open(OUT, 'w') as f:
    json.dump(out, f)
print(f'落盘 {OUT}，函数带证据串: {len(func_strs)}，区间数: {len(bins)}')
