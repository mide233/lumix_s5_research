#!/usr/bin/env python3
"""Look up functions in the decompiled index and optionally print bodies."""
import csv, sys, os

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
IDX = os.path.join(ROOT, "output/decompiled/program/_index.csv")
DEC = os.path.join(ROOT, "output/decompiled/program")

rows = []
with open(IDX) as f:
    for r in csv.reader(f):
        if len(r) >= 3:
            try:
                rows.append((int(r[1], 16), r[0], r[2]))
            except ValueError:
                pass
rows.sort()
starts = [r[0] for r in rows]

def enclosing(va):
    import bisect
    i = bisect.bisect_right(starts, va) - 1
    if i < 0:
        return None
    return rows[i]

for arg in sys.argv[1:]:
    va = int(arg, 16)
    hit = enclosing(va)
    if hit is None:
        print("%#x: NOT FOUND" % va)
        continue
    s, name, path = hit
    tag = "START" if s == va else "inside"
    print("%#x -> %s %s start=%#x file=%s" % (va, tag, name, s, path))
    body = os.path.join(DEC, path)
    if os.path.exists(body) and ("body" in sys.argv or len(sys.argv) == 2):
        txt = open(body, errors="replace").read()
        print("---- body ----")
        print(txt[:4000])
        print("---- end ----")
