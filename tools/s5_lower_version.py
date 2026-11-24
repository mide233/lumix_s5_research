#!/usr/bin/env python3
"""Install a normal-mode focus-hook payload that lowers the runtime body
version from 2.90 to 2.89, so the official 2.90 update is accepted.

Read-only unless --yes is given.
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
                            "payloads", "lower_version", "lower_version.bin")
BODY1 = 0x863B0000
BODY2 = 0x863181E2


def open_svc():
    return S.Service(settle=0.002)


def rd(svc, addr, n):
    return S.read_bytes(svc, addr, n)


def wr(svc, addr, data):
    S.write_bytes(svc, addr, data)


def hw(svc, addr):
    return struct.unpack("<H", rd(svc, addr, 2))[0]


def cmd_status(args):
    svc = open_svc()
    try:
        print("focus hook 0x%08X: %s" % (FOCUS_HOOK, rd(svc, FOCUS_HOOK, 8).hex()))
        print("focus original?", rd(svc, FOCUS_HOOK, 8) == FOCUS_ORIG)
        print("body1 0x%08X: %s" % (BODY1, [hex(hw(svc, BODY1 + i)) for i in (0, 2)]))
        print("body2 0x%08X: %s" % (BODY2, [hex(hw(svc, BODY2 + i)) for i in (0, 2)]))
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
            raise SystemExit("focus hook is not original; refusing to apply")
        wr(svc, PAYLOAD_ADDR, payload)
        back = rd(svc, PAYLOAD_ADDR, len(payload))
        if back != payload:
            raise SystemExit("payload readback mismatch")
        print("payload written and verified: %d bytes" % len(payload))
        wr(svc, FOCUS_HOOK, FOCUS_NEW)
        back = rd(svc, FOCUS_HOOK, 8)
        if back != FOCUS_NEW:
            raise SystemExit("focus hook readback mismatch: %s" % back.hex())
        print("focus hook installed:", back.hex())
    finally:
        svc.close()


def cmd_restore(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, FOCUS_HOOK, FOCUS_ORIG)
        back = rd(svc, FOCUS_HOOK, 8)
        print("focus hook restored:", back.hex(), "ok" if back == FOCUS_ORIG else "MISMATCH")
    finally:
        svc.close()


def cmd_check(args):
    svc = open_svc()
    try:
        print("body1:", [hex(hw(svc, BODY1 + i)) for i in (0, 2)])
        print("body2:", [hex(hw(svc, BODY2 + i)) for i in (0, 2)])
    finally:
        svc.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["status", "apply", "restore", "check"])
    ap.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    {"status": cmd_status, "apply": cmd_apply, "restore": cmd_restore,
     "check": cmd_check}[args.cmd](args)


if __name__ == "__main__":
    main()
