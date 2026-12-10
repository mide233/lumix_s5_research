#!/bin/sh
# Run the official LUMIX S5 program.bin under the pvc03v QEMU machine.
#
#   ./qemu/run.sh              # UART on stdio (Ctrl-A X to quit)
#   ./qemu/run.sh /tmp/uart.log # UART to a file, no monitor
#
# The machine model and shim images are documented in qemu/README.md.
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
qemu=${QEMU:-$root/tools_re/qemu-build/qemu-system-arm}
out=$root/output/qemu

if [ ! -x "$qemu" ]; then
    echo "qemu-system-arm not found at $qemu" >&2
    echo "build it with: $here/build_qemu.sh" >&2
    exit 1
fi
if [ ! -f "$out/program_bringup2.bin" ]; then
    python3 "$here/mk_shims.py"
fi

args="-M pvc03v -smp 3
      -kernel $out/loader3_bringup.bin
      -device loader,file=$out/loader3_low330.bin,addr=0x330
      -device loader,file=$out/loader3_low2084.bin,addr=0x2084
      -device loader,file=$out/program_bringup2.bin,addr=0x86280000"

if [ $# -ge 1 ]; then
    exec "$qemu" $args -display none -serial "file:$1" -monitor none
else
    exec "$qemu" $args -nographic
fi
