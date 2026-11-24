#!/usr/bin/env python3
"""Normal-mode focus payload that sets the update signature flag to 1.

Read-only unless --yes. The payload runs on half-press in normal mode, writes
0x8631801A=1, records a marker at 0x8F7F1000/0x8F7F1004, then returns to the
focus wrapper. It does not touch firmware or flash.
"""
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
                            "payloads", "focus_setflag", "focus_setflag.bin")
MARKER = 0x8F7F1000
READBACK = 0x8F7F1004
SIG_FLAG = 0x8631801A
SHA_HOOK = 0x868C32FA
SHA_ORIG = bytes.fromhex("2de9f04700f12009")


def open_svc():
    return S.Service(settle=0.002)


def rd(svc, addr, n):
    return S.read_bytes(svc, addr, n)


def wr(svc, addr, data):
    S.write_bytes(svc, addr, data)


def u32(svc, addr):
    return struct.unpack("<I", rd(svc, addr, 4))[0]


def u16(svc, addr):
    return struct.unpack("<H", rd(svc, addr, 2))[0]


def cmd_status(args):
    svc = open_svc()
    try:
        print("focus hook:", rd(svc, FOCUS_HOOK, 8).hex())
        print("focus original?", rd(svc, FOCUS_HOOK, 8) == FOCUS_ORIG)
        print("sha hook:", rd(svc, SHA_HOOK, 8).hex())
        print("sha original?", rd(svc, SHA_HOOK, 8) == SHA_ORIG)
        print("sig flag 0x%08X: 0x%04X" % (SIG_FLAG, u16(svc, SIG_FLAG)))
        print("marker 0x%08X: 0x%08X" % (MARKER, u32(svc, MARKER)))
        print("readback 0x%08X: 0x%08X" % (READBACK, u32(svc, READBACK)))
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
        wr(svc, MARKER, b"\x00" * 8)
        wr(svc, FOCUS_HOOK, FOCUS_NEW)
        if rd(svc, FOCUS_HOOK, 8) != FOCUS_NEW:
            raise SystemExit("focus hook readback mismatch")
        print("setflag payload installed, marker cleared, focus hook installed")
    finally:
        svc.close()


def cmd_clear(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, MARKER, b"\x00" * 8)
        print("marker/readback cleared")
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
