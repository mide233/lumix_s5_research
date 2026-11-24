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
