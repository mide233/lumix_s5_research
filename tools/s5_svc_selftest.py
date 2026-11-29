#!/usr/bin/env python3
"""End-to-end acceptance for the pvc03v out-of-band service channel (M2).

Starts the official boot chain, waits until the guest UI/program image is
alive, then drives the existing service tools through the QEMU Unix-socket
backend:

    s5_status.py          (0x5C 1 KiB reads)
    s5_load_program.py    (0x9C halfword writes + 0x5C readback)

The test writes a 16-byte payload at 0x86370000 and patches/restores the
focus hook, exactly as the camera tools do.  Nothing is written to the
host flash image.
"""
import hashlib
import json
import os
import socket
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402

SOCK = "/tmp/s5_m2.svc"
QMP = "/tmp/s5_m2.qmp"
UART = "/tmp/s5_m2.uart"
ERR = "/tmp/s5_m2.err"
FLASH = os.path.join(ROOT, "output/qemu/flash_full.bin")


def sha256(path):
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def wait_socket(path, proc, timeout):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError("QEMU exited early rc=%s" % proc.returncode)
        if os.path.exists(path):
            return
        time.sleep(0.1)
    raise RuntimeError("service socket did not appear")


def qmp_quit(path):
    try:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(3)
        s.connect(path)
        f = s.makefile("rwb", buffering=0)
        f.readline()
        f.write(json.dumps({"execute": "qmp_capabilities"}).encode() + b"\n")
        f.readline()
        f.write(json.dumps({"execute": "quit"}).encode() + b"\n")
        time.sleep(0.2)
        s.close()
    except OSError:
        pass


def run_tool(env, *args):
    p = subprocess.run([sys.executable] + list(args), cwd=ROOT, env=env,
                       stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       timeout=60)
    return p.returncode, p.stdout.decode("utf-8", "replace")


def main():
    for path in (SOCK, QMP, UART, ERR):
        if os.path.exists(path):
            os.unlink(path)
    before = sha256(FLASH)
    env = dict(BASE_ENV)
    env["PVC03V_SVC"] = "1"
    cmd = [QEMU, "-M", "pvc03v", "-smp", "4",
           "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
           "-device", "loader,file=%s,addr=0x86280000" %
           os.path.join(ROOT, "output/decrypted/program.bin"),
           "-chardev", "socket,id=pvc03v-svc,path=%s,server=on,wait=off" % SOCK,
           "-display", "none", "-serial", "file:" + UART,
           "-monitor", "none", "-qmp", "unix:%s,server,nowait" % QMP]
    p = subprocess.Popen(cmd, env=env, stderr=open(ERR, "wb"),
                         stdout=subprocess.DEVNULL, cwd="/tmp")
    result = {"ok": False}
    try:
        wait_socket(SOCK, p, 10)
        tool_env = dict(os.environ)
        tool_env["S5_SVC_BACKEND"] = "qemu"
        tool_env["S5_QEMU_SVC"] = SOCK

        # Wait until the program image is live (body version becomes nonzero).
        from s5svc_qemu import Service, read_bytes
        version = 0
        deadline = time.time() + 30
        while time.time() < deadline:
            if p.poll() is not None:
                raise RuntimeError("QEMU exited before boot rc=%s" %
                                   p.returncode)
            try:
                with Service(path=SOCK, connect_timeout=1) as svc:
                    version = int.from_bytes(read_bytes(svc, 0x863B0000, 2),
                                             "little")
                if version:
                    break
            except (OSError, RuntimeError):
                pass
            time.sleep(0.5)
        if not version:
            raise RuntimeError("guest body version never became readable")

        status_rc, status_out = run_tool(
            tool_env, os.path.join(ROOT, "tools/s5_status.py"))
        payload = os.path.join(tempfile.mkdtemp(prefix="s5_m2_"), "tiny.bin")
        with open(payload, "wb") as f:
            f.write(b"\x00" * 16)
        push_rc, push_out = run_tool(
            tool_env, os.path.join(ROOT, "tools/s5_load_program.py"),
            "push", payload)
        verify_rc, verify_out = run_tool(
            tool_env, os.path.join(ROOT, "tools/s5_load_program.py"),
            "verify", payload)
        restore_rc, restore_out = run_tool(
            tool_env, os.path.join(ROOT, "tools/s5_load_program.py"),
            "restore")

        ok = (
            status_rc == 0 and "body version : 0x0290" in status_out and
            "hook bytes" in status_out and
            push_rc == 0 and '"ok": true' in push_out and
            verify_rc == 0 and '"ok": true' in verify_out and
            restore_rc == 0 and '"ok": true' in restore_out
        )
        result = {
            "ok": ok,
            "version": "0x%04X" % version,
            "status_rc": status_rc,
            "push_rc": push_rc,
            "verify_rc": verify_rc,
            "restore_rc": restore_rc,
            "status": status_out.splitlines()[:4],
            "push": push_out.strip(),
            "verify": verify_out.strip(),
            "restore": restore_out.strip(),
        }
    finally:
        qmp_quit(QMP)
        try:
            p.wait(timeout=15)
        except subprocess.TimeoutExpired:
            p.kill()
            p.wait()
        after = sha256(FLASH)
        result["baseline_unchanged"] = before == after
        result["qemu_rc"] = p.returncode
        result["ok"] = bool(result.get("ok")) and before == after and \
            p.returncode == 0
    print(json.dumps(result, indent=2, ensure_ascii=False))
    return 0 if result["ok"] else 1


if __name__ == "__main__":
    sys.exit(main())
