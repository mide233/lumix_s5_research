#!/usr/bin/env python3
"""End-to-end pvc03v NAND write/erase/persistence self-test.

Builds the bare-metal payload in tools/nand_selftest.S, runs it against a
*private copy* of the baseline flash image, then proves the modified image
survives a clean QEMU exit and reads back identically in a fresh process.

The real baseline (output/qemu/flash_full.bin) is never opened for writing;
its SHA-256 is checked before and after the run.

Usage:
    tools/nand_selftest.py
    tools/nand_selftest.py --work /tmp/nand_selftest --keep
"""
import argparse
import hashlib
import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import time

ROOT = "/work"
QEMU = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")
BASELINE = os.path.join(ROOT, "output/qemu/flash_full.bin")
SOURCE = os.path.join(ROOT, "tools/nand_selftest.S")

PAGE = 64000
PAGE_SIZE = 2112
BLOCK_PAGES = 64
QOFF = (0, 534, 1060, 1586)

R_MAGIC = 0x4E535430
R_ERASE_OK = 1
R_ERASE_FF = 2
R_PROG_OK = 4
R_READBACK = 8
R_ECC_ERR = 0x100


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def build_variant(work, suffix, defines):
    elf = os.path.join(work, "selftest_%s.elf" % suffix)
    raw = os.path.join(work, "selftest_%s.bin" % suffix)
    cmd = ["arm-none-eabi-gcc", "-mcpu=cortex-a7", "-marm", "-nostdlib"]
    cmd += ["-D%s" % d for d in defines]
    cmd += ["-Wl,-Ttext=0x80000000", "-Wl,-e,_start", "-o", elf, SOURCE]
    subprocess.run(cmd, check=True)
    subprocess.run(["arm-none-eabi-objcopy", "-O", "binary", elf, raw],
                   check=True)
    return raw


class QMP:
    def __init__(self, path):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(20)
        self.sock.connect(path)
        self.file = self.sock.makefile("rwb", buffering=0)
        self._read()
        self.command({"execute": "qmp_capabilities"})

    def _read(self):
        while True:
            line = self.file.readline()
            if not line:
                raise RuntimeError("QMP closed")
            try:
                obj = json.loads(line.decode(errors="replace"))
            except json.JSONDecodeError:
                continue
            if "event" in obj:
                continue
            return obj

    def command(self, obj):
        self.file.write(json.dumps(obj).encode() + b"\n")
        return self._read()

    def close(self):
        try:
            self.file.close()
        finally:
            self.sock.close()


def run_payload(work, name, payload, flash_in, allow_write, save_path=None,
                timeout=15.0, ecc=False):
    qmp_path = os.path.join(work, name + ".qmp")
    err_path = os.path.join(work, name + ".err")
    result_path = os.path.join(work, name + ".result")
    for path in (qmp_path, err_path, result_path):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass

    env = os.environ.copy()
    for key in ("PVC03V_BOOT", "PVC03V_FLASH", "PVC03V_FLASH_ALLOW_WRITE",
                "PVC03V_FLASH_SAVE", "PVC03V_NAND_TRACE",
                "PVC03V_NAND_ECC"):
        env.pop(key, None)
    env["PVC03V_FLASH"] = os.path.abspath(flash_in)
    if allow_write:
        env["PVC03V_FLASH_ALLOW_WRITE"] = "1"
    if save_path:
        env["PVC03V_FLASH_SAVE"] = os.path.abspath(save_path)
    if ecc:
        env["PVC03V_NAND_ECC"] = "1"

    cmd = [QEMU, "-M", "pvc03v", "-smp", "4", "-kernel", payload,
           "-display", "none", "-serial", "none", "-monitor", "none",
           "-qmp", "unix:%s,server,nowait" % qmp_path]
    stderr = open(err_path, "wb")
    proc = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=stderr,
                            cwd=work)
    try:
        deadline = time.time() + 5.0
        while time.time() < deadline and not os.path.exists(qmp_path):
            if proc.poll() is not None:
                raise RuntimeError("%s: QEMU exited rc=%s (see %s)" %
                                   (name, proc.returncode, err_path))
            time.sleep(0.02)
        if not os.path.exists(qmp_path):
            raise RuntimeError("%s: QMP socket did not appear" % name)

        qmp = QMP(qmp_path)
        try:
            deadline = time.time() + timeout
            result = None
            while time.time() < deadline:
                qmp.command({"execute": "pmemsave",
                             "arguments": {"val": 0x80080000, "size": 32,
                                           "filename": result_path}})
                try:
                    with open(result_path, "rb") as f:
                        data = f.read()
                    if len(data) == 32:
                        words = struct.unpack("<8I", data)
                        if (words[0] & 0xFFFF0000) == 0x4E530000:
                            result = words
                            break
                except FileNotFoundError:
                    pass
                time.sleep(0.05)
            if result is None:
                raise RuntimeError("%s: payload produced no result" % name)
            qmp.command({"execute": "quit"})
        finally:
            qmp.close()
        try:
            proc.wait(timeout=60)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait()
            raise RuntimeError("%s: QEMU did not exit after quit" % name)
        if proc.returncode != 0:
            raise RuntimeError("%s: QEMU rc=%s (see %s)" %
                               (name, proc.returncode, err_path))
        return result
    finally:
        stderr.close()
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def run_power_loss(work, name, payload, flash_in, save_path):
    """Run until the payload reports completion, then SIGKILL QEMU.

    A clean exit would persist the NAND image; a power loss must not.
    """
    qmp_path = os.path.join(work, name + ".qmp")
    err_path = os.path.join(work, name + ".err")
    result_path = os.path.join(work, name + ".result")
    for path in (qmp_path, err_path, result_path, save_path):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass

    env = os.environ.copy()
    for key in ("PVC03V_BOOT", "PVC03V_FLASH", "PVC03V_FLASH_ALLOW_WRITE",
                "PVC03V_FLASH_SAVE", "PVC03V_NAND_TRACE"):
        env.pop(key, None)
    env["PVC03V_FLASH"] = os.path.abspath(flash_in)
    env["PVC03V_FLASH_ALLOW_WRITE"] = "1"
    env["PVC03V_FLASH_SAVE"] = os.path.abspath(save_path)

    cmd = [QEMU, "-M", "pvc03v", "-smp", "4", "-kernel", payload,
           "-display", "none", "-serial", "none", "-monitor", "none",
           "-qmp", "unix:%s,server,nowait" % qmp_path]
    stderr = open(err_path, "wb")
    proc = subprocess.Popen(cmd, env=env, stdin=subprocess.DEVNULL,
                            stdout=subprocess.DEVNULL, stderr=stderr,
                            cwd=work)
    try:
        deadline = time.time() + 5.0
        while time.time() < deadline and not os.path.exists(qmp_path):
            if proc.poll() is not None:
                raise RuntimeError("%s: QEMU exited rc=%s (see %s)" %
                                   (name, proc.returncode, err_path))
            time.sleep(0.02)
        qmp = QMP(qmp_path)
        try:
            deadline = time.time() + 15.0
            seen = False
            while time.time() < deadline:
                qmp.command({"execute": "pmemsave",
                             "arguments": {"val": 0x80080000, "size": 32,
                                           "filename": result_path}})
                try:
                    with open(result_path, "rb") as f:
                        data = f.read()
                    if len(data) == 32:
                        words = struct.unpack("<8I", data)
                        if (words[0] & 0xFFFF0000) == 0x4E530000:
                            seen = True
                            break
                except FileNotFoundError:
                    pass
                time.sleep(0.05)
            expect(seen, "power-loss payload produced no result")
        finally:
            qmp.close()
        proc.kill()
        proc.wait()
        expect(not os.path.exists(save_path),
               "power loss unexpectedly persisted the NAND image")
    finally:
        stderr.close()
        if proc.poll() is None:
            proc.kill()
            proc.wait()


def expect(cond, message):
    if not cond:
        raise AssertionError(message)


def verify_packed_page(flash, page_index):
    with open(flash, "rb") as f:
        f.seek(page_index * PAGE_SIZE)
        page = f.read(PAGE_SIZE)
    expect(len(page) == PAGE_SIZE, "short read from saved flash")
    pattern = bytes((0x41 + 13 * i) & 0xFF for i in range(PAGE_SIZE))
    expected = bytearray(b"\xff" * PAGE_SIZE)
    for q in range(4):
        src = q * 520
        dst = QOFF[q]
        expected[dst:dst + 520] = pattern[src:src + 520]
    expect(page == bytes(expected),
           "saved page does not match the packed program stream")


def verify_bad_block_preserved(flash):
    start = PAGE * PAGE_SIZE
    with open(flash, "rb") as f:
        f.seek(start)
        page = f.read(PAGE_SIZE)
    expect(len(page) == PAGE_SIZE, "short read of bad-block test page")
    expect(page[512] == 0x00, "factory bad-block marker was cleared by erase")
    expect(all(b == 0xFF for i, b in enumerate(page) if i != 512),
           "erase did not clear the bad-block test page")


def verify_erased_block(flash, programmed):
    start = PAGE * PAGE_SIZE
    end = start + BLOCK_PAGES * PAGE_SIZE
    with open(flash, "rb") as f:
        f.seek(start)
        block = f.read(end - start)
    expect(len(block) == end - start, "short read of test block")
    page = block[:PAGE_SIZE]
    after = block[PAGE_SIZE:]
    expect(all(b == 0xFF for b in after),
           "pages after the programmed test page were not erased")
    if not programmed:
        expect(all(b == 0xFF for b in page),
               "erase-only test page was not fully erased")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--work", default="/tmp/nand_selftest")
    ap.add_argument("--keep", action="store_true",
                    help="keep flash copies and build artifacts")
    args = ap.parse_args()

    os.makedirs(args.work, exist_ok=True)
    baseline_hash = sha256(BASELINE)
    print("baseline sha256:", baseline_hash)

    flash0 = os.path.join(args.work, "flash0.bin")
    flash1 = os.path.join(args.work, "flash1.bin")
    for path in (flash0, flash1):
        try:
            os.unlink(path)
        except FileNotFoundError:
            pass
    print("copying baseline to", flash0)
    shutil.copyfile(BASELINE, flash0)

    erase_bin = build_variant(args.work, "erase", ["ERASE_ONLY"])
    bad_bin = build_variant(args.work, "badblock",
                            ["ERASE_ONLY", "IGNORE_BAD_MARKER"])
    full_bin = build_variant(args.work, "full", [])
    verify_bin = build_variant(args.work, "verify", ["VERIFY_ONLY"])

    print("== bad-block marker survives erase ==")
    flash_bad_in = os.path.join(args.work, "flash_bad_in.bin")
    flash_bad_out = os.path.join(args.work, "flash_bad_out.bin")
    shutil.copyfile(BASELINE, flash_bad_in)
    with open(flash_bad_in, "r+b") as f:
        f.seek(PAGE * PAGE_SIZE + 512)
        f.write(b"\x00")
    words = run_payload(args.work, "badblock", bad_bin, flash_bad_in, True,
                        flash_bad_out)
    print("  result:", [hex(w) for w in words])
    expect(words[0] == (R_MAGIC | R_ERASE_OK | R_ERASE_FF),
           "bad-block erase flags were not 0x%x" %
           (R_MAGIC | R_ERASE_OK | R_ERASE_FF))
    expect(words[3] == 0 and words[4] == 0xFFFFFFFF,
           "bad-block erase verification reported mismatches")
    verify_bad_block_preserved(flash_bad_out)
    for path in (flash_bad_in, flash_bad_out):
        os.unlink(path)

    print("== erase-only ==")
    words = run_payload(args.work, "erase", erase_bin, flash0, True, flash1)
    print("  result:", [hex(w) for w in words])
    expect(words[0] == (R_MAGIC | R_ERASE_OK | R_ERASE_FF),
           "erase-only flags were not 0x%x" %
           (R_MAGIC | R_ERASE_OK | R_ERASE_FF))
    expect(words[3] == 0 and words[4] == 0xFFFFFFFF,
           "erase verification reported mismatches")
    verify_erased_block(flash1, programmed=False)
    expect(sha256(flash1) != baseline_hash, "saved flash was not modified")

    print("== power loss does not persist ==")
    run_power_loss(args.work, "powerloss", erase_bin, flash0,
                   os.path.join(args.work, "flash_powerloss.bin"))
    print("  no save file created")

    print("== program + readback ==")
    os.unlink(flash1)
    words = run_payload(args.work, "full", full_bin, flash0, True, flash1)
    print("  result:", [hex(w) for w in words])
    expect(words[0] == (R_MAGIC | 0xF), "full selftest flags were not 0xF")
    expect((words[1] & 1) == 0 and (words[2] & 1) == 0,
           "controller reported an erase/program failure")
    expect(words[5] == 0 and words[6] == 0xFFFFFFFF,
           "readback comparison reported mismatches")
    verify_packed_page(flash1, PAGE)
    verify_erased_block(flash1, programmed=True)

    print("== cold-process persistence ==")
    words = run_payload(args.work, "verify", verify_bin, flash1, False)
    print("  result:", [hex(w) for w in words])
    expect(words[0] == (R_MAGIC | R_ERASE_OK | R_READBACK),
           "persistence run flags were not 0x%x" %
           (R_MAGIC | R_ERASE_OK | R_READBACK))
    expect((words[1] & 1) == 0 and (words[2] & 2) == 0,
           "persistence run unexpectedly reported an erase/ECC failure")
    expect(words[5] == 0 and words[6] == 0xFFFFFFFF,
           "persistence readback comparison reported mismatches")

    print("== ECC uncorrectable detection ==")
    flash_ecc = os.path.join(args.work, "flash_ecc.bin")
    words = run_payload(args.work, "ecc_write", full_bin, flash0, True,
                        flash_ecc, ecc=True)
    expect(words[0] == (R_MAGIC | 0xF),
           "ECC-enabled full selftest failed")
    with open(flash_ecc, "r+b") as f:
        f.seek(PAGE * PAGE_SIZE + 100)
        old = f.read(1)
        f.seek(PAGE * PAGE_SIZE + 100)
        f.write(bytes([old[0] ^ 0xFF]))
    words = run_payload(args.work, "ecc_read", verify_bin, flash_ecc, False,
                        ecc=True)
    print("  result:", [hex(w) for w in words])
    expect(words[2] & 2, "corrupted page did not flag an ECC error")
    expect(words[0] & R_ECC_ERR, "ECC error bit was not published in flags")
    os.unlink(flash_ecc)

    expect(sha256(BASELINE) == baseline_hash,
           "baseline flash image changed during the test")
    print("baseline unchanged:", baseline_hash)
    print("PASS")

    if not args.keep:
        for path in (flash0, flash1):
            try:
                os.unlink(path)
            except FileNotFoundError:
                pass
    return 0


if __name__ == "__main__":
    try:
        sys.exit(main())
    except AssertionError as exc:
        print("FAIL:", exc, file=sys.stderr)
        sys.exit(1)
