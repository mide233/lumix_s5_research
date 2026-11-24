"""Round-1 combined session: capture never-dumped regions, then push the probe.

Run as soon as the camera is in service mode with USB connected:

    /opt/venv/bin/python tools/s5_round1.py            # reads + push probe
    /opt/venv/bin/python tools/s5_round1.py --no-push  # reads only

Steps in one USB session:
  1. read the AES key slot region 0x88AB4E00..0x88AB4F00  (48 B of key slots
     per KEY_AND_UPDATE_ASSESSMENT.md §0.3)
  2. dump 1 MiB at 0x82300000 (zboot jump target, never dumped)
  3. push output/probe_combo.bin + install the focus hook (unless --no-push)

Then the user does the ritual: warm reboot to NORMAL mode, half-press,
back to service mode (PLAY+AF-ON), reconnect USB, run s5_read_markers.py.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import s5svc_linux as S

KEY_REGION = 0x88AB4E00
KEY_LEN = 0x100
BOOT_STAGE = 0x82300000
BOOT_LEN = 0x100000
SLOTS = (0x88, 0x98, 0xA8)              # 16-byte key slots inside the region


def main():
    do_push = "--no-push" not in sys.argv
    svc = S.Service(settle=0.002)
    try:
        blob = S.read_bytes(svc, KEY_REGION, KEY_LEN)
        open('output/s5_aes_key_region.bin', 'wb').write(blob)
        print("=== key slot region 0x%08X..0x%08X ===" % (KEY_REGION, KEY_REGION + KEY_LEN))
        for i in range(0, KEY_LEN, 16):
            row = blob[i:i + 16]
            hx = " ".join("%02X" % b for b in row)
            asc = "".join(chr(b) if 32 <= b < 127 else "." for b in row)
            print("  0x%08X: %s  %s" % (KEY_REGION + i, hx, asc))
        for off in SLOTS:
            k = blob[off:off + 16]
            hx = " ".join("%02X" % b for b in k)
            print("slot +0x%02X (0x%08X): %s" % (off, KEY_REGION + off, hx))

        boot = S.read_bytes(svc, BOOT_STAGE, BOOT_LEN)
        open('output/s5_boot23_ram.bin', 'wb').write(boot)
        nz = sum(1 for b in boot if b)
        print("\n0x%08X 1MiB dumped -> output/s5_boot23_ram.bin (nonzero %d/1048576)"
              % (BOOT_STAGE, nz))
        print("head 64: %s" % boot[:64].hex())
    finally:
        svc.close()

    if do_push:
        import s5_load_program as L
        print("\n=== pushing probe_combo.bin ===")
        L.cmd_push('output/probe_combo.bin')
        print("""
NOW DO THE RITUAL:
  1. warm-reboot the camera into NORMAL mode (normal shutdown, then power on;
     do NOT pull the battery)
  2. half-press the shutter once (focus sound silent = payload took over)
  3. power off, then hold PLAY + AF-ON and power on -> service mode
  4. connect USB and tell the assistant; markers will be read with
     tools/s5_read_markers.py""")
    else:
        print("\nreads done (--no-push: hook untouched).")


if __name__ == "__main__":
    main()
