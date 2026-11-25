#!/bin/sh
# Run the pvc03v OSD/key self-test payload (not the camera firmware).
#
#   ./qemu/run_demo.sh                 # VNC on 127.0.0.1:5901
#   PVC03V_VNC=0 ./qemu/run_demo.sh    # no VNC, use screen.py/keys.py
#   ./qemu/run_demo.sh /tmp/demo.uart  # serial log path
#
# The payload draws a 1024x720 test UI into OSD plane A and reads the
# virtual key controller.  Use a VNC viewer, or:
#   ./qemu/screen.py /tmp/demo.png
#   ./qemu/keys.py right
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
root=$(CDPATH= cd -- "$here/.." && pwd)
qemu=${QEMU:-$root/tools_re/qemu-build/qemu-system-arm}
demo=$root/output/qemu/keydemo.bin
qmp=${PVC03V_QMP:-/tmp/pvc03v.qmp}
vnc=${PVC03V_VNC:-127.0.0.1:1}
serial=${1:-/tmp/pvc03v-demo.uart}

if [ ! -x "$qemu" ]; then
    echo "QEMU not found: $qemu" >&2
    echo "Build it with ./qemu/build_qemu.sh" >&2
    exit 1
fi
if [ ! -f "$demo" ]; then
    "$here/build_demo.sh"
fi

extra=""
if [ "$vnc" != "0" ]; then
    extra="-vnc $vnc"
    echo "VNC: $vnc (port 5901 for :1)"
fi
echo "QMP: $qmp"
echo "screen: $here/screen.py /tmp/demo.png"
echo "keys:   $here/keys.py right"

PVC03V_DEMO=1 exec "$qemu" \
    -M pvc03v -smp 4 \
    -device loader,file="$demo",addr=0x88000000 \
    -display none $extra \
    -serial "file:$serial" \
    -qmp "unix:$qmp,server,nowait" \
    -monitor none
