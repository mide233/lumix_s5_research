#!/bin/sh
# Baseline run with GDB stub, halted at reset.
set -eu
cd "$(dirname "$0")/.."
ROOT=$(pwd)
export PVC03V_BOOT=loader1
export PVC03V_FLASH="$ROOT/output/qemu/flash_full.bin"
export PVC03V_TICKLE_11C=1
export PVC03V_SKIP_MEDIA_INIT=1
export PVC03V_SKIP_RES_SVC=1
export PVC03V_SKIP_PARK=1
export PVC03V_SKIP_CONSOLE=1
export PVC03V_SKIP_SVC_WAIT=1
exec "$ROOT/tools_re/qemu-build/qemu-system-arm" \
    -M pvc03v -smp 4 \
    -kernel output/decrypted/loader1.bin \
    -device loader,file=output/decrypted/program.bin,addr=0x86280000 \
    -display none \
    -serial file:/tmp/s5_gdbx.uart \
    -monitor none \
    -qmp unix:/tmp/s5_gdbx.qmp,server,nowait \
    -gdb tcp::1234 -S
