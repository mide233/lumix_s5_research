#!/usr/bin/env python3
"""Staged S5 custom V2.7 verification & interlocked flash helper (Service USB).

Subcommands:
  status                         Read-only status + Stage 1/2/3 markers (0x8F300000)
  push-dryrun                    Push s5_upd_dryrun.bin + hook + arm one-shot Stage 1 (READ-ONLY)
  push-flash --crc HEX --yes     Push s5_upd_flash.bin + hook + arm one-shot CRC-locked Stage 2/3
  restore                        Restore original focus hook bytes & clear arm/skip flags
"""
import argparse
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import s5svc_linux as S  # noqa: E402

HOOK = 0x8647994C
HOOK_ORIG = bytes.fromhex("f0b591b00d460446")
PROGRAM_ADDR = 0x86370000
MARK_BASE = 0x8F300000
ARM_SLOT = 0x8F300080
EXPECT_CRC_SLOT = 0x8F300084
SKIP_SWITCH = 0x8631801A

ARM_MAGIC_DRYRUN = 0xD2D2A241
ARM_MAGIC_FLASH = 0x5AFE2701

OUT_DIR = os.path.join(os.path.dirname(HERE), "output", "custom_v27")


def read_bytes(svc, addr, n):
    aligned = addr & ~0x3FF
    skip = addr - aligned
    out = b""
    for off in range(0, skip + n, 1024):
        r = svc.exchange(S.build_0x5c(aligned + off))
        out += r[4:1028]
    return out[skip:skip + n]


def write_bytes(svc, addr, data):
    if len(data) % 2:
        data += b"\x00"
    for i in range(0, len(data), 2):
        svc.exchange_write(S.build_0x9c(addr + i, struct.unpack_from("<H", data, i)[0]))


def write_u32(svc, addr, val):
    write_bytes(svc, addr, struct.pack("<I", val))


def hook_bytes(target):
    return bytes.fromhex("dff800f0") + struct.pack("<I", target | 1)


def cmd_status():
    svc = S.Service(settle=0.002)
    try:
        ver3b = struct.unpack("<HH", read_bytes(svc, 0x863B0000, 4))
        ver31 = struct.unpack("<HH", read_bytes(svc, 0x863181E2, 4))
        sw = struct.unpack("<H", read_bytes(svc, SKIP_SWITCH, 2))[0]
        hook = read_bytes(svc, HOOK, 8)
        mk = struct.unpack("<16I", read_bytes(svc, MARK_BASE, 64))
        arm, ecrc = struct.unpack("<2I", read_bytes(svc, ARM_SLOT, 8))
        print(f"body_ver 0x863B0000 : {[hex(x) for x in ver3b]}")
        print(f"body_ver 0x863181E2 : {[hex(x) for x in ver31]}")
        print(f"skip_sw  0x8631801A : {sw:#06x}")
        print(f"hook     0x8647994C : {hook.hex()} ({'ORIG' if hook == HOOK_ORIG else 'HOOKED'})")
        print(f"arm_slot 0x8F300080 : {arm:#010x}   expect_crc : {ecrc:#010x}")
        print("markers  0x8F300000 :")
        for i in range(0, 16, 4):
            print("  " + "  ".join(f"MK{j:02d}={mk[j]:#010x}" for j in range(i, i + 4)))
    finally:
        svc.close()


def push_and_arm(bin_path, arm_magic, expect_crc=0):
    data = open(bin_path, "rb").read()
    assert len(data) > 0 and len(data) <= 0x40000 and len(data) % 2 == 0
    svc = S.Service(settle=0.002)
    try:
        # Clear markers first
        write_bytes(svc, MARK_BASE, b"\x00" * 64)
        # Write payload + verify read-back
        write_bytes(svc, PROGRAM_ADDR, data)
        back = read_bytes(svc, PROGRAM_ADDR, len(data))
        if back != data:
            raise SystemExit("ABORT: payload RAM read-back mismatch!")
        # Write arming slots + verify read-back
        write_u32(svc, EXPECT_CRC_SLOT, expect_crc)
        write_u32(svc, ARM_SLOT, arm_magic)
        arm_rb, crc_rb = struct.unpack("<2I", read_bytes(svc, ARM_SLOT, 8))
        if arm_rb != arm_magic or crc_rb != expect_crc:
            raise SystemExit("ABORT: arm/crc RAM read-back mismatch!")
        # Install detour hook LAST + verify read-back
        hb = hook_bytes(PROGRAM_ADDR)
        write_bytes(svc, HOOK, hb)
        hb_rb = read_bytes(svc, HOOK, 8)
        if hb_rb != hb:
            raise SystemExit("ABORT: hook RAM read-back mismatch!")
        print(
            f"OK pushed {os.path.basename(bin_path)} ({len(data)} B) @ {PROGRAM_ADDR:#x}, "
            f"arm={arm_magic:#010x}, expect_crc={expect_crc:#010x}, hook={hb_rb.hex()}"
        )
    finally:
        svc.close()


def cmd_restore():
    svc = S.Service(settle=0.002)
    try:
        write_u32(svc, ARM_SLOT, 0)
        write_u32(svc, EXPECT_CRC_SLOT, 0)
        write_bytes(svc, SKIP_SWITCH, struct.pack("<H", 0))
        write_bytes(svc, HOOK, HOOK_ORIG)
        hb_rb = read_bytes(svc, HOOK, 8)
        print(f"RESTORED hook={hb_rb.hex()} (ok={hb_rb == HOOK_ORIG})")
    finally:
        svc.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("status")
    sub.add_parser("push-dryrun")
    pf = sub.add_parser("push-flash")
    pf.add_argument("--crc", required=True, help="Expected UPD header CRC32 (hex, e.g. 0x2920f6a4)")
    pf.add_argument("--yes", action="store_true", required=True, help="Explicit confirmation")
    sub.add_parser("restore")
    args = ap.parse_args()

    if args.cmd == "status":
        cmd_status()
    elif args.cmd == "push-dryrun":
        push_and_arm(os.path.join(OUT_DIR, "s5_upd_dryrun.bin"), ARM_MAGIC_DRYRUN, 0)
    elif args.cmd == "push-flash":
        crc = int(args.crc, 16)
        if crc == 0:
            raise SystemExit("ABORT: --crc must be non-zero")
        push_and_arm(os.path.join(OUT_DIR, "s5_upd_flash.bin"), ARM_MAGIC_FLASH, crc)
    elif args.cmd == "restore":
        cmd_restore()


if __name__ == "__main__":
    main()
