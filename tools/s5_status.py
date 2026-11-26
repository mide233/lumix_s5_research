"""Read-only status check for the S5 service interface.

Run with the camera in service mode (hold PLAY + AF-ON while powering on).

    micromamba run -n s5re python tools/s5_status.py

Reads:
  0x863B0000  body version (u16)
  0x8631801A  update-signature flag (u16; 0=verify, 1=skip)
  0x86E35100  28 x 32-byte sound table
  0x8647994C  focus-sound wrapper hook bytes
  0x8F300000  payload marker area
"""
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
if os.environ.get("S5_SVC_BACKEND", "usb") == "qemu":
    import s5svc_qemu as S
else:
    import s5svc_linux as S

BODY_VERSION = 0x863B0000
SIG_FLAG = 0x8631801A
SOUND_TABLE = 0x86E35100
HOOK = 0x8647994C
MARKER = 0x8F300000


def main():
    svc = S.Service(settle=0.002)
    try:
        ver = struct.unpack("<H", S.read_bytes(svc, BODY_VERSION, 2))[0]
        flag = struct.unpack("<H", S.read_bytes(svc, SIG_FLAG, 2))[0]
        hook = S.read_bytes(svc, HOOK, 8)
        marker = S.read_bytes(svc, MARKER, 16)
        print("body version : 0x%04X" % ver)
        print("sig flag     : 0x%04X" % flag)
        print("hook bytes   : %s" % hook.hex())
        print("marker       : %s" % marker.hex())
        table = S.read_bytes(svc, SOUND_TABLE, 28 * 32)
        print("sound table  :")
        for i in range(28):
            e = table[i * 32:(i + 1) * 32]
            sid, addr = struct.unpack_from("<II", e, 0)
            length = struct.unpack_from("<I", e, 0x14)[0]
            print("  %2d id=%-2d addr=0x%08X bytes=%-7d samples=%-6d"
                  % (i, sid, addr, length, length // 2))
    finally:
        svc.close()


if __name__ == "__main__":
    main()
