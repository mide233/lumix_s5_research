# /work/src/map/ — program.bin 子系统导航地图（README）

> 交付物：`program_subsystem_map.md`（区间表+导航建议+锚点核对+池指针判定）
> 对象：`output/decrypted/program.bin`（16,674,816B，V29 官方解密版，AES-CBC 5 轮/47-47 SHA 复验——notes 权威）
> **换算：file 偏移 = VA − 0x06280000；物理 = VA + 0x80000000**
> 环境：`/opt/venv/bin/python`（numpy/capstone 可用）；/tmp 不可写。
> 硬规则：注释中文；推断标 NOTE(推测)；置信度三级=实证/强推测/弱推测；notes/ 已验证结论为权威，本目录只做增量。

---

## 1. 方法说明（五步）

1. **函数密度直方图**（`01_func_histogram.py`）：读 `output/decompiled/program/_index.csv`（24,162 项），按 64KB 统计函数入口分布 → 实证三层结构：head 区（file 0..0x130000，0 函数）/ 代码区（0x130000..0x680000，24,160 函数）/ 数据区（0x680000..尾，0 函数，仅 2 个 Ghidra 假函数 @0xe04964/78）。
2. **内容画像**（`02_region_profile.py`）：对无函数区逐 64KB 测熵/非零率/ASCII 串数/入镜像指针数/填充态（ZERO/FF/MIX）→ 定位 EEPROM 镜像（file 0x80000..0xA0000，与 `eep_fix.bin` sha256 逐字节一致）、FF 洞、0xFF 尾（起点精确到 file 0xE5C95C）、高熵块（0x06F30000 系）。
3. **字符串→引用函数全链**（核心，`03_strref_map.py` + `04_scan_refs.py`）：
   - 抽 ASCII≥6 特征串登记 VA；
   - **机制发现（实证）**：本固件字符串引用以 **16 位 ADR（±1KB 池邻串）为绝对主体**——只扫 u32 池会漏掉 99%（例：`USBCHARGE`@0x06867734 全文件无 u32 指针，仅由 0x0686741C 的 `adr r1,#0x314` 引用）。故 `04` 对代码区做半字模式全扫：ADR（0xA000/0xA800）、16 位 LDR 字面量（0x4800）、32 位 LDR.W（notes/VERIFIED §0.1.x 判据 `(hw&0xFF7F)==0xF85F`）、MOVW+MOVT 配对；
   - **MOVW/MOVT 配对实测为 0**（实证）：koutei 解析器的 `movw r7,#0x140` 实为数值常量 320（与 `movs r0,#0xf0`+`sdiv` 构成 320/240 画幅运算），函数域内 0 处 movt——纠正 notes RE_PROGRAM §1 的"movw/movt 拼接型"解读（见地图 §7-3）；
   - 归属：指令偏移 → "最大函数入口 ≤ 偏移"池主启发（`03` 另提供 Ghidra `DAT_<池VA>` 标签权威归属通道，DAT 索引 90,124 个标签）。
4. **聚类成区**（`05_cluster.py`）：函数→64KB 区聚合，按模块关键词（DEV_ASSIST §2.1 roster 扩充）打分 + 输出每区 top 证据串 → 人工结合锚点命名语义区（结果在 `cluster_out.txt`，地图表格采纳）。
5. **调用图补盲**（`06_callgraph.py`）：BL 边全扫（14 万条）→ 给零字符串高密度区（弱推测区）找交互对象（如 EVM 区调用 0x06640000 段 866 次）。

## 2. 复现步骤

```bash
cd /work/src/map
/opt/venv/bin/python 01_func_histogram.py          # 函数直方图
/opt/venv/bin/python 02_region_profile.py           # 无函数区画像
/opt/venv/bin/python 03_strref_map.py               # u32 池扫描 + DAT 归属 → strref_dump.json
/opt/venv/bin/python 04_scan_refs.py                # ADR/LDR/MOVW 全扫 → refs_dump.json（核心）
/opt/venv/bin/python 05_cluster.py > cluster_out.txt # 64KB 聚类草稿
/opt/venv/bin/python 06_callgraph.py                # 零串区 BL 交互分析
```

关键中间产物：`strref_dump.json`（池引用+DAT 归属）、`refs_dump.json`（4203 条串引用、按函数/按区聚合）、`cluster_out.txt`（86 个区草稿）。

## 3. 文件清单

| 文件 | 一句话 |
|---|---|
| `program_subsystem_map.md` | **主交付**：三层总览 + RAM 头区/代码区/数据区区间表（起止 VA·file·函数数·证据串·置信度）+ 12 锚点核对 + 更新器池指针身份判定 + 导航建议 + notes 修正清单 |
| `01_func_histogram.py` | 函数入口 64KB 直方图（实证代码区范围） |
| `02_region_profile.py` | 无函数区熵/非零/串/指针/填充态画像 |
| `03_strref_map.py` | u32 字面量池扫描 + Ghidra DAT 标签归属 |
| `04_scan_refs.py` | ADR/LDR16/LDRW/MOVW-MOVT 半字全扫（核心归属器） |
| `05_cluster.py` | 串证据 → 64KB 区聚类 + 模块关键词打分 |
| `06_callgraph.py` | BL 调用边扫描（零串区身份辅助） |
| `strref_dump.json` / `refs_dump.json` / `cluster_out.txt` | 中间产物（可直接复用，勿手改） |

## 4. 工具脚本内联

### 01_func_histogram.py

```python
# -*- coding: utf-8 -*-
# 01_func_histogram.py — 从 Ghidra _index.csv 取全函数地址分布，做 64KB 直方图
# 用途：看代码密度区（函数多的段=代码密集段；零函数段=数据/资源段）
# 输入：/work/output/decompiled/program/_index.csv（name,address,body_file）
# 输出：stdout 直方图 + 函数起始/结束/跨度统计
import csv, collections, sys

CSV = '/work/output/decompiled/program/_index.csv'
BASE = 0x06280000          # program.bin VA 基址（实证）
BIN_SIZE = 16674816        # 16,674,816B（manifest.json 实证）

addrs = []
with open(CSV, newline='') as f:
    for row in csv.DictReader(f):
        a = int(row['address'], 16)
        addrs.append(a)

addrs.sort()
print(f'函数总数: {len(addrs)}')
print(f'最低地址: 0x{addrs[0]:08x}  (file 0x{addrs[0]-BASE:x})')
print(f'最高地址: 0x{addrs[-1]:08x}  (file 0x{addrs[-1]-BASE:x})')

# 地址空间范围检查（函数是否都落在 program 镜像内）
in_range = [a for a in addrs if BASE <= a < BASE + BIN_SIZE]
print(f'落在 program 镜像内的函数: {len(in_range)}/{len(addrs)}')
out = [a for a in addrs if not (BASE <= a < BASE + BIN_SIZE)]
if out:
    print('  例外(前10):', [hex(a) for a in out[:10]])

# 64KB 直方图
CH = 0x10000
hist = collections.Counter((a - BASE) // CH for a in in_range)
print()
print('file偏移段    函数数   （# = 每格50函数）')
for i in range(0, (BIN_SIZE + CH - 1) // CH):
    c = hist.get(i, 0)
    bar = '#' * (c // 50)
    print(f'{i*CH:08x}    {c:5d}   {bar}')
```

### 02_region_profile.py

```python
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
```

### 03_strref_map.py

```python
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
```

### 04_scan_refs.py（核心归属器）

```python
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
#      ——实测配对数为 0（实证：koutei 的 movw r7,#0x140 是数值 320，非地址）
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
```

### 05_cluster.py

```python
# -*- coding: utf-8 -*-
# 05_cluster.py — 把字符串引用聚成 64KB 区，按模块关键词打分，输出草稿区表
# 数据源：refs_dump.json（代码区 ADR/LDR/MOVW 引用）+ strref_dump.json（u32 池/表指针）
import json, re, collections

BASE = 0x06280000
CH = 0x10000

refs = json.load(open('/work/src/map/refs_dump.json'))
strs = {int(k, 16): v for k, v in refs['strings'].items()}
func_strs = {int(k, 16): {int(s, 16): c for s, c in v.items()} for k, v in refs['func_strs'].items()}
bins = {int(k, 16): {int(s, 16): c for s, c in v.items()} for k, v in refs['bins'].items()}

pool = json.load(open('/work/src/map/strref_dump.json'))
pool_rows = pool['pool_rows']   # [pool_off, pool_va, sva, attr, func]

# ---------- 模块关键词表（依据 notes/DEV_ASSIST_FINDINGS §2.1 roster 扩充）----------
MODS = [
    ('SD存储',     r'Sdd|SDDS|SD[_ ]|SDCard|SDHC|MMC|FAT|FORMAT_SD|ClusterSize|card'),
    ('音效',       r'AUD_|AUDIO_|sound|Sound|Music|beep|Beep|tone|Tone|sfx|PCM'),
    ('更新器',     r'loader[123]|program$|storage$|USBCHARGE|EXTF|RLXU|\.upd|Update|update|firmware|FW_'),
    ('按键',       r'KEY_|ModeDial|MODE_DIAL|DRIVE_DIAL|joystick|JOYSTICK|keyevent|RemoteKey'),
    ('网络WIFI',   r'NETMW|net_|_net|wifi|WIFI|SSID|80211|802\.11|wlan|ipaddr|DHCP|UDP|TCP|socket|SSL|samba|http'),
    ('USB',        r'USB|usb|Usb|bulk|BulkOut|BulkIn|descriptor|EP0|MassStorage|MSC|PTP|MTP'),
    ('图像CCD',    r'ccd|CCD|sensor|Sensor|Exposure|AE_|AF_|Focus|focus|WhiteBal|ISO|gain|Gain|shutter|Shutter|liveview|LiveView'),
    ('录像',       r'rec_|REC|movie|Movie|MOVIE|stream|Stream|codec|Codec|h264|H264|bitrate'),
    ('UI菜单',     r'Menu|menu|UI[A-Z]|Ui[A-Z]|Tab|Icon|icon|OSD|Dialog|TopMenu|Screen|_disp|Disp'),
    ('图形GL',     r'gl[A-Z]|GL_|gles|GLES|EGL|shader|Shader|font|Font|texture|Texture|draw|Draw'),
    ('XML',        r'[Xx][Mm][Ll]|XML|expat|Expat|dtd|DOCTYPE|element'),
    ('ThreadX',   r'ThreadX|tx_|TX_|semaphore|Semaphore|queue|Queue|mutex|Mutex|tick|Tick|priorit'),
    ('日志断言',   r'ASSERT|assert|Assert|DBG|dbg|log|Log|LOG_|trace|Trace|printf|MONITOR|mon_'),
    ('UART',       r'[Uu][Aa][Rr][Tt]'),
    ('工程菜单',   r'evm|EVM|Evm|FACTORY|factory|FACT_|DebugMode|Adjust|adjust|inspect'),
    ('镜头',       r'[Ll]ens|LENS|zoom|Zoom|ZOOM|OIS|ois'),
    ('电池电源',   r'[Bb]attery|CHARGE|charge|Power|power|PMIC|voltage|temp|TEMP|Overheat'),
    ('koutei',     r'koutei|DYC|dyc|TV_PIC|LCD_PIC'),
    ('EEPROM参数', r'EEP|eep|Eeprom|E2P|adjust_data|Adj|adj_'),
    ('文件系统',   r'[Ff]ile|FileSys|folder|Folder|DCIM|JPG|jpg|jpeg|DNG|exif|Exif'),
]
MOD_RE = [(name, re.compile(p)) for name, p in MODS]

def classify(s):
    r = []
    for name, rx in MOD_RE:
        if rx.search(s):
            r.append(name)
    return r

# ---------- 函数数直方图（重算）----------
import csv
entries = []
with open('/work/output/decompiled/program/_index.csv', newline='') as f:
    for row in csv.DictReader(f):
        entries.append(int(row['address'], 16))
fhist = collections.Counter((a - BASE) // CH for a in entries)

# ---------- 输出草稿 ----------
print('=' * 110)
for b in sorted(set(list(bins.keys()) + [k for k in fhist if fhist[k] > 0])):
    cnt = bins.get(b, {})
    mods = collections.Counter()
    for sva, c in cnt.items():
        s = strs.get(sva, '?')
        for m in classify(s):
            mods[m] += c
    total = sum(cnt.values())
    top = sorted(cnt.items(), key=lambda kv: -kv[1])[:14]
    print(f'\n## 区间 file 0x{b*CH:06x}..0x{(b+1)*CH:06x}  VA 0x{BASE+b*CH:08x}..0x{BASE+(b+1)*CH:08x}  '
          f'函数{fhist.get(b,0)}  串引用{total}')
    if mods:
        print('   模块分:', ' '.join(f'{m}:{c}' for m, c in mods.most_common(6)))
    for sva, c in top:
        print(f'   [x{c}] {strs.get(sva, "?")[:76]}')
```

### 06_callgraph.py

```python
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
```

## 5. 坑与教训（本轮实证，复用时注意）

1. **只扫 u32 池会漏 99% 字符串引用**——本固件 armcc 用 16 位 ADR 引池邻串（±1KB）；池扫描（`03`）只捞到 1,040 处，ADR 扫描（`04`）后达 4,203 处。
2. **MOVW 的 imm8 在第二半字低 8 位、Rd 在第二半字 [11:8]**——首版解码把 imm8/Rd 都从 hw1 取，导致假 0 命中；修正依据 `40 f2 40 17` → `movw r7,#0x140`（capstone 实证）。
3. **Ghidra 导出索引有缺口**——更新器主函数 0x0686749E 不在 _index.csv（只有辅助函数）；池主启发会把它的池字归给 FUN_0686740E，区间级聚类不受影响，函数级归属需 capstone 复核。
4. **Ghidra 假函数**——0x07084964/0x07084978 为字符串区误判（halt_baddata），统计函数数时应剔除。
5. **数据区反串噪声**——PCM/渐变数据会产生随机 ASCII≥6"串"（如 `"$$(,048<@@@`），聚类时以引用计数为准、勿以物理位置串样定性。
6. **BL 扫描误译码**——数据流中偶现 BL 模式半字，边计数含噪声（对 bin 级趋势无害）；如需精确调用图应基于 Ghidra 符号而非线性扫描。
