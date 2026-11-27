"""QEMU backend for the S5 service protocol.

The real camera exposes vendor USB endpoint 04da:2370.  QEMU cannot be a
USB peripheral, so the pvc03v machine optionally bridges the same fixed
16-byte / 1030-byte request-reply protocol to a chardev (normally a Unix
socket).  This class is API-compatible with ``s5svc_linux.Service`` so the
existing read-only tools can use the emulator with::

    S5_SVC_BACKEND=qemu S5_QEMU_SVC=/tmp/pvc03v-svc.sock \
        python3 tools/s5_status.py

Start QEMU with::

    -chardev socket,id=pvc03v-svc,path=/tmp/pvc03v-svc.sock,server=on,wait=off
    PVC03V_SVC=1
"""
from __future__ import annotations

import os
import socket
import struct
import sys
import time

DEFAULT_PATH = "/tmp/pvc03v-svc.sock"
BLOCK_FRAME_LEN = 1030
READ_OPCODES = frozenset({0x35, 0x38, 0x5C, 0x75, 0x9B})


def checksum(data):
    return sum(data[1:-2]) & 0xFF


def build_0x5c(addr, length=1024):
    if addr % 1024 or addr < 0 or addr + length > 0xFFFFFFFF:
        raise ValueError("address must be 1024-aligned and inside u32")
    f = bytearray(BLOCK_FRAME_LEN)
    f[0] = 0x01
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x5C
    f[4:8] = struct.pack("<I", addr)
    f[8:12] = struct.pack("<I", addr + length)
    f[1028] = checksum(f)
    return bytes(f)


def build_0x9b(addr):
    f = bytearray(16)
    f[0] = 0x08
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x9B
    f[4:8] = struct.pack("<I", addr)
    f[14] = checksum(f)
    return bytes(f)


def build_0x9c(addr, value):
    f = bytearray(16)
    f[0] = 0x08
    f[1] = 0x00
    f[2] = 0xFF
    f[3] = 0x9C
    f[4:8] = struct.pack("<I", addr)
    f[8] = value & 0xFF
    f[9] = (value >> 8) & 0xFF
    f[14] = checksum(f)
    return bytes(f)


def read_bytes(svc, addr, n):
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
        svc.exchange_write(
            build_0x9c(addr + i, struct.unpack_from("<H", data, i)[0]))


class Service:
    """Service transport over the pvc03v QEMU chardev socket."""

    def __init__(self, settle=0.1, path=None, connect_timeout=10.0):
        self.settle = settle
        self.path = path or os.environ.get("S5_QEMU_SVC", DEFAULT_PATH)
        deadline = time.time() + connect_timeout
        last_error = None
        while True:
            try:
                self._sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                self._sock.settimeout(5.0)
                self._sock.connect(self.path)
                break
            except OSError as exc:
                last_error = exc
                try:
                    self._sock.close()
                except Exception:
                    pass
                if time.time() >= deadline:
                    raise RuntimeError(
                        "cannot connect to QEMU service socket %r: %s"
                        % (self.path, last_error))
                time.sleep(0.1)

    def open(self):
        return self

    def close(self):
        sock = getattr(self, "_sock", None)
        if sock is not None:
            try:
                sock.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            sock.close()
            self._sock = None

    def __enter__(self):
        return self

    def __exit__(self, *exc):
        self.close()

    def _recv_exact(self, size):
        out = bytearray()
        while len(out) < size:
            chunk = self._sock.recv(size - len(out))
            if not chunk:
                raise RuntimeError("QEMU service socket closed")
            out += chunk
        return bytes(out)

    def exchange(self, frame, allow_write=False):
        if len(frame) not in (16, BLOCK_FRAME_LEN):
            raise ValueError("unreviewed frame size")
        op = frame[3]
        if op == 0x9C:
            if not allow_write:
                raise SystemExit("REFUSED: 0x9C is the write opcode")
        elif op not in READ_OPCODES:
            raise SystemExit("REFUSED: opcode 0x%02X not allow-listed" % op)
        if frame[-2] != checksum(frame) or frame[-1] != 0:
            raise SystemExit("REFUSED: bad checksum/terminator")
        kind = frame[0]
        size = BLOCK_FRAME_LEN if kind == 0x01 else 16
        self._sock.sendall(frame)
        reply = self._recv_exact(size)
        if reply[0] != kind or reply[1] != 0 or reply[2] != 0xFF:
            raise RuntimeError("bad service reply header: %s" % reply[:8].hex())
        if reply[-1] != 0 or reply[-2] != checksum(reply):
            raise RuntimeError("bad service reply checksum/terminator")
        return reply

    def exchange_write(self, frame):
        return self.exchange(frame, allow_write=True)


def _main(argv):
    import argparse

    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("cmd", choices=["read", "read16", "write", "status",
                                   "selftest"])
    ap.add_argument("addr", nargs="?", type=lambda s: int(s, 0),
                    default=0x863B0000)
    ap.add_argument("value", nargs="?", type=lambda s: int(s, 0), default=0)
    ap.add_argument("--count", type=int, default=16)
    ap.add_argument("--path", default=None)
    a = ap.parse_args(argv)

    svc = Service(path=a.path)
    try:
        if a.cmd == "read":
            print(read_bytes(svc, a.addr, a.count).hex())
        elif a.cmd == "read16":
            raw = read_bytes(svc, a.addr, 2)
            print("0x%08X: 0x%04X" % (a.addr, struct.unpack("<H", raw)[0]))
        elif a.cmd == "write":
            write_bytes(svc, a.addr, struct.pack("<H", a.value))
            raw = struct.unpack("<H", read_bytes(svc, a.addr, 2))[0]
            print("0x%08X: wrote 0x%04X read 0x%04X" %
                  (a.addr, a.value, raw))
        elif a.cmd == "status":
            print("body version : 0x%04X" % struct.unpack(
                "<H", read_bytes(svc, 0x863B0000, 2))[0])
            print("sig flag     : 0x%04X" % struct.unpack(
                "<H", read_bytes(svc, 0x8631801A, 2))[0])
            print("hook bytes   : %s" %
                  read_bytes(svc, 0x8647994C, 8).hex())
            print("marker       : %s" %
                  read_bytes(svc, 0x8F300000, 16).hex())
        else:
            body = struct.unpack("<H", read_bytes(svc, 0x863B0000, 2))[0]
            flag = struct.unpack("<H", read_bytes(svc, 0x8631801A, 2))[0]
            hook = read_bytes(svc, 0x8647994C, 8)
            table = read_bytes(svc, 0x86E35100, 28 * 32)
            print("body_version=0x%04X sig_flag=0x%04X hook=%s table=%d" %
                  (body, flag, hook.hex(), len(table)))
    finally:
        svc.close()


if __name__ == "__main__":
    _main(sys.argv[1:])
