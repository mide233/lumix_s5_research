#!/usr/bin/env python3
"""Install/check/restore the update-signature trace hook on an S5 v2.90.

The hook is at the ECDSA verification wrapper virtual 0x068C08C6
(physical 0x868C08C6).  It logs the
signature pointer, hash pointer, public-key pointer, caller LR, and the
pointed-to hash/signature/public key into scratch RAM at 0x8F310000.

Safety:
  * status/check are read-only.
  * apply/restore write only RAM and require --yes.
  * dummy only builds a local file; it does not touch the camera.
"""
import argparse
import hashlib
import os
import struct
import sys
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S

HOOK = 0x868C08C6  # physical alias; virtual is 0x068C08C6
HOOK_ORIG = bytes.fromhex("70b5b0b00d461446")
HOOK_NEW = bytes.fromhex("dff800f001003786")
PAYLOAD_ADDR = 0x86370000
LOG_ADDR = 0x86371000  # in the 256 KiB zero hole after the payload
LOG_SIZE = 0x1000
LOG_MAGIC = 0x53463554  # 'T5FS'
BODY_VERSION = 0x863B0000
SIG_FLAG = 0x8631801A

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PAYLOAD_PATH = os.path.join(ROOT, "payloads", "update_trace", "update_trace.bin")
OFFICIAL = os.path.join(ROOT, "official_firmware", "S5___V29.bin")
DUMMY = os.path.join(ROOT, "output", "S5___V299_dummy.bin")


def u16(buf, off):
    return struct.unpack_from("<H", buf, off)[0]


def u32(buf, off):
    return struct.unpack_from("<I", buf, off)[0]


def open_svc(args):
    # s5svc_linux.Service selects the first 04da:2370 device; it has no
    # serial/device selector parameter.
    return S.Service(settle=0.002)


def cmd_status(args):
    svc = open_svc(args)
    try:
        ver = u16(S.read_bytes(svc, BODY_VERSION, 2), 0)
        flag = u16(S.read_bytes(svc, SIG_FLAG, 2), 0)
        hook = S.read_bytes(svc, HOOK, 8)
        log = S.read_bytes(svc, LOG_ADDR, 0x20)
        print("body version : 0x%04X" % ver)
        print("sig flag     : 0x%04X" % flag)
        print("hook bytes   : %s" % hook.hex())
        print("hook state   : %s" % ("trace" if hook == HOOK_NEW else
                                     "original" if hook == HOOK_ORIG else "unknown"))
        print("log magic    : 0x%08X" % u32(log, 0))
        print("log count    : %d" % u32(log, 4))
    finally:
        svc.close()


def cmd_apply(args):
    if not args.yes:
        raise SystemExit("refusing to write without --yes")
    payload = open(PAYLOAD_PATH, "rb").read()
    if len(payload) > 0x40000:
        raise SystemExit("payload too large")
    if len(payload) & 1:
        payload += b"\x00"
    svc = open_svc(args)
    try:
        ver = u16(S.read_bytes(svc, BODY_VERSION, 2), 0)
        if ver != 0x0290:
            raise SystemExit("body version 0x%04X is not the verified 0x0290" % ver)
        orig = S.read_bytes(svc, HOOK, 8)
        if orig != HOOK_ORIG:
            raise SystemExit("hook site does not contain the expected bytes: %s" % orig.hex())
        S.write_bytes(svc, LOG_ADDR, b"\x00" * LOG_SIZE)
        S.write_bytes(svc, PAYLOAD_ADDR, payload)
        check = S.read_bytes(svc, PAYLOAD_ADDR, len(payload))
        if check != payload:
            raise SystemExit("payload readback mismatch")
        S.write_bytes(svc, HOOK, HOOK_NEW)
        hook = S.read_bytes(svc, HOOK, 8)
        if hook != HOOK_NEW:
            raise SystemExit("hook readback mismatch: %s" % hook.hex())
        print("installed trace hook at 0x%08X" % HOOK)
        print("payload %d bytes at 0x%08X" % (len(payload), PAYLOAD_ADDR))
        print("log cleared at 0x%08X" % LOG_ADDR)
        print("hook readback: %s" % hook.hex())
    finally:
        svc.close()


def cmd_check(args):
    from ecdsa import VerifyingKey, NIST256p, util
    from ecdsa.ellipticcurve import Point

    svc = open_svc(args)
    try:
        log = S.read_bytes(svc, LOG_ADDR, LOG_SIZE)
    finally:
        svc.close()
    magic = u32(log, 0)
    count = u32(log, 4)
    print("magic: 0x%08X  count: %d" % (magic, count))
    if magic != LOG_MAGIC:
        print("no trace log (magic mismatch)")
        return
    for i in range(min(count, 8)):
        rec = log[0x10 + i * 0x100:0x10 + (i + 1) * 0x100]
        print("\nrecord %d" % i)
        print("  lr        = 0x%08X" % u32(rec, 0x08))
        print("  sig ptr   = 0x%08X" % u32(rec, 0x0C))
        print("  hash ptr  = 0x%08X" % u32(rec, 0x10))
        print("  pub ptr   = 0x%08X" % u32(rec, 0x14))
        print("  sb        = 0x%08X" % u32(rec, 0x18))
        print("  r3        = 0x%08X" % u32(rec, 0x1C))
        print("  sb+0x64   = 0x%08X" % u32(rec, 0x20))
        print("  [[sb+64]+58] = 0x%08X" % u32(rec, 0x24))
        h = rec[0x40:0x60]
        s = rec[0x60:0xA0]
        p = rec[0xA0:0xE0]
        print("  hash  = %s" % h.hex())
        print("  sig   = %s" % s.hex())
        print("  pub   = %s" % p.hex())
        x = int.from_bytes(p[:32], "little")
        y = int.from_bytes(p[32:], "little")
        try:
            vk = VerifyingKey.from_public_point(
                Point(NIST256p.curve, x, y), curve=NIST256p, hashfunc=hashlib.sha256)
            print("  pubkey: valid P-256 point")
        except Exception as exc:
            print("  pubkey: NOT a P-256 point (%s)" % exc)
            continue
        try:
            vk.verify_digest(s, h, sigdecode=util.sigdecode_string)
            print("  signature: VALID over hash")
        except Exception:
            print("  signature: does not verify over the logged hash")


def cmd_restore(args):
    svc = open_svc(args)
    try:
        hook = S.read_bytes(svc, HOOK, 8)
        if hook == HOOK_ORIG:
            print("hook already original")
            return
        if hook != HOOK_NEW:
            raise SystemExit("hook is neither original nor trace: %s" % hook.hex())
        S.write_bytes(svc, HOOK, HOOK_ORIG)
        print("restored hook: %s" % S.read_bytes(svc, HOOK, 8).hex())
    finally:
        svc.close()


def cmd_dummy(args):
    d = bytearray(open(OFFICIAL, "rb").read())
    if d[:4] != b"UPD\x00":
        raise SystemExit("official file is not a UPD container")
    # Version gate is two u16 at 0x1C and again at 0x2BC. Raise 2.90 -> 2.99.
    for off in (0x1C, 0x2BC):
        d[off:off + 4] = b"\x99\x02\x99\x02"
    # Force the ECDSA check to fail even if the version fields are outside
    # the signed range: flip one ignored padding byte in the first partition
    # name ("loader1\0" ends at 0x2F3; 0x2F4 is padding).  This changes the
    # signed table hash without changing the name, any partition SHA-256, or
    # payload, so the camera reaches ECDSA and then fails before flashing.
    assert d[0x2F4] == 0
    d[0x2F4] ^= 0x01
    crc = zlib.crc32(d[0x200:]) & 0xFFFFFFFF
    struct.pack_into("<I", d, 0x40, crc)
    open(DUMMY, "wb").write(d)
    print("wrote %s" % DUMMY)
    print("size %d sha256 %s" % (len(d), hashlib.sha256(d).hexdigest()))
    print("version fields: %s / %s" % (d[0x1C:0x20].hex(), d[0x2BC:0x2C0].hex()))
    print("signed-table padding byte 0x2F4 flipped to force ECDSA failure")
    print("crc32 0x%08X" % crc)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--serial", default=None)
    sub = ap.add_subparsers(dest="cmd", required=True)
    for name, fn in (("status", cmd_status), ("apply", cmd_apply),
                     ("check", cmd_check), ("restore", cmd_restore),
                     ("dummy", cmd_dummy)):
        p = sub.add_parser(name)
        p.set_defaults(func=fn)
        if name == "apply":
            p.add_argument("--yes", action="store_true")
    args = ap.parse_args()
    args.func(args)


if __name__ == "__main__":
    main()
