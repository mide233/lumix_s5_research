#!/usr/bin/env python3
"""M3b audio capture acceptance test.

Boots the official chain, injects a small ARM payload that posts the same
UI sound message used by the firmware ({type=0,id=1,variant=1}) to queue #17,
and verifies that the consumer thread's PCM burst is captured as a 44.1 kHz
mono s16le WAV by the pvc03v audio overlay.

Artifacts: /tmp/s5_m3b_audio.wav, /tmp/s5_m3b_*.err/.uart/.gdb
"""
from __future__ import annotations

import hashlib
import os
import struct
import subprocess
import sys
import time
import wave

ROOT = "/work"
QEMU = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")
SRC = os.path.join(ROOT, "tools/audio_payload.S")
BUILD = "/tmp/s5_m3b_audio_payload"
BIN = BUILD + ".bin"
ELF = BUILD + ".elf"
WAV = "/tmp/s5_m3b_audio.wav"
ERR = "/tmp/s5_m3b_audio.err"
UART = "/tmp/s5_m3b_audio.uart"
QMP = "/tmp/s5_m3b_audio.qmp"
GDBLOG = "/tmp/s5_m3b_audio.gdb"
BASE_FLASH = os.path.join(ROOT, "output/qemu/flash_full.bin")
BASE_SHA = "64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b"

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from s5_qemu_run import BASE_ENV  # noqa: E402


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def build_payload():
    subprocess.run([
        "arm-none-eabi-gcc", "-mcpu=cortex-a7", "-marm", "-nostdlib",
        "-Wl,-Ttext=0x86370000", "-Wl,-e,_start", "-o", ELF, SRC,
    ], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", ELF, BIN],
                   check=True)


def main():
    failures = []

    def check(name, cond, detail=""):
        print(("PASS " if cond else "FAIL ") + name +
              (" " + detail if detail else ""))
        if not cond:
            failures.append(name)

    build_payload()
    for p in (WAV, ERR, UART, QMP, GDBLOG):
        try:
            os.unlink(p)
        except FileNotFoundError:
            pass
    for extra in (WAV + ".01", WAV + ".02"):
        try:
            os.unlink(extra)
        except FileNotFoundError:
            pass

    env = dict(BASE_ENV)
    env["PVC03V_AUDIO_CAPTURE"] = WAV
    env["PVC03V_AUDIO_TRACE"] = "1"
    cmd = [
        QEMU, "-M", "pvc03v", "-smp", "4",
        "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
        "-device", "loader,file=%s,addr=0x86280000"
        % os.path.join(ROOT, "output/decrypted/program.bin"),
        "-display", "none",
        "-serial", "file:" + UART,
        "-monitor", "none",
        "-qmp", "unix:%s,server,nowait" % QMP,
        "-gdb", "tcp::1239",
    ]
    proc = subprocess.Popen(cmd, cwd="/tmp", env=env,
                            stdout=subprocess.DEVNULL,
                            stderr=open(ERR, "wb"))
    time.sleep(20.0)

    gdb = [
        "gdb-multiarch", "-batch",
        "-ex", "set architecture arm",
        "-ex", "target remote :1239",
        "-ex", "interrupt",
        "-ex", "restore %s binary 0x86370000" % BIN,
        "-ex", "set $cpsr = $cpsr & 0xffffffdf",
        "-ex", "set $lr = 0x8647994d",
        "-ex", "set $pc = 0x86370000",
        "-ex", "continue",
    ]
    with open(GDBLOG, "wb") as g:
        grc = subprocess.run(gdb, stdout=g, stderr=subprocess.STDOUT,
                             timeout=120).returncode
    try:
        qrc = proc.wait(timeout=60)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait()
        qrc = -9

    check("GDB injection", grc == 0, "rc=%d" % grc)
    check("QEMU exit", qrc == 0, "rc=%d" % qrc)
    check("baseline unchanged", sha256(BASE_FLASH) == BASE_SHA)

    err = open(ERR, "rb").read().decode(errors="replace")
    check("queue message accepted", "guest result 0x00000000" in err)
    check("capture logged", "pvc03v.audio: captured" in err)
    check("clean shutdown", "clean shutdown requested by guest" in err)

    check("WAV exists", os.path.exists(WAV))
    if os.path.exists(WAV):
        with wave.open(WAV, "rb") as w:
            nch = w.getnchannels()
            sw = w.getsampwidth()
            rate = w.getframerate()
            nframes = w.getnframes()
            raw = w.readframes(nframes)
        nonzero = sum(1 for (v,) in struct.iter_unpack("<h", raw) if v)
        check("WAV mono 16-bit 44.1 kHz", nch == 1 and sw == 2 and rate == 44100,
              "ch=%d width=%d rate=%d" % (nch, sw, rate))
        check("WAV has PCM frames", nframes >= 1000, "frames=%d" % nframes)
        check("WAV nonzero samples", nonzero >= 100,
              "nonzero=%d frames=%d" % (nonzero, nframes))
        dur = nframes / float(rate)
        check("WAV plausible focus-beep duration", 0.1 <= dur <= 2.5,
              "duration=%.3fs" % dur)

    check("stderr has no QEMU error", "qemu-system-arm: " not in err.replace(
        "qemu-system-arm: pvc03v.", ""), "see " + ERR)
    print("artifacts: %s, %s" % (WAV, ERR))
    if failures:
        print("FAILURES: " + ", ".join(failures))
        return 1
    print("M3b PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main())
