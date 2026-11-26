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

# interactive session (QMP socket at /tmp/pvc03v.qmp for screen.py / keys.py;
# run_full.sh sets all required BASE_ENV switches by default)
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart
```

Then:

```sh
./qemu/screen.py /tmp/shot.png
./qemu/keys.py enter                 # MENU/SET (default --hold 1500 ms)
./qemu/keys.py right
```

The first-boot screen is the official Chinese **“请设置时区”** dialog with the
bottom-right **“设置”** button and top-right 5-bar battery indicator. Pressing
`enter` advances into the Time Zone map and Clock Set screens; `back` enters
the Live Shooting HUD; `enter` opens the Main Menu (navigable with `up`/`down`/
`left`/`right`/`enter`/`back`); `p` switches to Playback mode.

## Display model

- **DMP SMAPH-H OpenVG/2D GPU** at `0x7C168000` (size `0x3000`, GIC INTID
  256/257/258; `PVC03V_DMP_GPU=0` disables, `PVC03V_DMP_TRACE=1` traces jobs and
  strips). Executes `cmd1` geometry (`0x40` register writes with byte mask,
  `0x28` MOVE_TO, `0x29` LINE_TO, `0x30` QUAD_TO, `0x31` 3-point CUBIC_TO,
  `0x33` 4-point CUBIC, `0x2a..0x2c` stroke meta; 24-bit `s1e7m16` matrices),
  `cmd2` shading/compositing (solid / ARGB8888 texture / gradient paint,
  multi-rect scissor via `0x0115 bit 0` + `0x0100` + `0x00c0..0x00ff`,
  SRC / SRC_OVER via `0x01a5 bit 0`, mask-target skipping via `0x01a0`/`0x0184 bit 8`,
  fill and stroke, 2x vertical AA, 256-entry gradient LUT), and hardware surface
  fill on `irq surf` (`0x0010..0x001c`). Active color buffers are `0x8DA0A800` /
  `0x8DD0A800` (1024×768; active LCD viewport is 960×640 at OpenVG `y=128..768`,
  Y-flipped).
- `pvc03v_osd_refresh` scans out the active full-size (`>= 960×640`) DMP buffer
  so offscreen icon cache renders do not overwrite the display pointer; with
  `PVC03V_OSD_SELFTEST=1` it preserves Plane A (`0x8DC00000`, 1024×720,
  stride 4096, bytes `[A,B,G,R]`) for the factory self-test.
- `PVC03V_LIVEVIEW_TEST_PATTERN=1` replaces the alpha=0 DMP background with
  SMPTE-style color bars and a bottom grayscale ramp. This is an emulator-only
  visual target for HUD/layout work; no sensor/IPU frame stream is modeled yet
  (`tools/liveview_selftest.py`).

## Input model

- Real hardware path: 3 ADC blocks (`0x7F030000`/`1000`/`2000`) for the mode
  dial, main battery voltage (Block 0 ch 11 = `0x380`), AF joystick, PLAY/LVF
  and rear D-pad (`Block 2 ch 0`: `0`=LEFT, `184`=UP, `387`=RIGHT, `602`=DOWN),
  plus 10 GPIO button pads (`0x7F08xxxx`). The firmware's own poller `0x06544974`
  reads them and feeds the normal key pipeline.
- QMP keys map through `pvc03v_key_event()`: `ret`/`enter` → `KEY_CENTER`
  (`MENU/SET`, `0x7F082814`), arrows → rear D-pad ladder, `esc` → `Q_MENU`
  (`0x7F08106C`), `d` → `DISPLAY` (`0x7F080050`), `p` → `PLAY` (Block 1 ch 6 = 0),
  `e` → `LCD_EVF` (Block 1 ch 6 = 850), `back` → `DELETE/BACK` (`0x7F08103C`, active-high).
- The poller runs about 4 times per second in TCG wall time; debounced keys need
  three consecutive polls, so `qemu/keys.py` defaults to `--hold 1500` ms.
- `PVC03V_KEY_TRACE=1` logs QMP events and guest GPIO reads.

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
  wired to GIC INTID 36..61. AVIO VD IRQs 196/230/231/232/233 and sensor
  SOF/EOF VD IRQs 192/193 default ON (`PVC03V_VD_IRQ=0`,
  `PVC03V_SENSOR_VD_IRQ=0` disable).
- Sysctl window `0x7C000000..0x7C400000` (4 MiB RAM); DMP registers live at
  `0x7C168000`.
- 7-channel private firmware UART at `0x7F040000`; 5 PL011s; GICv2 with
  per-core distributor aliases at `0x70009000/0x70011000/0x70019000`.

## Bring-up switches

`PVC03V_LINUX_HS_STUB` (default ON) reports the Core-3 IPC ring offline,
pre-arms `*0x06F498F0=0x3F` and triggers the five NAND resource waves via
`*0x06F498B4=0x1F`. `PVC03V_SKIP_SVC_WAIT=1` covers four remote-RPC waits.
`PVC03V_POWER_OFF=1` turns the power lever off. At runtime the same lever is
`pvc03v.ctl` flags bit1; setting it makes the official firmware power down to
a black screen while QEMU stays alive, so a later process start models a cold
power-on. Sleep/wake is QMP `stop`/`cont`; `tools/power_selftest.py` covers both.
`PVC03V_OSD_SENTINEL=1` fills
the OSD planes with 0xA5/0x5A as an observation aid.

`PVC03V_SDHCI=1` enables the three standard SDHCI controllers at
`0x7C300000/0x7C302000/0x7C304000`; attach a raw image with
`-drive if=sd,index=0,format=raw,file=...` (or use `tools/s5_qemu_run.py --sd`).
`PVC03V_SVC=1` attaches the out-of-band service protocol to a chardev (default id
`pvc03v-svc`); for example `tools/s5_qemu_run.py --tag svc --seconds 45
--svc /tmp/pvc03v-svc.sock`, then run `S5_SVC_BACKEND=qemu
S5_QEMU_SVC=/tmp/pvc03v-svc.sock python3 tools/s5_status.py`.

`PVC03V_NAND_BOOT=1` enables the M4a boot-ROM assist: at machine init it reads
`PVC03V_FLASH` directly, extracts the `0xFE7000`-byte program payload starting
at NAND physical page 256 (`PVC03V_NAND_BOOT_PAGE` overrides; `_SIZE` must be a
multiple of 2048), and writes it linearly to `0x86280000`. This lets
`--no-program-loader` boots run the real image3 NAND scan and still reach the
UI. `tools/nand_boot_selftest.py` restores image3's original probe bytes in a
private flash copy and validates this path. Update/rollback cold boot (M4b) is
still blocked on M1d activation/resource staging. See
`notes/QEMU_FIDELITY_ROADMAP.md` for the full M1/M2 acceptance record.

Audio capture is opt-in: `PVC03V_AUDIO_CAPTURE=/tmp/out.wav` overlays the
AVIO channel-1 descriptor registers at `0x7C140618`/`0x7C14061c` and writes
each PCM burst as a 44.1 kHz mono s16le WAV; `PVC03V_AUDIO_TRACE=1` logs the
register accesses. See `tools/audio_selftest.py` for the official queue →
consumer → sound-table → AVIO path.

`pvc03v.ctl` at `0x7F03E000` exposes the mode dial (`+0x00`), drive dial
(`+0x04`), battery ADC (`+0x08`), AUX ADC (`+0x0C`) and control flags
(`+0x10`, bit0 card door, bit1 power off). Initial values come from
`PVC03V_MODE_DIAL`, `PVC03V_DRIVE_DIAL`, `PVC03V_BATTERY_ADC`,
`PVC03V_AUX_ADC`, and `PVC03V_CARD_DOOR_OPEN`; the service protocol can update
them at runtime. `tools/input_selftest.py` exercises the full path.

Never pre-arm `*0x06F498B8` directly: it can wake the UI before bank 4 is
loaded and fault in the C++ constructors.

## Current status

- Normal official UI & hardware input: **verified end-to-end** — first-boot
  Time Zone / Clock Set wizard, Live Shooting HUD, Main Menu navigation across
  all categories and sub-menus (Setup, Custom, Video, Photo, Version Display),
  and Playback mode (`p`) all render cleanly with zero stderr and rc 0.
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
