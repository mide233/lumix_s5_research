"""Step-by-step, read-only USB diagnostic for the S5 service interface.

Useful when a bulk frame makes the camera re-enumerate: this prints exactly
which USB step still has a live device.  It never writes camera memory.

    python tools/s5_usb_diag.py
"""
import struct
import sys
import time

import usb.core
import usb.util

VID, PID = 0x04DA, 0x2370


def find():
    devs = list(usb.core.find(find_all=True, idVendor=VID, idProduct=PID) or [])
    return devs[0] if devs else None


def state(tag):
    d = find()
    if d is None:
        print("%-12s NO DEVICE" % tag)
        return None
    print("%-12s bus=%d addr=%d speed=%s" % (tag, d.bus, d.address, d.speed))
    return d


def main():
    dev = state("start")
    if dev is None:
        sys.exit(1)
    try:
        cfg = dev.get_active_configuration()
        intf = cfg[(0, 0)]
        try:
            if dev.is_kernel_driver_active(intf.bInterfaceNumber):
                dev.detach_kernel_driver(intf.bInterfaceNumber)
        except Exception as exc:
            print("kernel-driver check:", exc)
        usb.util.claim_interface(dev, intf.bInterfaceNumber)
        print("claimed interface", intf.bInterfaceNumber)
    except Exception as exc:
        print("open/claim failed:", exc)
        sys.exit(1)

    addr = int(sys.argv[1], 0) if len(sys.argv) > 1 else 0x80000000
    frame = bytearray(16)
    frame[0] = 0x08
    frame[1] = 0x00
    frame[2] = 0xFF
    frame[3] = 0x9B
    frame[4:8] = struct.pack("<I", addr)
    frame[14] = sum(frame[1:-2]) & 0xFF
    frame[15] = 0
    print("frame", frame.hex())

    steps = [
        ("ctrl0", lambda: dev.ctrl_transfer(0x40, 0, 0, 0, 0, timeout=1500)),
        ("write9b", lambda: dev.write(0x01, bytes(frame), timeout=1500)),
        ("ctrl1", lambda: dev.ctrl_transfer(0x40, 0, 0, 1, 0, timeout=1500)),
        ("read1", lambda: bytes(dev.read(0x82, 1, timeout=2000)).hex()),
        ("ctrl1b", lambda: dev.ctrl_transfer(0x40, 0, 0, 1, 0, timeout=1500)),
        ("read16", lambda: bytes(dev.read(0x82, 16, timeout=2000)).hex()),
    ]
    for name, fn in steps:
        try:
            print("%-12s -> %s" % (name, fn()))
        except Exception as exc:
            print("%-12s -> ERROR %s" % (name, exc))
            state(name + " after")
            return
        if name != "ctrl0":
            state(name + " after")
        time.sleep(0.05)


if __name__ == "__main__":
    main()
