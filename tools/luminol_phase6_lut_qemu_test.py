#!/usr/bin/env python3
"""Phase 6 QEMU verification for the in-camera 3D LUT direct-output feature.

Covers:
  * .cube -> 0xBEEF 6-bit slot packing against an independent Python oracle.
  * Real 0x068243C0 CDU hook invocation for Fast / Lossless / BW NV16 frames.
  * Hook skip conditions: va_mon=0, playback out_jpeg, descriptor rejection,
    thumbnail de-duplication.
  * 0x066AE770 playback-fix patch on/off and 0x068243C0 B.W patch.
  * Luminol 8-row Hub + LUT sub-page screenshot.
  * 64-byte LMCF eep_ow persistence, CRC, sentinel and per-slot 0xBFE sentinel.

Read-only with respect to the workspace: uses a private 132 MiB flash copy
under /tmp and never writes official_firmware/ or output/decrypted/.
"""
from __future__ import annotations

import json
import os
import shutil
import struct
import subprocess
import sys
import time
import zlib

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(ROOT, "tools"))

from PIL import Image  # noqa: E402

from luminol_qemu_test import (  # noqa: E402
    LUMINOL_BIN,
    PROG_LUM,
    TEST_IMG_BUF,
    TEST_IMG_VA,
    gdb_invoke_run_mem,
    qmp_connect,
    read_diag,
)
from s5_qemu_run import BASE_ENV, QEMU  # noqa: E402
from s5svc_qemu import Service, read_bytes, write_bytes  # noqa: E402
import luminol_test_support as support  # noqa: E402
from luminol_test_support import prepare_private_flash  # noqa: E402

OUT_DIR = "/tmp/p6_lut_verify"
QMP_SOCK = support.PORT_MAP["phase6"]["qmp"]
SVC_SOCK = support.PORT_MAP["phase6"]["svc"]
GDB_PORT = support.PORT_MAP["phase6"]["gdb"]

LUT_HOOK_VA = 0x068243C0
LUT_PLAY_VA = 0x066AE770
LUT_IDX_MAP_VA = 0x06E39EB4
LUT_SLOTS_PTR_VA = 0x08A9D47C
LUT_VA_MON_VA = 0x08BDC310
LUT_VA_ID_VA = 0x08BDC330
SLOT_BASE = 0x062B6000
SLOT_SIZE = 0xC00
SLOT_BEEF_BYTES = 2920
SLOT_SENTINEL_OFF = 0xBFE
EEP_SLOT_PA = 0x862BA000
EEP_SENTINEL_PA = 0x862BA1FE
G_CFG_PA = None
EEP_SHADOW_BEFORE = b""
STAGE_PA = 0x8F300080
TELEM_PA = 0x8F300100
STATUS_PA = 0x8F302000
CUBE_BUF_PA = 0x8F600000
FRAME_Y_PA = 0x8F500000
FRAME_UV_PA = 0x8F502000
DESC_PA = 0x8F510000
CANARY_PA = 0x8F530000
CANARY_DESC_PA = 0x8F520000

BEEF_SUB_OFF = (0x004, 0x1F8, 0x388, 0x518, 0x658, 0x7E8, 0x928, 0xA68)


class Qmp:
    def __init__(self, path, timeout=25.0):
        deadline = time.time() + timeout
        while time.time() < deadline:
            if os.path.exists(path):
                try:
                    s = socket_connect(path)
                    break
                except OSError:
                    time.sleep(0.1)
            else:
                time.sleep(0.1)
        else:
            raise RuntimeError("QMP socket did not appear")
        self.s = s
        self.f = s.makefile("rwb", buffering=0)
        self._read()
        self.cmd({"execute": "qmp_capabilities"})

    def _read(self):
        while True:
            line = self.f.readline()
            if not line:
                raise RuntimeError("QMP closed")
            obj = json.loads(line.decode(errors="replace"))
            if "event" not in obj:
                return obj

    def cmd(self, obj):
        self.f.write(json.dumps(obj).encode() + b"\n")
        return self._read()


def socket_connect(path):
    import socket

    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(60)
    s.connect(path)
    return s


def qcmd(q, obj):
    if callable(q):
        return q(obj)
    return q.cmd(obj)


def send_key(q, key, hold_ms=400, wait_s=1.2):
    qcmd(q, {"execute": "input-send-event", "arguments": {"events": [
        {"type": "key", "data": {"down": True,
                                 "key": {"type": "qcode", "data": key}}}]}})
    time.sleep(hold_ms / 1000.0)
    qcmd(q, {"execute": "input-send-event", "arguments": {"events": [
        {"type": "key", "data": {"down": False,
                                 "key": {"type": "qcode", "data": key}}}]}})
    time.sleep(wait_s)


def shot(q, name):
    ppm = os.path.join(OUT_DIR, name + ".ppm")
    png = os.path.join(OUT_DIR, name + ".png")
    qcmd(q, {"execute": "screendump", "arguments": {"filename": ppm}})
    Image.open(ppm).save(png)
    os.unlink(ppm)
    print("[shot]", png, flush=True)
    return png


# ---------------------------------------------------------------------------
# Guest memory / GDB helpers
# ---------------------------------------------------------------------------

def u32(svc, va):
    return struct.unpack("<I", read_bytes(svc, va, 4))[0]


def u16(svc, va):
    return struct.unpack("<H", read_bytes(svc, va, 2))[0]


def nm_symbols(elf):
    return support.elf_symbols(elf)


def gdb_call(func, args=(), stop_pc=0x0F180002, timeout=35, reads=()):
    """Call a Thumb function from a stopped guest via a GDB trampoline.

    Returns (r0, {addr: bytes}) where reads are performed while stopped at
    stop_pc (after the call has completed / reached the requested point).
    """
    script = [
        "set pagination off",
        "set confirm off",
        "set architecture arm",
        f"target remote 127.0.0.1:{GDB_PORT}",
        "set scheduler-locking on",
    ]
    for i in range(13):
        script.append(f"set $sv_r{i} = $r{i}")
    script += [
        "set $sv_sp = $sp",
        "set $sv_lr = $lr",
        "set $sv_pc = $pc",
        "set $sv_cpsr = $cpsr",
        "set $cpsr = ($cpsr | 0xE0)",
        "set *(unsigned short*)0x0F180000 = 0x47a0",
        "set *(unsigned short*)0x0F180002 = 0xe7fe",
        f"hbreak *{stop_pc:#x}",
        "set $sp = 0x0F200000",
    ]
    for i in range(4):
        val = args[i] if i < len(args) else 0
        script.append(f"set $r{i} = {val:#x}")
    script += [
        f"set $r4 = {(func | 1):#x}",
        "set $lr = 0x0F180003",
        "set $pc = 0x0F180000",
        "continue",
        'printf "CALLRET 0x%08x\\n", $r0',
    ]
    for addr in reads:
        script.append(f'printf "READ {addr:#x} "')
        script.append(
            f'x/4xb {addr:#x}')
    script += [
        "delete breakpoints",
    ]
    for i in range(13):
        script.append(f"set $r{i} = $sv_r{i}")
    script += [
        "set $sp = $sv_sp",
        "set $lr = $sv_lr",
        "set $pc = $sv_pc",
        "set $cpsr = $sv_cpsr",
        "set scheduler-locking off",
        "detach",
        "quit",
    ]
    path = os.path.join(OUT_DIR, "call.gdb")
    with open(path, "w") as f:
        f.write("\n".join(script) + "\n")
    p = subprocess.run(["gdb-multiarch", "-q", "-batch", "-x", path],
                       capture_output=True, text=True, timeout=timeout)
    out = p.stdout + p.stderr
    if "CALLRET" not in out:
        raise RuntimeError("gdb call failed:\n" + out)
    ret = int(out.split("CALLRET", 1)[1].split()[0], 16)
    raw = {}
    lines = out.splitlines()
    for i, line in enumerate(lines):
        if line.startswith("READ "):
            addr = int(line.split()[1], 16)
            payload = bytearray()
            for nxt in lines[i + 1:i + 5]:
                if ":" in nxt:
                    payload += bytes.fromhex(nxt.split(":", 1)[1].strip())
                else:
                    break
            raw[addr] = bytes(payload)
    return ret, raw


# ---------------------------------------------------------------------------
# Cube / 0xBEEF oracle
# ---------------------------------------------------------------------------

def parse_q16(tok):
    tok = tok.strip()
    if not tok:
        raise ValueError("empty number")
    sign = 1
    if tok[0] in "+-":
        if tok[0] == "-":
            sign = -1
        tok = tok[1:]
    exp = 0
    if "e" in tok.lower():
        base, etxt = tok.lower().split("e", 1)
        tok = base
        exp = int(etxt)
    has_dot = "." in tok
    if has_dot:
        ip, fp = tok.split(".", 1)
    else:
        ip, fp = tok, ""
    ipart = int(ip) if ip else 0
    if len(fp) > 4:
        fp = fp[:4]
    fscale = 10 ** len(fp) if fp else 0
    fpart = int(fp) if fp else 0
    if has_dot or ipart <= 1:
        q = (min(ipart, 1000) << 16) + ((fpart << 16) // fscale if fscale else 0)
        if exp:
            if exp > 0:
                q <<= min(exp, 16)
            else:
                q >>= min(-exp, 16)
        q = max(0, min(q, 65536))
    else:
        q = (min(ipart, 4095) << 16) // 4095
    if sign < 0:
        q = max(0, min(65536, -q))
    return q


def q16_to_6bit(v):
    v = max(0, min(v, 65536))
    return min(63, (v * 63 + 32768) >> 16)


def parse_cube(path, n=9):
    size = None
    vals = []
    with open(path, "r", errors="replace") as f:
        for line in f:
            s = line.strip()
            if not s or s.startswith("#"):
                continue
            up = s.upper()
            if up.startswith("LUT_3D_SIZE"):
                size = int(s.split()[-1])
                continue
            if up.startswith(("TITLE", "DOMAIN_", "LUT_1D")):
                continue
            parts = s.split()
            if len(parts) != 3:
                continue
            try:
                vals.append(tuple(parse_q16(x) for x in parts))
            except ValueError:
                continue
    if size is None:
        raise RuntimeError("no LUT_3D_SIZE in " + path)
    if len(vals) != size ** 3:
        raise RuntimeError(f"{path}: got {len(vals)} entries, expected {size**3}")
    if size == n:
        step = 1
    elif (size - 1) % 8 == 0:
        step = (size - 1) // 8
    else:
        raise RuntimeError("test only supports direct 9/17/33/65 cube")
    rgb6 = [(0, 0, 0)] * 729
    for idx, (rq, gq, bq) in enumerate(vals):
        ri = idx % size
        gi = (idx // size) % size
        bi = idx // (size * size)
        if ri % step or gi % step or bi % step:
            continue
        r9, g9, b9 = ri // step, gi // step, bi // step
        di = (r9 * 9 + g9) * 9 + b9
        rgb6[di] = (q16_to_6bit(rq), q16_to_6bit(gq), q16_to_6bit(bq))
    return rgb6


def load_idx_map():
    data = open(os.path.join(ROOT, "output/decrypted/program.bin"), "rb").read()
    off = LUT_IDX_MAP_VA - 0x06280000
    pairs = struct.unpack_from("<1458H", data, off)
    return pairs


def build_beef(rgb6, pairs):
    beef = bytearray(SLOT_BEEF_BYTES)
    struct.pack_into("<I", beef, 0, 0x0001BEEF)
    for g in range(9):
        for b in range(9):
            for r in range(9):
                flat = (g * 9 + b) * 9 + r
                tnum = pairs[flat * 2]
                idx = pairs[flat * 2 + 1]
                off = BEEF_SUB_OFF[tnum & 7] + idx * 4
                r6, g6, b6 = rgb6[(r * 9 + g) * 9 + b]
                struct.pack_into("<I", beef, off,
                                 (g6 << 12) | (b6 << 6) | r6)
    return bytes(beef)


def rgb9_from_6bit(rgb6):
    out = []
    for r6, g6, b6 in rgb6:
        r8 = (r6 << 2) | (r6 >> 4)
        g8 = (g6 << 2) | (g6 >> 4)
        b8 = (b6 << 2) | (b6 >> 4)
        out.append(r8 | (g8 << 8) | (b8 << 16))
    return out


def usat8(v):
    return 0 if v < 0 else (255 if v > 255 else v)


def ssat8(v):
    return -128 if v < -128 else (127 if v > 127 else v)


def ssat7(v):
    return -64 if v < -64 else (63 if v > 63 else v)


def tetra9(lut, r, g, b):
    ri, rf = r >> 5, r & 31
    gi, gf = g >> 5, g & 31
    bi, bf = b >> 5, b & 31
    p = (ri * 9 + gi) * 9 + bi
    a = (rf << 8) | 81
    x = (gf << 8) | 9
    c = (bf << 8) | 1
    if a < x:
        a, x = x, a
    if x < c:
        x, c = c, x
    if a < x:
        a, x = x, a
    smax, smid = a & 0xFF, x & 0xFF
    fmax, fmid, fmin = a >> 8, x >> 8, c >> 8
    w0, w1, w2, w3 = 32 - fmax, fmax - fmid, fmid - fmin, fmin
    p0, p1 = lut[p], lut[p + smax]
    p2, p3 = lut[p + smax + smid], lut[p + 91]
    rb = (w0 * (p0 & 0x00FF00FF) + w1 * (p1 & 0x00FF00FF) +
          w2 * (p2 & 0x00FF00FF) + w3 * (p3 & 0x00FF00FF) + 0x00100010)
    gg = (w0 * ((p0 >> 8) & 255) + w1 * ((p1 >> 8) & 255) +
          w2 * ((p2 >> 8) & 255) + w3 * ((p3 >> 8) & 255) + 16)
    return (rb >> 5) & 255, gg >> 5, rb >> 21


def bake_fast_table(rgb9):
    table = [0] * (9 * 9 * 33)
    k = 0
    for cbi in range(9):
        cb = (cbi << 4) - 64
        dB = (454 * cb) >> 8
        g_cb = 88 * cb
        for cri in range(9):
            cr = (cri << 4) - 64
            dR = (359 * cr) >> 8
            dG = (g_cb + 183 * cr) >> 8
            for yi in range(33):
                y = 255 if yi == 32 else yi << 3
                ro, go, bo = tetra9(rgb9, usat8(y + dR),
                                    usat8(y - dG), usat8(y + dB))
                ny = usat8((77 * ro + 150 * go + 29 * bo + 128) >> 8)
                ncb = ssat8((-43 * ro - 85 * go + 128 * bo + 128) >> 8) + 128
                ncr = ssat8((128 * ro - 107 * go - 21 * bo + 128) >> 8) + 128
                table[k] = ny | (ncb << 8) | (ncr << 16)
                k += 1
    return table


def sample_yuv(table, base, y, u0, u1):
    a = ((u0 & 15) << 10) | 297
    b = ((u1 & 15) << 10) | 33
    c = ((y & 7) << 11) | 1
    if a < b:
        a, b = b, a
    if b < c:
        b, c = c, b
    if a < b:
        a, b = b, a
    smax, smid = a & 0x3FF, b & 0x3FF
    fmax, fmid, fmin = a >> 10, b >> 10, c >> 10
    w0, w1, w2, w3 = 16 - fmax, fmax - fmid, fmid - fmin, fmin
    p = base + (y >> 3)
    p0 = table[p]
    p1 = table[p + smax]
    p2 = table[p + smax + smid]
    p3 = table[p + 331]
    ycr = (w0 * (p0 & 0x00FF00FF) + w1 * (p1 & 0x00FF00FF) +
           w2 * (p2 & 0x00FF00FF) + w3 * (p3 & 0x00FF00FF) + 0x00080008)
    cbs = (w0 * ((p0 >> 8) & 255) + w1 * ((p1 >> 8) & 255) +
           w2 * ((p2 >> 8) & 255) + w3 * ((p3 >> 8) & 255) + 8)
    return (ycr >> 4) & 255, cbs >> 4, ycr >> 20


def sim_fast(rgb9, y_bytes, uv_bytes, w, h):
    table = bake_fast_table(rgb9)
    oy = bytearray(y_bytes)
    ouv = bytearray(uv_bytes)
    pairs = w >> 1
    for row in range(h):
        ybase = row * w
        ubase = row * w
        for px in range(pairs):
            y16 = y_bytes[ybase + px * 2] | (y_bytes[ybase + px * 2 + 1] << 8)
            uv16 = uv_bytes[ubase + px * 2] | (uv_bytes[ubase + px * 2 + 1] << 8)
            y0, y1 = y16 & 255, y16 >> 8
            cb = ssat7((uv16 & 255) - 256 if (uv16 & 255) >= 128 else (uv16 & 255))
            cr = ssat7((uv16 >> 8) - 256 if (uv16 >> 8) >= 128 else (uv16 >> 8))
            u0, u1 = cb + 64, cr + 64
            base = ((u0 >> 4) * 9 + (u1 >> 4)) * 33
            ny0, ncb0, ncr0 = sample_yuv(table, base, y0, u0, u1)
            dy = y1 - y0
            if -3 <= dy <= 3:
                ny1, ncb, ncr = usat8(ny0 + ((dy * 3) >> 1)), ncb0, ncr0
            else:
                ny1, ncb1, ncr1 = sample_yuv(table, base, y1, u0, u1)
                ncb, ncr = (ncb0 + ncb1) >> 1, (ncr0 + ncr1) >> 1
            oy[ybase + px * 2] = ny0
            oy[ybase + px * 2 + 1] = ny1
            uv = (ncb | (ncr << 8)) ^ 0x8080
            ouv[ubase + px * 2] = uv & 255
            ouv[ubase + px * 2 + 1] = uv >> 8
    return bytes(oy), bytes(ouv)


def sim_lossless(rgb9, y_bytes, uv_bytes, w, h):
    oy = bytearray(y_bytes)
    ouv = bytearray(uv_bytes)
    pairs = w >> 1
    for row in range(h):
        ybase = row * w
        ubase = row * w
        for px in range(pairs):
            y0 = y_bytes[ybase + px * 2]
            y1 = y_bytes[ybase + px * 2 + 1]
            uv16 = uv_bytes[ubase + px * 2] | (uv_bytes[ubase + px * 2 + 1] << 8)
            cb = (uv16 & 255) - 256 if (uv16 & 255) >= 128 else (uv16 & 255)
            cr = (uv16 >> 8) - 256 if (uv16 >> 8) >= 128 else (uv16 >> 8)
            dR = (359 * cr) >> 8
            dG = (88 * cb + 183 * cr) >> 8
            dB = (454 * cb) >> 8
            or0, og0, ob0 = tetra9(rgb9, usat8(y0 + dR),
                                   usat8(y0 - dG), usat8(y0 + dB))
            ny0 = usat8((77 * or0 + 150 * og0 + 29 * ob0 + 128) >> 8)
            if y1 == y0:
                ny1 = ny0
                ar, ag, ab = or0, og0, ob0
            else:
                or1, og1, ob1 = tetra9(rgb9, usat8(y1 + dR),
                                       usat8(y1 - dG), usat8(y1 + dB))
                ny1 = usat8((77 * or1 + 150 * og1 + 29 * ob1 + 128) >> 8)
                ar, ag, ab = (or0 + or1) >> 1, (og0 + og1) >> 1, (ob0 + ob1) >> 1
            ncb = ssat8((-43 * ar - 85 * ag + 128 * ab + 128) >> 8)
            ncr = ssat8((128 * ar - 107 * ag - 21 * ab + 128) >> 8)
            oy[ybase + px * 2] = ny0
            oy[ybase + px * 2 + 1] = ny1
            ouv[ubase + px * 2] = ncb & 255
            ouv[ubase + px * 2 + 1] = ncr & 255
    return bytes(oy), bytes(ouv)


def sim_bw(rgb9, y_bytes, uv_bytes, w, h):
    ytab = []
    for v in range(256):
        i, f = v >> 5, v & 31
        i1 = min(i + 1, 8)
        c0 = rgb9[(i * 9 + i) * 9 + i] & 0xFF
        c1 = rgb9[(i1 * 9 + i1) * 9 + i1] & 0xFF
        ytab.append((c0 * (32 - f) + c1 * f + 16) >> 5)
    oy = bytes(ytab[v] for v in y_bytes)
    return oy, bytes(len(uv_bytes))


# ---------------------------------------------------------------------------
# Test frame
# ---------------------------------------------------------------------------

def make_frame(w=324, h=8):
    y = bytearray(w * h)
    uv = bytearray(w * h)
    ys = [0, 16, 32, 48, 64, 80, 96, 112, 128, 144, 160, 176, 192, 208, 232, 255]
    cbs = [-64, -32, -8, 0, 8, 24, 47, 63, 0, 32, -64, 16, -16, 63, -32, 8]
    crs = [63, 32, 8, 0, -8, -24, -47, -63, 0, -32, 64, -16, 16, -63, 32, -8]
    for row in range(h):
        for pair in range(w // 2):
            y0 = ys[(row * 2 + pair) % len(ys)]
            y1 = ys[(row * 2 + pair + 1) % len(ys)]
            if pair & 1:
                y1 = min(255, y0 + 20)
            else:
                y1 = min(255, y0 + 2)
            y[row * w + pair * 2] = y0
            y[row * w + pair * 2 + 1] = y1
            cb = cbs[(row * 3 + pair) % len(cbs)]
            cr = crs[(row * 5 + pair) % len(crs)]
            uv[row * w + pair * 2] = cb & 255
            uv[row * w + pair * 2 + 1] = cr & 255
    return bytes(y), bytes(uv)


def put_frame(svc, y, uv):
    write_bytes(svc, FRAME_Y_PA, y)
    write_bytes(svc, FRAME_UV_PA, uv)
    desc = bytearray(256)
    struct.pack_into("<I", desc, 0, 0)              # ch
    struct.pack_into("<I", desc, 4, FRAME_Y_PA)     # y_addr
    struct.pack_into("<I", desc, 8, FRAME_UV_PA)    # uv_addr
    fh = 8
    fw = len(y) // fh
    struct.pack_into("<I", desc, 32, fw)            # w
    struct.pack_into("<I", desc, 36, fh)            # h
    struct.pack_into("<I", desc, 40, fw)            # y_stride
    struct.pack_into("<I", desc, 44, fw)            # uv_stride
    struct.pack_into("<I", desc, 60, 0)             # packed
    struct.pack_into("<I", desc, 68, 1)             # sampling
    write_bytes(svc, DESC_PA, desc)


def read_telemetry(svc):
    raw = read_bytes(svc, TELEM_PA, 48)
    return struct.unpack("<12I", raw)


def set_cfg(svc, g_cfg, enable=None, mode=None, play_fix=None):
    pa = g_cfg | 0x80000000
    raw = bytearray(read_bytes(svc, pa, 64))
    if enable is not None:
        raw[0x20] = enable
    if mode is not None:
        raw[0x21] = mode
    if play_fix is not None:
        raw[0x22] = play_fix
    write_bytes(svc, pa, bytes(raw))


def apply_lut(svc, ctx, g_cfg):
    write_bytes(svc, STATUS_PA, bytes(32))
    ret, _ = gdb_call(syms["feat_lut_apply"], (ctx, g_cfg, STATUS_PA))
    return ret


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------

def main():
    os.makedirs(OUT_DIR, exist_ok=True)
    for p in (QMP_SOCK, SVC_SOCK):
        try:
            os.unlink(p)
        except FileNotFoundError:
            pass
    flash = prepare_private_flash(os.path.join(OUT_DIR, "flash_full.bin"))

    global syms
    syms = nm_symbols(os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf"))

    env = dict(BASE_ENV)
    # prepare_private_flash() rejects any destination outside /tmp at runtime.
    # luminol-doctor: tmp-flash-guarded
    env["PVC03V_FLASH"] = flash
    env["PVC03V_SVC"] = "1"
    env["PVC03V_KEY_TRACE"] = "1"
    cmd = [
        QEMU, "-M", "pvc03v", "-smp", "4",
        "-kernel", os.path.join(ROOT, "output/decrypted/loader1.bin"),
        "-device", f"loader,file={PROG_LUM},addr=0x86280000",
        "-chardev", f"socket,id=pvc03v-svc,path={SVC_SOCK},server=on,wait=off",
        "-display", "none",
        "-serial", "none",
        "-monitor", "none",
        "-qmp", f"unix:{QMP_SOCK},server,nowait",
        "-gdb", f"tcp:127.0.0.1:{GDB_PORT}",
    ]
    print("launch", " ".join(cmd), flush=True)
    proc = subprocess.Popen(cmd, env=env, cwd=OUT_DIR,
                            stdout=subprocess.DEVNULL,
                            stderr=open(os.path.join(OUT_DIR, "qemu.err"), "wb"))
    q = None
    try:
        _, q = qmp_connect(QMP_SOCK, timeout=20.0)
        deadline = time.monotonic() + support.BOOT_WAIT_S
        ready_ppm = os.path.join(OUT_DIR, "_p6_ready.ppm")
        while time.monotonic() < deadline:
            if proc.poll() is not None:
                raise RuntimeError(f"QEMU exited early (rc={proc.returncode})")
            try:
                q({"execute": "screendump", "arguments": {"filename": ready_ppm}})
                with Image.open(ready_ppm) as im:
                    sz = im.size
                if os.path.exists(ready_ppm):
                    os.unlink(ready_ppm)
                if sz == (960, 640):
                    time.sleep(5.0)
                    break
            except Exception:
                pass
            time.sleep(0.8)
        else:
            raise RuntimeError(f"Timed out waiting for 960x640 DMP UI after {support.BOOT_WAIT_S:.0f}s")
        svc = Service(path=SVC_SOCK, connect_timeout=5.0)
        print("QMP/SVC connected", flush=True)

        img = open(LUMINOL_BIN, "rb").read()
        write_bytes(svc, TEST_IMG_BUF, img)
        rc = gdb_invoke_run_mem(GDB_PORT, TEST_IMG_VA, len(img))
        diag = read_diag(svc)
        print(f"load rc={rc:#x} status={diag['status']:#x} "
              f"mod={diag['mod_name']!r} load={diag['load_addr']:#x}", flush=True)
        assert rc == 0x4C4D4F4B and diag["status"] == 0x4C4D4F4B
        assert diag["reserved"][0] == 0x554E4D4C

        hook0 = struct.unpack("<2H", read_bytes(svc, LUT_HOOK_VA | 0x80000000, 4))
        play0 = u16(svc, LUT_PLAY_VA | 0x80000000)
        print("original hook/play:", [hex(x) for x in hook0], hex(play0), flush=True)
        assert hook0 == (0xE92D, 0x43F0)
        assert play0 == 0xD013

        ctx = u32(svc, syms["g_ctx"] | 0x80000000)
        g_cfg = syms["g_cfg"]
        global G_CFG_PA, EEP_SHADOW_BEFORE
        G_CFG_PA = (g_cfg & 0x7FFFFFFF) | 0x80000000
        EEP_SHADOW_BEFORE = read_bytes(svc, EEP_SLOT_PA, 64)
        drive = u16(svc, (ctx | 0x80000000) + 6)
        print(f"ctx={ctx:#x} g_cfg={g_cfg:#x} drive={drive:#x}", flush=True)
        assert drive in (0xFF, 0xFFFF)

        sentinels = {}
        for slot in range(5):
            base = SLOT_BASE + slot * SLOT_SIZE
            sentinels[slot] = u16(svc, (base + SLOT_SENTINEL_OFF) | 0x80000000)
        print("slot sentinels:", [hex(x) for x in sentinels.values()], flush=True)

        pairs = load_idx_map()
        cube_cw = os.path.join(ROOT, "playground/Lumix_Tool/luts/CINEWARM.cube")
        cube_bw = os.path.join(ROOT, "playground/Lumix_Tool/luts/BW_HC.cube")
        rgb6_cw = parse_cube(cube_cw)
        rgb6_bw = parse_cube(cube_bw)
        beef_cw = build_beef(rgb6_cw, pairs)
        beef_bw = build_beef(rgb6_bw, pairs)
        print(f"oracle CINEWARM beef crc={zlib.crc32(beef_cw)&0xffffffff:08x} "
              f"BW crc={zlib.crc32(beef_bw)&0xffffffff:08x}", flush=True)

        # ---- Stage cube through the SD fallback path --------------------
        for slot, blob, name in ((1, open(cube_cw, "rb").read(), "CINEWARM"),
                                 (2, open(cube_bw, "rb").read(), "BW_HC")):
            write_bytes(svc, CUBE_BUF_PA, blob)
            stage = struct.pack("<7I", 0x554D4551, 0, 0, 0, 0,
                                CUBE_BUF_PA, len(blob))
            write_bytes(svc, STAGE_PA, stage)
            ret, _ = gdb_call(syms["feat_lut_load_sd_to_slot"], (ctx, slot))
            print(f"load_sd slot{slot} {name} ret={ret}", flush=True)
            assert ret == 0
            got = read_bytes(svc, (SLOT_BASE + slot * SLOT_SIZE) | 0x80000000,
                             SLOT_BEEF_BYTES)
            want = beef_cw if slot == 1 else beef_bw
            diff = sum(1 for a, b in zip(got, want) if a != b)
            print(f"  slot{slot} diff bytes={diff} sentinel="
                  f"{u16(svc, (SLOT_BASE+slot*SLOT_SIZE+SLOT_SENTINEL_OFF)|0x80000000):#x}",
                  flush=True)
            assert got == want, f"0xBEEF mismatch for {name}: {diff} bytes"
            assert u16(svc, (SLOT_BASE + slot * SLOT_SIZE +
                             SLOT_SENTINEL_OFF) | 0x80000000) == sentinels[slot]

        # ---- Apply hook / playback patch ------------------------------
        set_cfg(svc, g_cfg, enable=1, mode=0, play_fix=0)
        ret = apply_lut(svc, ctx, g_cfg)
        hook1 = bytes(read_bytes(svc, LUT_HOOK_VA | 0x80000000, 4))
        play1 = u16(svc, LUT_PLAY_VA | 0x80000000)
        en = read_bytes(svc, syms["g_lut_enabled"] | 0x80000000, 1)[0]
        print(f"apply ret={ret} hook={hook1.hex()} play={play1:#x} enabled={en}",
              flush=True)
        tgt = syms["feat_lut_trampoline"]
        delta = (tgt & ~1) - (LUT_HOOK_VA + 4)
        u = delta & 0x1FFFFFF
        s = (u >> 24) & 1
        i1 = (u >> 23) & 1
        i2 = (u >> 22) & 1
        j1 = ((~i1) ^ s) & 1
        j2 = ((~i2) ^ s) & 1
        want_hook = struct.pack(
            "<HH",
            0xF000 | (s << 10) | ((u >> 12) & 0x3FF),
            0x9000 | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FF),
        )
        assert ret == 0 and hook1 == want_hook
        assert play1 == 0xE013 and en == 1

        set_cfg(svc, g_cfg, play_fix=1)
        ret = apply_lut(svc, ctx, g_cfg)
        play_off = u16(svc, LUT_PLAY_VA | 0x80000000)
        print(f"playback fix OFF ret={ret} play={play_off:#x}", flush=True)
        assert ret == 0 and play_off == 0xD013

        set_cfg(svc, g_cfg, mode=0, play_fix=0)
        ret = apply_lut(svc, ctx, g_cfg)
        assert ret == 0

        # ---- Pixel engines --------------------------------------------
        y_frame, uv_frame = make_frame()
        rgb9_cw = rgb9_from_6bit(rgb6_cw)
        rgb9_bw = rgb9_from_6bit(rgb6_bw)
        write_bytes(svc, LUT_VA_MON_VA | 0x80000000, struct.pack("<I", 1))
        write_bytes(svc, LUT_VA_ID_VA | 0x80000000, struct.pack("<I", 1))

        put_frame(svc, y_frame, uv_frame)
        ret, _ = gdb_call(LUT_HOOK_VA, (DESC_PA,), stop_pc=0x068243C4)
        got_y = read_bytes(svc, FRAME_Y_PA, len(y_frame))
        got_uv = read_bytes(svc, FRAME_UV_PA, len(uv_frame))
        exp_y, exp_uv = sim_fast(rgb9_cw, y_frame, uv_frame, 324, 8)
        t = read_telemetry(svc)
        print(f"fast r0={ret} telem magic={t[0]:#x} calls={t[1]} baked={t[3]} "
              f"w={t[4]} h={t[5]} is_bw={t[10]}", flush=True)
        dy = sum(1 for a, b in zip(got_y, exp_y) if a != b)
        duv = sum(1 for a, b in zip(got_uv, exp_uv) if a != b)
        print(f"  fast Y diff={dy} UV diff={duv}", flush=True)
        assert got_y == exp_y and got_uv == exp_uv
        assert t[0] == 0x4C55543B and t[10] == 0

        set_cfg(svc, g_cfg, mode=1)
        assert apply_lut(svc, ctx, g_cfg) == 0
        put_frame(svc, y_frame, uv_frame)
        gdb_call(LUT_HOOK_VA, (DESC_PA,), stop_pc=0x068243C4)
        got_y = read_bytes(svc, FRAME_Y_PA, len(y_frame))
        got_uv = read_bytes(svc, FRAME_UV_PA, len(uv_frame))
        exp_y, exp_uv = sim_lossless(rgb9_cw, y_frame, uv_frame, 324, 8)
        t = read_telemetry(svc)
        dy = sum(1 for a, b in zip(got_y, exp_y) if a != b)
        duv = sum(1 for a, b in zip(got_uv, exp_uv) if a != b)
        print(f"lossless magic={t[0]:#x} Y diff={dy} UV diff={duv}", flush=True)
        assert got_y == exp_y and got_uv == exp_uv
        assert t[0] == 0x4C55543A

        write_bytes(svc, LUT_VA_ID_VA | 0x80000000, struct.pack("<I", 2))
        put_frame(svc, y_frame, uv_frame)
        gdb_call(LUT_HOOK_VA, (DESC_PA,), stop_pc=0x068243C4)
        got_y = read_bytes(svc, FRAME_Y_PA, len(y_frame))
        got_uv = read_bytes(svc, FRAME_UV_PA, len(uv_frame))
        exp_y, exp_uv = sim_bw(rgb9_bw, y_frame, uv_frame, 324, 8)
        t = read_telemetry(svc)
        dy = sum(1 for a, b in zip(got_y, exp_y) if a != b)
        print(f"bw magic={t[0]:#x} is_bw={t[10]} Y diff={dy} "
              f"UV zero={got_uv == bytes(len(got_uv))}", flush=True)
        assert got_y == exp_y and got_uv == bytes(len(got_uv))
        assert t[10] == 1

        # ---- Skip conditions ------------------------------------------
        write_bytes(svc, LUT_VA_ID_VA | 0x80000000, struct.pack("<I", 1))
        write_bytes(svc, CANARY_PA, bytes(256))
        desc = bytearray(256)
        struct.pack_into("<I", desc, 4, CANARY_PA)
        struct.pack_into("<I", desc, 8, CANARY_PA + 128)
        struct.pack_into("<I", desc, 32, 16)
        struct.pack_into("<I", desc, 36, 8)
        struct.pack_into("<I", desc, 40, 16)
        struct.pack_into("<I", desc, 44, 16)
        struct.pack_into("<I", desc, 68, 1)
        write_bytes(svc, CANARY_DESC_PA, desc)

        def hook_direct(mon=1, out_jpeg=0, packed=0, sampling=1, ch=0, w=16,
                        h=8, y_addr=CANARY_PA, uv_addr=CANARY_PA + 128):
            write_bytes(svc, LUT_VA_MON_VA | 0x80000000, struct.pack("<I", mon))
            d = bytearray(read_bytes(svc, CANARY_DESC_PA, 256))
            struct.pack_into("<I", d, 0, ch)
            struct.pack_into("<I", d, 4, y_addr)
            struct.pack_into("<I", d, 8, uv_addr)
            struct.pack_into("<I", d, 20, out_jpeg)
            struct.pack_into("<I", d, 32, w)
            struct.pack_into("<I", d, 36, h)
            struct.pack_into("<I", d, 40, w)
            struct.pack_into("<I", d, 44, w)
            struct.pack_into("<I", d, 60, packed)
            struct.pack_into("<I", d, 68, sampling)
            write_bytes(svc, CANARY_DESC_PA, d)
            return gdb_call(syms["feat_lut_cdu_hook"],
                            (CANARY_DESC_PA, 0x12345678))[0]

        write_bytes(svc, CANARY_PA, bytes([0xAA]) * 256)
        before = read_bytes(svc, CANARY_PA, 256)
        hook_direct(mon=0)
        assert read_bytes(svc, CANARY_PA, 256) == before
        t = read_telemetry(svc)
        print("skip va_mon=0 calls", t[1], "magic", hex(t[0]), flush=True)

        hook_direct(mon=1, out_jpeg=0x10000000)
        assert read_bytes(svc, CANARY_PA, 256) == before
        print("skip out_jpeg=0x10000000 ok", flush=True)

        hook_direct(mon=1, packed=1)
        assert read_bytes(svc, CANARY_PA, 256) == before
        hook_direct(mon=1, sampling=0)
        assert read_bytes(svc, CANARY_PA, 256) == before
        hook_direct(mon=1, ch=1)
        assert read_bytes(svc, CANARY_PA, 256) == before
        print("skip descriptor rejects ok", flush=True)

        t0 = read_telemetry(svc)
        hook_direct(mon=1, w=320, h=8, y_addr=CANARY_PA,
                    uv_addr=CANARY_PA + 320 * 8)
        first = read_bytes(svc, CANARY_PA, 320 * 8 * 2)
        t1 = read_telemetry(svc)
        hook_direct(mon=1, w=320, h=8, y_addr=CANARY_PA,
                    uv_addr=CANARY_PA + 320 * 8)
        second = read_bytes(svc, CANARY_PA, 320 * 8 * 2)
        t2 = read_telemetry(svc)
        print(f"thumb dedup calls {t1[1]}->{t2[1]} equal={first == second} "
              f"last_thumb={t2[2]:#x}", flush=True)
        assert first == second
        assert t1[1] == t0[1] + 1 and t2[1] == t1[1] + 1

        # restore normal monitoring state
        write_bytes(svc, LUT_VA_MON_VA | 0x80000000, struct.pack("<I", 1))
        write_bytes(svc, LUT_VA_ID_VA | 0x80000000, struct.pack("<I", 1))

        # ---- UI screenshot -------------------------------------------
        live = False
        for attempt in range(5):
            send_key(q, "backspace", 400, 1.5)
            send_key(q, "a", 400, 4.0)
            png = shot(q, f"10_live_{attempt}")
            im = Image.open(png).convert("RGB")
            bright = sum(1 for y in range(585, 630, 2)
                         for x in range(120, 170, 2)
                         if sum(im.getpixel((x, y))) > 500)
            print(f"live {attempt} bright={bright}", flush=True)
            if bright > 50:
                live = True
                break
        assert live

        menu = False
        for attempt in range(10):
            send_key(q, "ret", 400, 2.5)
            png = shot(q, f"11_menu_{attempt}")
            r, g, b = Image.open(png).convert("RGB").getpixel((60, 355))
            print(f"menu {attempt} sidebar=({r},{g},{b})", flush=True)
            if r < 10 and g < 10 and b < 10:
                menu = True
                time.sleep(0.8)
                break
        assert menu

        highlighted = False
        # Official menu resumes at a position that varies with boot timing (seen 3..5 rows
        # above the target), so allow a full lap of the Setup->Other list.
        for attempt in range(9):
            send_key(q, "down", 380, 1.0)
            for poll in range(3):
                png = shot(q, f"12_hook_{attempt}")
                r, g, b = Image.open(png).convert("RGB").getpixel((650, 520))
                print(f"hook row {attempt}.{poll} highlight=({r},{g},{b})", flush=True)
                if r > 200 and g > 140 and b < 60:
                    highlighted = True
                    break
                time.sleep(0.5)
            if highlighted:
                break
        assert highlighted

        entered = False
        for attempt in range(3):
            send_key(q, "ret", 500, 1.5)
            if read_diag(svc)["reserved"][4] != 0:
                entered = True
                break
        assert entered
        shot(q, "13_hub")
        hub_probe = os.path.join(OUT_DIR, "_hub_probe.ppm")
        support.hub_select_row(q, 4, hub_probe)
        shot(q, "14_hub_lut")
        send_key(q, "ret", 400, 1.5)
        shot(q, "15_lut_page")
        for _ in range(4):
            send_key(q, "down", 360, 0.9)
        shot(q, "16_lut_rows")
        send_key(q, "ret", 400, 1.5)  # load LUT action (SD/CINEWARM/...)
        shot(q, "17_lut_action")

        # Configure LUT through its own page: the "Save & Exit" row is gone, so
        # the Hub only becomes dirty if a sub-page reports a change, and BACK
        # (any exit) is what writes the SD record.
        # sel is on row 4 (Load) now -> walk up to row 0 (master switch).
        for _ in range(4):
            send_key(q, "up", 360, 0.8)
        # The Hub only becomes dirty when a sub-page reports a change, and the
        # "Save & Exit" row no longer exists, so the save path is exercised by
        # toggling the switch OFF then back ON (ends ON, dirty=1).
        en0 = read_bytes(svc, G_CFG_PA + 0x20, 1)[0]
        send_key(q, "ret", 400, 2.0)
        en1 = read_bytes(svc, G_CFG_PA + 0x20, 1)[0]
        print(f"LUT enable toggle {en0}->{en1}", flush=True)
        assert en1 == (1 - en0), "LUT enable did not toggle"
        send_key(q, "ret", 400, 2.0)
        en2 = read_bytes(svc, G_CFG_PA + 0x20, 1)[0]
        print(f"LUT enable toggle {en1}->{en2}", flush=True)
        assert en2 == 1, "LUT enable must end ON"
        shot(q, "17b_lut_on")
        # row 1 = engine; must end on LOSSLESS (mode 1) for the saved record.
        send_key(q, "down", 360, 0.9)
        for _ in range(3):
            if read_bytes(svc, G_CFG_PA + 0x21, 1)[0] == 1:
                break
            send_key(q, "ret", 400, 1.6)
        shot(q, "17c_lut_mode")
        assert read_bytes(svc, G_CFG_PA + 0x21, 1)[0] == 1, "LUT mode did not stick"
        # LUT page -> BACK returns to the Hub -> BACK again exits (= save).
        send_key(q, "esc", 400, 1.4)
        send_key(q, "esc", 400, 2.5)
        shot(q, "18_after_save")

        # ---- SD-only persistence: live record is g_cfg; shadow must stay stock
        eep = read_bytes(svc, G_CFG_PA, 64)
        magic, ver, size, count, crc = struct.unpack_from("<IHHII", eep, 0)
        sent = u16(svc, EEP_SENTINEL_PA)
        shadow_now = read_bytes(svc, EEP_SLOT_PA, 64)
        calc = zlib.crc32(eep[16:64]) & 0xFFFFFFFF
        print(f"g_cfg/SD magic={magic:#x} ver={ver} size={size} count={count} "
              f"crc={crc:#x} calc={calc:#x} sent={sent:#x} shadow_untouched="
              f"{shadow_now == EEP_SHADOW_BEFORE} "
              f"lut={eep[0x20]} mode={eep[0x21]} fix={eep[0x22]}", flush=True)
        assert magic == 0x46434D4C and ver == 1 and size == 64
        assert crc == calc
        assert sent == 0xDF19
        assert eep[0x20] == 1 and eep[0x21] == 1 and eep[0x22] == 0
        assert shadow_now == EEP_SHADOW_BEFORE, "eep_ow shadow must stay untouched (SD-only)"

        for slot in range(5):
            now = u16(svc, (SLOT_BASE + slot * SLOT_SIZE +
                            SLOT_SENTINEL_OFF) | 0x80000000)
            assert now == sentinels[slot], (slot, hex(now), hex(sentinels[slot]))
        print("all slot sentinels preserved", flush=True)

        # Disable hook and verify clean restore.
        set_cfg(svc, g_cfg, enable=0)
        assert apply_lut(svc, ctx, g_cfg) == 0
        hook2 = struct.unpack("<2H", read_bytes(svc, LUT_HOOK_VA | 0x80000000, 4))
        play2 = u16(svc, LUT_PLAY_VA | 0x80000000)
        print(f"restored hook={[hex(x) for x in hook2]} play={play2:#x}", flush=True)
        assert hook2 == (0xE92D, 0x43F0) and play2 == 0xD013

        print("PHASE6_LUT_TEST_PASS", flush=True)
        return 0
    finally:
        try:
            from luminol_test_support import capture_guest_state
            capture_guest_state(locals().get("svc"),
                                os.path.join(OUT_DIR, "guest"),
                                globals().get("syms"), tag="phase6")
        except Exception:
            pass
        if q is not None:
            try:
                q({"execute": "quit"})
            except Exception:
                pass
        try:
            proc.wait(timeout=5)
        except Exception:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except Exception:
                proc.kill()


if __name__ == "__main__":
    sys.exit(main())
