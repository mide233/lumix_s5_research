"""Read and decode the payload marker area after a focus-hook round.

Run with the camera in service mode (hold PLAY + AF-ON while powering on).

    micromamba run -n s5re python tools/s5_read_markers.py
    /opt/venv/bin/python tools/s5_read_markers.py

Decodes everything the current payload set can write:
  probe_combo.bin : MK0..MK7 @ 0x8F300010..0x8F30002C
  fat_load.bin    : state/result/size/first @ 0x8F300040, G_* @ 0x8F300050..
  LUMIX.BIN demo  : 0x8F3000A0 / 0x8F3000A4
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S

MARKER_BASE = 0x8F300000
MARKER_LEN = 0xB0

PROBE_ERRS = {
    0xE101: "card_info global is NULL (SD driver not open)",
    0xE103: "ctx struct not found in 0x88AB0000..0x88AB1000",
}

LOADER_STATES = {
    0xB1B1: "started",
    0xB2B2: "BPB parsed",
    0xB0B0: "LOADED + JUMPED",
}

LOADER_ERRS = {
    0xE001: "sector-0 read failed (SDD_Read)",
    0xE002: "no FAT32 partition (need type 0x0B/0x0C)",
    0xE003: "bad BPB (fatsz32/rootclu zero)",
    0xE004: "LUMIX.BIN not in FAT32 root",
    0xE005: "file empty / >184KiB / first<2",
    0xE006: "data-cluster read failed",
    0xE007: "SD ctx invalid",
    0xE008: "SPC > 128 (reformat FAT32 in camera)",
}


def main():
    svc = S.Service(settle=0.002)
    try:
        blob = S.read_bytes(svc, MARKER_BASE, MARKER_LEN)
    finally:
        svc.close()
    words = struct.unpack("<%dI" % (MARKER_LEN // 4), blob)

    def w(i):
        return words[i]

    print("raw 0x8F300000..0x8F3000B0:")
    for i in range(0, MARKER_LEN // 4, 4):
        chunk = " ".join("%08X" % w(j) for j in range(i, min(i + 4, len(words))))
        print("  +0x%02X  %s" % (i * 4, chunk))

    print("\n--- probe_combo (MK0..MK7 @ +0x10) ---")
    mk = [w(4 + i) for i in range(8)]
    if mk[0] == 0xCAFEBABE:
        print("MK0 0x%08X  payload executed" % mk[0])
        print("MK1 0x%08X  ctx (scan-found; %s)" % (mk[1], "OK" if mk[1] else "NOT FOUND"))
        print("MK2 0x%08X  ioctl cmd8 ret (%s)" % (mk[2], "OK" if mk[2] & 0xFF == 0 else "ERR"))
        print("MK3 0x%08X  sector size (%s)" % (mk[3], "OK" if mk[3] == 0x200 else "BAD"))
        print("MK4 0x%08X  SDD_Read ret (%s)" % (mk[4], "OK" if mk[4] & 0xFF == 0 else "ERR"))
        print("MK5 0x%08X  LBA0 first u32" % mk[5])
        print("MK6 0x%08X  boot-sign flag (%s)" % (mk[6], "OK" if mk[6] == 0xAA55AA55 else "no 55AA"))
        print("MK7 0x%08X  u32@0x1FC" % mk[7])
        mk2 = [w(12 + i) for i in range(3)]   # +0x30..0x38
        print("MK8 0x%08X  TTBR0 = L1 page table base %s" % (mk2[0], "(16KB-aligned)" if mk2[0] & 0x3FFF == 0 else "(UNALIGNED?)"))
        print("MK9 0x%08X  TTBCR (N=%d, TTBR1 %s)" % (mk2[1], mk2[1] & 3, "ACTIVE" if mk2[1] & 3 else "off"))
        print("MK10 0x%08X  DACR" % mk2[2])
        print("MK11 0x%08X  global 0x88AB07A4 raw (=card_info in normal mode)" % w(15))
        verdict = (mk[1] != 0 and mk[2] & 0xFF == 0 and mk[3] == 0x200
                   and mk[4] & 0xFF == 0)
        print("PROBE VERDICT: %s" % ("PASS - go fat_load" if verdict else "see markers above"))
    elif mk[0] in PROBE_ERRS:
        print("MK0 0x%08X  %s" % (mk[0], PROBE_ERRS[mk[0]]))
    else:
        print("MK0 0x%08X  probe payload did not run (or markers cleared)" % mk[0])

    print("\n--- fat_load (state @ +0x40) ---")
    state, result, size, first = w(0x10), w(0x11), w(0x12), w(0x13)
    if state & 0xFFFF in LOADER_STATES or result in LOADER_ERRS or state == 0:
        print("state  0x%08X  %s" % (state, LOADER_STATES.get(state & 0xFFFF, "?")))
        if result in LOADER_ERRS:
            print("result 0x%08X  ERROR: %s" % (result, LOADER_ERRS[result]))
        elif result == 0:
            print("result 0x%08X  no error" % result)
        else:
            print("result 0x%08X  ?" % result)
        print("size   %d bytes   first cluster 0x%X" % (size, first))
        print("G_CTX 0x%08X  G_DATA_START 0x%08X  G_SPC %d  G_FAT_START 0x%08X  G_ROOT_CLU 0x%08X"
              % (w(0x14), w(0x18), w(0x19), w(0x1A), w(0x1B)))
        print("  layout words +0x50..+0x6C:",
              " ".join("%08X" % w(0x14 + i) for i in range(8)))
    print("\n--- LUMIX.BIN demo (@ +0xA0) ---")
    d0, d1 = w(0x28), w(0x29)
    if d0 == 0x5A5A5A5A and d1 == 0x1234ABCD:
        print("0x8F3000A0=0x5A5A5A5A  0x8F3000A4=0x1234ABCD")
        print("*** SD-CARD SIDELOAD PROVEN: camera executed a binary it read from the card ***")
    elif d0 or d1:
        print("0x8F3000A0=0x%08X  0x8F3000A4=0x%08X (unexpected)" % (d0, d1))
    else:
        print("demo markers empty")


if __name__ == "__main__":
    main()
