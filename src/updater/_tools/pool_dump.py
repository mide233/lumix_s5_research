#!/usr/bin/env python3
"""Dump u32 literal pool values + verify strings for the updater module."""
import struct

BASE = 0x06280000
BIN = "/work/output/decrypted/program.bin"

with open(BIN, "rb") as f:
    data = f.read()

def u32(va):
    off = va - BASE
    return struct.unpack_from("<I", data, off)[0]

def cstr(va, maxlen=48):
    off = va - BASE
    if not (0 <= off < len(data)):
        return None
    end = data.find(b"\x00", off, off + maxlen)
    if end < 0:
        return None
    try:
        return data[off:end].decode("ascii")
    except UnicodeDecodeError:
        return None

print("== pool region 0x6867720..0x6867798 (u32 view + in-place strings) ==")
for va in range(0x06867720, 0x06867798, 4):
    v = u32(va)
    inpl = cstr(va)
    tag = ""
    if inpl and all(0x20 <= ord(c) < 0x7f for c in inpl) and len(inpl) >= 2:
        tag = '   in-place="%s"' % inpl
    print("  0x%08x: 0x%08x%s" % (va, v, tag))

print()
print("== named DAT targets ==")
targets = {
    "DAT_06867724": 0x06867724,
    "s_USBCHARGE_06867734": 0x06867734,
    "DAT_06867740": 0x06867740,
    "DAT_06867744": 0x06867744,
    "pcRam06867748": 0x06867748,
    "iRam0686774c": 0x0686774c,
    "uRam06867750": 0x06867750,
    "uRam06867754": 0x06867754,
    "uRam06867758": 0x06867758,
    "s_loader1_0686775c": 0x0686775c,
    "s_loader2_06867764": 0x06867764,
    "s_loader3_0686776c": 0x0686776c,
    "s_program_06867774": 0x06867774,
    "s_storage_0686777c": 0x0686777c,
    "0x6867784": 0x06867784,
    "0x6867788": 0x06867788,
    "0x6867790": 0x06867790,
    "DAT_06867b88": 0x06867b88,
    "0x6867b8c(EXTF?)": 0x06867b8c,
    "0x6867b98(RLXU?)": 0x06867b98,
    "0x6867ba4(INT?)": 0x06867ba4,
    "s_eep_fix_06867bac": 0x06867bac,
    "s_eep_act_a_06867bb4": 0x06867bb4,
    "s_eep_act_b_06867bc0": 0x06867bc0,
    "s_history_06867bcc": 0x06867bcc,
    "s_lens_hist_06867bd4": 0x06867bd4,
    "s_fileinfo_06867be0": 0x06867be0,
    "s_ninsho_db_06867bec": 0x06867bec,
    "s_wifi_info_06867bf8": 0x06867bf8,
    "s_menu_save_06867c04": 0x06867c04,
    "uRam06867c10": 0x06867c10,
    "iRam06867c14": 0x06867c14,
    "uRam06867c18": 0x06867c18,
    "DAT_06867c1c": 0x06867c1c,
    "DAT_06867c20": 0x06867c20,
    "DAT_06867e1c": 0x06867e1c,
    "DAT_06867e20": 0x06867e20,
}
for name, va in targets.items():
    v = u32(va)
    inpl = cstr(va)
    print("  %-24s @0x%08x = 0x%08x   in-place=%r" % (name, va, v, inpl))

print()
print("== error bases / misc DAT ==")
misc = {
    "DAT_066bddc0": 0x066bddc0,
    "DAT_068f9148": 0x068f9148,
    "DAT_068c7384": 0x068c7384,
    "DAT_068c6da8": 0x068c6da8,
    "DAT_0686057c": 0x0686057c,
    "DAT_06860a8c": 0x06860a8c,
    "DAT_0686093c": 0x0686093c,
    "DAT_0686095c": 0x0686095c,
    "DAT_0685c9d0": 0x0685c9d0,
    "DAT_0685c9d4": 0x0685c9d4,
    "DAT_06449270": 0x06449270,
    "DAT_0681efc0": 0x0681efc0,
    "DAT_0681eb7c": 0x0681eb7c,
    "DAT_0681efb0": 0x0681efb0,
    "DAT_068c38d0": 0x068c38d0,
    "DAT_068c71cc": 0x068c71cc,
    "DAT_068c75bc": 0x068c75bc,
    "DAT_066c2484": 0x066c2484,
    "DAT_066c2488": 0x066c2488,
    "DAT_066c248c": 0x066c248c,
    "DAT_066c2490": 0x066c2490,
}
for name, va in misc.items():
    print("  %-16s @0x%08x = 0x%08x" % (name, va, u32(va)))

print()
print("== update control block 0x06318000 (static initial image) ==")
off = 0x06318000 - BASE
print("  u32[0..8]:", " ".join("%08x" % struct.unpack_from('<I', data, off + 4 * i)[0] for i in range(8)))
print("  u16[0..0x1a]:", " ".join("%04x" % struct.unpack_from('<H', data, off + 2 * i)[0] for i in range(0x1b)))
