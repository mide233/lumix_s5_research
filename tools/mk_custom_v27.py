#!/usr/bin/env python3
"""Build customized S5 V2.90 -> V2.70 ("我要玩原神") firmware artifacts safely.

Strictly read-only on official_firmware/ and output/decrypted/.
Writes all derived artifacts into output/custom_v27/ (or --out-dir):
  - decrypted_mod/: symlinked untouched partitions + patched copies of
      program.bin, eep_fix.bin, osdover.bin
  - flash_v27.bin : full QEMU pvc03v NAND image built via qemu/mk_flash_full.py

Patches applied:
  1. Version 2.9 (0x0290) -> 2.7 (0x0270):
     - program.bin @ 0x130000 (VA 0x063B0000): u16 0x0290 -> 0x0270
     - program.bin @ 0x130002 (VA 0x063B0002): u16 0x0290 -> 0x0270
     - program.bin @ 0x0981E2 (VA 0x063181E2): u16 0x0290 -> 0x0270
     - program.bin @ 0x0981E4 (VA 0x063181E4): u16 0x0290 -> 0x0270
     - eep_fix.bin @ 0x0181E2 (VA 0x063181E2): u16 0x0290 -> 0x0270
     - eep_fix.bin @ 0x0181E4 (VA 0x063181E4): u16 0x0290 -> 0x0270
  2. Menu string "在线使用手册" -> "我要玩原神":
     - osdover.bin @ 0x880208 (UTF-16LE, 14 bytes including NUL padding)
"""
import argparse
import hashlib
import os
import struct
import subprocess
import sys
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DECRYPTED_SRC = os.path.join(ROOT, "output", "decrypted")

OLD_VER = b"\x90\x02\x90\x02"
NEW_VER = b"\x70\x02\x70\x02"

OLD_STR_OFF = 0x880208
OLD_STR = "在线使用手册\x00".encode("utf-16le")          # 14 bytes
NEW_STR = "我要玩原神\x00\x00".encode("utf-16le")        # 14 bytes
assert len(OLD_STR) == len(NEW_STR) == 14


def sha256_bytes(b: bytes) -> str:
    return hashlib.sha256(b).hexdigest()


def patch_exact(buf: bytearray, off: int, expected: bytes, replacement: bytes, label: str):
    actual = bytes(buf[off:off + len(expected)])
    if actual != expected:
        raise SystemExit(
            f"ABORT {label} @ {off:#x}: expected {expected.hex()}, got {actual.hex()}"
        )
    buf[off:off + len(replacement)] = replacement
    print(f"  patched {label} @ {off:#x}: {expected.hex()} -> {replacement.hex()}")


def build_minimal_upd(
    entries: list,
    out_path: str,
    pkg_ver: int = 0x0299,
    hdr_type: int = 0x00010004,
) -> None:
    """Build a minimal UPD container containing ONLY the specified entries.

    Safety invariants:
      - Zero boot-chain entries (loader1/loader2/loader3 omitted -> untouched).
      - Zero EEPROM/template entries (eep_*/history/menu_save omitted -> untouched).
      - hdr+0x20 bit17=0 and no 'storage' entry -> default storage_unit=0x92
        bypasses the 5-entry gate cleanly.
      - Plaintext flags=2 with real SHA-256 hashes and real payload CRC32.
      - payload[0]=0 (unsigned marker: accepted when strict==0 OR 0x8631801A==1).
    """
    data_start_rel = 0x1400  # payload-relative offset -> file offset 0x1600
    total_data = sum(len(b) for _, _, b in entries)
    payload_len = data_start_rel + total_data

    # Build 0x200-byte primary header (0x00..0x40 duplicated into payload+0xA0..0xE0)
    hdr = bytearray(0x200)
    hdr[0x00:0x04] = b"UPD\x00"
    struct.pack_into("<II", hdr, 0x04, 0x200, 0x200)
    hdr[0x0C:0x11] = b"MC801"
    struct.pack_into("<HH", hdr, 0x1C, pkg_ver, pkg_ver)
    struct.pack_into("<II", hdr, 0x20, hdr_type, 0x07101450)
    struct.pack_into("<IIIIII", hdr, 0x28, 0, 3, 0, 3, 0x200, payload_len)

    # Build payload (0x1400 table header + contiguous partition data)
    tbl = bytearray(data_start_rel)
    # payload[0x00..0x20] left 0x00 -> unsigned container marker
    tbl[0xA0:0xE0] = hdr[0x00:0x40]
    struct.pack_into("<III", tbl, 0xE0, data_start_rel, total_data, len(entries))

    cur_tag = data_start_rel
    for idx, (name, flash_off, blob) in enumerate(entries):
        eoff = 0xEC + idx * 0x5C
        nb = name.encode("ascii")
        tbl[eoff:eoff + len(nb)] = nb
        struct.pack_into("<IIII", tbl, eoff + 0x0C, cur_tag, len(blob), flash_off, 2)
        tbl[eoff + 0x1C:eoff + 0x3C] = hashlib.sha256(blob).digest()
        # IV at +0x3C..+0x4C stays 0 (flags=2 plaintext)
        cur_tag += len(blob)

    crc = zlib.crc32(tbl)
    for _, _, blob in entries:
        crc = zlib.crc32(blob, crc)
    crc &= 0xFFFFFFFF
    struct.pack_into("<I", hdr, 0x40, crc)

    with open(out_path, "wb") as f:
        f.write(hdr)
        f.write(tbl)
        for _, _, blob in entries:
            f.write(blob)

    print(
        f"  wrote {out_path} ({0x200 + payload_len} B, N={len(entries)}, "
        f"ver={pkg_ver:#06x}, crc32={crc:#010x})"
    )


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument(
        "--out-dir",
        default=os.path.join(ROOT, "output", "custom_v27"),
        help="Output directory (default: %(default)s)",
    )
    ap.add_argument(
        "--no-qemu-flash",
        action="store_true",
        help="Skip building QEMU flash_v27.bin",
    )
    ap.add_argument(
        "--no-upd",
        action="store_true",
        help="Skip building minimal 2-entry MC801.upd container",
    )
    args = ap.parse_args()

    out_dir = os.path.abspath(args.out_dir)
    mod_dir = os.path.join(out_dir, "decrypted_mod")
    os.makedirs(mod_dir, exist_ok=True)

    # Symlink all untouched decrypted partitions
    for name in sorted(os.listdir(DECRYPTED_SRC)):
        if not name.endswith(".bin"):
            continue
        if name in ("program.bin", "eep_fix.bin", "osdover.bin"):
            continue
        dst = os.path.join(mod_dir, name)
        src = os.path.join(DECRYPTED_SRC, name)
        if os.path.lexists(dst):
            os.unlink(dst)
        os.symlink(src, dst)

    # 1. Patch program.bin
    print("[1/3] Patching program.bin ...")
    prog = bytearray(open(os.path.join(DECRYPTED_SRC, "program.bin"), "rb").read())
    patch_exact(prog, 0x130000, OLD_VER, NEW_VER, "program VA 0x063B0000..03")
    patch_exact(prog, 0x0981E2, OLD_VER, NEW_VER, "program VA 0x063181E2..E5")
    prog_out = os.path.join(mod_dir, "program.bin")
    open(prog_out, "wb").write(prog)
    print(f"  wrote {prog_out} ({len(prog)} B, sha256={sha256_bytes(prog)[:16]}...)")

    # 2. Patch eep_fix.bin
    print("[2/3] Patching eep_fix.bin ...")
    eep = bytearray(open(os.path.join(DECRYPTED_SRC, "eep_fix.bin"), "rb").read())
    patch_exact(eep, 0x0181E2, OLD_VER, NEW_VER, "eep_fix VA 0x063181E2..E5")
    eep_out = os.path.join(mod_dir, "eep_fix.bin")
    open(eep_out, "wb").write(eep)
    print(f"  wrote {eep_out} ({len(eep)} B, sha256={sha256_bytes(eep)[:16]}...)")

    # 3. Patch osdover.bin
    print("[3/3] Patching osdover.bin ...")
    osd = bytearray(open(os.path.join(DECRYPTED_SRC, "osdover.bin"), "rb").read())
    patch_exact(osd, OLD_STR_OFF, OLD_STR, NEW_STR, "osdover '在线使用手册' -> '我要玩原神'")
    osd_out = os.path.join(mod_dir, "osdover.bin")
    open(osd_out, "wb").write(osd)
    print(f"  wrote {osd_out} ({len(osd)} B, sha256={sha256_bytes(osd)[:16]}...)")

    if not args.no_upd:
        print("[4/5] Building staged minimal UPD containers ...")
        build_minimal_upd(
            [("osdover", 0x024A0000, bytes(osd))],
            os.path.join(out_dir, "MC801_osdonly.upd"),
        )
        build_minimal_upd(
            [("program", 0x00080000, bytes(prog))],
            os.path.join(out_dir, "MC801_progonly.upd"),
        )
        build_minimal_upd(
            [("program", 0x00080000, bytes(prog)), ("osdover", 0x024A0000, bytes(osd))],
            os.path.join(out_dir, "MC801.upd"),
        )

    if not args.no_qemu_flash:
        flash_out = os.path.join(out_dir, "flash_v27.bin")
        print(f"[5/5] Building QEMU NAND image {flash_out} ...")
        cmd = [
            sys.executable,
            os.path.join(ROOT, "qemu", "mk_flash_full.py"),
            "--program", prog_out,
            "--decrypted-dir", mod_dir,
            "-o", flash_out,
        ]
        subprocess.run(cmd, check=True, cwd=ROOT)


if __name__ == "__main__":
    main()
