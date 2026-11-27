#!/usr/bin/env python3
"""Phase 3 zero-flash real-hardware dry-run controller for Luminol.

Pushes luminol_stub.bin (0x86351000) and luminol_ram_dryrun.bin (0x86370800)
into volatile RAM via Service Mode USB (04da:2370) or QEMU SVC backend, arms
the one-shot trigger, and reads back the 0x8F300000 Luminol diagnostic record.

ZERO NAND writes. Pulling the battery reverts everything.

Usage:
    sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py push
    # Switch camera to Normal Mode with SD card containing a:\\LUMINOL.BIN,
    # half-press shutter once, then return to Service Mode (Single + AF-ON + PLAY):
    sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py status
    sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py restore
"""
from __future__ import annotations

import argparse
import os
import struct
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

if os.environ.get("S5_SVC_BACKEND", "usb") == "qemu":
    import s5svc_qemu as S
else:
    import s5svc_linux as S

STUB_ADDR = 0x86351000
DRYRUN_ADDR = 0x86370800
HOOK_ADDR = 0x8647994C
HOOK_ORIG = bytes.fromhex("f0b591b00d460446")
DIAG_BASE = 0x8F300000
ARM_SLOT = 0x8F300080
ARM_MAGIC = 0x4C554D31

STATUS_NAMES = {
    0x00000000: "NONE",
    0x4C4D0001: "START",
    0x4C534B50: "SKIP_KEY (Q.MENU held)",
    0x4C4E4F46: "NO_FILE (LUMINOL.BIN not found)",
    0x4C450001: "ERR_HDR",
    0x4C450002: "ERR_VER",
    0x4C450003: "ERR_ADDR",
    0x4C450004: "ERR_READ",
    0x4C450005: "ERR_CRC",
    0x4C4D4F4B: "LMOK (module executed!)",
}


def cmd_status(svc):
    ver = struct.unpack("<H", S.read_bytes(svc, 0x863B0000, 2))[0]
    hook = S.read_bytes(svc, HOOK_ADDR, 8)
    arm = struct.unpack("<I", S.read_bytes(svc, ARM_SLOT, 4))[0]
    raw = S.read_bytes(svc, DIAG_BASE, 96)
    vals = struct.unpack_from("<16I", raw, 0)
    name = raw[64:96].split(b"\x00", 1)[0].decode("ascii", "replace")
    st = vals[0]
    print(f"Body version : 0x{ver:04x}")
    print(f"Focus hook   : {hook.hex()} ({'STOCK' if hook == HOOK_ORIG else 'HOOKED'})")
    print(f"Arm slot     : 0x{arm:08x}")
    print(f"Status       : 0x{st:08x} ({STATUS_NAMES.get(st, 'UNKNOWN')})")
    print(f"Detail       : 0x{vals[1]:08x}")
    print(f"Module RC    : 0x{vals[2]:08x}")
    print(f"Load/Size    : 0x{vals[3]:08x} ({vals[4]} bytes)")
    print(f"Drive/Ver    : drive={vals[5]} body_ver=0x{vals[6]:04x} mounts={vals[7]}")
    print(f"Module Name  : {name!r}")
    print(f"Mod Diag[0..3]: {[hex(x) for x in vals[8:12]]}")


def cmd_push(svc):
    stub_path = os.path.join(ROOT, "output/luminol/luminol_stub.bin")
    dry_path = os.path.join(ROOT, "output/luminol/luminol_ram_dryrun.bin")
    stub = open(stub_path, "rb").read()
    dry = open(dry_path, "rb").read()

    hook_now = S.read_bytes(svc, HOOK_ADDR, 8)
    if hook_now != HOOK_ORIG:
        print(f"WARNING: focus hook is already modified ({hook_now.hex()})")

    print(f"Uploading luminol_stub.bin ({len(stub)} B) -> 0x{STUB_ADDR:08x} ...")
    S.write_bytes(svc, STUB_ADDR, stub)
    assert S.read_bytes(svc, STUB_ADDR, len(stub)) == stub, "stub readback mismatch!"

    print(f"Uploading luminol_ram_dryrun.bin ({len(dry)} B) -> 0x{DRYRUN_ADDR:08x} ...")
    S.write_bytes(svc, DRYRUN_ADDR, dry)
    assert S.read_bytes(svc, DRYRUN_ADDR, len(dry)) == dry, "dryrun readback mismatch!"

    # Clear diagnostics and arm one-shot trigger
    S.write_bytes(svc, DIAG_BASE, b"\x00" * 96)
    S.write_bytes(svc, ARM_SLOT, struct.pack("<I", ARM_MAGIC))

    # Install focus hook -> 0x86370801 (Thumb)
    tramp = bytes.fromhex("dff800f0") + struct.pack("<I", DRYRUN_ADDR | 1)
    S.write_bytes(svc, HOOK_ADDR, tramp)
    assert S.read_bytes(svc, HOOK_ADDR, 8) == tramp, "hook readback mismatch!"
    print("ARMED (100% volatile RAM, zero NAND writes).")
    print("Next: power off (keep battery in!), insert SD with a:\\LUMINOL.BIN,")
    print("      boot normally, half-press shutter ONCE, then return to Service Mode and run 'status'.")


def cmd_restore(svc):
    S.write_bytes(svc, HOOK_ADDR, HOOK_ORIG)
    S.write_bytes(svc, ARM_SLOT, b"\x00\x00\x00\x00")
    assert S.read_bytes(svc, HOOK_ADDR, 8) == HOOK_ORIG
    print("Restored stock focus hook and disarmed trigger.")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("action", choices=["status", "push", "restore"])
    args = ap.parse_args()
    with S.Service() as svc:
        if args.action == "status":
            cmd_status(svc)
        elif args.action == "push":
            cmd_push(svc)
        elif args.action == "restore":
            cmd_restore(svc)


if __name__ == "__main__":
    main()
