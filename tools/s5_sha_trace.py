#!/usr/bin/env python3
"""S5 SHA-256 plaintext oracle: loader1 proof of concept.

Hook the SHA-256 compress entry used by the firmware update partition loop.
Capture the first 0x1000-byte plaintext (loader1), then flip one byte so the
updater's partition SHA check fails before any flash commit.

Read-only unless --yes is given.
"""
import argparse
import hashlib
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S  # noqa: E402

HOOK = 0x868C32FA
HOOK_ORIG = bytes.fromhex("2de9f04700f12009")
HOOK_NEW = bytes.fromhex("dff800f001003786")
PAYLOAD_ADDR = 0x86370000
PAYLOAD_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                            "payloads", "sha_trace", "sha_trace.bin")
META_ADDR = 0x8F7F0000
DATA_ADDR = 0x8F400000
BODY_ADDR = 0x863B0000
SIG_FLAG = 0x8631801A
LOADER1_SHA = "e009d688fb152a70d90fb4df88705b29f441e3dc50c57e4ea1fddf1a49c19d32"
OUT_PATH = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
                        "output", "sha_loader1.bin")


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
        print("meta count: 0x%08X" % u32(svc, META_ADDR))
        print("meta magic: 0x%08X" % u32(svc, META_ADDR + 0x10))
        print("meta buf/len/entry/lr:", [hex(u32(svc, META_ADDR + o)) for o in (0x14, 0x18, 0x1c, 0x20)])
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
        # clear metadata (count + first record)
        wr(svc, META_ADDR, b"\x00" * 0x40)
        print("meta cleared")
        # write payload
        wr(svc, PAYLOAD_ADDR, payload)
        back = rd(svc, PAYLOAD_ADDR, len(payload))
        if back != payload:
            raise SystemExit("payload readback mismatch")
        print("payload written and verified: %d bytes" % len(payload))
        # install hook
        wr(svc, HOOK, HOOK_NEW)
        back = rd(svc, HOOK, 8)
        if back != HOOK_NEW:
            raise SystemExit("hook readback mismatch: %s" % back.hex())
        print("hook installed:", back.hex())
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


def cmd_lower_version(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, BODY_ADDR, struct.pack("<HH", 0x0289, 0x0289))
        print("body version now:", [hex(u16(svc, BODY_ADDR + i)) for i in (0, 2)])
    finally:
        svc.close()


def cmd_restore_version(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    svc = open_svc()
    try:
        wr(svc, BODY_ADDR, struct.pack("<HH", 0x0290, 0x0290))
        print("body version now:", [hex(u16(svc, BODY_ADDR + i)) for i in (0, 2)])
    finally:
        svc.close()


def cmd_readlog(args):
    svc = open_svc()
    try:
        count = u32(svc, META_ADDR)
        print("count:", count)
        if count == 0:
            print("no capture")
            return
        magic = u32(svc, META_ADDR + 0x10)
        buf = u32(svc, META_ADDR + 0x14)
        ln = u32(svc, META_ADDR + 0x18)
        entry = u32(svc, META_ADDR + 0x1c)
        lr = u32(svc, META_ADDR + 0x20)
        print("magic=0x%08X buf=0x%08X len=0x%X entry=0x%08X lr=0x%08X" % (magic, buf, ln, entry, lr))
        data = rd(svc, DATA_ADDR, ln)
        open(OUT_PATH, "wb").write(data)
        got = hashlib.sha256(data).hexdigest()
        print("saved:", OUT_PATH, "bytes:", len(data))
        print("sha256:", got)
        print("expected:", LOADER1_SHA)
        print("MATCH" if got == LOADER1_SHA else "MISMATCH")
    finally:
        svc.close()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["status", "apply", "restore", "readlog", "lower-version", "restore-version"])
    ap.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    {"status": cmd_status, "apply": cmd_apply, "restore": cmd_restore,
     "readlog": cmd_readlog, "lower-version": cmd_lower_version,
     "restore-version": cmd_restore_version}[args.cmd](args)


if __name__ == "__main__":
    main()
