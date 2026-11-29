#!/usr/bin/env python3
"""Shared harness, protocol, and forensics library for Luminol QEMU testing.

Single source of truth imported by:
  - ``tools/luminol_test_doctor.py`` (static preflight gate)
  - ``tools/luminol_test_runner.py`` (suite orchestration & failure bundles)
  - ``tools/luminol_minimal_repro.py`` (fast hypothesis probes)
  - ``tools/luminol_*_qemu_test.py`` (canonical QEMU suites)

Design rules:
  - Python stdlib only at import time (Pillow is imported lazily for PNG ops).
  - Forensics helpers never raise so evidence collection never masks a failure.
  - All shared constants, instruction anchors, and QMP/SVC/GDB ports live here.
"""
from __future__ import annotations

import hashlib
import json
import os
import shutil
import socket
import struct
import subprocess
import tempfile
import time
import zlib

# ---------------------------------------------------------------------------
# Workspace paths & firmware/ABI constants (single source of truth)
# ---------------------------------------------------------------------------
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

QEMU_BIN = os.path.join(ROOT, "tools_re/qemu-build/qemu-system-arm")
LOADER1 = os.path.join(ROOT, "output/decrypted/loader1.bin")
PROGRAM_STOCK = os.path.join(ROOT, "output/decrypted/program.bin")
PROGRAM_LUM = os.path.join(ROOT, "output/luminol/program_v20_luminol.bin")
POSTBOOT1 = os.path.join(ROOT, "output/decrypted/postboot1.bin")
LUMINOL_BIN = os.path.join(ROOT, "output/luminol/LUMINOL.BIN")
MOD_ELF = os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf")
MOD_HELLO_BIN = os.path.join(ROOT, "output/luminol/mod_hello.bin")
MOD_HELLO_ELF = os.path.join(ROOT, "output/luminol/mod_hello.elf")
BASELINE_FLASH = os.path.join(ROOT, "output/qemu/flash_full.bin")
PVC03V_SRC = os.path.join(ROOT, "qemu/pvc03v.c")
PVC03V_VENDORED = os.path.join(ROOT, "tools_re/qemu-8.2.2/hw/arm/pvc03v.c")

BSS_LIMIT = 0x06380000          # Official runtime overlay red line
SCRATCH_START = 0x8F000000      # Official 8 MiB audio/scratch pool
SCRATCH_END = 0x8F800000
WIN0 = (0x06371000, 0x063B0000)
WIN1 = (0x0F000000, 0x0F1F0000)

EEP_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
EEP_B_PA = 0x862DA000
EEP_B_SENTINEL_PA = 0x862DA1FE
DIAG_PA = 0x8F300000
BODY_VER_PA = 0x863B0000
EXPECT_BODY_VER = 0x0200
STUB_RUN_MEM = 0x06351005       # Thumb entry of luminol_run_mem_impl()

PROGRAM_BASE = 0x06280000
POSTBOOT1_BASE = 0x07267000

# Stock V2.90 instruction anchors (used by doctor + failure bundles).
PROGRAM_ANCHORS = (
    ("version-1", 0x063181E2, "90029002"),
    ("version-2", 0x063B0000, "90029002"),
    ("mount-hook-1", 0x0646F8DC, "64f16dfb"),
    ("mount-hook-2", 0x0646FE98, "64f18ff8"),
    ("plan-b", 0x068C70A4, "99f86800"),
    ("menu-enter", 0x068A35A6, "70b50e46"),
    ("lut-cdu", 0x068243C0, "2de9f043"),
    ("lut-play", 0x066AE770, "13d0"),
)
POSTBOOT1_ANCHORS = (
    ("page-compose-0", 0x072895F8, "fff76efd"),
    ("page-compose-1", 0x0728962E, "fff753fd"),
    ("menu-swap-bl", 0x0728A3B8, "05f0d7ff"),
    ("egl-swap-0", 0x07290378, "33f6afd4"),
    ("egl-swap-1", 0x07299282, "2af62ad5"),
    ("egl-swap-2", 0x072994D4, "2af601d4"),
)
HOOK_READS = (
    (0x068243C0, 4, "lut_cdu_hook"),
    (0x066AE770, 2, "lut_playback_fix"),
    (0x068A35A6, 10, "menu_enter_hook"),
    (0x0646F8DC, 4, "stub_mount_hook_1"),
    (0x0646FE98, 4, "stub_mount_hook_2"),
)

# Central QMP/SVC/GDB port map (doctor asserts uniqueness across entries).
BOOT_WAIT_S = 90.0   # cold boot to 960x640 UI; generous but bounded (slow CI / after long suites)

PORT_MAP = {
    "phase2": {
        "qmp": "/tmp/s5_lum_c.qmp",
        "svc": "/tmp/s5_lum_c.svc",
        "gdb": 12345,
    },
    "menu": {
        "qmp": "/tmp/s5_lmn_menu.qmp",
        "svc": "/tmp/s5_lmn_menu.svc",
        "gdb": 12369,
    },
    "phase5": {
        "qmp": "/tmp/s5_p5.qmp",
        "svc": "/tmp/s5_p5.svc",
        "gdb": 12379,
    },
    "phase6": {
        "qmp": "/tmp/p6_lut_verify/qmp.sock",
        "svc": "/tmp/p6_lut_verify/svc.sock",
        "gdb": 12381,
    },
    "wallpaper": {
        "qmp": "/tmp/luminol_wallpaper_test/qmp.sock",
        "svc": "/tmp/luminol_wallpaper_test/svc.sock",
        "gdb": 12391,
    },
    "commit-lite": {
        "qmp": "/tmp/luminol_commit_lite_test/cl.qmp",
        "svc": "/tmp/luminol_commit_lite_test/cl.svc",
        "gdb": 12393,
    },
    "minimal-p6": {
        "qmp": "<run-dir>/qmp.sock",
        "svc": "<run-dir>/svc.sock",
        "gdb": 12397,
    },
    "minimal-p5": {
        "qmp": "<run-dir>/qmp.sock",
        "svc": "<run-dir>/svc.sock",
        "gdb": 12398,
    },
    "s5_qemu_run": {
        "qmp": "/tmp/s5_<tag>.qmp",
        "svc": "/tmp/s5_<tag>.svc (with --svc)",
        "gdb": None,
    },
    "s5_svc_selftest": {
        "qmp": "/tmp/s5_m2.qmp",
        "svc": "/tmp/s5_m2.svc",
        "gdb": None,
    },
    "run_gdb": {
        "qmp": "/tmp/s5_gdbx.qmp",
        "svc": None,
        "gdb": 1234,
    },
}


# ---------------------------------------------------------------------------
# Safety guards & basic utilities
# ---------------------------------------------------------------------------
def _truthy(value) -> bool:
    return str(value).strip().lower() in ("1", "true", "yes", "on")


def assert_private_flash(env_or_path=None) -> None:
    """Refuse writable QEMU runs against the shared baseline flash image."""
    if env_or_path is None or hasattr(env_or_path, "get"):
        env = os.environ if env_or_path is None else env_or_path
        target = env.get("PVC03V_FLASH")
        allow = env.get("PVC03V_FLASH_ALLOW_WRITE")
    else:
        target = os.fspath(env_or_path)
        allow = os.environ.get("PVC03V_FLASH_ALLOW_WRITE")
    if not _truthy(allow):
        return
    baseline = os.path.realpath(BASELINE_FLASH)
    resolved = (os.path.realpath(os.path.expanduser(os.fspath(target)))
                if target else baseline)
    if resolved == baseline:
        raise RuntimeError(
            "refusing PVC03V_FLASH_ALLOW_WRITE=1 against shared baseline %s; "
            "use prepare_private_flash() under /tmp" % BASELINE_FLASH
        )


def prepare_private_flash(dest: str, source: str | None = None) -> str:
    """Atomically create a fresh private flash copy under /tmp (never stale)."""
    if source is None:
        source = BASELINE_FLASH
    dest = os.path.abspath(dest)
    assert_private_flash(dest)
    if not dest.startswith("/tmp/"):
        raise ValueError(f"private flash must live under /tmp: {dest}")
    if not os.path.isfile(source):
        raise FileNotFoundError(source)
    os.makedirs(os.path.dirname(dest), exist_ok=True)
    tmp = dest + ".tmp"
    try:
        os.unlink(tmp)
    except FileNotFoundError:
        pass
    shutil.copyfile(source, tmp)
    os.replace(tmp, dest)
    print(f"[flash] fresh private copy {dest} <- {source} ({os.path.getsize(dest)} B)",
          flush=True)
    return dest


def assert_port_free(port: int, host: str = "127.0.0.1") -> None:
    """Raise RuntimeError if TCP port is already bound by another process."""
    s = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    try:
        s.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
        s.bind((host, port))
    except OSError as exc:
        raise RuntimeError(f"TCP port {host}:{port} is already in use: {exc}") from exc
    finally:
        s.close()


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def phys(va: int) -> int:
    return (va & 0x7FFFFFFF) | 0x80000000


def elf_symbols(elf: str) -> dict[str, int]:
    """Best-effort ``{name: value}`` symbol map from arm-none-eabi-nm/nm."""
    for tool in ("arm-none-eabi-nm", "nm"):
        path = shutil.which(tool)
        if not path:
            continue
        try:
            p = subprocess.run([path, elf], capture_output=True, text=True,
                               timeout=30, errors="replace")
        except (OSError, subprocess.TimeoutExpired):
            continue
        if p.returncode != 0:
            continue
        syms: dict[str, int] = {}
        for line in p.stdout.splitlines():
            parts = line.split()
            if len(parts) >= 3:
                try:
                    syms[parts[2]] = int(parts[0], 16)
                except ValueError:
                    pass
        if syms:
            return syms
    return {}


def sym_value(symbols, name: str):
    if not symbols or name not in symbols:
        return None
    v = symbols[name]
    return v[0] if isinstance(v, tuple) else v


def encode_thumb2_bl(src_va: int, dst_va: int) -> bytes:
    """Encode 4-byte Thumb-2 BL (T1, second halfword base 0xD000)."""
    rel = (dst_va & ~1) - (src_va + 4)
    s = (rel >> 24) & 1
    i1 = (rel >> 23) & 1
    i2 = (rel >> 22) & 1
    j1 = ((~i1) ^ s) & 1
    j2 = ((~i2) ^ s) & 1
    hw1 = 0xF000 | (s << 10) | ((rel >> 12) & 0x3FF)
    hw2 = 0xD000 | (j1 << 13) | (j2 << 11) | ((rel >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


def encode_thumb2_bw(src_va: int, dst_va: int) -> bytes:
    """Encode 4-byte Thumb-2 B.W (T4, second halfword base 0x9000)."""
    rel = (dst_va & ~1) - (src_va + 4)
    s = (rel >> 24) & 1
    i1 = (rel >> 23) & 1
    i2 = (rel >> 22) & 1
    j1 = ((~i1) ^ s) & 1
    j2 = ((~i2) ^ s) & 1
    hw1 = 0xF000 | (s << 10) | ((rel >> 12) & 0x3FF)
    hw2 = 0x9000 | (j1 << 13) | (j2 << 11) | ((rel >> 1) & 0x7FF)
    return struct.pack("<HH", hw1, hw2)


# ---------------------------------------------------------------------------
# Guest SVC, QMP, and unified GDB trampoline helpers
# ---------------------------------------------------------------------------
def _read(svc, pa: int, n: int) -> bytes:
    from s5svc_qemu import read_bytes
    return read_bytes(svc, pa, n)


def read_u16(svc, va: int) -> int:
    return struct.unpack("<H", _read(svc, phys(va), 2))[0]


def read_u32(svc, va: int) -> int:
    return struct.unpack("<I", _read(svc, phys(va), 4))[0]


def read_diag(svc) -> dict:
    """Read and decode the 96-byte uncached luminol_diag_t at 0x8F300000."""
    raw = _read(svc, DIAG_PA, 96)
    fields = struct.unpack_from("<8I", raw, 0)
    res = list(struct.unpack_from("<8I", raw, 32))
    name = raw[64:96].split(b"\x00", 1)[0].decode("ascii", errors="replace")
    return {
        "status": fields[0],
        "detail": fields[1],
        "mod_rc": fields[2],
        "load_addr": fields[3],
        "payload_size": fields[4],
        "drive": fields[5],
        "body_ver": fields[6],
        "boot_count": fields[7],
        "reserved": res,
        "mod_name": name,
    }


def decode_lmcf(raw64: bytes) -> dict:
    """Decode a 64-byte v1 LMCF configuration record."""
    if len(raw64) < 64:
        raise ValueError(f"LMCF record too short: {len(raw64)} B")
    magic, ver, size, saves, crc = struct.unpack_from("<IHHII", raw64, 0)
    mute, theme, badge, pmode, demo = struct.unpack_from("<5B", raw64, 16)
    bg_en, bg_op, bg_mode, sfx_en, spec_en = struct.unpack_from("<5B", raw64, 21)
    sfx_mask = struct.unpack_from("<I", raw64, 28)[0]
    lut_en, lut_mode, lut_fix = struct.unpack_from("<3B", raw64, 32)
    calc = zlib.crc32(raw64[16:64]) & 0xFFFFFFFF
    return {
        "magic": magic, "version": ver, "size": size, "save_count": saves,
        "crc": crc, "calc": calc, "crc_ok": crc == calc,
        "focus_beep_mute": mute, "menu_theme": theme, "boot_diag_badge": badge,
        "persist_mode": pmode, "demo_flag": demo,
        "menu_bg_enable": bg_en, "menu_bg_opacity": bg_op, "menu_bg_mode": bg_mode,
        "sfx_enable": sfx_en, "spec_unlock_enable": spec_en, "sfx_slot_mask": sfx_mask,
        "lut_enable": lut_en, "lut_mode": lut_mode, "lut_playback_fix": lut_fix,
    }


def qmp_connect(sock_path: str, timeout: float = 15.0):
    """Connect to QEMU QMP Unix socket and return ``(socket, cmd_fn)``."""
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(timeout)
    deadline = time.monotonic() + timeout
    while True:
        try:
            s.connect(sock_path)
            break
        except OSError:
            if time.monotonic() >= deadline:
                s.close()
                raise
            time.sleep(0.15)
    f = s.makefile("rwb", buffering=0)

    def recv_json():
        while True:
            line = f.readline()
            if not line:
                raise EOFError("QMP closed")
            obj = json.loads(line.decode("utf-8"))
            if "event" not in obj:
                return obj

    recv_json()  # QMP greeting
    f.write(b'{"execute":"qmp_capabilities"}\n')
    recv_json()

    def cmd(payload: dict):
        f.write((json.dumps(payload) + "\n").encode("utf-8"))
        return recv_json()

    return s, cmd


def send_key(qmp_cmd, key: str, hold_ms: int = 350, wait_s: float = 0.7) -> None:
    """Press and release a QMP key code with hold and settle delays."""
    qmp_cmd({
        "execute": "input-send-event",
        "arguments": {
            "events": [{"type": "key", "data": {"down": True, "key": {"type": "qcode", "data": key}}}]
        },
    })
    time.sleep(hold_ms / 1000.0)
    qmp_cmd({
        "execute": "input-send-event",
        "arguments": {
            "events": [{"type": "key", "data": {"down": False, "key": {"type": "qcode", "data": key}}}]
        },
    })
    if wait_s > 0:
        time.sleep(wait_s)


def screendump_png(qmp_cmd, png_path: str, quiet: bool = False) -> str:
    """Capture QMP screendump as PNG at ``png_path``."""
    from PIL import Image
    os.makedirs(os.path.dirname(os.path.abspath(png_path)), exist_ok=True)
    ppm = png_path + ".ppm"
    qmp_cmd({"execute": "screendump", "arguments": {"filename": ppm}})
    with Image.open(ppm) as im:
        im.save(png_path)
    if os.path.exists(ppm):
        os.unlink(ppm)
    if not quiet:
        print(f"  [shot] {png_path}", flush=True)
    return png_path


def _is_accent_cyan(rgb: tuple[int, int, int]) -> bool:
    r, g, b = rgb
    return r < 100 and g > 150 and b > 200


def hub_current_row(qmp_cmd, probe_ppm: str, nrows: int = 8) -> int | None:
    """Return active row index (0..nrows-1) on Luminol Hub, or None if not on Hub."""
    from PIL import Image
    os.makedirs(os.path.dirname(os.path.abspath(probe_ppm)), exist_ok=True)
    qmp_cmd({"execute": "screendump", "arguments": {"filename": probe_ppm}})
    try:
        with Image.open(probe_ppm) as raw:
            im = raw.convert("RGB")
            if im.size != (960, 640):
                return None
            # Hub left sidebar cyan tab indicator (x=0..5, y=108..179)
            if not _is_accent_cyan(im.getpixel((2, 140))):
                return None
            for i in range(nrows):
                if _is_accent_cyan(im.getpixel((119, 122 + i * 55 + 23))):
                    return i
            return None
    finally:
        if os.path.exists(probe_ppm):
            os.unlink(probe_ppm)


def hub_select_row(qmp_cmd, target_row: int, probe_ppm: str, *,
                   nrows: int = 8, hold_ms: int = 360, wait_s: float = 0.85,
                   max_steps: int = 16) -> int:
    """Move Luminol Hub cursor to ``target_row`` with pixel-verified feedback."""
    cur = None
    for _ in range(5):
        cur = hub_current_row(qmp_cmd, probe_ppm, nrows=nrows)
        if cur is not None:
            break
        time.sleep(0.5)
    if cur is None:
        raise RuntimeError(f"Not on Luminol Hub screen when selecting row {target_row}")
    for _ in range(max_steps):
        if cur == target_row:
            return cur
        down_dist = (target_row - cur) % nrows
        up_dist = (cur - target_row) % nrows
        key = "down" if down_dist <= up_dist else "up"
        send_key(qmp_cmd, key, hold_ms=hold_ms, wait_s=wait_s)
        cur = hub_current_row(qmp_cmd, probe_ppm, nrows=nrows)
        if cur is None:
            time.sleep(0.5)
            cur = hub_current_row(qmp_cmd, probe_ppm, nrows=nrows)
        if cur is None:
            raise RuntimeError(f"Left Luminol Hub unexpectedly while moving to row {target_row}")
    raise RuntimeError(f"Failed to reach Hub row {target_row} (stuck at row {cur})")


def gdb_call(port: int, fn_va: int, args: tuple[int, ...] = (), *,
             stop_pc: int | None = None, timeout: float = 25.0,
             signed: bool = False):
    """Call an ARM/Thumb function on live Cortex-A7 via 0x0F180000 trampoline.

    Supports 0..4 register arguments (r0..r3).  When ``stop_pc`` is None,
    returns ``r0`` (int).  When ``stop_pc`` is set, places ``hbreak *stop_pc``
    instead of the trampoline return address and returns ``(r0, r1)``.
    """
    if len(args) > 4:
        raise ValueError("gdb_call supports at most 4 register args")
    target = fn_va | 1
    brk = stop_pc if stop_pc is not None else 0x0F180002
    set_args = "\n".join(f"set $r{i} = {int(v) & 0xFFFFFFFF:#x}" for i, v in enumerate(args))
    script = f"""set pagination off
set confirm off
set architecture arm
target remote 127.0.0.1:{port}
thread 1
si
set scheduler-locking on
set $saved_r0 = $r0
set $saved_r1 = $r1
set $saved_r2 = $r2
set $saved_r3 = $r3
set $saved_r4 = $r4
set $saved_r12 = $r12
set $saved_sp = $sp
set $saved_lr = $lr
set $saved_pc = $pc
set $saved_cpsr = $cpsr
set $cpsr = (($cpsr & ~0x0700FC00) | 0xE0)
set *(unsigned short*)0x0F180000 = 0x47a0
set *(unsigned short*)0x0F180002 = 0xe7fe
hbreak *{brk:#x}
set $sp = 0x0F200000
{set_args}
set $r4 = {target:#x}
set $lr = 0x0F180003
set $pc = 0x0F180000
c
printf "LUMINOL_RET=0x%08x 0x%08x\\n", $r0, $r1
delete breakpoints
set $r0 = $saved_r0
set $r1 = $saved_r1
set $r2 = $saved_r2
set $r3 = $saved_r3
set $r4 = $saved_r4
set $r12 = $saved_r12
set $sp = $saved_sp
set $lr = $saved_lr
set $pc = $saved_pc
set $cpsr = $saved_cpsr
set scheduler-locking off
detach
quit
"""
    with tempfile.NamedTemporaryFile("w", suffix=".gdb", delete=False) as tf:
        tf.write(script)
        gdb_path = tf.name
    try:
        p = subprocess.run(
            ["gdb-multiarch", "-q", "-batch", "-x", gdb_path],
            text=True, capture_output=True, timeout=timeout,
        )
    except subprocess.TimeoutExpired as exc:
        raise RuntimeError(
            f"GDB call to {fn_va:#x} timed out after {timeout}s:\n"
            f"STDOUT:\n{exc.stdout or ''}\nSTDERR:\n{exc.stderr or ''}"
        ) from exc
    finally:
        if os.path.exists(gdb_path):
            os.unlink(gdb_path)
    for line in p.stdout.splitlines():
        if line.startswith("LUMINOL_RET="):
            parts = line.split("=", 1)[1].split()
            r0 = int(parts[0], 16)
            r1 = int(parts[1], 16)
            if signed and r0 >= 0x80000000:
                r0 -= 0x100000000
            return (r0, r1) if stop_pc is not None else r0
    raise RuntimeError(
        f"GDB call to {fn_va:#x} failed:\nSTDOUT:\n{p.stdout}\nSTDERR:\n{p.stderr}"
    )


def gdb_invoke_run_mem(port: int, img_va: int, img_len: int, drive: int = 0xFF) -> int:
    """Invoke luminol_run_mem_impl(img_va, img_len, drive) on live Cortex-A7."""
    return gdb_call(port, STUB_RUN_MEM, (img_va, img_len, drive), timeout=25.0)


# ---------------------------------------------------------------------------
# Managed QEMU pvc03v test session
# ---------------------------------------------------------------------------
class QemuSession:
    """Context manager for isolated, deterministic pvc03v QEMU test sessions."""

    def __init__(
        self,
        out_dir: str,
        gdb_port: int,
        *,
        qmp_sock: str | None = None,
        svc_sock: str | None = None,
        flash_path: str | None = None,
        program_path: str = PROGRAM_LUM,
        extra_env: dict[str, str] | None = None,
        serial_log: bool = False,
        readonly_baseline: bool = False,
    ):
        self.out_dir = out_dir
        self.gdb_port = gdb_port
        self.qmp_sock = qmp_sock or os.path.join(out_dir, "qmp.sock")
        self.svc_sock = svc_sock or os.path.join(out_dir, "svc.sock")
        self.flash_path = flash_path or os.path.join(out_dir, "flash_full.bin")
        self.program_path = program_path
        self.extra_env = dict(extra_env or {})
        self.serial_log = serial_log
        self.readonly_baseline = readonly_baseline
        self.err_path = os.path.join(out_dir, "qemu.err")
        self.uart_path = os.path.join(out_dir, "uart.log")
        self.proc: subprocess.Popen | None = None
        self._errf = None
        self.qmp_s = None
        self.qmp_cmd = None
        self.svc = None

    def __enter__(self) -> "QemuSession":
        from s5_qemu_run import BASE_ENV

        os.makedirs(self.out_dir, exist_ok=True)
        for p in (self.qmp_sock, self.svc_sock):
            if os.path.exists(p):
                os.unlink(p)
        assert_port_free(self.gdb_port)

        env = dict(BASE_ENV)
        if not self.readonly_baseline:
            self.flash_path = prepare_private_flash(self.flash_path)
            # luminol-doctor: tmp-flash-guarded
            env["PVC03V_FLASH"] = self.flash_path
        env["PVC03V_SVC"] = "1"
        env["PVC03V_KEY_TRACE"] = "1"
        env.update(self.extra_env)
        assert_private_flash(env)

        cmd = [
            QEMU_BIN, "-M", "pvc03v", "-smp", "4",
            "-kernel", LOADER1,
            "-device", f"loader,file={self.program_path},addr=0x86280000",
            "-chardev", f"socket,id=pvc03v-svc,path={self.svc_sock},server=on,wait=off",
            "-display", "none",
            "-serial", f"file:{self.uart_path}" if self.serial_log else "none",
            "-monitor", "none",
            "-qmp", f"unix:{self.qmp_sock},server,nowait",
            "-gdb", f"tcp:127.0.0.1:{self.gdb_port}",
        ]
        self._errf = open(self.err_path, "wb")
        self.proc = subprocess.Popen(
            cmd, env=env, cwd=self.out_dir,
            stdout=subprocess.DEVNULL, stderr=self._errf,
        )
        return self

    def __exit__(self, exc_type, exc, tb) -> None:
        self.close()

    def close(self) -> None:
        try:
            if self.qmp_cmd is not None:
                self.qmp_cmd({"execute": "quit"})
                if self.proc is not None:
                    self.proc.wait(timeout=5)
        except Exception:
            pass
        for obj in (self.svc, self.qmp_s):
            try:
                if obj is not None:
                    obj.close()
            except Exception:
                pass
        self.svc = None
        self.qmp_s = None
        self.qmp_cmd = None
        if self.proc is not None and self.proc.poll() is None:
            self.proc.terminate()
            try:
                self.proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                self.proc.kill()
                self.proc.wait()
        if self._errf is not None:
            try:
                self._errf.close()
            except Exception:
                pass
            self._errf = None
        for p in (self.qmp_sock, self.svc_sock):
            if p and os.path.exists(p):
                try:
                    os.unlink(p)
                except OSError:
                    pass

    def connect_qmp(self, timeout: float = 15.0):
        if self.qmp_cmd is None:
            self.qmp_s, self.qmp_cmd = qmp_connect(self.qmp_sock, timeout=timeout)
        return self.qmp_cmd

    def connect_svc(self, timeout: float = 5.0):
        if self.svc is None:
            from s5svc_qemu import Service
            self.svc = Service(path=self.svc_sock, connect_timeout=timeout)
        return self.svc

    def wait_svc_ready(self, timeout: float = 60.0, settle_s: float = 3.0):
        """Poll SVC until body_ver == 0x0200, then wait ``settle_s``."""
        from s5svc_qemu import Service
        deadline = time.monotonic() + timeout
        last = None
        while time.monotonic() < deadline:
            if self.proc is not None and self.proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early rc={self.proc.returncode}")
            if os.path.exists(self.svc_sock):
                try:
                    svc = Service(path=self.svc_sock, connect_timeout=1.0)
                    ver = read_u16(svc, BODY_VER_PA)
                    if ver == EXPECT_BODY_VER:
                        self.svc = svc
                        if settle_s > 0:
                            time.sleep(settle_s)
                        return svc
                    svc.close()
                    last = ver
                except Exception as exc:
                    last = repr(exc)
            time.sleep(0.4)
        raise RuntimeError(f"SVC readiness timeout (last={last!r})")

    def wait_ui_ready(self, timeout: float = 90.0, settle_s: float = 2.0):
        """Wait until DMP switches from 1024x720 pre-UI to 960x640 official UI.

        On timeout, report what the screen actually did (size history) and the
        tail of qemu.err: a stuck 1024x720 means the firmware never reached the
        UI, which is a different failure from a slow boot."""
        from PIL import Image
        deadline = time.monotonic() + timeout
        ppm = os.path.join(self.out_dir, "_ui_ready_probe.ppm")
        seen: list[str] = []
        while time.monotonic() < deadline:
            if self.proc is not None and self.proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early rc={self.proc.returncode}")
            if self.qmp_cmd is None:
                if os.path.exists(self.qmp_sock):
                    try:
                        self.connect_qmp(timeout=5.0)
                    except Exception:
                        pass
                time.sleep(0.4)
                continue
            try:
                self.qmp_cmd({"execute": "screendump", "arguments": {"filename": ppm}})
                with Image.open(ppm) as im:
                    sz = im.size
                if os.path.exists(ppm):
                    os.unlink(ppm)
                tag = f"{sz[0]}x{sz[1]}"
                if not seen or seen[-1] != tag:
                    seen.append(tag)
                if sz == (960, 640):
                    if settle_s > 0:
                        time.sleep(settle_s)
                    self.connect_svc(timeout=5.0)
                    return self.qmp_cmd, self.svc
            except Exception:
                pass
            time.sleep(0.8)
        tail = ""
        try:
            with open(self.err_path, "rb") as f:
                data = f.read()[-1500:]
            tail = data.decode("utf-8", errors="replace").strip()
        except Exception:
            pass
        raise RuntimeError(
            f"Timed out waiting for 960x640 DMP UI after {timeout:.0f}s "
            f"(screen sizes seen: {' -> '.join(seen) or 'none'}; "
            f"qemu.err tail: {tail or '<empty>'})"
        )

    def load_luminol(self, img_path: str = LUMINOL_BIN,
                     buf_pa: int = 0x8F010000, buf_va: int = 0x0F010000,
                     drive: int = 0xFF) -> dict:
        """Stage LUMINOL.BIN into RAM, invoke stub, assert LMOK, return diag."""
        from s5svc_qemu import write_bytes
        svc = self.connect_svc()
        img = open(img_path, "rb").read()
        write_bytes(svc, buf_pa, img)
        rc = gdb_invoke_run_mem(self.gdb_port, buf_va, len(img), drive)
        diag = read_diag(svc)
        if rc != 0x4C4D4F4B or diag["status"] != 0x4C4D4F4B:
            raise RuntimeError(f"LUMINOL.BIN load failed: rc={rc:#x} diag={diag}")
        return diag

    def send_key(self, key: str, hold_ms: int = 350, wait_s: float = 0.7) -> None:
        send_key(self.connect_qmp(), key, hold_ms=hold_ms, wait_s=wait_s)

    def screendump(self, filename: str, quiet: bool = False) -> str:
        path = filename if os.path.isabs(filename) else os.path.join(self.out_dir, filename)
        return screendump_png(self.connect_qmp(), path, quiet=quiet)

    def enter_live_view(self, tag: str = "lv0.png") -> str:
        """Dismiss the first-boot timezone wizard into Live View (verified, bounded).

        Keys sent while the UI task is still starting are silently dropped, so
        retry up to 10 rounds and FAIL LOUDLY if the HUD never appears instead of
        returning a screenshot that still shows the wizard (seen as a flaky
        "Official Main Menu did not open" two steps later)."""
        from PIL import Image
        last = ""
        for _ in range(10):
            self.send_key("backspace", hold_ms=400, wait_s=1.5)
            self.send_key("a", hold_ms=400, wait_s=4.0)
            last = self.screendump(tag)
            im = Image.open(last).convert("RGB")
            bright = sum(
                1 for y in range(585, 630, 2) for x in range(120, 170, 2)
                if sum(im.getpixel((x, y))) > 500
            )
            if bright > 50:
                return last
        raise RuntimeError(f"Live View HUD never appeared after 10 rounds (last shot: {last})")

    def open_official_menu(self, tag: str = "menu0.png") -> str:
        """Press MENU/SET until Official Main Menu black sidebar is visible."""
        from PIL import Image
        for _ in range(10):
            self.send_key("ret", hold_ms=400, wait_s=2.5)
            p = self.screendump(tag)
            r, g, b = Image.open(p).convert("RGB").getpixel((60, 355))
            if r < 10 and g < 10 and b < 10:
                time.sleep(0.8)
                return p
        raise RuntimeError("Official Main Menu did not open")

    def enter_luminol_hub(self, hl_tag: str = "hl0.png", hub_tag: str = "hub0.png") -> str:
        """Highlight Setup -> Other -> '原神，启动!' and enter Control Center."""
        from PIL import Image
        svc = self.connect_svc()
        highlighted = False
        for _ in range(6):
            p = self.screendump(hl_tag)
            im = Image.open(p).convert("RGB")
            r, g, b = im.getpixel((650, 520))
            if r > 200 and g > 140 and b < 60:
                highlighted = True
                break
            # If cursor wrapped onto top '卡/文件' sub-tab (blue icon at x=165..190, y=60..105), move UP!
            cr, cg, cb = im.getpixel((177, 108))
            key = "up" if (cb > 150 and cr < 80) else "down"
            self.send_key(key, hold_ms=380, wait_s=1.2)
            for _poll in range(3):
                p = self.screendump(hl_tag)
                r, g, b = Image.open(p).convert("RGB").getpixel((650, 520))
                if r > 200 and g > 140 and b < 60:
                    highlighted = True
                    break
                time.sleep(0.5)
            if highlighted:
                break
        if not highlighted:
            raise RuntimeError("Could not highlight '在线使用手册 / 原神，启动!' row")
        time.sleep(0.5)
        for _ in range(5):
            self.send_key("ret", hold_ms=420, wait_s=1.6)
            if read_diag(svc)["reserved"][4] != 0:
                return self.screendump(hub_tag)
        raise RuntimeError(f"Luminol Control Center did not open: {read_diag(svc)['reserved']}")

    def hub_select_row(self, target_row: int, *, hold_ms: int = 360, wait_s: float = 0.85) -> int:
        return hub_select_row(
            self.connect_qmp(), target_row,
            os.path.join(self.out_dir, "_hub_probe.ppm"),
            hold_ms=hold_ms, wait_s=wait_s,
        )

    def capture_state(self, symbols=None, tag: str = "") -> dict:
        return capture_guest_state(
            self.svc, os.path.join(self.out_dir, "guest"), symbols=symbols, tag=tag
        )


# ---------------------------------------------------------------------------
# Forensics & evidence capture (never raise)
# ---------------------------------------------------------------------------
def _write(path: str, data: bytes) -> None:
    with open(path, "wb") as f:
        f.write(data)


def capture_guest_state(svc, out_dir: str, symbols=None, tag: str = "") -> dict:
    """Snapshot EEP/diag/cfg/hooks/telemetry to ``out_dir``. Never raises."""
    state: dict = {"tag": tag, "errors": [], "files": {}}
    if svc is None:
        state["errors"].append("no live service handle (failure before boot/SVC)")
        return state
    try:
        os.makedirs(out_dir, exist_ok=True)
    except OSError as exc:
        state["errors"].append(f"cannot create {out_dir}: {exc}")
        return state

    def grab(name: str, pa: int, n: int):
        try:
            data = _read(svc, pa, n)
            path = os.path.join(out_dir, name)
            _write(path, data)
            state["files"][name] = path
            return data
        except Exception as exc:
            state["errors"].append(f"{name} @0x{pa:08x}: {exc}")
            return None

    eep = grab("eep_64.bin", EEP_PA, 64)
    grab("eep_sentinel_2.bin", EEP_SENTINEL_PA, 2)
    grab("diag_96.bin", DIAG_PA, 96)

    if eep is not None and len(eep) == 64:
        lm = decode_lmcf(eep)
        state["eep"] = {
            "magic": f"0x{lm['magic']:08x}",
            "version": lm["version"],
            "size": lm["size"],
            "save_count": lm["save_count"],
            "crc": f"0x{lm['crc']:08x}",
            "calc": f"0x{lm['calc']:08x}",
            "crc_ok": lm["crc_ok"],
            "persist_mode": lm["persist_mode"],
            "hex": eep.hex(),
        }

    g_cfg = sym_value(symbols, "g_cfg")
    if g_cfg is not None:
        cfg = grab("cfg_64.bin", phys(g_cfg), 64)
        if cfg is not None:
            state["cfg_hex"] = cfg.hex()

    g_ctx = sym_value(symbols, "g_ctx")
    if g_ctx is not None:
        raw = grab("g_ctx_4.bin", phys(g_ctx), 4)
        if raw is not None:
            ctx = struct.unpack("<I", raw)[0]
            state["g_ctx"] = f"0x{ctx:08x}"
            try:
                ctx_raw = _read(svc, phys(ctx), 8)
                api_ver, body_ver, drive = struct.unpack_from("<IHH", ctx_raw, 0)
                state["ctx"] = {
                    "api_ver": api_ver,
                    "body_ver": f"0x{body_ver:04x}",
                    "drive": f"0x{drive:04x}",
                }
            except Exception as exc:
                state["errors"].append(f"ctx @0x{ctx:08x}: {exc}")

    hooks = {}
    for va, n, label in HOOK_READS:
        try:
            raw = _read(svc, phys(va), n)
            hooks[label] = {"va": f"0x{va:08x}", "hex": raw.hex()}
        except Exception as exc:
            state["errors"].append(f"{label} @0x{va:08x}: {exc}")
    if hooks:
        state["hooks"] = hooks

    for name in ("g_swap_hits", "g_swap_calls", "g_bg_enabled", "g_bg_ready",
                 "g_bg_suspended", "g_bg_opacity_idx", "g_bg_mode",
                 "g_lut_enabled", "g_lut_mode", "g_hook_installed"):
        va = sym_value(symbols, name)
        if va is None:
            continue
        try:
            raw = _read(svc, phys(va), 4)
            state.setdefault("symbols", {})[name] = {
                "va": f"0x{va:08x}",
                "u32": f"0x{struct.unpack('<I', raw)[0]:08x}",
                "bytes": raw.hex(),
            }
        except Exception as exc:
            state["errors"].append(f"{name} @0x{va:08x}: {exc}")

    path = os.path.join(out_dir, "guest_state.json")
    try:
        with open(path, "w", encoding="utf-8") as f:
            json.dump(state, f, indent=2, sort_keys=True)
        state["files"]["guest_state.json"] = path
    except OSError as exc:
        state["errors"].append(f"guest_state.json: {exc}")
    return state


def _read_va(path: str, base: int, va: int, size: int):
    if not os.path.isfile(path):
        return None
    off = va - base
    if off < 0:
        return None
    with open(path, "rb") as f:
        f.seek(off)
        data = f.read(size)
    return data if len(data) == size else None


def hook_sites_snapshot() -> dict:
    """Compare stock program/postboot1 anchors and Luminol image patches."""
    out = {
        "program_stock": PROGRAM_STOCK,
        "program_luminol": PROGRAM_LUM,
        "postboot1": POSTBOOT1,
        "anchors": [],
        "luminol_patches": [],
    }
    for label, va, want_hex in PROGRAM_ANCHORS:
        got = _read_va(PROGRAM_STOCK, PROGRAM_BASE, va, len(want_hex) // 2)
        out["anchors"].append({
            "image": "program.bin", "label": label, "va": f"0x{va:08x}",
            "want": want_hex, "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want_hex,
        })
    for label, va, want_hex in POSTBOOT1_ANCHORS:
        got = _read_va(POSTBOOT1, POSTBOOT1_BASE, va, len(want_hex) // 2)
        out["anchors"].append({
            "image": "postboot1.bin", "label": label, "va": f"0x{va:08x}",
            "want": want_hex, "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want_hex,
        })
    for va, label in ((0x063181E2, "version-1"), (0x063B0000, "version-2")):
        got = _read_va(PROGRAM_LUM, PROGRAM_BASE, va, 4)
        out["luminol_patches"].append({
            "label": label, "va": f"0x{va:08x}", "want": "00020002",
            "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == "00020002",
        })
    for va, label in ((0x0646F8DC, "mount-1"), (0x0646FE98, "mount-2")):
        want = encode_thumb2_bl(va, 0x06351000).hex()
        got = _read_va(PROGRAM_LUM, PROGRAM_BASE, va, 4)
        out["luminol_patches"].append({
            "label": label, "va": f"0x{va:08x}", "want": want,
            "got": got.hex() if got else None,
            "ok": got is not None and got.hex() == want,
        })
    return out


def image_stats(path: str) -> dict:
    """Mean / unique colours / key pixels for a screenshot (PIL optional)."""
    try:
        from PIL import Image, ImageStat
    except Exception as exc:
        return {"error": f"PIL unavailable: {exc}"}
    try:
        im = Image.open(path).convert("RGB")
        w, h = im.size
        mean = [round(v, 2) for v in ImageStat.Stat(im).mean]
        colors = im.getcolors(maxcolors=w * h + 1)
        key = {}
        for x, y in ((480, 300), (60, 355), (820, 24), (650, 520),
                     (650, 440), (480, 320), (120, 600)):
            if 0 <= x < w and 0 <= y < h:
                key[f"{x},{y}"] = list(im.getpixel((x, y)))
        return {
            "path": path,
            "size": [w, h],
            "mean": mean,
            "mean_all": round(sum(mean) / 3.0, 2),
            "unique_colors": len(colors) if colors is not None else None,
            "key_pixels": key,
        }
    except Exception as exc:
        return {"path": path, "error": repr(exc)}
