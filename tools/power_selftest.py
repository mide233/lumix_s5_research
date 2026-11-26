#!/usr/bin/env python3
"""M3c power / sleep / wake acceptance test.

Exercises:
  1. sleep/wake via QMP stop/cont (guest state and framebuffer preserved),
  2. firmware power-down through the virtual power lever (ctl flags bit1),
  3. cold power-on in a fresh QEMU process (same baseline NAND),
  4. optionally the NAND power-loss test (write in flight + SIGKILL).

The real baseline flash image is never modified; all runs use the official
read-only image and a fresh process.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import os
import socket
import struct
import subprocess
import sys
import time

ROOT = "/work"
QEMU = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")
BASE_FLASH = os.path.join(ROOT, "output/qemu/flash_full.bin")
BASE_SHA = "64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b"

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from s5_qemu_run import BASE_ENV  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def qmp_connect(path, timeout=20.0):
    deadline = time.time() + timeout
    while True:
        try:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(10)
            s.connect(path)
            break
        except OSError:
            s.close()
            if time.time() >= deadline:
                raise
            time.sleep(0.2)
    f = s.makefile("rwb", buffering=0)

    def read():
        while True:
            line = f.readline()
            if not line:
                raise RuntimeError("QMP closed")
            try:
                obj = json.loads(line.decode(errors="replace"))
            except json.JSONDecodeError:
                continue
            if "event" in obj:
                continue
            return obj

    read()
    f.write(json.dumps({"execute": "qmp_capabilities"}).encode() + b"\n")
    read()

    def command(obj):
        f.write(json.dumps(obj).encode() + b"\n")
        return read()

    return s, command


def key_event(qcode, down):
    return {"type": "key", "data": {
        "down": down, "key": {"type": "qcode", "data": qcode}}}


def colors(im):
    return len(im.getcolors(1 << 20))


class PowerRunner:
    def __init__(self, index):
        self.index = index
        self.tag = "m3c_%d" % index
        self.qmp_path = "/tmp/s5_%s.qmp" % self.tag
        self.svc_path = "/tmp/s5_%s.sock" % self.tag
        self.uart_path = "/tmp/s5_%s.uart" % self.tag
        self.err_path = "/tmp/s5_%s.err" % self.tag
        self.proc = None
        self.qmp_sock = None
        self.qmp = None

    def start(self):
        for p in (self.qmp_path, self.svc_path, self.uart_path,
                  self.err_path):
            try:
                os.unlink(p)
            except FileNotFoundError:
                pass
        env = dict(BASE_ENV)
        env["PVC03V_SVC"] = "1"
        cmd = [
            QEMU, "-M", "pvc03v", "-smp", "4",
            "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
            "-device", "loader,file=%s,addr=0x86280000"
            % os.path.join(ROOT, "output/decrypted/program.bin"),
            "-display", "none",
            "-serial", "file:" + self.uart_path,
            "-monitor", "none",
            "-qmp", "unix:%s,server,nowait" % self.qmp_path,
            "-chardev",
            "socket,id=pvc03v-svc,path=%s,server=on,wait=off" % self.svc_path,
        ]
        self.proc = subprocess.Popen(cmd, cwd="/tmp", env=env,
                                     stdout=subprocess.DEVNULL,
                                     stderr=open(self.err_path, "wb"))
        self.qmp_sock, self.qmp = qmp_connect(self.qmp_path)

    def shot(self, name):
        ppm = "/tmp/s5_%s_%s.ppm" % (self.tag, name)
        png = "/tmp/s5_%s_%s.png" % (self.tag, name)
        r = self.qmp({"execute": "screendump",
                      "arguments": {"filename": ppm, "format": "ppm"}})
        if "error" in r:
            raise RuntimeError("screendump: %s" % r["error"])
        time.sleep(0.25)
        from PIL import Image
        im = Image.open(ppm).convert("RGB")
        im.save(png)
        os.unlink(ppm)
        return im

    def wait_ready(self, timeout=120.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            im = self.shot("probe")
            if im.size == (960, 640) and colors(im) >= 10:
                return im
            time.sleep(1.5)
        raise RuntimeError("UI did not become ready")

    def press(self, qcode, hold=1.0):
        self.qmp({"execute": "input-send-event",
                  "arguments": {"events": [key_event(qcode, True)]}})
        time.sleep(hold)
        self.qmp({"execute": "input-send-event",
                  "arguments": {"events": [key_event(qcode, False)]}})

    def quit(self):
        try:
            self.qmp({"execute": "quit"})
        except Exception:
            pass
        try:
            rc = self.proc.wait(timeout=15)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait()
            rc = -9
        try:
            self.qmp_sock.close()
        except Exception:
            pass
        return rc


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--nand", action="store_true",
                    help="also run tools/nand_selftest.py (incl. power-loss)")
    args = ap.parse_args()

    failures = []

    def check(name, cond, detail=""):
        print(("PASS " if cond else "FAIL ") + name +
              (" " + detail if detail else ""))
        if not cond:
            failures.append(name)

    r = PowerRunner(1)
    r.start()
    try:
        boot = r.wait_ready()
        time.sleep(3)
        check("power-on boot wizard", boot.size == (960, 640) and
              colors(boot) >= 10, "size=%s colors=%d" % (boot.size,
                                                          colors(boot)))

        # --- sleep / wake ---------------------------------------------------
        r.qmp({"execute": "stop"})
        time.sleep(3)
        sleep = r.shot("sleep")
        u0 = os.path.getsize(r.uart_path)
        time.sleep(2)
        u1 = os.path.getsize(r.uart_path)
        check("sleep freezes guest", sleep.size == (960, 640) and
              colors(sleep) >= 10, "size=%s colors=%d" % (sleep.size,
                                                           colors(sleep)))
        check("sleep freezes UART", u0 == u1, "uart=%d..%d" % (u0, u1))
        with Service(path=r.svc_path) as svc:
            live = read_bytes(svc, 0x7F03E010, 4)
        check("service alive while sleeping", live == b"\0\0\0\0",
              live.hex())
        r.qmp({"execute": "cont"})
        time.sleep(3)
        wake = r.shot("wake")
        check("wake restores framebuffer", wake.size == (960, 640) and
              colors(wake) >= 10, "size=%s colors=%d" % (wake.size,
                                                         colors(wake)))
        r.press("ret")
        time.sleep(3)
        tzmap = r.shot("wake_key")
        check("wake resumes UI input", colors(tzmap) > 50,
              "size=%s colors=%d" % (tzmap.size, colors(tzmap)))

        # --- firmware power-down via virtual power lever --------------------
        with Service(path=r.svc_path) as svc:
            write_bytes(svc, 0x7F03E010, struct.pack("<I", 2))
        off = None
        deadline = time.time() + 20
        while time.time() < deadline:
            time.sleep(1.0)
            off = r.shot("power_off")
            if off.size == (960, 640) and colors(off) <= 2:
                break
        check("power lever off powers down UI", off is not None and
              off.size == (960, 640) and colors(off) <= 2,
              "size=%s colors=%d" % (off.size, colors(off)))
        check("QEMU stays alive while powered off", r.proc.poll() is None)
        rc1 = r.quit()
        check("power-off process exit", rc1 == 0, "rc=%d" % rc1)
    finally:
        if r.proc is not None and r.proc.poll() is None:
            r.quit()

    # --- cold power-on in a fresh process ----------------------------------
    r2 = PowerRunner(2)
    r2.start()
    try:
        on = r2.wait_ready()
        check("cold power-on reaches UI", on.size == (960, 640) and
              colors(on) >= 10, "size=%s colors=%d" % (on.size,
                                                       colors(on)))
        rc2 = r2.quit()
        check("power-on process exit", rc2 == 0, "rc=%d" % rc2)
    finally:
        if r2.proc is not None and r2.proc.poll() is None:
            r2.quit()

    check("baseline unchanged", sha256(BASE_FLASH) == BASE_SHA)

    if args.nand:
        log = "/tmp/s5_m3c_nand.log"
        with open(log, "wb") as f:
            proc = subprocess.run(
                [sys.executable, os.path.join(ROOT, "tools/nand_selftest.py")],
                cwd=ROOT, stdout=f, stderr=subprocess.STDOUT)
        ok = proc.returncode == 0
        check("NAND power-loss suite", ok, "rc=%d log=%s"
              % (proc.returncode, log))
        if not ok:
            print(open(log, "rb").read().decode(errors="replace")[-2000:])

    if failures:
        print("FAILURES: " + ", ".join(failures))
        return 1
    print("M3c PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
