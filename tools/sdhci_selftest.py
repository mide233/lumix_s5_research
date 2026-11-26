#!/usr/bin/env python3
"""Build and run the bare-metal SDHCI/card smoke test.

The payload initializes the card through CMD0/CMD8/ACMD41/CMD2/CMD3/CMD7/
CMD16, reads LBA 0 through CMD17, and publishes the result block at
0x80080000.  A 128 MiB FAT32 image containing MC801.upd is attached as
the first SD card.
"""
import os
import struct
import subprocess
import sys
import time

ROOT = "/work"
QEMU = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")
WORK = "/tmp/m1c"
RESULT = 0x80080000
MAGIC = 0x53444000


class QMP:
    def __init__(self, path):
        import socket

        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(10)
        self.sock.connect(path)
        self.f = self.sock.makefile("rwb", buffering=0)
        self._read()
        self.command({"execute": "qmp_capabilities"})

    def _read(self):
        import json

        while True:
            line = self.f.readline()
            if not line:
                raise RuntimeError("QMP closed")
            try:
                obj = json.loads(line.decode(errors="replace"))
            except json.JSONDecodeError:
                continue
            if "event" not in obj:
                return obj

    def command(self, obj):
        import json

        self.f.write(json.dumps(obj).encode() + b"\n")
        return self._read()

    def close(self):
        self.sock.close()


def build():
    os.makedirs(WORK, exist_ok=True)
    elf = os.path.join(WORK, "sdhci_selftest.elf")
    raw = os.path.join(WORK, "sdhci_selftest.bin")
    subprocess.run([
        "arm-none-eabi-gcc", "-mcpu=cortex-a7", "-marm", "-nostdlib",
        "-Wl,-Ttext=0x80000000", "-Wl,-e,_start", "-o", elf,
        os.path.join(ROOT, "tools/sdhci_selftest.S")], check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, raw],
                   check=True)
    subprocess.run([
        sys.executable, os.path.join(ROOT, "tools/mk_sd_fat32.py"),
        "--out", os.path.join(WORK, "sd.img")], check=True)
    return raw, os.path.join(WORK, "sd.img")


def main():
    raw, image = build()
    qmp_path = os.path.join(WORK, "run.qmp")
    err_path = os.path.join(WORK, "run.err")
    result_path = os.path.join(WORK, "result.bin")
    for p in (qmp_path, err_path, result_path):
        try:
            os.unlink(p)
        except FileNotFoundError:
            pass
    env = os.environ.copy()
    for key in ("PVC03V_BOOT", "PVC03V_FLASH", "PVC03V_FLASH_ALLOW_WRITE",
                "PVC03V_FLASH_SAVE", "PVC03V_NAND_TRACE",
                "PVC03V_NAND_ECC", "PVC03V_NAND_EXTEND"):
        env.pop(key, None)
    env["PVC03V_SDHCI"] = "1"
    cmd = [QEMU, "-M", "pvc03v", "-smp", "4", "-kernel", raw,
           "-drive", "if=sd,index=0,format=raw,file=" + image,
           "-display", "none", "-serial", "none", "-monitor", "none",
           "-trace", "enable=sdhci_send_command",
           "-D", os.path.join(WORK, "sd_trace.log"),
           "-qmp", "unix:%s,server,nowait" % qmp_path]
    stderr = open(err_path, "wb")
    proc = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=stderr,
                            cwd=WORK)
    words = None
    try:
        deadline = time.time() + 5
        while time.time() < deadline and not os.path.exists(qmp_path):
            if proc.poll() is not None:
                raise RuntimeError("QEMU exited rc=%s" % proc.returncode)
            time.sleep(0.02)
        qmp = QMP(qmp_path)
        try:
            deadline = time.time() + 20
            while time.time() < deadline:
                qmp.command({"execute": "pmemsave",
                             "arguments": {"val": RESULT, "size": 32,
                                           "filename": result_path}})
                try:
                    data = open(result_path, "rb").read()
                except FileNotFoundError:
                    data = b""
                if len(data) == 32:
                    words = struct.unpack("<8I", data)
                    if (words[0] & 0xFFFFF000) == MAGIC:
                        break
                time.sleep(0.05)
            qmp.command({"execute": "quit"})
        finally:
            qmp.close()
        proc.wait(timeout=30)
    finally:
        stderr.close()
        if proc.poll() is None:
            proc.kill()
            proc.wait()
    if words is None or (words[0] & 0xFFFFF000) != MAGIC:
        print("no result; see", err_path)
        return 1
    print("magic=0x%08x flags=0x%03x" % (words[0], words[0] & 0xff))
    print("caps=0x%08x present=0x%08x" % (words[1], words[2]))
    print("cmd8=0x%08x acmd41=0x%08x rca=0x%08x" %
          (words[3], words[4], words[5]))
    print("cmd17=0x%08x sector0=0x%08x" % (words[6], words[7]))
    names = ["CAP", "CARD", "CMD0", "CMD8", "ACMD41", "CMD2", "CMD3",
             "CMD7", "CMD16", "CMD17", "SIG"]
    print("ok:", " ".join(n for i, n in enumerate(names)
                          if words[0] & (1 << i)))
    print("missing:", " ".join(n for i, n in enumerate(names)
                               if not words[0] & (1 << i)))
    return 0 if (words[0] & 0x7ff) == 0x7ff else 1


if __name__ == "__main__":
    sys.exit(main())
