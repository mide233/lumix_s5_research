#!/bin/sh
set -eu
cd "$(dirname "$0")"
arm-none-eabi-gcc -mcpu=cortex-a7 -mthumb -O2 -nostdlib -ffreestanding \
  -fno-builtin -fno-stack-protector -fno-pic \
  -Wl,-Ttext=0x86370000 -Wl,-e,_start \
  key_trace.S -o key_trace.elf
arm-none-eabi-objcopy -O binary key_trace.elf key_trace.bin
arm-none-eabi-objdump -d key_trace.elf
ls -l key_trace.bin
xxd -p key_trace.bin | tr -d '\n'; echo
