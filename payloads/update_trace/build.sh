#!/usr/bin/env bash
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
out="$here/update_trace"
arm-none-eabi-gcc -mcpu=cortex-a7 -mthumb -O2 -nostdlib -ffreestanding \
  -fno-builtin -fno-stack-protector -fno-pic \
  -Wl,-Ttext=0x86370000 -Wl,-e,_start \
  -o "$out.elf" "$here/start.S" "$here/trace.c"
arm-none-eabi-objcopy -O binary "$out.elf" "$out.bin"
arm-none-eabi-size "$out.elf"
ls -l "$out.bin"
