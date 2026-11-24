#!/usr/bin/env python3
"""Marker-only focus-hook test. Read-only unless --yes."""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S  # noqa: E402

FOCUS_HOOK = 0x8647994C
FOCUS_ORIG = bytes.fromhex("f0b591b00d460446")
FOCUS_NEW = bytes.fromhex("dff800f001203786")  # -> 0x86372001
PAYLOAD_ADDR = 0x86372000
PAYLOAD_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                            "payloads", "focus_marker", "focus_marker.bin")
MARKER = 0x8F7F1000


def open_svc():
    return S.Service(settle=0.002)


def rd(svc, addr, n):
    return S.read_bytes(svc, addr, n)


def wr(svc, addr, data):
    S.write_bytes(svc, addr, data)


def cmd_status(args):
    svc = open_svc()
    try:
        print("focus hook:", rd(svc, FOCUS_HOOK, 8).hex())
        print("focus original?", rd(svc, FOCUS_HOOK, 8) == FOCUS_ORIG)
        print("marker 0x%08X:" % MARKER, rd(svc, MARKER, 4).hex())
        print("payload[0:16]:", rd(svc, PAYLOAD_ADDR, 16).hex())
    finally:
        svc.close()


def cmd_apply(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    payload = open(PAYLOAD_PATH, "rb").read()
    svc = open_svc()
    try:
        cur = rd(svc, FOCUS_HOOK, 8)
        print("current focus hook:", cur.hex())
        if cur != FOCUS_ORIG:
            raise SystemExit("focus hook is not original; refusing")
        wr(svc, PAYLOAD_ADDR, payload)
        if rd(svc, PAYLOAD_ADDR, len(payload)) != payload:
            raise SystemExit("payload readback mismatch")
        wr(svc, MARKER, b"\x00\x00\x00\x00")
        wr(svc, FOCUS_HOOK, FOCUS_NEW)
        if rd(svc, FOCUS_HOOK, 8) != FOCUS_NEW:
            raise SystemExit("hook readback mismatch")
        print("payload installed, marker cleared, hook installed")
    finally:
        svc.close()


def cmd_clear(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, MARKER, b"\x00\x00\x00\x00")
        print("marker cleared")
    finally:
        svc.close()


def cmd_restore(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, FOCUS_HOOK, FOCUS_ORIG)
        print("focus hook restored:", rd(svc, FOCUS_HOOK, 8).hex())
    finally:
        svc.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["status", "apply", "clear", "restore"])
    ap.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    {"status": cmd_status, "apply": cmd_apply, "clear": cmd_clear,
     "restore": cmd_restore}[args.cmd](args)


if __name__ == "__main__":
    main()
