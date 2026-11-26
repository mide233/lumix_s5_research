#!/usr/bin/env python
"""S5 5-round AES key scan (GM1/GX9-style reduced-round AES hypothesis).

The prior lumix-firmware-research recovered GM1/GX9 firmware keys and showed
Panasonic containers use REDUCED 5-round AES (panasonic_aes5.c). All earlier
S5 slot/candidate verifications used standard 10-round AES and failed.

Phase 1: re-test the three live key slots + every 16B window of the 0x88AB4E00
         region (241 windows) with rounds=5 (and 10 as control) against two
         known-plaintext probes (music, zboot).
Phase 2 (optional --full): scan every <=16MB dump in output/ as key windows.

Each probe checks the first CBC block: (D(ct0, key, rounds) ^ iv)[:4] == magic.
Every hit is verified by a full CBC decrypt + SHA-256 against the V29 table.

Usage:
  /opt/venv/bin/python tools/s5_5round_scan.py            # phase 1 only
  /opt/venv/bin/python tools/s5_5round_scan.py --full     # phase 1 + 2
"""
import ctypes as C
import hashlib
import json
import struct
import sys
from pathlib import Path

sys.path.insert(0, 'notes/repos/lumix-firmware-research/tools')
from panasonic_buffer_key_check import HostCodec  # noqa: E402

ROOT = Path('.')
CONTAINER = ROOT / 'official_firmware/S5___V29.bin'
OUT = ROOT / 'output/s5_5round_scan_result.json'


def load_entries(blob):
    n = struct.unpack_from('<I', blob, 0x2E8)[0]
    ents = {}
    for i in range(n):
        e = 0x2EC + i * 92
        name = blob[e:e + 12].split(b'\0')[0].decode()
        tag32, size = struct.unpack_from('<II', blob, e + 0x0C)
        ents[name] = (tag32, size, blob[e + 0x1C:e + 0x3C], blob[e + 0x3C:e + 0x4C])
    return ents


def main():
    full = '--full' in sys.argv
    blob = CONTAINER.read_bytes()
    ents = load_entries(blob)

    music = ents['music']
    zboot = ents['zboot']
    m_off, m_size, m_sha, m_iv = music
    z_off, z_size, z_sha, z_iv = zboot
    m_ct = blob[0x200 + m_off:0x200 + m_off + m_size]
    z_ct = blob[0x200 + z_off:0x200 + z_off + z_size]
    m_plain = (ROOT / 'analysis/k32/music_v29_plain.bin').read_bytes()
    z_plain = (ROOT / 'output/s5_boot_region_ram.bin').read_bytes()[0x20000:0x20800]
    assert hashlib.sha256(m_plain).digest() == m_sha, 'music plaintext mismatch'
    assert hashlib.sha256(z_plain).digest() == z_sha, 'zboot plaintext mismatch'

    probes = [
        {'name': 'music', 'ciphertext': m_ct[:16], 'iv': m_iv, 'magic': m_plain[:4],
         'full_ct': m_ct, 'full_sha': m_sha},
        {'name': 'zboot', 'ciphertext': z_ct[:16], 'iv': z_iv, 'magic': z_plain[:4],
         'full_ct': z_ct, 'full_sha': z_sha},
    ]

    tmp = Path('output/_s5codec')
    tmp.mkdir(parents=True, exist_ok=True)
    codec = HostCodec(tmp)
    print('[+] host codec compiled, self-test ok')

    def verify(key, rounds):
        """Full CBC decrypt + SHA for every probe. Returns list of matched names."""
        ok = []
        for p in probes:
            out = (C.c_ubyte * len(p['full_ct']))()
            src = (C.c_ubyte * len(p['full_ct'])).from_buffer_copy(p['full_ct'])
            k = (C.c_ubyte * 16).from_buffer_copy(key)
            v = (C.c_ubyte * 16).from_buffer_copy(p['iv'])
            if codec.decrypt(src, len(p['full_ct']), out, k, v, rounds) != 1:
                continue
            if hashlib.sha256(bytes(out)).digest() == p['full_sha']:
                ok.append(p['name'])
        return ok

    results = {'phase1': [], 'phase2': [], 'verified': []}

    # ---- Phase 1: slots + aes_key_region windows --------------------------
    region = (ROOT / 'output/s5_aes_key_region.bin').read_bytes()
    cands = []
    for off, tag in ((0x88, 'slot88'), (0x98, 'slot98'), (0xA8, 'slotA8')):
        cands.append((region[off:off + 16], f'{tag}@0x{off:02x}'))
    for off in range(0, len(region) - 15):
        cands.append((region[off:off + 16], f'region@0x{off:02x}'))
    # base64-ish token variants
    import base64
    for off in range(0xA8, 0xF4):
        frag = region[off:off + 16]
        if all(32 <= b < 127 for b in frag):
            cands.append((base64.b64decode(frag + b'=' * ((4 - len(frag) % 4) % 4))[:16] if len(frag) % 4 == 0 else frag, f'b64@0x{off:02x}'))
    print(f'[+] phase1: {len(cands)} candidates (3 slots + region windows + b64 variants)')

    for key, tag in cands:
        if len(key) < 16:
            continue
        key = key[:16]
        for rounds in (5, 10):
            hits = []
            for p in probes:
                out = (C.c_ubyte * 16)()
                src = (C.c_ubyte * 16).from_buffer_copy(p['ciphertext'])
                k = (C.c_ubyte * 16).from_buffer_copy(key)
                v = (C.c_ubyte * 16).from_buffer_copy(p['iv'])
                if codec.decrypt(src, 16, out, k, v, rounds) != 1:
                    continue
                if bytes(out[:4]) == p['magic']:
                    hits.append(p['name'])
            if hits:
                full_ok = verify(key, rounds)
                print(f'  HIT rounds={rounds} {tag} key={key.hex()} probes={hits} full={full_ok}')
                results['phase1'].append({'tag': tag, 'key': key.hex(), 'rounds': rounds,
                                          'probes': hits, 'full_verify': full_ok})
                if full_ok:
                    results['verified'].append({'tag': tag, 'key': key.hex(), 'rounds': rounds})
    print(f"[*] phase1 done: {len(results['phase1'])} first-block hits, "
          f"{len(results['verified'])} fully verified")

    # ---- Phase 2: full window scan over output dumps ----------------------
    if full:
        windows = [
            's5_program_ram.bin', 's5_program_ram_after.bin', 's5_postboot_ram.bin',
            's5_rootfs1_ram.bin', 's5_rootfs2_ram.bin', 's5_low_ram.bin',
            's5_scratch_8m.bin', 's5_flash_A_0_2MB.bin', 's5_flash_image3.bin',
            's5_flash_loader2_real.bin', 's5_flash_B_3B0000.bin', 's5_flash_C_3B00000.bin',
            's5_loader_region_ram.bin', 's5_boot_region_ram.bin', 's5_boot23_ram.bin',
            's5_loader_gap_ram.bin', 's5_osd_a_1m.bin', 's5_loader3_ram.bin',
            's5_flash_loader3_plain.bin', 's5_mmu_l1_table.bin', 's5_aes_key_region.bin',
        ]
        ct = b''.join(p['ciphertext'] for p in probes)
        ivs = b''.join(p['iv'] for p in probes)
        magics = b''.join(p['magic'] for p in probes)

        def arr(data):
            return (C.c_ubyte * len(data)).from_buffer_copy(data)

        positions, tags = (C.c_uint32 * 1024)(), (C.c_uint32 * 1024)()
        for fname in windows:
            path = ROOT / 'output' / fname
            if not path.exists():
                continue
            data = path.read_bytes()
            if len(data) < 16 or len(data) > 16 * 1024 * 1024:
                print(f'[-] skip {fname} ({len(data)}B)')
                continue
            count = codec.magic_scan(arr(data), len(data), arr(ct), arr(ivs),
                                    arr(magics), len(probes), positions, tags, 1024)
            if count == C.c_size_t(-1).value:
                print(f'[-] {fname}: hit capacity exceeded')
                continue
            print(f'[*] {fname}: {count} raw hits' if count else f'[*] {fname}: 0')
            for i in range(count):
                pos, tg = positions[i], tags[i]
                key = data[pos:pos + 16]
                rounds, probe_idx = (tg >> 16) & 0xFFFF, tg & 0xFFFF
                pname = probes[probe_idx]['name']
                full_ok = verify(key, rounds)
                results['phase2'].append({
                    'file': fname, 'offset': pos, 'key': key.hex(),
                    'rounds': rounds, 'probe': pname, 'full_verify': full_ok})
                mark = ' *** VERIFIED ***' if full_ok else ''
                print(f'    {fname}+0x{pos:x} key={key.hex()} rounds={rounds} probe={pname}{mark}')
                if full_ok:
                    results['verified'].append({
                        'file': fname, 'offset': pos, 'key': key.hex(), 'rounds': rounds})

    OUT.write_text(json.dumps(results, indent=2))
    print(f'[+] results -> {OUT}')
    if results['verified']:
        print('\n[!] KEY RECOVERED:')
        for v in results['verified']:
            print('   ', v)
    else:
        print('\n[-] no verified key found')


if __name__ == '__main__':
    main()
