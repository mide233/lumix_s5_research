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

## Display and keys

The machine models the two OSD planes as a QEMU console.  Plane A is at
`0x8DC00000`, 1024 pixels wide, row stride 4096, pixels are 32-bit with
memory bytes `[A, B, G, R]`; the visible area is 1024x720.  The machine
refreshes the console from plane A at 10 Hz, so `screendump`, VNC and any
QEMU display backend show live OSD content.

### Interactive self-test

```sh
./qemu/run_demo.sh
# VNC on 127.0.0.1:5901 (port 5901 for display :1)
./qemu/screen.py /tmp/demo.png
./qemu/keys.py right --hold 600
```

`run_demo.sh` loads `qemu/demo/keydemo.c` at `0x88000000` and starts it
instead of the camera firmware.  It draws a 1024x720 test UI and responds to
arrows / Enter / Space / Esc.  This is an emulator self-test, not the camera
firmware UI.

### Key controller

The virtual key controller is at `0x7F03F000`:

| Offset | Access | Meaning |
|---|---|---|
| `+0x00` | RO | pressed bitmap |
| `+0x04` | W1C | press-event latch |
| `+0x08` | RW | IRQ enable mask |
| `+0x0c` | RO/W1C | IRQ status |

Bits follow the firmware keyevent codes: `UP=0x8`, `DOWN=0x1`, `LEFT=0x2`,
`RIGHT=0x10`, `CENTER=0x20`, `PLAY=0x40`, `DISPLAY=0x80`,
`SHUTTER_HALF=0x200`, `MOVIE=0x400`, `SHUTTER_FULL=0x800`,
`AF_AE_LOCK=0x2000`, `Q_MENU=0x4000`.

`keys.py` sends QMP `input-send-event`; a VNC viewer can send the same keys
directly.  The controller raises GIC line 100 when an enabled press latches.

### Firmware UI status

All 567 logical blocks (`L=0..566`) of the resource partition (`postboot1..5`,
`dram_sleep`, `eep_*`, `osdover`, `osddata`, `music`, `menu_save`) are now
populated in the 132 MiB `output/qemu/flash_full.bin` image using the camera's
real `L -> P` block map (`output/qemu/feed_all.bin`) and read-only dumps.
With the 512-queue RTOS scheduler handoff, SP804 INTID 36 tick pulse shaper,
Media DSP #0/#1 handshakes and `0x7C160000` domain-ack mirror, all five real
`postboot1..5` stages load, C++ `.init_array` (`0x63B007C`) and `postboot3` UI
startup (`0x68AD8DC -> 0x786115C`) execute with zero GDB patches and zero CPU
faults (~3.2 KiB on private UART at 20 s, 30 `postboot3` UI workers alive in
message wait).

OSD plane A (`0x8DC00000`) is still all-zero because `PVC03V_SKIP_RES_SVC=1`
currently skips `0x63C8A7A -> 0x653EE1C` (`osddata`/`osdover` runtime load) and
the AVIO VSync / `/dev/fb0` OpenVG display trigger is not yet signalled.  See
`/work/HANDOFF.md` for the exact next steps.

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
- Low 1 MiB SRAM at `0` for loader1/reset; 4 MiB SRAM at `0x70000000` for
  loader trampolines, mailboxes, the boot window and the RTOS message ring
  (0x70100Axx access observed during phase 3; the earlier 256 KiB model
  bus-faulted there).
- NAND controller at `0x70021000` with a 2112-byte physical page layout
  (`512+22 / 512+14 / 512+14 / 512+14`) and a double-buffered block FIFO.
  Pages 0..255 come from `s5_flash_A_0_2MB.bin`; program pages are synthesized
  from `program.bin`.
- Boot window at `0x7C148000` (`0x102`/`0x104`), DDR handshake at
  `0x7C015210`, DDR PHY stub at `0x7C3C0000`; the sysctl window
  `0x7C000000..0x7C400000` is 4 MiB of RAM (the RTOS per-mode context save
  uses 0x7C3C8300/0x7C3E8300).
- 7-channel private firmware UART at `0x7F040000`; 5 PL011s, 13 SP804s and
  a GICv2 are modelled, with per-core distributor aliases at
  `0x70009000/0x70011000/0x70019000` (the firmware addresses SGIR as
  `0x70001F00 + MPIDR*0x8000`).
- Bring-up env switches: `PVC03V_RTOS_TICKLE=0` disables the optional
  SGI-0 heartbeat; `PVC03V_SRAM_HELPER_STUB=0` disables the two-call
  resource-helper stub; `PVC03V_STAGE_STATUS_STUB=0` disables the media
  status window emulation.

## Known limitations

- Full chain currently needs the three flash patches above, a preloaded
  `program.bin`, and (for the resource staging) the synthetic overlay
  below.
- **Resource staging passes; stage-processor loop (2026-11-26,
  GDB-proven)**: all five official staging jobs pass their "LOAD" cookie.
  The per-core GIC distributor aliases (0x70009000/0x70011000/0x70019000)
  let the firmware's own SGI-0 reschedule IPIs work, so no heartbeat is
  needed; UART reaches 207 bytes and uiTSK001 runs the phase-3 body. The
  0x1800-byte resource helper blob (L=108 / sector 0x6C00) is absent from
  the synthetic image, so a two-call SRAM stub
  (`PVC03V_SRAM_HELPER_STUB=0` disables) restores the caller stack and
  returns. The media-channel status window at 0x7C160000 is emulated by
  `PVC03V_STAGE_STATUS_STUB` (default on): status reads report 0x0F and
  control readbacks OR 0x110. The stage processor loops through its 32
  channels without the real helper results; tick-init/GIC-enable/UI sit
  downstream. The faithful completion is the real resource-partition dump
  (~14.6 MB via the existing RTOS read primitive).
- The RTOS NAND probe passes with clearly-marked bring-up models in the
  controller stub: a fabricated chip ID latch (`0x8006` trigger serves
  `0xd398`; real ID never recorded — override with `PVC03V_NAND_ID`), an
  ECC-tail mask (the 8th spare byte of data blocks 1..3 reads as 0xFF),
  out-of-image reads returning 0xFF (erased-flash semantics), a
  stored-value status register at +0x6 (the driver arms bit4 as a
  per-quarter valid flag), a consumer-typed block-advance prune, and a
  DMA emulation for the stage copies (the driver routes stage data
  through a controller DMA window at [0x06F165EC], not the data port).
- CPU3 waits on `0x80128000`; the fourth-core next stage (Linux) is not
  modelled.
- NAND data is page-accurate for the boot images but the controller is a
  simplified FIFO model, not cycle-accurate.
- DDR PHY and DDR handshake are readiness stubs, not training models.
- The private 7-channel UART returns a zero ACK for every TX byte; echoing the
  byte back causes an init retry storm.
- SP804 counters are virtualised when `ENABLE` is clear; the firmware uses
  them as free-running time bases with only the interrupt-enable bit set.
- No sensor/PMIC/display/USB models, so the firmware does not reach a
  visible UI.

See `notes/QEMU.md` for the memory map, device list, debug recipes and the
next modelling steps.
