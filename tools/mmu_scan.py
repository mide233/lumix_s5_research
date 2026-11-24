#!/usr/bin/env python3
"""Scan RAM dumps for the ARMv7 L1 page table (16KB, 4096 x 4B section entries).

Signals:
  - identity section run: entries[i]=0xAAA.. with PA==index (e.g. idx 0x862 -> 0x862...)
  - alias section run:    entries[i]=0x862.. at index 0x062 (virtual 0x062 -> phys 0x862)

A candidate table base is validated against known regions:
  0x800 loader / 0x834 rootfs2 / 0x862 program / 0x872 postboot / 0x8F0 scratch
  0x062 program alias / 0x0C0 low-RAM alias (PA learned if present)

Then decode: XN(bit4 for sections) AP TEX C/B domain for every mapped entry,
and print exec verdicts for regions of interest.
"""
import struct, sys

DUMPS = [
    ("output/s5_loader_region_ram.bin", 0x80000000),
    ("output/s5_program_ram.bin",       0x86280000),
    ("output/s5_postboot_ram.bin",     0x87267000),
    ("output/s5_rootfs2_ram.bin",      0x83400000),
    ("output/s5_rootfs1_ram.bin",      0x83100000),  # assumed; fixed below if wrong
    ("output/s5_scratch_8m.bin",       0x8F000000),
    ("output/s5_low_ram.bin",          0x0C000000),
    ("output/s5_loader_gap_ram.bin",   0x80000000),
    ("output/s5_boot_region_ram.bin",  0x80000000),
]

# entries that must hold section descriptors with given PA if the base is right
IDENT_CHECKS = {0x800: 0x800, 0x834: 0x834, 0x862: 0x862, 0x863: 0x863,
                0x872: 0x872, 0x8F0: 0x8F0}
ALIAS_CHECKS = {0x062: 0x862, 0x063: 0x863, 0x0C0: None}  # 0x0C0 PA learned

def sec_pa(e):
    return e & 0xFFF00000

def sec_str(e):
    xn = (e >> 4) & 1
    ap = (e >> 10) & 3
    tex = (e >> 12) & 7
    dom = (e >> 5) & 0xF
    c, b = (e >> 2) & 1, (e >> 3) & 1
    ng = (e >> 17) & 1; s = (e >> 16) & 1
    return f"PA={sec_pa(e):#010x} XN={xn} AP={ap:02b} TEX={tex} DOM={dom:X} C={c} B={b}{' NG' if ng else ''}{' S' if s else ''}"

def scan_dump(path, base):
    d = open(path, "rb").read()
    n = len(d) // 4
    words = struct.unpack_from(f"<{n}I", d, 0) if n else ()
    hits = []
    # find consecutive section-descriptor runs >= 4 with monotonically +1 PAs (identity or contiguous map)
    i = 0
    while i < n - 4:
        e = words[i]
        if (e & 3) == 2 and (words[i+1] & 3) == 2 and (words[i+2] & 3) == 2 and (words[i+3] & 3) == 2:
            pa0 = sec_pa(e)
            # contiguous PA run?
            if sec_pa(words[i+1]) == pa0 + 0x100000 and sec_pa(words[i+2]) == pa0 + 0x200000 and sec_pa(words[i+3]) == pa0 + 0x300000:
                # extend run
                j = i + 4
                while j < n and (words[j] & 3) == 2 and sec_pa(words[j]) == pa0 + (j - i) * 0x100000:
                    j += 1
                run_pa = pa0
                run_len = j - i
                # identity hypothesis: file word at run start belongs to L1 index == pa0>>20
                idx0 = run_pa >> 20
                tbl_phys = base + i * 4 - idx0 * 4
                hits.append((i, tbl_phys, run_pa, run_len, "identity?"))
                # alias hypothesis: virtual index 0x062 maps to PA 0x862...
                #   i.e. run at indices 0x062.. (if pa0==0x86200000): tbl = base+i*4-0x062*4
                if run_pa >= 0x80000000:
                    alias_idx_guess = run_pa >> 20  # e.g. pa 0x862 -> idx 0x062
                    tbl2 = base + i * 4 - 0x062 * 4 if run_pa == 0x86200000 else None
                    if tbl2 is not None:
                        hits.append((i, tbl2, run_pa, run_len, "alias@0x062?"))
                i = j
                continue
        i += 1
    return hits, words

def validate(base_addr, words, wbase, tbl_phys):
    """given hypothesized table phys addr inside this dump, check known indices"""
    ok = 0; detail = []
    for idx, want in IDENT_CHECKS.items():
        off = tbl_phys - base_addr
        if 0 <= off <= len(words) * 4 - 4:
            e = words[off // 4]
            if (e & 3) == 2 and sec_pa(e) == want << 20:
                ok += 1; detail.append(f"idx {idx:#05x}->{want:#05x} OK")
            else:
                detail.append(f"idx {idx:#05x} e={e:#010x} != {want << 20:#010x}")
        else:
            detail.append(f"idx {idx:#05x} outside dump")
    return ok, detail

def main():
    for path, base in DUMPS:
        try:
            hits, words = scan_dump(path, base)
        except FileNotFoundError:
            print(f"-- {path}: missing, skip"); continue
        print(f"-- {path} base {base:#010x}: {len(hits)} candidate run(s)")
        seen = set()
        for off, tbl_phys, run_pa, run_len, kind in hits:
            if tbl_phys in seen or tbl_phys < 0: continue
            seen.add(tbl_phys)
            print(f"   run@file {off*4:#x} PA {run_pa:#x} len {run_len} -> tbl {tbl_phys:#010x} ({kind})")
            # show first entries' flags for interesting indices if table inside dump
            for idx in (0x062, 0x063, 0x0C0, 0x800, 0x834, 0x862, 0x863, 0x864,
                        0x86a, 0x86b, 0x86c, 0x870, 0x872, 0x88a, 0x8F0):
                o = tbl_phys + idx * 4 - base
                if 0 <= o <= len(words) * 4 - 4:
                    e = words[o // 4]
                    tag = ""
                    if (e & 3) == 2:
                        tag = sec_str(e)
                        if idx == (sec_pa(e) >> 20): tag += "  [identity]"
                    elif (e & 3) == 1:
                        tag = f"COARSE -> L2@{e & 0xFFFFFC00:#010x}"
                    elif (e & 3) == 0:
                        tag = "FAULT"
                    print(f"      [{idx:#05x}] {e:#010x} {tag}")
        print()

if __name__ == "__main__":
    main()
