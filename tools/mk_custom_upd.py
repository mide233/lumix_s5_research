#!/usr/bin/env python3
"""Reusable LUMIX DC-S5 custom firmware UPD packer (Plan B: unsigned + mandatory CRC32/SHA-256).

Strictly read-only on official_firmware/ and output/decrypted/.
Builds safe minimal UPD packages (zero boot-chain entries, zero EEPROM/template entries).

Plan B 4-byte patch inside program.bin @ file offset 0x6470A4 (VA 0x068C70A4):
  Original: 99 f8 68 00   (ldrb.w r0, [sb, #0x68]) -> rejects unsigned when strict==1
  Patched : f8 e7 00 bf   (b #0x068c7098; nop)     -> accepts payload[0]==0 while keeping
                          verify_enabled=1 (mandatory full CRC32 + per-partition SHA-256)
                          and leaving official signed ("panasonic") ECDSA-P256 path 100% intact.

Examples:
  # 1) Build V2.7 Plan B unlock package (1-entry program only, for Stage A/B USB flash):
  ./tools/mk_custom_upd.py --body-ver 0x0270 --pkg-ver 0x0299 --plan-b --prog-only \\
      -o output/custom_v27/MC801_v27_planb.upd --save-prog output/custom_v27/program_v27_planb.bin

  # 2) Build V2.8 official-menu package with custom menu text (2-entry program + osdover):
  ./tools/mk_custom_upd.py --body-ver 0x0280 --pkg-ver 0x0280 --plan-b --menu-text 原神启动 \\
      -o output/custom_v28/S5___V28.bin
"""
import argparse
import hashlib
import os
import struct
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DECRYPTED_SRC = os.path.join(ROOT, "output", "decrypted")

OLD_VER = b"\x90\x02\x90\x02"
PROG_VA_BASE = 0x06280000
PLANB_OFF = 0x6470A4  # VA 0x068C70A4
PLANB_ORIG = bytes.fromhex("99f86800")
PLANB_NEW = bytes.fromhex("f8e700bf")  # b #0x068c7098; nop

# Luminol resident green-zone SD modloader constants (verified prog == ram)
LUMINOL_STUB_VA = 0x06351000
LUMINOL_STUB_OFF = LUMINOL_STUB_VA - PROG_VA_BASE  # 0x0D1000
LUMINOL_STUB_MAX = 0x2000
LUMINOL_HOOKS = [
    (0x0646F8DC, bytes.fromhex("64f16dfb"), "Luminol hook #1 (vfs_mount @ 0x0646F8DC)"),
    (0x0646FE98, bytes.fromhex("64f18ff8"), "Luminol hook #2 (vfs_mount @ 0x0646FE98)"),
]

OSD_STR_OFF = 0x880208
OSD_STR_ORIG = "在线使用手册\x00".encode("utf-16le")  # 14 bytes (6 chars + NUL)


def encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    rel = dst_va - (src_va + 4)
    if not (-0x1000000 <= rel < 0x1000000) or (rel & 1):
        raise SystemExit(f"ABORT: BL target {dst_va:#x} out of Thumb-2 range from {src_va:#x}")
    S = (rel >> 24) & 1
    I1 = (rel >> 23) & 1
    I2 = (rel >> 22) & 1
    J1 = (~(I1 ^ S)) & 1
    J2 = (~(I2 ^ S)) & 1
    imm10 = (rel >> 12) & 0x3FF
    imm11 = (rel >> 1) & 0x7FF
    hw1 = 0xF000 | (S << 10) | imm10
    hw2 = 0xD000 | (J1 << 13) | (J2 << 11) | imm11
    return struct.pack("<HH", hw1, hw2)


def patch_exact(buf: bytearray, off: int, expected: bytes, replacement: bytes, label: str):
    actual = bytes(buf[off:off + len(expected)])
    if actual != expected:
        raise SystemExit(
            f"ABORT {label} @ {off:#x}: expected {expected.hex()}, got {actual.hex()}"
        )
    buf[off:off + len(replacement)] = replacement
    print(f"  patched {label} @ {off:#x}: {expected.hex()} -> {replacement.hex()}")


def verify_zh_glyphs(osd: bytes, text: str):
    for ch in text:
        pat = ch.encode("utf-16le")
        lo, hi = (0x700000, 0x950000) if ord(ch) < 0x80 else (0x870000, 0x895000)
        idx = osd.find(pat, lo, hi)
        if idx < 0 or (idx % 2) != 0:
            raise SystemExit(
                f"ABORT: character '{ch}' (U+{ord(ch):04X}) not found in verified UI string table "
                f"({lo:#x}..{hi:#x}); refusing to emit missing glyph!"
            )


def build_upd(entries: list, out_path: str, pkg_ver: int, hdr_type: int = 0x00010004) -> int:
    data_start_rel = 0x1400  # payload-relative -> file offset 0x1600
    total_data = sum(len(b) for _, _, b in entries)
    payload_len = data_start_rel + total_data

    hdr = bytearray(0x200)
    hdr[0x00:0x04] = b"UPD\x00"
    struct.pack_into("<II", hdr, 0x04, 0x200, 0x200)
    hdr[0x0C:0x11] = b"MC801"
    struct.pack_into("<HH", hdr, 0x1C, pkg_ver, pkg_ver)
    struct.pack_into("<II", hdr, 0x20, hdr_type, 0x07101450)
    struct.pack_into("<IIIIII", hdr, 0x28, 0, 3, 0, 3, 0x200, payload_len)

    tbl = bytearray(data_start_rel)
    # payload[0x00..0x20] = 0x00 -> unsigned container marker
    tbl[0xA0:0xE0] = hdr[0x00:0x40]
    struct.pack_into("<III", tbl, 0xE0, data_start_rel, total_data, len(entries))

    cur_tag = data_start_rel
    for idx, (name, flash_off, blob) in enumerate(entries):
        eoff = 0xEC + idx * 0x5C
        nb = name.encode("ascii")
        tbl[eoff:eoff + len(nb)] = nb
        struct.pack_into("<IIII", tbl, eoff + 0x0C, cur_tag, len(blob), flash_off, 2)
        tbl[eoff + 0x1C:eoff + 0x3C] = hashlib.sha256(blob).digest()
        cur_tag += len(blob)

    crc = zlib.crc32(tbl)
    for _, _, blob in entries:
        crc = zlib.crc32(blob, crc)
    crc &= 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x40, crc)

    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as f:
        f.write(hdr)
        f.write(tbl)
        for _, _, blob in entries:
            f.write(blob)

    print(
        f"  wrote {out_path} ({0x200 + payload_len} B, N={len(entries)}, "
        f"pkg_ver={pkg_ver:#06x}, crc32={crc:#010x})"
    )
    return crc


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--body-ver", type=lambda x: int(x, 0), required=True,
                    help="Body firmware version BCD (e.g. 0x0270 or 0x0280)")
    ap.add_argument("--pkg-ver", type=lambda x: int(x, 0), required=True,
                    help="UPD header version BCD (e.g. 0x0280 or 0x0299)")
    ap.add_argument("--plan-b", action="store_true",
                    help="Apply 4-byte Plan B unsigned+SHA256 verifier patch at 0x068C70A4")
    ap.add_argument("--luminol", metavar="STUB_BIN", default=None,
                    help="Embed Luminol green-zone SD modloader stub at 0x06351000 "
                         "and hook normal-mode vfs_mount (0x0646F8DC / 0x0646FE98)")
    ap.add_argument("--menu-text", default=None,
                    help="Replacement Chinese text (1..6 chars) for '在线使用手册' in osdover")
    ap.add_argument("--prog-only", action="store_true",
                    help="Include ONLY program partition (omit osdover)")
    ap.add_argument("--save-prog", default=None,
                    help="Optional path to save patched program.bin for QEMU testing")
    ap.add_argument("-o", "--output", required=True, help="Output UPD path")
    args = ap.parse_args()

    new_ver_bytes = struct.pack("<HH", args.body_ver, args.body_ver)

    print("[1] Preparing program.bin ...")
    prog = bytearray(open(os.path.join(DECRYPTED_SRC, "program.bin"), "rb").read())
    patch_exact(prog, 0x130000, OLD_VER, new_ver_bytes, "program VA 0x063B0000..03")
    patch_exact(prog, 0x0981E2, OLD_VER, new_ver_bytes, "program VA 0x063181E2..E5")
    if args.plan_b:
        patch_exact(prog, PLANB_OFF, PLANB_ORIG, PLANB_NEW, "Plan B VA 0x068C70A4 (b 0x068c7098; nop)")
    if args.luminol:
        stub = open(args.luminol, "rb").read()
        if not (12 <= len(stub) <= LUMINOL_STUB_MAX):
            raise SystemExit(f"ABORT: Luminol stub size {len(stub)} outside 12..{LUMINOL_STUB_MAX}")
        cave = bytes(prog[LUMINOL_STUB_OFF:LUMINOL_STUB_OFF + len(stub)])
        if cave != b"\xff" * len(stub):
            raise SystemExit(f"ABORT: ROM cave @ {LUMINOL_STUB_VA:#x} is not clean 0xFF!")
        prog[LUMINOL_STUB_OFF:LUMINOL_STUB_OFF + len(stub)] = stub
        print(f"  embedded Luminol stub ({len(stub)} B) @ VA {LUMINOL_STUB_VA:#x}")
        for hook_va, orig_bytes, label in LUMINOL_HOOKS:
            bl = encode_thumb2_bl(hook_va, LUMINOL_STUB_VA)
            patch_exact(prog, hook_va - PROG_VA_BASE, orig_bytes, bl, label)
    if args.save_prog:
        os.makedirs(os.path.dirname(os.path.abspath(args.save_prog)), exist_ok=True)
        open(args.save_prog, "wb").write(prog)
        print(f"  saved patched program.bin -> {args.save_prog}")

    entries = [("program", 0x00080000, bytes(prog))]

    if not args.prog_only:
        print("[2] Preparing osdover.bin ...")
        osd = bytearray(open(os.path.join(DECRYPTED_SRC, "osdover.bin"), "rb").read())
        if args.menu_text is not None:
            if not (1 <= len(args.menu_text) <= 6):
                raise SystemExit("ABORT: --menu-text must be 1..6 characters")
            verify_zh_glyphs(osd, args.menu_text)
            rep = (args.menu_text + "\x00" * (7 - len(args.menu_text))).encode("utf-16le")
            assert len(rep) == 14
            patch_exact(osd, OSD_STR_OFF, OSD_STR_ORIG, rep, f"osdover '在线使用手册' -> '{args.menu_text}'")
        entries.append(("osdover", 0x024A0000, bytes(osd)))

    print("[3] Building UPD container ...")
    build_upd(entries, args.output, args.pkg_ver)


if __name__ == "__main__":
    main()
