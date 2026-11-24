#!/usr/bin/env python3
"""Live MMU L1 page-table scanner for the DC-S5 (service mode, READ-ONLY).

Facts used as the anchor signature (all previously proven on hardware):
  * program RAM: virtual 0x06280000 == physical 0x86280000  -> L1 idx 0x062 maps PA 0x862
  * focus-hook payload executed at physical 0x86370000      -> L1 idx 0x862/0x863 map PA
    0x862/0x863 identity, XN=0
So the real table satisfies BOTH:
  idx 0x062 -> descriptor (sec/super/coarse) targeting PA 0x862
  idx 0x862 -> descriptor targeting PA 0x862 (identity), XN=0
  idx 0x863 -> descriptor targeting PA 0x863 (identity), XN=0

The table is 16KB-aligned. For every 16KB candidate we read only two 1KB
slices (offset +0x0000 covers idx 0x062, +0x2000 covers idx 0x860..0x86F),
so a full 128MB sweep costs ~16MB of USB traffic.

On a hit the whole 16KB table is dumped and decoded; verdicts answer:
  where can a >184KB user binary (e.g. DOOM) live?

Usage:
  python tools/mmu_live_scan.py                       # default ranges
  python tools/mmu_live_scan.py --start 0x81000000 --end 0x83000000
  python tools/mmu_live_scan.py --decode output/mmu_l1_table_XXX.bin
"""
from __future__ import annotations

import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__))))
from s5_service_usb import Service  # noqa: E402

DEFAULT_RANGES = [
    (0x80100000, 0x83000000),   # between loader dump and rootfs1
    (0x83E00000, 0x86280000),   # between rootfs2 dump and program dump
    (0x87280000, 0x88B00000),   # after postboot dump, incl. globals 0x88Axxxxx
    (0x8F800000, 0x90000000),   # after scratch dump
]

INTEREST = [0x062, 0x063, 0x06A, 0x08A, 0x0C0, 0x0F3,
            0x800, 0x831, 0x834, 0x862, 0x863, 0x86A, 0x86B, 0x86C,
            0x870, 0x872, 0x88A, 0x8F0, 0x8F3]


def desc(e):
    t = e & 3
    if t == 0:
        return "fault", None, None
    if t == 1:  # coarse (L2 ptr) / large page if in L2
        return "coarse", e & 0xFFFFFC00, None
    # t == 2: section or supersection
    pa = e & 0xFFF00000
    xn = (e >> 4) & 1
    return "sec", pa, xn


def anchors_match(w062, w862, w863):
    """Strict dual-anchor check. Returns None or dict of matched form."""
    def ok062(e):
        if (e & 3) == 2:
            return (e & 0xFFF00000) == 0x86200000 or (e & 0xFF000000) == 0x86000000
        if (e & 3) == 1:
            return True  # coarse accepted only if paired with exact identity below
        return False

    def ok86(e, pa):
        if (e & 3) != 2:
            return False
        if (e & 0xFFF00000) == (pa << 20):
            return True
        if (e & 0xFF000000) == 0x86000000:  # supersection covering 0x86x
            return True
        return False

    if not (ok062(w062) and ok86(w862, 0x862) and ok86(w863, 0x863)):
        return None
    # XN of 0x863 must be 0 (payload ran at 0x86370000)
    if (w863 & 3) == 2 and ((w863 >> 4) & 1):
        return None
    return {"w062": w062, "w862": w862, "w863": w863}


def decode_table(tbl: bytes, base_va_idx_hint=None):
    n = len(tbl) // 4
    w = struct.unpack_from(f"<{n}I", tbl, 0)
    out = []
    for idx in INTEREST:
        if idx >= n:
            continue
        e = w[idx]
        kind, pa, xn = desc(e)
        if kind == "sec":
            ap = (e >> 10) & 3
            tex = (e >> 12) & 7
            note = f"PA={pa:#010x} XN={xn} AP={ap:02b} TEX={tex}"
            if (e & 0xFF000000) == 0x86000000 and (e & 0xFFF00000) not in (0x86200000, 0x86300000):
                note += " [16MB-supersection?]"
        elif kind == "coarse":
            note = f"COARSE -> L2@{pa:#010x}"
        else:
            note = kind
        out.append((idx, e, note))
    return out


def read_word_at(s, addr):
    blk = s.read_block(addr & ~1023)
    return struct.unpack_from("<I", blk, addr & 1023)[0]


def sweep(s, start, end, outdir, stop_on_hit=False):
    hits = []
    pos = start
    step = 0x4000
    while pos + 0x4000 <= end:
        try:
            lo = s.read_block(pos)            # covers idx 0x000..0xFF (incl. 0x062)
            hi = s.read_block(pos + 0x2000)   # covers idx 0x800..0x8FF (incl. 0x860..0x86F)
        except Exception as e:
            print(f"  read fail @{pos:#x}: {e}; skipping 16KB", file=sys.stderr)
            pos += step
            continue
        w062 = struct.unpack_from("<I", lo, 0x062 * 4)[0]
        w862 = struct.unpack_from("<I", hi, (0x862 - 0x800) * 4)[0]
        w863 = struct.unpack_from("<I", hi, (0x863 - 0x800) * 4)[0]
        m = anchors_match(w062, w862, w863)
        if m:
            print(f"  ** TABLE CANDIDATE at {pos:#010x} (w062={m['w062']:#010x} "
                  f"w862={m['w862']:#010x} w863={m['w863']:#010x})")
            tbl = b"".join(s.read_block(pos + k * 1024) for k in range(16))
            path = os.path.join(outdir, f"mmu_l1_table_{pos:08x}.bin")
            with open(path, "wb") as f:
                f.write(tbl)
            print(f"     dumped -> {path}")
            hits.append((pos, path))
            if stop_on_hit:
                break
        if (pos - start) % (16 * 1024 * 1024) < step:
            print(f"  ... {pos:#010x} / {end:#010x}", flush=True)
        pos += step
    return hits


def cmd_sweep(args):
    os.makedirs(args.outdir, exist_ok=True)
    ranges = []
    if args.start and args.end:
        ranges = [(int(args.start, 0), int(args.end, 0))]
    else:
        ranges = DEFAULT_RANGES
    all_hits = []
    with Service(args.serial) as s:
        for i, (a, b) in enumerate(ranges):
            print(f"range {i + 1}/{len(ranges)}: {a:#010x}..{b:#010x} "
                  f"({(b - a) // 0x100000} MB, ~{(b - a) // 0x8000} candidates)")
            all_hits += sweep(s, a, b, args.outdir)
    print(f"\n{len(all_hits)} table(s) found")
    for pos, path in all_hits:
        print(f"  {pos:#010x} -> {path}")
    return 0


def cmd_decode(args):
    tbl = open(args.path, "rb").read()
    if len(tbl) < 0x4000:
        sys.exit("table file smaller than 16KB")
    print(f"decode {args.path}")
    for idx, e, note in decode_table(tbl):
        print(f"  [{idx:#05x}] {e:#010x}  {note}")
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--serial", default=None)
    p.add_argument("--outdir", default="output")
    sub = p.add_subparsers(dest="cmd", required=True)
    q = sub.add_parser("scan", help="sweep undumped RAM (read-only)")
    q.add_argument("--start")
    q.add_argument("--end")
    q.set_defaults(func=cmd_sweep)
    q = sub.add_parser("decode", help="decode a dumped table file")
    q.add_argument("path")
    q.set_defaults(func=cmd_decode)
    args = p.parse_args()
    return args.func(args)


if __name__ == "__main__":
    raise SystemExit(main())
