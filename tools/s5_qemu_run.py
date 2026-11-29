#!/usr/bin/env python3
"""Timed pvc03v run driver with QMP capture.

Launches the full official chain for a fixed wall time, then captures a
screendump (OSD plane scanout), optional guest memory windows, and the
private-UART/stderr artifacts, and quits the emulator cleanly.

Usage:
    tools/s5_qemu_run.py --tag base --seconds 30
    tools/s5_qemu_run.py --tag nores --seconds 60 \
        --env PVC03V_SKIP_RES_SVC=0 --pmem 0x8DC00000:0x400000:planeA.bin
"""
import argparse
import json
import os
import socket
import subprocess
import sys
import time

from luminol_test_support import assert_private_flash

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
QEMU = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")

BASE_ENV = {
    "PVC03V_BOOT": "loader1",
    "PVC03V_FLASH": os.path.join(ROOT, "output/qemu/flash_full.bin"),
    "PVC03V_TICKLE_11C": "1",
    "PVC03V_SKIP_MEDIA_INIT": "1",
    "PVC03V_SKIP_RES_SVC": "1",
    "PVC03V_SKIP_PARK": "1",
    "PVC03V_SKIP_CONSOLE": "1",
    "PVC03V_SKIP_SVC_WAIT": "1",
}


def qmp_connect(path):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(10)
    s.connect(path)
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

    read()  # greeting
    f.write(json.dumps({"execute": "qmp_capabilities"}).encode() + b"\n")
    read()

    def command(obj):
        f.write(json.dumps(obj).encode() + b"\n")
        return read()

    return s, f, command


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--tag", required=True, help="run tag for artifact names")
    ap.add_argument("--seconds", type=float, default=30.0)
    ap.add_argument("--env", action="append", default=[],
                    help="extra VAR=VAL overrides (repeatable)")
    ap.add_argument("--pmem", action="append", default=[],
                    help="saveaddr:hex,save:size:hex,out:name guest window")
    ap.add_argument("--no-screendump", action="store_true")
    ap.add_argument("--no-program-loader", action="store_true",
                    help="cold-boot program from NAND (PVC03V_NAND_BOOT=1) "
                         "instead of a host loader")
    ap.add_argument("--svc", metavar="PATH",
                    help="enable the pvc03v service protocol on Unix socket PATH")
    ap.add_argument("--program", default=None,
                    help="program image loaded at 0x86280000 (default: "
                         "output/decrypted/program.bin)")
    args = ap.parse_args()

    uart = "/tmp/s5_%s.uart" % args.tag
    err = "/tmp/s5_%s.err" % args.tag
    qmp = "/tmp/s5_%s.qmp" % args.tag
    png = "/tmp/s5_%s.png" % args.tag

    env = dict(BASE_ENV)
    if args.no_program_loader:
        env["PVC03V_NAND_BOOT"] = "1"
    if args.svc:
        env["PVC03V_SVC"] = "1"
    env.update({k: v for k, v in
                (item.split("=", 1) for item in args.env)})
    try:
        assert_private_flash(env)
    except RuntimeError as exc:
        print("REFUSING to start QEMU: %s" % exc, file=sys.stderr)
        return 2

    program = args.program or os.path.join(
        ROOT, "output/decrypted/program.bin")
    if not os.path.isabs(program):
        program = os.path.join(ROOT, program)
    cmd = [QEMU, "-M", "pvc03v", "-smp", "4",
           "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin")]
    if not args.no_program_loader:
        cmd += ["-device", "loader,file=%s,addr=0x86280000" % program]
    if args.svc:
        svc = os.path.abspath(args.svc)
        if os.path.exists(svc):
            os.unlink(svc)
        cmd += ["-chardev",
                "socket,id=pvc03v-svc,path=%s,server=on,wait=off" % svc]
    cmd += ["-display", "none",
            "-serial", "file:" + uart,
            "-monitor", "none",
            "-qmp", "unix:%s,server,nowait" % qmp]
    for p in [uart, err, png]:
        if os.path.exists(p):
            os.unlink(p)

    p = subprocess.Popen(cmd, env=env, stderr=open(err, "wb"),
                         stdout=subprocess.DEVNULL, cwd="/tmp")

    deadline = time.time() + 3.0
    while time.time() < deadline and not os.path.exists(qmp):
        if p.poll() is not None:
            print("EMULATOR EXITED EARLY rc=%s" % p.returncode)
            break
        time.sleep(0.05)

    result = {"tag": args.tag, "uart_bytes": None, "stderr_bytes": None,
              "pmem": []}
    try:
        s, f, command = qmp_connect(qmp)
        time.sleep(max(0.0, args.seconds - 3.0))
        if not args.no_screendump:
            ppm = png + ".ppm"
            r = command({"execute": "screendump",
                         "arguments": {"filename": ppm, "format": "ppm"}})
            result["screendump"] = "error" not in r
            time.sleep(0.2)
            try:
                from PIL import Image
                Image.open(ppm).save(png)
                os.unlink(ppm)
            except Exception as e:
                result["screendump_convert"] = repr(e)
        for spec in args.pmem:
            addr_s, size_s, out = spec.split(":", 2)
            addr = int(addr_s, 0)
            size = int(size_s, 0)
            r = command({"execute": "pmemsave",
                         "arguments": {"val": addr, "size": size,
                                       "filename": "/tmp/%s_%s" % (args.tag, out)}})
            result["pmem"].append(out)
        command({"execute": "quit"})
        f.close()
        s.close()
    except Exception as e:
        print("QMP_FAIL", repr(e))
        p.terminate()
    try:
        p.wait(timeout=15)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()

    for k, path in (("uart", uart), ("stderr", err)):
        if os.path.exists(path):
            result[k + "_bytes"] = os.path.getsize(path)
    result["rc"] = p.returncode
    print(json.dumps(result))
    return 0


if __name__ == "__main__":
    sys.exit(main())
