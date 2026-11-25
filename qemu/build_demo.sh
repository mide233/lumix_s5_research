#!/bin/sh
# Build the pvc03v OSD/key self-test payload.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
out=$root/output/qemu
mkdir -p "$out"

arm-none-eabi-gcc \
    -mcpu=cortex-a7 -marm -O2 -g \
    -ffreestanding -nostdlib -nostartfiles \
    -T "$here/demo/link.ld" \
    "$here/demo/start.S" "$here/demo/keydemo.c" \
    -lgcc -o "$out/keydemo.elf"

arm-none-eabi-objcopy -O binary "$out/keydemo.elf" "$out/keydemo.bin"
ls -l "$out/keydemo.bin"
