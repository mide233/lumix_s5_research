# pvc03v QEMU machine

Custom QEMU 8.2.2 machine for the Panasonic LUMIX DC-S5 (`panasonic,pvc03v`,
4× Cortex-A7).  The full official boot chain **loader1 → loader2 → image3 →
program** now runs: CPU0/1/2 reach the RTOS idle WFI loop, CPU3 stays in the
loader3 core-3 mailbox wait.  The full-chain path uses a patched flash copy and
preloads `program.bin`; details and the remaining gaps are below.

## Layout

| Path | Purpose |
|---|---|
| `pvc03v.c` | machine model (copy into `hw/arm/`) |
| `patches/` | meson/Kconfig registration + SP804 virtual-counter patch |
| `build_qemu.sh` | install the files into a QEMU 8.2.2 tree and build |
| `mk_flash.py` | build the plain NAND image from the 2 MiB dump + `program.bin` |
| `mk_flash_full.py` | build the full-chain NAND image and apply the three bring-up shims |
| `run_full.sh` | start the full loader1 → program chain |
| `mk_shims.py` | legacy direct-loader3 shim images |
| `run.sh` | legacy direct-loader3 launcher |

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

## Run the full boot chain

```sh
./qemu/mk_flash_full.py          # -> output/qemu/flash_full.bin (8398 pages)
./qemu/run_full.sh /tmp/s5.uart  # UART to a file; no arg = mon:stdio
```

Expected result:

- private firmware UART emits **129 bytes** of 3-byte commands (`04 xx yy`);
- CPU0/1/2 settle in the RTOS idle WFI loop at `0x063BE8AA`;
- CPU3 remains at `0x00000384` waiting for the loader3 core-3 mailbox
  (`0x80128000`), which is reserved for the next stage / Linux;
- no UDEF, data abort or prefetch abort.

There is no ASCII console output; the firmware's private UART is not the
Linux `ttyAMA`.

## Legacy direct-loader3 path

Kept as a quick regression path and as a fallback if the flash model changes:

```sh
./qemu/mk_shims.py
./qemu/run.sh /tmp/s5.uart
```

Expected: 69 bytes on the private UART, three cores in the RTOS idle loop.

## Bring-up shims

### Full chain (`mk_flash_full.py`, flash file offsets)

| Offset | Image | Change | Why |
|---|---|---|---|
| `0x5C20` | loader2 body | ARM `beq` → `nop` | current platform probe returns 1, which skips the image3 NAND read |
| `0x6CA0` | loader2 body | Thumb `b .` → `nop` | loader2's platform/UART probe returns failure in the model |
| `0x13F6C` | image3 | NAND probe entry → `movs r0,#0; bx lr` | image3 NAND init cannot probe the controller yet |

`run_full.sh` also passes:

```sh
-device loader,file=output/decrypted/program.bin,addr=0x86280000
```

image3 currently does not read program pages 256+ from NAND in this model, so
program is preloaded at its physical address.  The rest of the chain
(loader1, loader2, image3) executes from the synthesized NAND image.

### Legacy shims (`mk_shims.py`, file offsets)

| Image | Offset | Change | Why |
|---|---|---|---|
| loader3 | `0x2D4` | `wfi` → `nop` | secondaries reach WFI before core0 publishes their slots |
| loader3 | `0x5DC8` | NAND probe → `movs r0,#0; bx lr` | avoids the NAND probe in the direct path |
| program | `0x1CFABA` / `0x1CFC22` | `blx r6` → `nop` | target mailbox slot `0x70029CE0` is `-1` |
| program | `0x130136` | `cmp/bne` → two `nop` | three-core startup barrier |

## Memory / device notes

- RAM 512 MiB at `0x80000000`; low 256 MiB alias at `0x00000000` (VA
  `0x06280000` → PA `0x86280000`).
- Low 1 MiB SRAM at `0` for loader1/reset; 256 KiB SRAM at `0x70000000` for
  loader trampolines, mailboxes and the boot window.
- NAND controller at `0x70021000` with a 2112-byte physical page layout
  (`512+22 / 512+14 / 512+14 / 512+14`) and a double-buffered block FIFO.
  Pages 0..255 come from `s5_flash_A_0_2MB.bin`; program pages are synthesized
  from `program.bin`.
- Boot window at `0x7C148000` (`0x102`/`0x104`), DDR handshake at
  `0x7C015210`, DDR PHY stub at `0x7C3C0000`.
- 7-channel private firmware UART at `0x7F040000`; 5 PL011s, 13 SP804s and
  a GICv2 are modelled.

## Known limitations

- Full chain currently needs the three flash patches above and a preloaded
  `program.bin`.
- CPU3 waits on `0x80128000`; the fourth-core next stage (Linux) is not
  modelled.
- NAND data is page-accurate for the boot images but the controller is a
  simplified FIFO model, not cycle-accurate.
- DDR PHY and DDR handshake are readiness stubs, not training models.
- The private 7-channel UART returns a zero ACK for every TX byte; echoing the
  byte back causes an init retry storm.
- SP804 counters are virtualised when `ENABLE` is clear; the firmware uses
  them as free-running time bases with only the interrupt-enable bit set.
- No sensor/PMIC/display/USB models, so the firmware reaches idle rather than
  a visible UI.

See `notes/QEMU.md` for the memory map, device list, debug recipes and the
next modelling steps.
