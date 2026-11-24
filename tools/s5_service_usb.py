#!/usr/bin/env python3
"""Read-only-first USB service tool for Panasonic LUMIX DC-S5.

Protocol reverse-engineered from the GM5/GX9 service interface
(04da:2370, interface 0 alt 0, bulk OUT 0x01, bulk IN 0x82).
The S5 public repo never tested vendor request 0 with index 0 before
bulk OUT, so this tool deliberately starts there.

SAFETY:
  * every command is read-only unless --write / --set-flag is given
  * --set-flag requires the explicit confirmation token
  * writes are halfword writes (0x9c) followed by a readback
  * no flash/updater command is implemented

Examples:
  micromamba run -n s5re python tools/s5_service_usb.py list
  micromamba run -n s5re python tools/s5_service_usb.py probe
  micromamba run -n s5re python tools/s5_service_usb.py read 0x86318000 --count 64
  micromamba run -n s5re python tools/s5_service_usb.py flag
  # only after a successful read and explicit consent:
  micromamba run -n s5re python tools/s5_service_usb.py set-flag --yes SET_S5_FLAG
"""
from __future__ import annotations

import argparse
import struct
import sys
import time

try:
    import usb.core
    import usb.util
except ImportError:
    sys.exit("pyusb is missing: micromamba install -n s5re -c conda-forge pyusb libusb")

VID = 0x04DA
PID = 0x2370
EP_OUT = 0x01
EP_IN = 0x82
FLAG_BASE = 0x86318000
FLAG_OFFSET = 0x1A
FLAG_ADDR = FLAG_BASE + FLAG_OFFSET


def checksum(data: bytes) -> int:
    return sum(data[1:-2]) & 0xFF


def frame16(op: int, addr: int, data: bytes = b"") -> bytes:
    if not 0 <= addr <= 0xFFFFFFFF:
        raise ValueError("address out of range")
    if len(data) > 6:
        raise ValueError("16-byte frame holds at most 6 data bytes")
    b = bytearray(16)
    b[0] = 0x08
    b[1] = 0x00
    b[2] = 0xFF
    b[3] = op
    struct.pack_into("<I", b, 4, addr)
    b[8:8 + len(data)] = data
    b[14] = checksum(b)
    b[15] = 0x00
    return bytes(b)


def frame_read_block(addr: int) -> bytes:
    if addr & 1023 or addr + 1024 > 0xFFFFFC00:
        raise ValueError("0x5c read address must be 1 KiB aligned")
    b = bytearray(1030)
    b[:4] = b"\x01\x00\xff\x5c"
    struct.pack_into("<II", b, 4, addr, addr + 1024)
    b[-2] = checksum(b)
    b[-1] = 0x00
    return bytes(b)


class Service:
    def __init__(self, serial: str | None = None, settle: float = 0.002):
        self.settle = settle
        kwargs = dict(find_all=True, idVendor=VID, idProduct=PID)
        devs = list(usb.core.find(**kwargs) or [])
        if not devs:
            raise RuntimeError(
                "No 04da:2370 device. Put the S5 in service mode "
                "(hold PLAY + AF-ON while powering on) and connect USB."
            )
        if serial:
            devs = [d for d in devs if d.serial_number == serial]
            if not devs:
                raise RuntimeError(f"no 04da:2370 with serial {serial!r}")
        if len(devs) != 1:
            raise RuntimeError(f"expected exactly one 04da:2370, found {len(devs)}")
        self.dev = devs[0]
        self.claimed = False

    def open(self):
        dev = self.dev
        try:
            cfg = dev.get_active_configuration()
        except usb.core.USBError:
            dev.set_configuration(1)
            cfg = dev.get_active_configuration()
        intf = cfg[(0, 0)]
        # Detach a kernel driver only if it is actually bound to this interface.
        try:
            if dev.is_kernel_driver_active(intf.bInterfaceNumber):
                dev.detach_kernel_driver(intf.bInterfaceNumber)
        except (NotImplementedError, usb.core.USBError):
            pass
        usb.util.claim_interface(dev, intf.bInterfaceNumber)
        self.claimed = True
        return self

    def close(self):
        if self.claimed:
            try:
                usb.util.release_interface(self.dev, 0)
            except usb.core.USBError:
                pass
        usb.util.dispose_resources(self.dev)

    def __enter__(self):
        return self.open()

    def __exit__(self, *exc):
        self.close()

    def _prepare(self, index: int):
        # Vendor request 0, OUT, wIndex=0 before bulk OUT; wIndex=1 before IN.
        n = self.dev.ctrl_transfer(0x40, 0, 0, index, b"", timeout=1500)
        if n not in (0, None):
            raise RuntimeError(f"unexpected prepare({index}) reply length {n}")

    def _bulk_write(self, data: bytes):
        n = self.dev.write(EP_OUT, data, timeout=1500)
        if n != len(data):
            raise RuntimeError(f"short bulk write: {n}/{len(data)}")

    def _bulk_read(self, size: int) -> bytes:
        return bytes(self.dev.read(EP_IN, size, timeout=1500))

    def exchange(self, request: bytes, kind: int, size: int) -> bytes:
        if len(request) not in (16, 1030):
            raise ValueError("unreviewed request size")
        self._prepare(0)
        self._bulk_write(request)
        time.sleep(self.settle)
        self._prepare(1)
        t = self._bulk_read(1)
        if t != bytes([kind]):
            raise RuntimeError(f"unexpected response type {t.hex()} (wanted {kind:02x})")
        self._prepare(1)
        reply = self._bulk_read(size)
        if len(reply) != size:
            raise RuntimeError(f"short bulk read: {len(reply)}/{size}")
        return reply

    def read_halfword(self, addr: int) -> int:
        req = frame16(0x9B, addr)
        rep = self.exchange(req, 0x08, 16)
        if rep[:4] != b"\x08\x00\xff\x36":
            raise RuntimeError(f"0x9b read failed: {rep.hex()}")
        # success reply: opcode 0x36, data at 4..5
        return struct.unpack_from("<H", rep, 4)[0]

    def write_halfword(self, addr: int, value: int) -> bytes:
        if not 0 <= value <= 0xFFFF:
            raise ValueError("halfword value out of range")
        req = frame16(0x9C, addr, struct.pack("<H", value))
        rep = self.exchange(req, 0x08, 16)
        if rep[:4] != b"\x08\x00\xff\x01":
            raise RuntimeError(f"0x9c write was not acknowledged: {rep.hex()}")
        if any(rep[4:14]):
            raise RuntimeError(f"0x9c non-zero acknowledgement: {rep.hex()}")
        return rep

    def read_block(self, addr: int) -> bytes:
        req = frame_read_block(addr)
        rep = self.exchange(req, 0x01, 1030)
        if rep[:4] != b"\x01\x00\xff\x05":
            raise RuntimeError(f"0x5c read failed: {rep[:16].hex()}...")
        if rep[-1] != 0 or rep[-2] != checksum(rep):
            raise RuntimeError("0x5c reply checksum/terminator invalid")
        data = rep[4:-2]
        if data == req[4:-2]:
            raise RuntimeError("service buffer was not replaced (read likely rejected)")
        return data


def cmd_list(_args):
    devs = list(usb.core.find(find_all=True, idVendor=VID, idProduct=PID) or [])
    if not devs:
        print("no 04da:2370 device")
        return 1
    for d in devs:
        print(f"{d.idVendor:04x}:{d.idProduct:04x} bus={d.bus} addr={d.address} "
              f"serial={getattr(d, 'serial_number', None)!r}")
    return 0


def cmd_handshake(args):
    """Send only vendor request 0 OUT wIndex=0. No bulk frame, no write."""
    with Service(args.serial) as s:
        try:
            s._prepare(0)
            print("prepare(0) accepted (vendor request 0 OUT, wIndex=0)")
            return 0
        except Exception as e:
            print(f"prepare(0) failed: {e}")
            return 1


def cmd_probe(args):
    targets = [int(x, 0) for x in args.addresses.split(",")]
    with Service(args.serial) as s:
        for addr in targets:
            try:
                v = s.read_halfword(addr)
                print(f"0x{addr:08x}: 0x{v:04x}")
            except Exception as e:
                print(f"0x{addr:08x}: ERROR {e}")
    return 0


def cmd_dump(args):
    start = int(args.start, 0)
    size = args.size
    out = args.out
    end = start + size
    with Service(args.serial) as s, open(out, "wb") as f:
        pos = start
        while pos < end:
            want = min(1024, end - pos)
            if want == 1024 and (pos & 1023) == 0:
                try:
                    block = s.read_block(pos)
                    f.write(block)
                    pos += 1024
                    if args.progress and (pos - start) % (64 * 1024) == 0:
                        print(f"0x{pos:08x} / 0x{end:08x}", flush=True)
                    continue
                except Exception as e:
                    print(f"0x{pos:08x}: 0x5c failed ({e}); falling back to 0x9b", file=sys.stderr)
            # fallback: halfword reads
            chunk = bytearray()
            while len(chunk) < want:
                chunk += struct.pack("<H", s.read_halfword(pos + len(chunk)))
            f.write(chunk)
            pos += want
    print(f"wrote {out}: 0x{start:08x}..0x{end:08x}")
    return 0


def cmd_read(args):
    addr = int(args.address, 0)
    count = args.count
    end = addr + count
    with Service(args.serial) as s:
        if count <= 2:
            print(f"0x{addr:08x}: 0x{s.read_halfword(addr):04x}")
            return 0
        # 0x5c block reads are 1 KiB aligned; fall back to 0x9b for the edges.
        pos = addr
        while pos < end:
            if pos & 1023 == 0 and pos + 1024 <= end and count >= 64:
                block = s.read_block(pos)
                print(f"0x{pos:08x}: {block.hex()}")
                pos += 1024
            else:
                v = s.read_halfword(pos)
                print(f"0x{pos:08x}: {v:04x}")
                pos += 2
    return 0


def cmd_write(args):
    addr = int(args.address, 0)
    value = int(args.value, 0)
    if not args.yes:
        sys.exit("refusing to write without --yes (read the address first!)")
    with Service(args.serial) as s:
        before = s.read_halfword(addr)
        print(f"before 0x{addr:08x}: 0x{before:04x}")
        s.write_halfword(addr, value)
        after = s.read_halfword(addr)
        print(f"after  0x{addr:08x}: 0x{after:04x}")
        if after != value:
            print("READBACK MISMATCH", file=sys.stderr)
            return 2
    return 0


def cmd_flag(args):
    with Service(args.serial) as s:
        base = s.read_halfword(FLAG_BASE)
        flag = s.read_halfword(FLAG_ADDR)
        print(f"0x{FLAG_BASE:08x}: 0x{base:04x}")
        print(f"0x{FLAG_ADDR:08x}: 0x{flag:04x}  (signature-verification halfword)")
        # A small surrounding block gives context without writing anything.
        try:
            block = s.read_block(FLAG_BASE & ~1023)
            off = FLAG_ADDR - (FLAG_BASE & ~1023)
            print(f"block 0x{FLAG_BASE & ~1023:08x} +0x{off:x}: "
                  f"{block[off:off + 16].hex()}")
        except Exception as e:
            print(f"block read: {e}")
    return 0


def cmd_set_flag(args):
    if args.confirm != "SET_S5_FLAG":
        sys.exit("refusing: pass --confirm SET_S5_FLAG (read-only 'flag' first!)")
    with Service(args.serial) as s:
        before = s.read_halfword(FLAG_ADDR)
        print(f"before 0x{FLAG_ADDR:08x}: 0x{before:04x}")
        if before != 0:
            sys.exit(f"refusing: expected 0x0000, found 0x{before:04x}")
        s.write_halfword(FLAG_ADDR, 1)
        after = s.read_halfword(FLAG_ADDR)
        print(f"after  0x{FLAG_ADDR:08x}: 0x{after:04x}")
        if after != 1:
            print("READBACK MISMATCH", file=sys.stderr)
            return 2
    return 0


def main():
    p = argparse.ArgumentParser(description=__doc__,
                                formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument("--serial", default=None)
    sub = p.add_subparsers(dest="cmd", required=True)

    q = sub.add_parser("list")
    q.set_defaults(func=cmd_list)

    q = sub.add_parser("handshake", help="send only prepare(0); no bulk frame")
    q.set_defaults(func=cmd_handshake)

    q = sub.add_parser("probe", help="read a few candidate addresses (read-only)")
    q.add_argument("--addresses", default="0x86318000,0x80000000,0x80208000")
    q.set_defaults(func=cmd_probe)

    q = sub.add_parser("dump", help="read a RAM range to a file (read-only)")
    q.add_argument("start")
    q.add_argument("size", type=lambda x: int(x, 0))
    q.add_argument("out")
    q.add_argument("--progress", action="store_true")
    q.set_defaults(func=cmd_dump)

    q = sub.add_parser("read")
    q.add_argument("address")
    q.add_argument("--count", type=int, default=2)
    q.set_defaults(func=cmd_read)

    q = sub.add_parser("write")
    q.add_argument("address")
    q.add_argument("value")
    q.add_argument("--yes", action="store_true")
    q.set_defaults(func=cmd_write)

    q = sub.add_parser("flag", help="read the third-party signature flag (read-only)")
    q.set_defaults(func=cmd_flag)

    q = sub.add_parser("set-flag", help="write 1 to 0x8631801a after verification")
    q.add_argument("--confirm", default="")
    q.set_defaults(func=cmd_set_flag)

    args = p.parse_args()
    try:
        return args.func(args)
    except Exception as e:
        print(f"error: {e}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
