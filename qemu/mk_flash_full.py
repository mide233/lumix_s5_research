#!/usr/bin/env python3
"""Build the full-chain NAND image with the bring-up shims applied.

The base image is produced exactly like mk_flash.py (first 256 physical
pages copied from the NAND dump, program.bin appended from logical page
256).  Three small patches are then applied so the official loader1 ->
loader2 -> image3 chain reaches program in QEMU:

  0x5C20   loader2 ARM "beq skip image3"  -> nop  (always read image3)
  0x6CA0   loader2 Thumb "b ." fail loop  -> nop  (continue after probe)
  0x13F6C  image3 NAND probe entry        -> movs r0,#0; bx lr

These patches are emulator bring-up shims, not changes to the official
firmware files.  They are applied to the flash copy only.

Usage:
    python3 qemu/mk_flash_full.py
    python3 qemu/mk_flash_full.py -o /tmp/flash_full.bin
"""
import argparse
import os
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import mk_flash  # noqa: E402


PATCHES = [
    (0x5C20, bytes.fromhex("0000a0e1"),
     "loader2: force image3 read (ARM beq -> nop)"),
    (0x6CA0, bytes.fromhex("00bf"),
     "loader2: skip platform probe fail loop (Thumb b . -> nop)"),
    (0x13F6C, bytes.fromhex("00207047"),
     "image3: NAND probe -> movs r0,#0; bx lr"),
]

# Synthetic resource partition (bring-up shim, env PVC03V_SYNTH_RESOURCE=1).
#
# The RTOS resource-staging stages (driver fn 0x6549440, stage table
# 0x06F52BB0) copy five media blobs from the resource partition into RAM
# and require each staged blob to begin with the magic "LOAD"
# (0x44414F4C).  The real resource partition (physical rows 9344+) was
# never captured in our 2 MB dump, so this shim synthesises one that
# satisfies the gate:
#
#  * The RTOS boot scan fills the logical->physical offset table
#    (0x08CDFD38) from the spare field (gap0[2..3], big-endian) of the
#    page held in its extraction buffer.  Empirically (GDB hbreak at the
#    table write 0x640467e, re-confirmed after the copy-side FIFO fix),
#    while the scan processes block B (row register R = B*64) that
#    buffer holds the page 256 rows ahead of R (a stable artifact of
#    the scan's own command pipeline, which leaves unconsumed entries
#    in the controller FIFO between block reads).
#  * STAGE_MAP below assigns five (scan block, stage start logical page)
#    pairs so the scan maps each stage's starting logical page L to a
#    block B, with a "LOAD" descriptor on the page the stage cookie
#    actually reads (row = (L & 63) + B*64).  The descriptor's fields
#    are all zero: the cookie's bss-clear and copy loops degenerate to
#    no-ops and the stage returns success.
#  * Every other synthetic page is all-0xff: its spare field reads
#    0xffff, which the driver's range check (bound 7854 = [mirror+0x2c])
#    rejects, so no accidental offset-table entries appear.
#
# The faithful completion remains dumping the real resource partition
# (physical rows 9344..~23039 via the RTOS read primitive) and merging
# it here instead of the synthetic pages.
SYNTH_ROW_BASE = 9344          # resource partition base (capacity 0x3dee blocks)
SYNTH_ROWS = 14208             # blocks 146..367: full L=0..107 coverage
GAP0_OFF = 512                 # user spare lives at page bytes 512..533
BUF_LAG = 256                  # scan extraction buffer lag (stable, see below)

# (scan block B, stage start L): the scan writes table[L] = B; the
# stage cookie reads the page at (L & 63) + B*64.
#
# L is the driver's page index = stage_start_sector >> 8 (the read
# setup 0x640564e computes page = (sector>>2)>>shift with
# [mirror+0x11] = 6, i.e. a 128 KiB "super-page"; row = (L & 63) +
# table[L] << 6 with mask [mirror+0x10] = 0x3f).  GDB evidence: at
# stage1's cookie check [mirror+0x18] (the page field) held 0x24 for
# sector 0x2400.  The stage start sectors are {0, 9216, 9472, 25600,
# 25856} (media offsets /512), so L = {0, 36, 37, 100, 101}.
STAGE_MAP = [
    (146, 0),      # stage0: L=0,  cookie row (0&63)+146*64  = 9344
    (148, 36),     # stage1: L=36, cookie row 36+148*64        = 9508
    (150, 37),     # stage2: L=37, cookie row 37+150*64        = 9637
    (152, 100),    # stage3: L=100, cookie row (100&63)+152*64 = 9764
    (154, 101),    # stage4: L=101, cookie row 37+154*64       = 9893
]

# The five entries above only map each stage's *starting* logical page.
# The stages copy contiguous media spans totalling L=0..107, so every
# intermediate 128 KiB block must resolve too; otherwise the copy stops
# at the first unmapped L (observed: L=1, then L=2, ...).  Fill all gaps
# with consecutive even scan blocks starting at 156 (the next block after
# stage4's feed); the first scan pass only visits even blocks.  L=108 is
# deliberately left unmapped: it is the 0x1800 resource-helper blob whose
# destination (0x8C98940) is outside the modelled DMA window, so the
# two-case SRAM helper stub at 0x70028000 handles that call instead.
_NEXT_BLK = 156
_PRESENT_L = {logical for _, logical in STAGE_MAP}
for _l in range(108):
    if _l in _PRESENT_L:
        continue
    STAGE_MAP.append((_NEXT_BLK, _l))
    _NEXT_BLK += 2

LOAD_BLOB = b"LOAD" + b"\x00" * 28   # magic + zero bss/copy fields -> no-op


def synth_resource_pages():
    pages = bytearray(b"\xff" * (mk_flash.PAGE_PHYS * SYNTH_ROWS))

    def page_off(row):
        if not (SYNTH_ROW_BASE <= row < SYNTH_ROW_BASE + SYNTH_ROWS):
            raise ValueError(f"row {row} outside the synthetic region")
        return (row - SYNTH_ROW_BASE) * mk_flash.PAGE_PHYS

    for blk, logical in STAGE_MAP:
        # Offset-table feed: the extraction buffer holds this page while
        # the scan processes block `blk`; its spare field = `logical`.
        ext_off = page_off(blk * 64 + BUF_LAG)
        pages[ext_off + GAP0_OFF + 2] = (logical >> 8) & 0xff
        pages[ext_off + GAP0_OFF + 3] = logical & 0xff
    # Stage cookie robustness: the copy's page commands land with a
    # one-slot lag (empirically the DMA for row R writes the dest slot
    # of R-1), so whichever page ends up at a stage's dest[0] must carry
    # the descriptor.  Put "LOAD"+zero fields at EVERY synthetic page's
    # data head; the extraction pages' gap fields above are unaffected.
    for off in range(0, len(pages), mk_flash.PAGE_PHYS):
        pages[off:off + len(LOAD_BLOB)] = LOAD_BLOB
    return pages


def encode_resource_block(data_128k: bytes, logical: int) -> bytes:
    """Encode a 128 KiB logical resource block into 64 physical 2112B pages."""
    if len(data_128k) < 64 * mk_flash.PAGE_DATA:
        data_128k = data_128k + b"\xff" * (
            64 * mk_flash.PAGE_DATA - len(data_128k)
        )
    sp0 = (
        bytes([0xDD, 0xFF, (logical >> 8) & 0xFF, logical & 0xFF])
        + b"\xff" * (mk_flash.BLOCK0_SPARE - 4)
    )
    spn = b"\xff" * mk_flash.BLOCK_SPARE
    out = bytearray()
    for pg in range(64):
        base = pg * mk_flash.PAGE_DATA
        out += data_128k[base:base + 512] + sp0
        for q in range(1, 4):
            out += data_128k[base + q * 512:base + (q + 1) * 512] + spn
    return bytes(out)


def build_decrypted_resource_map(container_path: str, decrypted_dir: str):
    """Map L=0..566 -> 128 KiB plaintext from official container + decrypted/."""
    import struct as _st

    with open(container_path, "rb") as f:
        hdr = f.read(0x4000)
    idx0 = hdr.find(b"loader1\x00")
    if idx0 < 0:
        raise SystemExit(f"{container_path}: loader1 entry not found")
    res_base = 0x01240000
    blk_size = 64 * mk_flash.PAGE_DATA  # 131072
    l_data = {}
    for i in range(48):
        raw = hdr[idx0 + i * 0x5C:idx0 + (i + 1) * 0x5C]
        name = raw[:12].split(b"\x00", 1)[0].decode("ascii", errors="ignore")
        if not name:
            break
        _foff, size, tgt, _flags = _st.unpack_from("<IIII", raw, 12)
        if size == 0 or tgt < res_base:
            continue
        fpath = os.path.join(decrypted_dir, f"{name}.bin")
        if not os.path.isfile(fpath):
            continue
        with open(fpath, "rb") as f:
            blob = f.read()
        rel = tgt - res_base
        l_start = rel // blk_size
        in_blk_off = rel % blk_size
        pos = 0
        cur_l = l_start
        while pos < len(blob):
            buf = bytearray(l_data.get(cur_l, b"\xff" * blk_size))
            take = min(blk_size - in_blk_off, len(blob) - pos)
            buf[in_blk_off:in_blk_off + take] = blob[pos:pos + take]
            l_data[cur_l] = bytes(buf)
            pos += take
            in_blk_off = 0
            cur_l += 1
    return l_data


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dump", default="output/s5_flash_A_0_2MB.bin",
                    help="raw NAND dump (default: %(default)s)")
    ap.add_argument("--program", default="output/decrypted/program.bin",
                    help="decrypted program.bin (default: %(default)s)")
    ap.add_argument("--feed-all", default="output/qemu/feed_all.bin",
                    help="camera mode-2 L->P scan table (default: %(default)s)")
    ap.add_argument("--container", default="official_firmware/S5___V29.bin",
                    help="official firmware container for directory layout")
    ap.add_argument("--decrypted-dir", default="output/decrypted",
                    help="directory of decrypted official partition images")
    ap.add_argument("--resource-real", default="output/qemu/resource_real.bin",
                    help="contiguous real resource dump from row 9344 "
                         "(default: %(default)s, used if present)")
    ap.add_argument("--stage6-pairs", default="output/qemu/stage6_pairs.bin",
                    help="mode-3 6-pair dump for L={0,36,37,100,101,108} "
                         "(default: %(default)s, used if present)")
    ap.add_argument("--extra-pairs", action="append", default=[],
                    help="additional <meta_or_csv>:<bin> mode-3 pair dumps")
    ap.add_argument("-o", "--output", default="output/qemu/flash_full.bin",
                    help="output image (default: %(default)s)")
    args = ap.parse_args()

    with open(args.dump, "rb") as f:
        dump = f.read(mk_flash.PROGRAM_PAGE * mk_flash.PAGE_PHYS)
    if len(dump) != mk_flash.PROGRAM_PAGE * mk_flash.PAGE_PHYS:
        raise SystemExit(f"{args.dump}: expected at least "
                         f"{mk_flash.PROGRAM_PAGE * mk_flash.PAGE_PHYS} bytes")

    with open(args.program, "rb") as f:
        program = f.read()

    out = bytearray(dump)
    pages = (len(program) + mk_flash.PAGE_DATA - 1) // mk_flash.PAGE_DATA
    for page in range(pages):
        out += mk_flash.program_phys_page(program, page)

    # Bring-up shim #4 (env-gated): synthetic resource partition with
    # "LOAD" stage descriptors.  See the comment above
    # synth_resource_pages() for the rationale.  The pages are placed at
    # FILE positions == driver rows, so pad the erased gap between the
    # program region end and the resource partition base first.
    synth = os.environ.get("PVC03V_SYNTH_RESOURCE") == "1"
    real_used = []
    if synth:
        pad_rows = SYNTH_ROW_BASE - (len(out) // mk_flash.PAGE_PHYS)
        if pad_rows < 0:
            raise SystemExit("flash image larger than SYNTH_ROW_BASE")
        out += b"\xff" * (pad_rows * mk_flash.PAGE_PHYS)
        out += synth_resource_pages()
    else:
        has_feed = (
            args.feed_all and os.path.isfile(args.feed_all)
            and os.path.isfile(args.container)
            and os.path.isdir(args.decrypted_dir)
        )
        has_rr = args.resource_real and os.path.isfile(args.resource_real)
        has_s6 = args.stage6_pairs and os.path.isfile(args.stage6_pairs)
        if has_feed or has_rr or has_s6 or args.extra_pairs:
            full_size = 65536 * mk_flash.PAGE_PHYS
            if len(out) < full_size:
                out += b"\xff" * (full_size - len(out))
            if has_feed:
                import struct as _st

                raw_feed = open(args.feed_all, "rb").read()
                vals = _st.unpack_from("<%dI" % (len(raw_feed) // 4),
                                       raw_feed, 0)
                l_to_p = {
                    v: 146 + i for i, v in enumerate(vals) if v <= 0xFEFF
                }
                l_data = build_decrypted_resource_map(args.container,
                                                      args.decrypted_dir)
                placed = 0
                blk_phys = 64 * mk_flash.PAGE_PHYS
                for logical, pblk in sorted(l_to_p.items()):
                    if logical not in l_data:
                        continue
                    boff = pblk * blk_phys
                    out[boff:boff + blk_phys] = encode_resource_block(
                        l_data[logical], logical
                    )
                    placed += 1
                real_used.append(
                    f"feed_all mapped {placed}/{len(l_to_p)} blocks "
                    f"(L=0..{max(l_to_p)})"
                )
            if has_rr:
                with open(args.resource_real, "rb") as f:
                    rr = f.read()
                rr_off = SYNTH_ROW_BASE * mk_flash.PAGE_PHYS
                out[rr_off:rr_off + len(rr)] = rr
                real_used.append(
                    f"resource_real rows {SYNTH_ROW_BASE}.."
                    f"{SYNTH_ROW_BASE + len(rr) // mk_flash.PAGE_PHYS - 1}"
                )
            if has_s6:
                with open(args.stage6_pairs, "rb") as f:
                    s6 = f.read()
                pair_bytes = 128 * mk_flash.PAGE_PHYS
                s6_blocks = [156, 733, 749, 879, 895, 1007]
                if len(s6) != len(s6_blocks) * pair_bytes:
                    raise SystemExit(
                        f"{args.stage6_pairs}: expected "
                        f"{len(s6_blocks) * pair_bytes} bytes, got {len(s6)}"
                    )
                for i, pblk in enumerate(s6_blocks):
                    boff = pblk * 64 * mk_flash.PAGE_PHYS
                    out[boff:boff + pair_bytes] = (
                        s6[i * pair_bytes:(i + 1) * pair_bytes]
                    )
                real_used.append(f"stage6 blocks {s6_blocks}")
            for spec in args.extra_pairs:
                blks_str, bpath = spec.split(":", 1)
                blks = [int(x) for x in blks_str.split(",") if x]
                pair_bytes = 128 * mk_flash.PAGE_PHYS
                with open(bpath, "rb") as f:
                    eb = f.read()
                if len(eb) != len(blks) * pair_bytes:
                    raise SystemExit(
                        f"{bpath}: expected {len(blks) * pair_bytes} bytes, "
                        f"got {len(eb)}"
                    )
                for i, pblk in enumerate(blks):
                    boff = pblk * 64 * mk_flash.PAGE_PHYS
                    out[boff:boff + pair_bytes] = (
                        eb[i * pair_bytes:(i + 1) * pair_bytes]
                    )
                real_used.append(f"extra {len(blks)} pairs from {bpath}")

    for off, value, desc in PATCHES:
        if off + len(value) > len(out):
            raise SystemExit(f"patch out of range: {desc} @ {off:#x}")
        out[off:off + len(value)] = value

    os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
    with open(args.output, "wb") as f:
        f.write(out)

    print(f"wrote {args.output}: {len(out)} bytes, "
          f"{len(out) // mk_flash.PAGE_PHYS} physical pages")
    print(f"  loader1 pages 0..7, loader2 8..26, image3 27..50, "
          f"program {mk_flash.PROGRAM_PAGE}..")
    if synth:
        print(f"  synthetic resource rows {SYNTH_ROW_BASE}.."
              f"{SYNTH_ROW_BASE + SYNTH_ROWS - 1} "
              f"(stage map: {STAGE_MAP})")
    for info in real_used:
        print(f"  real resource: {info}")
    for off, value, desc in PATCHES:
        print(f"  patch {off:#08x}: {value.hex()}  {desc}")


if __name__ == "__main__":
    main()
