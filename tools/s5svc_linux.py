"""Linux backend for the Lumix_Tool `s5svc` API.

Drop-in replacement for the Windows-only `tools/s5svc.py` from
USER-HFC/Lumix_Tool.  Uses pyusb (libusb) instead of WinUSB, but speaks the
same 04da:2370 vendor protocol:

  prepare(0) -> bulk OUT frame -> settle -> prepare(1) -> type byte
  -> prepare(1) -> fixed-size reply

Opcodes:
  0x5C absolute 1 KiB read
  0x9B absolute 2-byte read
  0x9C absolute 2-byte write (requires exchange_write)
  0x38 / 0x35 / 0x75 legacy reads

Usage as a module:
    import s5svc_linux as S
    svc = S.Service(settle=0.002)
    r = svc.exchange(S.build_0x5c(0x86318000))
    svc.close()
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from s5_service_usb import Service as _PyUsbService, checksum  # noqa: E402

VID = 0x04DA
PID = 0x2370
EP_OUT = 0x01
EP_IN = 0x82
REQUEST_KIND = 0x08
BLOCK_KIND = 0x01
BLOCK_DATA_LEN = 1024
BLOCK_FRAME_LEN = 1030
READ_OPCODES = frozenset({0x35, 0x38, 0x5C, 0x75, 0x9B})


class Service:
    """Opens the camera immediately, matching the Windows `Service` class."""

    def __init__(self, settle=0.1):
        self.settle = settle
        self._svc = _PyUsbService(settle=settle)
        self._svc.open()

    def close(self):
        self._svc.close()

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def exchange(self, frame, allow_write=False):
        if len(frame) not in (16, BLOCK_FRAME_LEN):
            raise ValueError("unreviewed frame size")
        op = frame[3]
        if op == 0x9C:
            if not allow_write:
                raise SystemExit("REFUSED: 0x9C is the write opcode")
        elif op not in READ_OPCODES:
            raise SystemExit("REFUSED: opcode 0x%02X not allow-listed" % op)
        if frame[-2] != (sum(frame[1:-2]) & 0xFF) or frame[-1] != 0:
            raise SystemExit("REFUSED: bad checksum/terminator")
        kind = frame[0]
        size = BLOCK_FRAME_LEN if kind == BLOCK_KIND else 16
        return self._svc.exchange(frame, kind, size)

    def exchange_write(self, frame):
        return self.exchange(frame, allow_write=True)


def build_0x38(index, area=0x20):
    f = bytearray(16)
    f[0] = REQUEST_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x38
    f[4] = index & 0xFF
    f[5] = (index >> 8) & 0xFF
    f[6] = area
    f[14] = checksum(f)
    return bytes(f)


def build_0x35(index, selector):
    f = bytearray(16)
    f[0] = REQUEST_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x35
    f[4] = index & 0xFF
    f[5] = (index >> 8) & 0xFF
    f[6] = selector
    f[14] = checksum(f)
    return bytes(f)


def build_0x9b(addr):
    f = bytearray(16)
    f[0] = REQUEST_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x9B
    f[4:8] = struct.pack("<I", addr)
    f[14] = checksum(f)
    return bytes(f)


def build_0x75(index):
    f = bytearray(16)
    f[0] = REQUEST_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x75
    f[4:8] = struct.pack("<I", index)
    f[14] = checksum(f)
    return bytes(f)


def build_0x9c(addr, value):
    f = bytearray(16)
    f[0] = REQUEST_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x9C
    f[4:8] = struct.pack("<I", addr)
    f[8] = value & 0xFF
    f[9] = (value >> 8) & 0xFF
    f[14] = checksum(f)
    return bytes(f)


def build_0x5c(addr, length=BLOCK_DATA_LEN):
    if addr % 1024 or addr < 0 or addr + length > 0xFFFFFFFF:
        raise ValueError("address must be 1024-aligned and inside u32")
    f = bytearray(BLOCK_FRAME_LEN)
    f[0] = BLOCK_KIND
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x5C
    f[4:8] = struct.pack("<I", addr)
    f[8:12] = struct.pack("<I", addr + length)
    f[1028] = checksum(f)
    return bytes(f)


def read_bytes(svc, addr, n):
    """Read an arbitrary unaligned window via 1 KiB 0x5C blocks."""
    aligned = addr & ~0x3FF
    skip = addr - aligned
    out = b""
    for off in range(0, skip + n, 1024):
        r = svc.exchange(build_0x5c(aligned + off))
        if len(r) != 1030 or r[3] != 0x05:
            raise RuntimeError("read failed at 0x%X" % (aligned + off))
        out += r[4:1028]
    return out[skip:skip + n]


def write_bytes(svc, addr, data):
    if len(data) % 2:
        data += b"\x00"
    for i in range(0, len(data), 2):
        svc.exchange_write(build_0x9c(addr + i, struct.unpack_from("<H", data, i)[0]))


def _main(argv):
    import argparse
    ap = argparse.ArgumentParser()
    ap.add_argument("cmd", choices=["read", "write", "flag", "selftest"])
    ap.add_argument("addr", nargs="?", type=lambda s: int(s, 0), default=0x86318000)
    ap.add_argument("value", nargs="?", type=lambda s: int(s, 0), default=0)
    ap.add_argument("--settle", type=float, default=0.002)
    a = ap.parse_args(argv)
    svc = Service(settle=a.settle)
    try:
        if a.cmd == "read":
            raw = read_bytes(svc, a.addr, 16)
            print("0x%08X: %s" % (a.addr, raw.hex()))
        elif a.cmd == "write":
            write_bytes(svc, a.addr, struct.pack("<H", a.value))
            print("wrote 0x%04X to 0x%08X" % (a.value, a.addr))
        elif a.cmd == "flag":
            raw = read_bytes(svc, a.addr, 2)
            print("0x%08X halfword: %s" % (a.addr, raw.hex()))
        else:
            for addr in (0x80000000, 0x86318000, 0x86E35100):
                raw = read_bytes(svc, addr, 32)
                print("0x%08X: %s" % (addr, raw.hex()))
    finally:
        svc.close()


if __name__ == "__main__":
    _main(sys.argv[1:])
