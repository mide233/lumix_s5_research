#!/usr/bin/env python3
"""S5 update AES key capture.

Hook the AES object set-key method used by the firmware updater
(physical 0x868550EC, virtual 0x068550EC) and copy the 16-byte key
passed by the updater to scratch 0x8F7E0000.

Read-only unless --yes is given.
"""
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S  # noqa: E402

HOOK = 0x868550EC
HOOK_ORIG = bytes.fromhex("10b504460069c210")
HOOK_NEW = bytes.fromhex("dff800f001003786")
PAYLOAD_ADDR = 0x86370000
PAYLOAD_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                            "payloads", "key_trace", "key_trace.bin")
META_ADDR = 0x8F7E0000
BODY_ADDR = 0x863B0000
SIG_FLAG = 0x8631801A
OUT_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                        "output", "s5_update_key.txt")


def open_svc():
    return S.Service(settle=0.002)


def rd(svc, addr, n):
    return S.read_bytes(svc, addr, n)


def wr(svc, addr, data):
    S.write_bytes(svc, addr, data)


def u16(svc, addr):
    return struct.unpack("<H", rd(svc, addr, 2))[0]


def u32(svc, addr):
    return struct.unpack("<I", rd(svc, addr, 4))[0]


def cmd_status(args):
    svc = open_svc()
    try:
        print("body version:", [hex(u16(svc, BODY_ADDR + i)) for i in (0, 2)])
        print("sig flag 0x%08X: 0x%04X" % (SIG_FLAG, u16(svc, SIG_FLAG)))
        print("hook 0x%08X: %s" % (HOOK, rd(svc, HOOK, 8).hex()))
        print("hook original?", rd(svc, HOOK, 8) == HOOK_ORIG)
        count = u32(svc, META_ADDR)
        print("key meta count: %d" % count)
        if count:
            for i in range(min(count, 8)):
                r = META_ADDR + 0x10 + i * 0x20
                magic, src, obj, lr = struct.unpack("<IIII", rd(svc, r, 16))
                key = rd(svc, r + 0x10, 16)
                print("  [%d] magic=0x%08X src=0x%08X obj=0x%08X lr=0x%08X key=%s"
                      % (i, magic, src, obj, lr, key.hex()))
        print("payload[0:16]:", rd(svc, PAYLOAD_ADDR, 16).hex())
    finally:
        svc.close()


def cmd_apply(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    payload = open(PAYLOAD_PATH, "rb").read()
    svc = open_svc()
    try:
        cur = rd(svc, HOOK, 8)
        print("current hook:", cur.hex())
        if cur != HOOK_ORIG:
            raise SystemExit("hook is not original; refusing to apply")
        print("body version:", [hex(u16(svc, BODY_ADDR + i)) for i in (0, 2)])
        print("sig flag: 0x%04X" % u16(svc, SIG_FLAG))
        wr(svc, META_ADDR, b"\x00" * 0x140)
        print("key metadata cleared")
        wr(svc, PAYLOAD_ADDR, payload)
        back = rd(svc, PAYLOAD_ADDR, len(payload))
        if back != payload:
            raise SystemExit("payload readback mismatch")
        print("payload written and verified: %d bytes" % len(payload))
        wr(svc, HOOK, HOOK_NEW)
        back = rd(svc, HOOK, 8)
        if back != HOOK_NEW:
            raise SystemExit("hook readback mismatch: %s" % back.hex())
        print("hook installed:", back.hex())
        print("now: warm reboot (no battery pull), half-press shutter once, then run the firmware update menu")
    finally:
        svc.close()


def cmd_readlog(args):
    svc = open_svc()
    try:
        count = u32(svc, META_ADDR)
        print("count:", count)
        if count == 0:
            print("no key capture")
            return
        lines = []
        for i in range(min(count, 8)):
            r = META_ADDR + 0x10 + i * 0x20
            magic, src, obj, lr = struct.unpack("<IIII", rd(svc, r, 16))
            key = rd(svc, r + 0x10, 16)
            print("[%d] magic=0x%08X src=0x%08X obj=0x%08X lr=0x%08X key=%s"
                  % (i, magic, src, obj, lr, key.hex()))
            lines.append("record %d magic=0x%08X src=0x%08X obj=0x%08X lr=0x%08X key=%s"
                         % (i, magic, src, obj, lr, key.hex()))
        open(OUT_PATH, "w").write("\n".join(lines) + "\n")
        print("saved:", OUT_PATH)
    finally:
        svc.close()


def cmd_restore(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, HOOK, HOOK_ORIG)
        back = rd(svc, HOOK, 8)
        print("hook restored:", back.hex(), "ok" if back == HOOK_ORIG else "MISMATCH")
    finally:
        svc.close()


def cmd_clear(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, META_ADDR, b"\x00" * 0x140)
        print("key metadata cleared")
    finally:
        svc.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["status", "apply", "readlog", "restore", "clear"])
    ap.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    {"status": cmd_status, "apply": cmd_apply, "readlog": cmd_readlog,
     "restore": cmd_restore, "clear": cmd_clear}[args.cmd](args)


if __name__ == "__main__":
    main()
