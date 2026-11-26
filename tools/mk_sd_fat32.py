#!/usr/bin/env python3
"""Build a small FAT32 SD-card image with the custom UPD in the root.

The S5 RTOS expects an MBR-partitioned card.  This intentionally keeps the
filesystem simple: one 0x0c partition, 512-byte sectors, 8-sector clusters,
two FATs, and 8.3 names so no long-name support is required.
"""
import argparse
import os
import struct

SECTOR = 512
PART_START = 2048
RESERVED = 32
NUM_FATS = 2
SECTORS_PER_CLUSTER = 8
ROOT_CLUSTER = 2


def dirent(name, ext, attr, cluster, size):
    n = name.encode("ascii").ljust(8)[:8]
    e = ext.encode("ascii").ljust(3)[:3]
    return (n + e + bytes([attr]) + b"\x00" * 10 +
            struct.pack("<H", 0) + struct.pack("<H", 0) +
            struct.pack("<H", 0) + struct.pack("<H", cluster) +
            struct.pack("<I", size))


def build(out, payload, volume_label=b"LUMIX      "):
    data = open(payload, "rb").read()
    cluster_bytes = SECTOR * SECTORS_PER_CLUSTER
    nclusters = len(data) // cluster_bytes + (1 if len(data) % cluster_bytes else 0)
    total_clusters = 16384
    fat_sectors = ((total_clusters + 2) * 4 + SECTOR - 1) // SECTOR
    part_sectors = RESERVED + NUM_FATS * fat_sectors + total_clusters * SECTORS_PER_CLUSTER

    img = bytearray((PART_START + part_sectors) * SECTOR)

    # MBR: one active FAT32-LBA partition.
    mbr = bytearray(SECTOR)
    mbr[446:462] = (b"\x80\x00\x00\x00\x0c\x00\x00\x00" +
                    struct.pack("<I", PART_START) +
                    struct.pack("<I", part_sectors))
    mbr[510:512] = b"\x55\xaa"
    img[0:SECTOR] = mbr

    base = PART_START * SECTOR
    bs = bytearray(SECTOR)
    bs[0:3] = b"\xeb\x58\x90"
    bs[3:11] = b"MSWIN4.1"
    struct.pack_into("<H", bs, 11, SECTOR)
    bs[13] = SECTORS_PER_CLUSTER
    struct.pack_into("<H", bs, 14, RESERVED)
    bs[16] = NUM_FATS
    bs[21] = 0xF8
    struct.pack_into("<H", bs, 24, 32)
    struct.pack_into("<H", bs, 26, 64)
    struct.pack_into("<I", bs, 32, part_sectors)
    struct.pack_into("<I", bs, 36, fat_sectors)
    struct.pack_into("<I", bs, 44, ROOT_CLUSTER)
    struct.pack_into("<H", bs, 48, 1)
    struct.pack_into("<H", bs, 50, 6)
    bs[64] = 0x80
    bs[66] = 0x29
    struct.pack_into("<I", bs, 67, 0x12345678)
    bs[71:82] = volume_label
    bs[82:90] = b"FAT32   "
    bs[510:512] = b"\x55\xaa"
    img[base:base + SECTOR] = bs

    # FSInfo sector.
    fsinfo = bytearray(SECTOR)
    struct.pack_into("<I", fsinfo, 0, 0x41615252)
    struct.pack_into("<I", fsinfo, 484, 0x61417272)
    struct.pack_into("<I", fsinfo, 488, total_clusters - nclusters)
    struct.pack_into("<I", fsinfo, 492, 3)
    fsinfo[510:512] = b"\x55\xaa"
    img[base + SECTOR:base + 2 * SECTOR] = fsinfo

    fat = bytearray(fat_sectors * SECTOR)
    struct.pack_into("<I", fat, 0, 0x0FFFFFF8)
    struct.pack_into("<I", fat, 4, 0x0FFFFFFF)
    for c in range(nclusters):
        cl = ROOT_CLUSTER + 1 + c
        nxt = 0x0FFFFFFF if c + 1 == nclusters else cl + 1
        struct.pack_into("<I", fat, cl * 4, nxt)
    fat_off = base + RESERVED * SECTOR
    for i in range(NUM_FATS):
        img[fat_off + i * fat_sectors * SECTOR:
            fat_off + (i + 1) * fat_sectors * SECTOR] = fat

    # Root directory cluster.
    root = bytearray(cluster_bytes)
    root[0:32] = dirent("LUMIX", "", 0x08, 0, 0)
    root[32:64] = dirent("MC801", "UPD", 0x20, ROOT_CLUSTER + 1, len(data))
    root[64:96] = dirent("S5___V2", "9BIN", 0x20, 0, 0)
    img[base + (RESERVED + NUM_FATS * fat_sectors) * SECTOR:
        base + (RESERVED + NUM_FATS * fat_sectors) * SECTOR + cluster_bytes] = root

    data_off = base + (RESERVED + NUM_FATS * fat_sectors +
                       SECTORS_PER_CLUSTER) * SECTOR
    img[data_off:data_off + len(data)] = data
    # QEMU's SD card model requires a power-of-two capacity.  Keep the
    # partition smaller than the card and pad the raw image to 128 MiB.
    card_size = 128 * 1024 * 1024
    if len(img) < card_size:
        img.extend(b"\x00" * (card_size - len(img)))
    with open(out, "wb") as f:
        f.write(img)
    print(f"wrote {out}: {len(img)} bytes, payload {len(data)}, "
          f"clusters {nclusters}, FAT {fat_sectors} sectors")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--payload", default="/work/output/custom_v27/MC801.upd")
    ap.add_argument("--out", default="/tmp/m1c/sd.img")
    args = ap.parse_args()
    os.makedirs(os.path.dirname(args.out), exist_ok=True)
    build(args.out, args.payload)


if __name__ == "__main__":
    main()
