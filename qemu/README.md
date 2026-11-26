# pvc03v QEMU machine

Custom QEMU 8.2.2 machine for the Panasonic LUMIX DC-S5 (`panasonic,pvc03v`,
4× Cortex-A7). The complete official chain **loader1 → loader2 → image3 →
program** boots from `output/qemu/flash_full.bin` (all 567 resource blocks),
the RTOS starts the official UI, and the modelled DMP SMAPH-H OpenVG GPU
renders the normal camera screen. A modelled hardware ADC/GPIO matrix delivers
real button events into the firmware's own key pipeline.

## Layout

| Path | Purpose |
|---|---|
| `pvc03v.c` | machine model (copy into `hw/arm/`; must stay identical to `tools_re/qemu-8.2.2/hw/arm/pvc03v.c`) |
| `patches/` | meson/Kconfig registration + SP804 virtual-counter patch |
| `build_qemu.sh` | install the model into a QEMU 8.2.2 tree and build |
| `mk_flash.py` | plain NAND image from the 2 MiB dump + `program.bin` |
| `mk_flash_full.py` | full-chain NAND image from the real resource partition |
| `run_full.sh` | start the full loader1 → program chain |
| `screen.py` | QMP screendump → PNG |
| `keys.py` | QMP key injection (`enter`, arrows, `esc`, `d`, `p`, `back`, …) |
| `mk_shims.py`, `run.sh`, `demo/` | legacy direct-loader3 self-test path |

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

Dependencies: `ninja-build`, `meson`, `libglib2.0-dev`, `libpixman-1-dev`,
`zlib1g-dev` (plus a normal C toolchain and Python 3 for the helper scripts).
Only `arm-softmmu` is enabled; TCG is used.

## Run the normal camera UI

```sh
# reproduce a timed run, capture UART + screenshot
tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1
# screenshot: /tmp/s5_ui.png (960x640)

# interactive session (QMP socket for screen.py / keys.py)
PVC03V_BOOT=loader1 \
PVC03V_FLASH=$PWD/output/qemu/flash_full.bin \
PVC03V_TICKLE_11C=1 \
PVC03V_SKIP_MEDIA_INIT=1 PVC03V_SKIP_RES_SVC=1 PVC03V_SKIP_PARK=1 \
PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
tools_re/qemu-build/qemu-system-arm -M pvc03v -smp 4 \
  -kernel output/decrypted/loader1.bin \
  -device loader,file=output/decrypted/program.bin,addr=0x86280000 \
  -display none -serial file:/tmp/s5.uart -monitor none \
  -qmp unix:/tmp/pvc03v.qmp,server,nowait -vnc :1
```

Then:

```sh
./qemu/screen.py /tmp/shot.png
./qemu/keys.py enter --hold 1800     # hardware center pad (MENU/SET)
./qemu/keys.py right --hold 1500
```

The first-boot screen is the official Chinese **“请设置时区”** dialog with the
bottom-right **“设置”** button. With the current model it is pixel-identical to
`output/qemu/ui_normal_boot.png` (0 pixels differ by more than 10).

## Display model

- **DMP SMAPH-H OpenVG/2D GPU** at `0x7C168000` (size `0x3000`, GIC INTID
  256/257/258; `PVC03V_DMP_GPU=0` disables, `PVC03V_DMP_TRACE=1` traces jobs and
  strips). Executes `cmd1` geometry (`0x40` register writes with byte mask,
  `0x28` MOVE_TO, `0x29` LINE_TO, `0x30` QUAD_TO, `0x33` CUBIC, `0x2a..0x2c`
  stroke meta; 24-bit `s1e7m16` matrices) and `cmd2` shading/compositing
  (solid / texture / gradient paint, scissor, SRC / SRC_OVER, fill and stroke,
  2x vertical AA, 256-entry gradient LUT). The active color buffer is
  `0x8DA0A800` (1024×768; the LCD viewport is 960×640 at OpenVG `y=128..768`,
  Y-flipped).
- `pvc03v_osd_refresh` scans out the active DMP buffer; with
  `PVC03V_OSD_SELFTEST=1` it instead preserves Plane A (`0x8DC00000`, 1024×720,
  stride 4096, bytes `[A,B,G,R]`) for the factory self-test.
- Indirect cmd2 surface jobs (`0x00a0..0x00a6`, tiny `cmd1` region) are detected
  and skipped instead of being rasterized; this removed a spurious black band
  over the “设置” button.

## Input model

- Real hardware path: 3 ADC blocks (`0x7F030000`/`1000`/`2000`) for the mode
  dial, AF joystick and rear D-pad, plus 10 GPIO button pads (`0x7F08xxxx`).
  The firmware's own poller `0x06544974` reads them and feeds the normal key
  pipeline.
- QMP keys map through `pvc03v_key_event()`: `ret` → `KEY_CENTER` (center pad
  `0x7F080050`), arrows → rear D-pad ladder / right pad, `esc` → `Q_MENU`,
  `d` → DISPLAY, `p` → PLAY, `back` → DELETE, etc.
- The poller runs about 4 times per second in TCG wall time; debounced keys need
  three consecutive polls, so hold keys for ~1.5 s.
- The old test controller at `0x7F03F000` is still present but the official
  firmware does not use it. `PVC03V_KEY_TRACE=1` logs QMP events and guest GPIO
  reads.
- Verified: `enter` sets bit `0x20`, the guest reads the center pad
  `pressed=1`/`0`, and the key pipeline consumes/frees Pool 11. The current
  open issue is that ENTER does not yet advance the timezone dialog.

## Memory / devices

- **2 GiB DDR** matching firmware table `0x06FF11B0`: Bank 0
  `0x80000000..0xBFFFFFFF` (low alias `0x00000000..0x3FFFFFFF`), Bank 1
  `0xC0000000..0xFFFFFFFF` (alias `0x40000000..0x6FFFFFFF`); NAND backing at
  `0x100000000`.
- Low 1 MiB SRAM at `0`; 4 MiB SRAM at `0x70000000` for loader trampolines,
  mailboxes and the RTOS ring.
- NAND controller at `0x70021000`, 2112-byte pages (`512+22 / 512+14 ×3`),
  double-buffered block FIFO; pages come from `flash_full.bin`.
- **26 SP804 timer channels** at `0x7F020000 + (ch/2)*0x1000 + (ch%2)*0x20`,
  wired to GIC INTID 36..61. AVIO VD IRQs 230/232 and sensor SOF/EOF VD IRQs
  192/193 default ON (`PVC03V_VD_IRQ=0`, `PVC03V_SENSOR_VD_IRQ=0` disable).
- Sysctl window `0x7C000000..0x7C400000` (4 MiB RAM); DMP registers live at
  `0x7C168000`.
- 7-channel private firmware UART at `0x7F040000`; 5 PL011s; GICv2 with
  per-core distributor aliases at `0x70009000/0x70011000/0x70019000`.

## Bring-up switches

`PVC03V_LINUX_HS_STUB` (default ON) reports the Core-3 IPC ring offline,
pre-arms `*0x06F498F0=0x3F` and triggers the five NAND resource waves via
`*0x06F498B4=0x1F`. `PVC03V_SKIP_SVC_WAIT=1` covers four remote-RPC waits.
`PVC03V_POWER_OFF=1` turns the power lever off. `PVC03V_OSD_SENTINEL=1` fills
the OSD planes with 0xA5/0x5A as an observation aid.

Never pre-arm `*0x06F498B8` directly: it can wake the UI before bank 4 is
loaded and fault in the C++ constructors.

## Current status / next work

- Normal official UI: **rendered and pixel-exact** on the first-boot timezone
  screen.
- Open: make ENTER advance past the timezone dialog, then verify MENU, D-pad
  navigation, playback and DISPLAY. See `HANDOFF.md` and `notes/QEMU.md` §7.2.
- Factory OSD self-test regression:
  `tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1`
  → Plane A byte-identical to `output/qemu/osd_final_planeA.bin`.

## Legacy direct-loader3 path

Kept only as a quick model regression:

```sh
./qemu/mk_shims.py
./qemu/run.sh /tmp/s5.uart
```

See `notes/QEMU.md` for the memory map, device details and debug recipes.
