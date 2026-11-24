"""Offline AES-key verification against the official V29 container.

For a candidate 16-byte key: AES-128-CBC decrypt a flags=3 partition entry
(IV = entry+0x3C) and compare SHA-256 with the value stored in the signed
partition table. A match proves the key with zero camera risk.

Self-tests built in:
  --check-parser : verify the parser using a flags=2 plaintext entry
                   (fileinfo #22) whose stored bytes must hash to the table SHA
                   without any decryption.
  default        : try the three live slots (from output/s5_aes_key_region.bin
                   +0x88/+0x98/+0xA8) plus every 16-byte window of the region.

Usage:
  /opt/venv/bin/python tools/verify_aes_key.py                 # slots + windows
  /opt/venv/bin/python tools/verify_aes_key.py --entry zboot
  /opt/venv/bin/python tools/verify_aes_key.py --key AABBCC..  # hex key
  /opt/venv/bin/python tools/verify_aes_key.py --check-parser
"""
import hashlib
import os
import struct
import sys

from Crypto.Cipher import AES

CONTAINER = 'official_firmware/S5___V29.bin'
KEY_REGION_FILE = 'output/s5_aes_key_region.bin'
SLOTS = (0x88, 0x98, 0xA8)

# table layout per KEY_AND_UPDATE_ASSESSMENT.md §1.1
TABLE_NAME0 = 0x2EC          # file offset of entry0 name
ENTRY_STRIDE = 92            # 0x5C
ENTRY = {
    'name': 0x00, 'tag32': 0x0C, 'size': 0x10, 'flash_off': 0x14,
    'flags': 0x18, 'sha': 0x1C, 'iv': 0x3C,
}


def entries(blob):
    n = struct.unpack_from('<I', blob, 0x2E8)[0]   # N @ header copy in signed area
    out = []
    for i in range(n):
        base = TABLE_NAME0 + i * ENTRY_STRIDE
        name = blob[base:base + 12].rstrip(b'\0').decode('latin1')
        out.append({
            'i': i, 'name': name,
            'tag32': struct.unpack_from('<I', blob, base + ENTRY['tag32'])[0],
            'size': struct.unpack_from('<I', blob, base + ENTRY['size'])[0],
            'flags': blob[base + ENTRY['flags']],
            'sha': blob[base + ENTRY['sha']:base + ENTRY['sha'] + 32],
            'iv': blob[base + ENTRY['iv']:base + ENTRY['iv'] + 16],
        })
    return out


def data_offset(e):
    return 0x200 + e['tag32'] + 0x200      # 0x200 header + tag32 == file offset used in the report


def try_key(blob, e, key):
    """AES-CBC decrypt the entry payload and compare SHA-256. Returns True on match."""
    off = 0x200 + e['tag32']               # == the 文件偏移 listed in the report
    size = e['size'] & ~0xF
    ct = blob[off:off + size]
    if len(ct) < size:
        return False
    if e['flags'] & 1:
        pt = AES.new(key, AES.MODE_CBC, e['iv']).decrypt(ct)
    else:
        pt = ct
    return hashlib.sha256(pt[:e['size']]).digest() == e['sha']


def main():
    blob = open(CONTAINER, 'rb').read()
    ents = entries(blob)
    by_name = {e['name']: e for e in ents}

    if '--check-parser' in sys.argv:
        # flags=2 stored-plaintext entries must hash to their table SHA as-is
        ok = 0
        for name in ('fileinfo', 'menu_save'):
            e = by_name[name]
            off = 0x200 + e['tag32']
            stored = blob[off:off + e['size']]
            match = hashlib.sha256(stored).digest() == e['sha']
            print("%-10s flags=%d size=%#x stored-SHA==table-SHA: %s"
                  % (name, e['flags'], e['size'], match))
            ok += match
        print("parser self-test: %s" % ("PASS" if ok == 2 else "FAIL"))
        return

    name = 'zboot'
    if '--entry' in sys.argv:
        name = sys.argv[sys.argv.index('--entry') + 1]
    e = by_name[name]
    print("entry %d %s size=%#x flags=%d" % (e['i'], e['name'], e['size'], e['flags']))

    keys = []
    if '--key' in sys.argv:
        keys.append(bytes.fromhex(sys.argv[sys.argv.index('--key') + 1]))
    else:
        region = open(KEY_REGION_FILE, 'rb').read()
        for off in SLOTS:
            keys.append(('slot+0x%02X' % off, region[off:off + 16]))
        for off in range(0, len(region) - 15):
            keys.append(('win+0x%02X' % off, region[off:off + 16]))

    for item in keys:
        label, key = item if isinstance(item, tuple) else ('--key', item)
        if len(key) != 16 or len(set(key)) < 2:
            continue
        if try_key(blob, e, key):
            print("*** KEY FOUND [%s]: %s" % (label, key.hex()))
            return
    print("no candidate matched entry '%s'" % name)


if __name__ == "__main__":
    main()
