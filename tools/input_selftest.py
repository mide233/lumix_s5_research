#!/usr/bin/env python3
"""M3a input / virtual-control acceptance test.

Runs the official boot chain, waits for the timezone wizard, then uses
QMP input events to navigate: wizard -> timezone map -> clock setup ->
back to the no-card popup -> main menu.  It also exercises the new
ISO/Fn1/Fn5/AF-joystick key mappings and the M3 virtual control panel
(mode/drive dials, battery, card door, power lever).

Artifacts: /tmp/s5_m3a_*.png, .uart, .err, .qmp
"""
from __future__ import annotations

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
QMP = "/tmp/s5_m3a.qmp"
SVC = "/tmp/s5_m3a.sock"
UART = "/tmp/s5_m3a.uart"
ERR = "/tmp/s5_m3a.err"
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


class Runner:
    def __init__(self, extra_env=None, prefix="m3a"):
        self.proc = None
        self.qmp = None
        self.shots = []
        self.extra_env = dict(extra_env or {})
        self.prefix = prefix
        self.qmp_path = "/tmp/s5_%s.qmp" % prefix
        self.svc_path = "/tmp/s5_%s.sock" % prefix
        self.uart_path = "/tmp/s5_%s.uart" % prefix
        self.err_path = "/tmp/s5_%s.err" % prefix

    def start(self):
        for p in (self.qmp_path, self.svc_path, self.uart_path, self.err_path):
            try:
                os.unlink(p)
            except FileNotFoundError:
                pass
        env = dict(BASE_ENV)
        env["PVC03V_SVC"] = "1"
        env["PVC03V_KEY_TRACE"] = "1"
        env.update(self.extra_env)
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
        ppm = "/tmp/s5_%s_%s.ppm" % (self.prefix, name)
        png = "/tmp/s5_%s_%s.png" % (self.prefix, name)
        r = self.qmp({"execute": "screendump",
                      "arguments": {"filename": ppm, "format": "ppm"}})
        if "error" in r:
            raise RuntimeError("screendump: %s" % r["error"])
        time.sleep(0.25)
        from PIL import Image
        im = Image.open(ppm).convert("RGB")
        im.save(png)
        os.unlink(ppm)
        self.shots.append((name, im))
        return im

    def wait_ready(self, timeout=100.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            im = self.shot("probe")
            if im.size == (960, 640) and len(im.getcolors(1 << 20)) >= 10:
                return im
            time.sleep(1.5)
        raise RuntimeError("UI did not become ready")

    def press(self, qcode, hold=1.6):
        down = self.qmp({"execute": "input-send-event",
                         "arguments": {"events": [key_event(qcode, True)]}})
        if "error" in down:
            raise RuntimeError("key down %s: %s" % (qcode, down["error"]))
        time.sleep(hold)
        up = self.qmp({"execute": "input-send-event",
                       "arguments": {"events": [key_event(qcode, False)]}})
        if "error" in up:
            raise RuntimeError("key up %s: %s" % (qcode, up["error"]))

    def close(self):
        try:
            self.qmp({"execute": "quit"})
        except Exception:
            pass
        rc = None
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


def colors(im):
    return len(im.getcolors(1 << 20))


def has_orange(im):
    for r, g, b in im.getdata():
        if r > 180 and 60 < g < 170 and b < 80:
            return True
    return False


def main():
    failures = []

    def check(name, cond, detail=""):
        print(("PASS " if cond else "FAIL ") + name + (" " + detail if detail else ""))
        if not cond:
            failures.append(name)

    r = Runner()
    r.start()
    try:
        boot = r.wait_ready()
        time.sleep(4.0)
        boot = r.shot("boot")
        check("boot wizard", colors(boot) >= 10 and boot.size == (960, 640),
              "size=%s colors=%d" % (boot.size, colors(boot)))

        def press_until(button, predicate, name, attempts=3, timeout=9.0):
            im = None
            for _ in range(attempts):
                r.press(button)
                deadline = time.time() + timeout
                while time.time() < deadline:
                    time.sleep(0.8)
                    im = r.shot(name)
                    if predicate(im):
                        return im
            return im

        tzmap = press_until("ret", lambda im: colors(im) > 50, "tzmap")
        check("MENU/SET -> timezone map",
              tzmap is not None and tzmap.size == (960, 640) and colors(tzmap) > 50,
              "size=%s colors=%d" % (tzmap.size, colors(tzmap)))

        clock = press_until(
            "ret", lambda im: im.size == (960, 640) and 22 <= colors(im) <= 80,
            "clock")
        check("MENU/SET -> clock setup",
              clock is not None and clock.size == (960, 640) and 22 <= colors(clock) <= 80,
              "size=%s colors=%d" % (clock.size, colors(clock)))

        popup = press_until(
            "backspace", lambda im: im.size == (960, 640) and colors(im) <= 20,
            "popup")
        check("BACK -> no-card popup",
              popup is not None and popup.size == (960, 640),
              "size=%s colors=%d" % (popup.size, colors(popup)))

        r.press("backspace")
        time.sleep(2.0)
        r.shot("hud")
        menu = press_until("ret", has_orange, "menu")
        check("MENU/SET -> main menu",
              menu is not None and menu.size == (960, 640) and has_orange(menu),
              "size=%s colors=%d orange=%s"
              % (menu.size, colors(menu), has_orange(menu)))

        # New M3a keys: prove delivery through the emulated key matrix.
        for qcode in ("i", "f1", "f5", "kp_4", "kp_8", "kp_6", "kp_2"):
            r.press(qcode, hold=0.8)
            time.sleep(0.5)
        r.shot("after_new_keys")

        # Runtime control panel + ADC wiring.
        with Service(path=SVC) as svc:
            def rd16(addr):
                return struct.unpack("<H", read_bytes(svc, addr, 2))[0]

            def wr16(addr, value):
                write_bytes(svc, addr, struct.pack("<H", value))

            check("ctl mode reset", rd16(0x7F03E000) == 0)
            wr16(0x7F03E000, 156)
            wr16(0x7F03E004, 1)
            wr16(0x7F03E008, 0x2F0)
            wr16(0x7F03E00C, 0x300)
            wr16(0x7F03E010, 1)  # card door open
            check("ctl mode readback", rd16(0x7F03E000) == 156)
            check("ctl drive readback", rd16(0x7F03E004) == 1)
            check("ctl battery readback", rd16(0x7F03E008) == 0x2F0)
            check("ctl aux readback", rd16(0x7F03E00C) == 0x300)
            check("ctl flags readback", rd16(0x7F03E010) == 1)
            check("ADC mode dial", rd16(0x7F030018) == 156)
            check("ADC drive dial", rd16(0x7F031024) == 1)
            check("ADC battery", rd16(0x7F030040) == 0x2F0)
            check("ADC aux", rd16(0x7F032020) == 0x300)
            wr16(0x7F03E010, 3)  # card door + power lever off
            pwr = rd16(0x7F081000)
            check("power lever off bit", (pwr & 0x10) != 0, "gpio=0x%04x" % pwr)
    finally:
        rc = r.close()

    check("QEMU exit", rc == 0, "rc=%d" % rc)
    check("baseline unchanged", sha256(BASE_FLASH) == BASE_SHA)

    err = open(ERR, "rb").read().decode(errors="replace")
    expected_bits = {
        "MENU/SET": "bit=0x20",
        "BACK": "bit=0x100",
        "ISO": "bit=0x1000000",
        "Fn1": "bit=0x100000",
        "Fn5": "bit=0x800000",
        "joy left": "bit=0x10000",
        "joy up": "bit=0x20000",
        "joy right": "bit=0x40000",
        "joy down": "bit=0x80000",
    }
    for name, needle in expected_bits.items():
        check("key trace " + name, needle in err)

    print("artifacts: /tmp/s5_m3a_*.png")
    if failures:
        print("FAILURES: " + ", ".join(failures))
        return 1
    print("M3a PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
