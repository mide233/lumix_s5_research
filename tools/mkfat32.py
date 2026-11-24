#!/usr/bin/env python3
"""Deterministic FAT32 test-card image builder for emulating fat_load.bin.

Semantics mirrored 1:1 from payloads/fat_load.c (the shipped binary):
  k_name        = "LUMIX   BIN" (11 bytes)
  VBR probe     : u16@11==512 && u8@13>=1 && u32@36!=0  -> partitionless card (lba=0)
  MBR scan      : type@446+i*16+4 in {0x0B,0x0C}, LBA@+8
  BPB           : spc@13 (1..128), reserved@14, nfats@16, fatsz32@36, rootclu@44
  FAT entry     : sector FAT_START+(c*4)/512, offset (c*4)%512, & 0x0FFFFFFF
  cluster sector: DATA_START + (c-2)*spc
  dir entry     : 0x00 end-of-dir (per cluster), 0xE5 deleted, attr&0x3F==0x0F LFN,
                  name 11B exact, first_clu = u16@26 | u16@20<<16, size u32@28
  OUT_MAX       = 0x2E000 (184320)

All numbers chosen so the payload's bounds/chain caps are exercised:
  card 16 MiB (32768 sectors), partition LBA 2048, reserved 32, nfats 2,
  fatsz32 32, spc 8 (4 KiB clusters), rootclu 2, DATA at partition+96.
"""
import struct

SEC = 512
CARD_SECTORS = 32768          # 16 MiB card
PART = 2048
RS = 32                       # reserved sectors
NF = 2                        # FAT copies
FSZ = 32                      # sectors per FAT
SPC = 8                       # sectors per cluster (4 KiB)
DATA_REL = RS + NF * FSZ      # 96, partition-relative
OUT_MAX = 0x2E000

EOC = 0x0FFFFFFF


def make_pattern(size, seed=0xA5000000):
    """Recognizable file content: dword[i] = seed ^ (offset)."""
    out = bytearray()
    for off in range(0, size, 4):
        n = min(4, size - off)
        out += struct.pack('<I', (seed ^ off) & 0xFFFFFFFF)[:n]
    return bytes(out)


def _short(name11, attr, first_clu, size, deleted=False):
    e = bytearray(32)
    if deleted:
        e[0] = 0xE5
        e[1:11] = name11[1:].ljust(10)[:10]
    else:
        e[0:11] = name11
    e[11] = attr
    struct.pack_into('<I', e, 20, first_clu >> 16)   # cluster high
    struct.pack_into('<H', e, 26, first_clu & 0xFFFF)  # cluster low
    struct.pack_into('<I', e, 28, size)
    return bytes(e)


def _vol_label():
    e = bytearray(32)
    e[0:11] = b'TESTVOLUME'
    e[11] = 0x08
    return bytes(e)


def _lfn_pair():
    """Two LFN entries + a short entry for a long-named file (parser must skip)."""
    l1 = bytearray(32)
    l1[0] = 0x41                       # seq 1 | 0x40 (last)
    l1[11] = 0x0F
    name1 = 'Readme.txt.lon'.encode('utf-16le')[:26]
    l1[1:1 + len(name1)] = name1
    l2 = bytearray(32)
    l2[0] = 0x02
    l2[11] = 0x0F
    name2 = 'g.txt'.encode('utf-16le')
    l2[1:1 + len(name2)] = name2
    short = _short(b'README  TXT', 0x20, 60, 100)
    return bytes(l1) + bytes(l2) + short


def _deleted_bin():
    return _short(b'OLD     BIN', 0x20, 0, 0, deleted=True)


class Card:
    def __init__(self, part_lba=PART, spc=SPC, fatsz=FSZ, nfats=NF, rs=RS):
        self.part = part_lba
        self.spc, self.fatsz, self.nfats, self.rs = spc, fatsz, nfats, rs
        self.img = bytearray(CARD_SECTORS * SEC)
        self.fat = {}                   # cluster -> next (chain links)

    # --- geometry ---
    def fat_start(self):
        return self.part + self.rs

    def data_start(self):
        return self.fat_start() + self.nfats * self.fatsz

    def cluster_lba(self, c):
        return self.data_start() + (c - 2) * self.spc

    # --- building ---
    def write_mbr(self, ptype=0x0C):
        m = bytearray(SEC)
        m[446:462] = bytes([0x80, 0xFE, 0xFF, 0xFF, ptype,
                            0xFE, 0xFF, 0xFF]) + struct.pack(
            '<II', self.part, CARD_SECTORS - self.part)
        m[510:512] = b'\x55\xAA'
        self.img[0:SEC] = m

    def write_vbr(self, rootclu=2):
        v = bytearray(SEC)
        v[0:3] = b'\xEB\x58\x90'             # plausible jump
        v[3:11] = b'MSDOS5.0'
        struct.pack_into('<H', v, 11, SEC)   # bytes/sector
        v[13] = self.spc                    # sectors/cluster
        struct.pack_into('<H', v, 14, self.rs)
        v[16] = self.nfats
        v[21] = 0xF8                        # media
        struct.pack_into('<H', v, 24, 63)   # sectors/track
        struct.pack_into('<H', v, 26, 255)  # heads
        struct.pack_into('<I', v, 32, CARD_SECTORS - self.part)
        struct.pack_into('<I', v, 36, self.fatsz)
        struct.pack_into('<I', v, 44, rootclu)
        struct.pack_into('<H', v, 48, 1)    # FSINFO sector
        struct.pack_into('<H', v, 50, 6)    # backup boot sector
        v[510:512] = b'\x55\xAA'
        self.img[self.part * SEC:(self.part + 1) * SEC] = v
        # cosmetic FSINFO
        fs = bytearray(SEC)
        fs[0:4] = b'RRaA'
        fs[484:488] = b'rrAa'
        off = (self.part + 1) * SEC
        self.img[off:off + SEC] = fs

    def set_chain(self, chain):
        """chain = list of clusters, last gets EOC; links recorded in FAT."""
        for a, b in zip(chain, chain[1:]):
            self.fat[a] = b
        self.fat[chain[-1]] = EOC

    def write_fats(self):
        if self.fatsz == 0:      # intentionally corrupt card (badbpb variant)
            return
        f = bytearray(self.fatsz * SEC)
        struct.pack_into('<I', f, 0, 0x0FFFFFF8)
        struct.pack_into('<I', f, 4, 0xFFFFFFFF)
        for c, nxt in self.fat.items():
            struct.pack_into('<I', f, c * 4, nxt)
        base = self.fat_start() * SEC
        for i in range(self.nfats):
            self.img[base + i * self.fatsz * SEC:
                     base + (i + 1) * self.fatsz * SEC] = f

    def write_cluster(self, c, data):
        off = self.cluster_lba(c) * SEC
        assert len(data) <= self.spc * SEC
        self.img[off:off + len(data)] = data

    def write_root_dir(self, clusters, entries):
        """entries = flat bytes or list of 32-byte entries, split across clusters."""
        data = (bytes(entries) if isinstance(entries, (bytes, bytearray))
                else b''.join(entries))
        data = data + b'\x00' * 32 * 16   # terminator padding
        for i, c in enumerate(clusters):
            chunk = data[i * self.spc * SEC:(i + 1) * self.spc * SEC]
            self.write_cluster(c, chunk.ljust(self.spc * SEC, b'\x00'))
        self.set_chain(clusters)

    def build(self):
        self.write_fats()
        return bytes(self.img)


def lumix_entry(chain, size):
    return _short(b'LUMIX   BIN', 0x20, chain[0], size)


def build_image(variant, demo_bin=None):
    """Returns (image_bytes, expect_dict)."""
    exp = {}
    part = PART if variant != 'vbr_only' else 0

    if variant == 'probe':
        img = bytearray(1024 * SEC)
        struct.pack_into('<I', img, 0, 0x11223344)          # MK5
        img[0x1FC:0x200] = bytes([0xAB, 0xCD, 0xEF, 0x01])  # MK7
        img[510:512] = b'\x55\xAA'                          # MK6
        exp.update(mk0=0xCAFEBABE, mk1=0x88AB07A4, mk2=0x600D0000,
                   mk3=0x200, mk4=0xB1000000, mk5=0x11223344,
                   mk6=0xAA55AA55)
        exp['mk7'] = struct.unpack_from('<I', img, 0x1FC)[0]
        return bytes(img[:CARD_SECTORS * SEC].ljust(CARD_SECTORS * SEC, b'\x00')), exp

    card = Card(part_lba=part)

    # ---- variant knobs ----
    root_clusters = [2]
    lumix = None                      # (chain, content)
    if variant == 'golden':
        content = demo_bin
        lumix = ([10], content)
    elif variant == 'frag':
        content = make_pattern(12000)
        lumix = ([10, 12, 11, 9], content)
    elif variant == 'second_root':
        root_clusters = [2, 3]
        content = make_pattern(5000)
        lumix = ([15, 14], content)
    elif variant == 'exact_fit':
        content = make_pattern(OUT_MAX)      # 45 clusters exactly
        chain = list(range(10, 10 + 45))
        lumix = (chain, content)
    elif variant == 'nofile':
        pass
    elif variant == 'ntfs':
        pass
    elif variant == 'oversize':
        lumix = ([10], make_pattern(64))      # size set below to OUT_MAX+1
    elif variant == 'empty':
        lumix = ([10], b'')                   # size 0
    elif variant == 'badbpb':
        card.fatsz = 0                        # -> E003
    elif variant == 'spcbig':
        card.spc = 129                        # -> E008
    elif variant == 'vbr_only':
        content = make_pattern(3000)
        lumix = ([7, 8], content)
    else:
        raise ValueError(variant)

    if variant != 'vbr_only':
        card.write_mbr(ptype=(0x07 if variant == 'ntfs' else 0x0C))
    card.write_vbr()

    # ---- directory ----
    if lumix is not None:
        chain, content = lumix
        size = len(content)
        if variant == 'oversize':
            size = OUT_MAX + 1
        card.set_chain(chain)
        for i, c in enumerate(chain):
            chunk = content[i * card.spc * SEC:(i + 1) * card.spc * SEC]
            card.write_cluster(c, chunk.ljust(card.spc * SEC, b'\x00'))
        lumix_ent = lumix_entry(chain, size)
    else:
        size = 0
        lumix_ent = None

    entries = [_vol_label(), _lfn_pair(), _deleted_bin()]
    if variant == 'second_root':
        # LUMIX.BIN goes into the SECOND root cluster
        dir1 = b''.join(entries) + b'\x00' * 32
        filler = _short(b'JUNK    DAT', 0x20, 30, 100)
        dir2 = filler + (lumix_ent or b'') + b'\x00' * 32
        card.write_root_dir(root_clusters, dir1.ljust(card.spc * SEC, b'\x00')
                            + dir2.ljust(card.spc * SEC, b'\x00'))
    elif lumix_ent is not None:
        entries.append(lumix_ent)
        card.write_root_dir(root_clusters, b''.join(entries))
    else:
        card.write_root_dir(root_clusters, b''.join(entries))

    img = card.build()

    # ---- expectations ----
    g_data = card.data_start()
    exp.update(g_ctx=0x88AB07A4, g_data_start=g_data, g_spc=card.spc,
               g_fat_start=card.fat_start(), g_root_clu=2)
    if variant == 'golden':
        exp.update(state=0xB0B0, result=0, size=len(demo_bin), first=10,
                   out=demo_bin, run_demo=True)
    elif variant in ('frag', 'second_root', 'exact_fit', 'vbr_only'):
        exp.update(state=0xB0B0, result=0, size=size,
                   first=chain[0] if lumix else 0, out=content, stop_at_out=True)
        if variant == 'vbr_only':
            exp['first'] = chain[0]
    elif variant == 'nofile':
        exp.update(state=0xB1B1, result=0xE004, size=0, first=0)
    elif variant == 'ntfs':
        exp.update(state=0xB1B1, result=0xE002, size=0, first=0)
    elif variant == 'oversize':
        exp.update(state=0xB1B1, result=0xE005, size=OUT_MAX + 1, first=10)
    elif variant == 'empty':
        exp.update(state=0xB1B1, result=0xE005, size=0, first=10)
    elif variant == 'badbpb':
        exp.update(state=0xB1B1, result=0xE003)
    elif variant == 'spcbig':
        exp.update(state=0xB1B1, result=0xE008)
    return img, exp


if __name__ == '__main__':
    import sys
    import os
    os.makedirs('/work/output/emu', exist_ok=True)
    demo = open(sys.argv[1], 'rb').read() if len(sys.argv) > 1 else None
    for v in ['probe', 'golden', 'frag', 'second_root', 'exact_fit',
              'vbr_only', 'nofile', 'ntfs', 'oversize', 'empty',
              'badbpb', 'spcbig']:
        img, exp = build_image(v, demo)
        open(f'/work/output/emu/img_{v}.bin', 'wb').write(img)
        print(v, 'size', len(img), 'expect',
              {k: (hex(x) if isinstance(x, int) else '...') for k, x in exp.items()
               if k in ('state', 'result', 'size', 'first', 'g_data_start')})
