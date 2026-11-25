# pvc03v QEMU machine

Custom QEMU 8.2.2 machine for the Panasonic LUMIX DC-S5 (`panasonic,pvc03v`,
4× Cortex-A7).  It runs the official decrypted `program.bin` to its RTOS idle
loop.  The full unmodified loader1 → loader2 → loader3 → program chain is not
modelled yet; see `notes/QEMU.md` for the current shims and roadmap.

## Layout

| Path | Purpose |
|---|---|
| `pvc03v.c` | machine model (copy into `hw/arm/`) |
| `patches/` | meson/Kconfig registration + SP804 virtual-counter patch |
| `build_qemu.sh` | install the files into a QEMU 8.2.2 tree and build |
| `mk_shims.py` | generate patched loader3/program images from `output/decrypted/` |
| `run.sh` | start the machine with the shims |

## Build

```sh
# one-time: download and extract QEMU 8.2.2
mkdir -p tools_re && cd tools_re
curl -LO https://download.qemu.org/qemu-8.2.2.tar.xz
tar xf qemu-8.2.2.tar.xz
cd ..

./qemu/build_qemu.sh
# -> tools_re/qemu-build/qemu-system-arm
```

Dependencies: `ninja-build`, `meson`, `libglib2.0-dev`, `libpixman-1-dev`.
The build only enables `arm-softmmu` and uses TCG.

## Run

```sh
./qemu/mk_shims.py       # needs output/decrypted/{loader3,program}.bin
./qemu/run.sh            # UART on stdio; quit with Ctrl-A X
./qemu/run.sh /tmp/s5.uart.log   # UART to a file
```

Expected: the private firmware UART emits 69 bytes of 3-byte commands
(`04 xx yy`), then CPU0/1/2 settle in the RTOS idle WFI loop at
`0x063BE8AA`.  There is no ASCII console output.

## Bring-up shims

`mk_shims.py` applies only these patches (all offsets are file offsets):

| Image | Offset | Change | Why |
|---|---|---|---|
| loader3 | `0x2D4` | `wfi` → `nop` | secondary cores reach WFI before core0 publishes their entry slots |
| loader3 | `0x5DC8` | NAND probe → `movs r0,#0; bx lr` | NAND controller is a stub |
| program | `0x1CFABA` | `blx r6` → `nop` | targets the loader2-published mailbox slot at `0x70029CE0`, which is `-1` |
| program | `0x1CFC22` | `blx r6` → `nop` | same callback, second path |
| program | `0x130136` | `cmp/bne` → two `nop` | 3-core startup barrier; CPU1/2 already passed the slot-clear point |

loader3 is started at `0x80000000`; its reset path jumps to VA `0x330`, so the
position-independent dispatch slice `0x330..0x1000` and helpers
`0x2084..0x216F` are also loaded into low RAM.

## Known limitations

- Official `program.bin` runs, but the boot chain is shimmed (see table).
- CPU3 is not started (`-smp 3`).  The fourth core waits on the
  `0x80128000` mailbox, which the real loader2 would populate.
- NAND is a register stub, not a page-accurate model.
- The private 7-channel firmware UART returns a zero ACK for every TX byte.
  Echoing the byte back causes an init retry storm.
- SP804 counters are virtualised when `ENABLE` is clear; the firmware uses
  them as free-running time bases with only the interrupt-enable bit set.
- No sensor/PMIC/display/USB models, so the firmware reaches idle rather than
  a visible UI.

See `notes/QEMU.md` for the memory map, device list, debug recipes and the
next modelling steps.
