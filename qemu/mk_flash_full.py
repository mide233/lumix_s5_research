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


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dump", default="output/s5_flash_A_0_2MB.bin",
                    help="raw NAND dump (default: %(default)s)")
    ap.add_argument("--program", default="output/decrypted/program.bin",
                    help="decrypted program.bin (default: %(default)s)")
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
    for off, value, desc in PATCHES:
        print(f"  patch {off:#08x}: {value.hex()}  {desc}")


if __name__ == "__main__":
    main()
