# QEMU `pvc03v` Machine Model — Panasonic LUMIX DC-S5 Reference

Custom QEMU 8.2.2 machine for the **Panasonic LUMIX DC-S5** (`panasonic,pvc03v`, 4× Cortex-A7, V2.90). Boots the unmodified official chain (**`loader1 -> loader2 -> image3 -> program`**) + all 567 NAND resource blocks, renders the official UI via the modelled **DMP SMAPH-H OpenVG/2D GPU**, and routes real button events through the firmware's own ADC/GPIO key pipeline.

> This is the single consolidated QEMU technical reference for `lumix_s5_research` (merging former `notes/QEMU.md` and `notes/QEMU_HW_MODEL_FACTS.md`).
> Keep `qemu/pvc03v.c` **byte-for-byte identical** to `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` and `playground/Luminol/qemu/pvc03v.c` (`make doctor` enforces parity).

---

## 1. Layout, Build & Quick Run

| Path | Purpose |
|---|---|
| `pvc03v.c` | `pvc03v` machine model (copied into `tools_re/qemu-8.2.2/hw/arm/`) |
| `patches/` | QEMU 8.2.2 meson/Kconfig registration + SP804 virtual-counter & one-shot LOAD-rearm patch |
| `build_qemu.sh` | Install model into QEMU 8.2.2 tree and build `tools_re/qemu-build/qemu-system-arm` |
| `mk_flash_full.py` | Build 132 MiB `output/qemu/flash_full.bin` (567 real NAND resource blocks) |
| `run_full.sh` | Boot full official chain into interactive UI (QMP `/tmp/pvc03v.qmp`, optional VNC) |
| `screen.py` / `keys.py` | QMP screendump (`PNG`) & key injector (default `--hold 1500` ms) |
| `mk_flash.py`, `mk_shims.py`, `run.sh`, `demo/` | Legacy direct-loader3 self-test path |

```sh
# Build (deps: ninja-build meson libglib2.0-dev libpixman-1-dev zlib1g-dev)
./qemu/build_qemu.sh

# Timed smoke run + screenshot (/tmp/s5_ui.png, 960x640)
make qemu-smoke
# or: tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1

# Interactive session
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart
./qemu/screen.py /tmp/shot.png
./qemu/keys.py enter    # MENU/SET
./qemu/keys.py right    # Rear D-pad right

# GDB debugging & Out-of-band service self-test
./tools/run_gdb.sh      # then: gdb-multiarch -ex 'target remote :1234'
make test-svc
```

---

## 2. Memory Map & Hardware Peripherals

| Region | Physical Address | Size / Notes |
|---|---|---|
| DDR Bank 0 | `0x80000000..0xBFFFFFFF` | 1 GiB main RAM (firmware table `0x06FF11B0`); `program.bin` at `0x86280000` |
| DDR Bank 1 | `0xC0000000..0xFFFFFFFF` | 1 GiB high DDR (eliminates REC-mode YUV Data Abort at `0x06735ce2`) |
| Bank 0 Low Alias | `0x00000000..0x3FFFFFFF` | 1 GiB Bank-0 mirror (hardware ignores bit31; VA `0x06280000 -> PA 0x86280000`) |
| Bank 1 Low Alias | `0x40000000..0x6FFFFFFF` | **Unmapped by default** (`0x06FF11B0` marks `0x0000dead`); `PVC03V_BANK1_LOW_ALIAS=1` restores old alias |
| Low SRAM / Sys SRAM | `0x00000000` (1 MiB) / `0x70000000` (4 MiB) | Vectors, loader trampoline (`0x70028000`), secondary mailboxes (`0x70029CE0`), RTOS ring (`0x70100Axx`) |
| GIC-400 (GICv2) | Dist `0x70001000` (+`i*0x8000`), CPUIF `0x70002000` | `num-irq=544`, per-core distributor aliases at `0x70009000/11000/19000` |
| NAND Controller | Reg `0x70021000`, DMA IPC `0x7F000D00`, Backing `0x100000000` | 132 MiB (or 1 GiB w/ `PVC03V_NAND_EXTEND=1`), 2112 B pages (`4×512 + spare`), 4-quarter FIFO |
| Media DSP & XM4 / IMX410 | `0x7B000000` (1 MiB) + `0x7B100000` (320 KiB) + `0x7B190000` (64 KiB) | DSP#0 (`0x7B004000` IBIS) & DSP#1 (`0x7B044200` L-Mount) handshake; dedicated `pvc03v.xm4_sram` (`0x7B100000..0x7B14FFFF`, decoupled from Bank-0 DDR alias) + `pvc03v.imx410_bus` (`0x7B190000..0x7B19FFFF`) |
| Sysctl & DMP GPU | `0x7C000000` (4 MiB); DMP at `0x7C168000` (`0x3000`) | `0x7C160000..0x7C16013F` power-domain req/ack; DMP SMAPH-H OpenVG/2D GPU |
| SP804 Timers ×26 | `0x7F020000 + (ch/2)*0x1000 + (ch%2)*0x20` | Exact GIC INTIDs `36..61` (table `0x06FF2B20`); `load-rearms-oneshot` enabled; default 1 MHz (`PVC03V_SP804_27MHZ=1` experimental) |
| Free-Running Counter | `0x7F02F000` (4 KiB) | 1 MHz virtual clock (`QEMU_CLOCK_VIRTUAL / 1000`) |
| ADC ×3 | `0x7F030000` / `0x7F031000` / `0x7F032000` | Dials, battery voltage (`Block 0 ch 11 = 0x380`), AF joystick, DISP/DELETE ladder, rear D-pad |
| System Controller | `0x7F038000` (4 KiB) | `+0x78=0xf`, `+0x7c=3`, `+0x32c` bit9=1 (PLL ready); `PVC03V_SYSCON_TRACE=1` |
| Virtual Control Panel | `0x7F03E000` (emulator-only) | `+0x00` Drive Dial, `+0x04` Mode Dial, `+0x08` Battery ADC, `+0x0C` Aux ADC, `+0x10` flags (bit 1 = power off) |
| SSP PL022 ×7 + RTC | `0x7F040000 + i*0x1000` | Real `TYPE_PL022`; ch3 hosts 3-byte RTC/backup peer via CS `0x7F081C0C` (`PVC03V_RTC_TRACE=1`, legacy `PVC03V_SSP_FWUART=1`) |
| PL011 UART ×5 | `0x7F050000 + i*0x1000` | GIC INTID `85/86/294/295/296` (SPI `53/54/262/263/264`) |
| I²C ×5 | `0x7F058000 + i*0x100` | GIC INTID `282..286`; defaults to observed error path (`PVC03V_I2C_NO_ERROR=1`, `PVC03V_I2C_TRACE=1`) |
| GPIO Button Pads | `0x7F081000` (Power Lever) + 10 pads `0x7F08xxxx` | Read natively by firmware poller `0x06544974` |

**Periodic Display / Sensor VD IRQs** (16 ms alternating half-frame, ~31 Hz full frame):
- AVIO VD: GIC INTID `196`, `230/232`, `231/233` (`PVC03V_VD_IRQ=0` disables)
- Sensor/IPU SOF/EOF VD: GIC INTID `192/193` (`PVC03V_SENSOR_VD_IRQ=0` disables)

---

## 3. Boot Chain, `flash_full.bin` Shims & Bring-up Switches

`mk_flash_full.py` synthesizes `output/qemu/flash_full.bin` from read-only dumps without modifying official firmware, applying only 3 minimal bring-up shims inside the generated flash image:
1. `0x005C20`: `0a000003` (`loader2 beq`) -> `e1a00000` (`nop`) — force `image3` read
2. `0x006CA0`: `fee7` (`loader2 b .`) -> `00bf` (`nop`) — skip unmodelled platform probe loop
3. `0x013F6C`: `image3` NAND probe -> `00 20 70 47` (`movs r0,#0; bx lr`) — succeed immediately

**Required Bring-up Environment (`BASE_ENV`, set automatically by `run_full.sh` & `s5_qemu_run.py`)**:
- `PVC03V_BOOT=loader1`, `PVC03V_FLASH=.../flash_full.bin`
- `PVC03V_TICKLE_11C=1`, `PVC03V_SKIP_MEDIA_INIT=1`, `PVC03V_SKIP_RES_SVC=1`, `PVC03V_SKIP_PARK=1`, `PVC03V_SKIP_CONSOLE=1`, `PVC03V_SKIP_SVC_WAIT=1` (covers 4 Core-3 RPC waits: `0x86786FCA`, `0x86786F48`, `0x8673C9E2`, `0x8673CB14`)
- `PVC03V_LINUX_HS_STUB` (default ON, `=0` disables): reports Core-3 IPC ring offline (`0x868C3B14`), pre-arms `*0x06F498F0=0x3F`, and triggers all 5 NAND resource banks via `*0x06F498B4=0x1F` so `TCB#253` (`0x06548f6a`) finishes loading banks 0..4 and natively raises `*0x06F498B8=0x7FFFFFFF` to wake UI controller `TCB#284`. **Never pre-arm `*0x06F498B8` directly** (triggers UDEF in C++ ctors before bank 4 loads).

**Opt-in Extensions & Trace Flags (off by default)**:
- `PVC03V_SVC=1` (`--svc /tmp/pvc03v.svc`): out-of-band `0x5C`/`0x9B`/`0x9C` service bridge (`S5_SVC_BACKEND=qemu`, verified by `tools/s5_svc_selftest.py`).
- `PVC03V_FLASH_ALLOW_WRITE=1` / `PVC03V_FLASH_SAVE=<path>` / `PVC03V_NAND_EXTEND=1` / `PVC03V_NAND_BOOT=1` (`--no-program-loader`): writable NAND, persistence on exit, 1 GiB backing, and cold boot loading `program` directly from NAND page 256.
- `PVC03V_AUDIO_CAPTURE=/tmp/out.wav` / `PVC03V_AUDIO_TRACE=1`: transparent AVIO DMA ch1 (`0x7C140600`) **48,000 Hz** 16-bit mono WAV export.
- `PVC03V_LIVEVIEW_TEST_PATTERN=1`: SMPTE bars + grayscale ramp behind transparent Live View HUD.
- `PVC03V_DRIVE_DIAL` / `PVC03V_MODE_DIAL` / `PVC03V_BATTERY_ADC` / `PVC03V_POWER_OFF=1`: initial virtual control panel state.
- `PVC03V_OSD_SELFTEST=1` / `PVC03V_OSD_SENTINEL=1`: Plane A (`0x8DC00000`, 1024×720, `[A,B,G,R]`) factory self-test / sentinel fill.
- `PVC03V_DMP_TRACE=1` / `PVC03V_DMP_PC_TRACE=1` / `PVC03V_KEY_TRACE=1` / `PVC03V_NAND_TRACE=1`: hardware tracing (DMP PC trace logs guest `PC/LR` and cmd1/cmd2 ranges on kick writes `0x10D0/0x10E0/0x20F0/0x0C18/0x001C`).

---

## 4. DMP SMAPH-H OpenVG/2D GPU (`0x7C168000`, Size `0x3000`)

- **IRQs**: `INTID 256` render done (`0x10D0`/`0x10E0`/`0x20F0` -> ack `0x1020=0`), `INTID 257` `irq surf` hardware clear (`0x0010..0x001C`), `INTID 258` 2D BitBLT (`0x0C18`).
- **Dual Command Lists (lockstep `cmd1[0x007c]=1 <-> cmd2[0x01a6]=1`)**: `0x10D4`/`0x10DC` (`cmd1` PA & len in 8-byte units), `0x10E4`/`0x10EC` (`cmd2` PA & len in 8-byte units).
- **`cmd1` Geometry Opcodes**:
  - `0x400<mask4><reg16>, val32` (8 B): masked reg write (`0x0040..0x0048` col-major 3×3 `f24` `s1e7m16` bias 63; `0x0060` bit1=4×AA, bit8=fill/stroke; `0x0069` stroke half-width; `0x0083` strip dims)
  - `0x28` (12 B) `MOVE_TO`, `0x29` (12 B) `LINE_TO`, `0x30` (20 B) `QUAD_TO`, `0x31` (28 B) 3-pt `CUBIC_TO`, `0x33` (36 B) 4-pt `CUBIC`, `0x2a..0x2c` (12 B) stroke meta
- **`cmd2` Shading/Compositing Regs** (verified vs firmware `0x064fd35a`, `0x064f39ee`, `0x0660bcb0`):
  - Scissor: `0x0115 bit 0` (`VG_SCISSORING`), `0x0100` count (`0..32`), `0x00c0..0x00ff` rects `(max<<16)|min`
  - Paint (`0x0184 & 0xf`): `8`=solid (`0x0185` ARGB), `2`=texture (`0x0155` PA, `0x0158`/`0x0152` dims/stride, `0x010c..0x0114` UV matrix), `0`=256-entry gradient LUT (`0x016b`/`0x016c`, `0x0103..0x010b`)
  - Target & Blend: `0x01a3` `(fb_h<<16)|fb_w`, `0x01a4` color buffer PA (`0x0da0a800`/`0x0dd0a800`), `0x01a5 bit 0` (`0`=SRC / `1`=SRC_OVER), `0x01a0`/`0x0184 bit 8` mask-surface skip
- **Scanout (`pvc03v_osd_refresh`)**: Tracks full-size (`>= 960×640`) DMP color buffers (`0x8DA0A800` / `0x8DD0A800`, 1024×768, top-down DDR `row 0..639, x 0..959`, pixel `0xRRGGBBAA` / LE `[A,B,G,R]`), ignoring offscreen icon caches.

---

## 5. Hardware ADC & GPIO Key Matrix (Verified Real-HW Labels)

Firmware key pipeline: `0x06544f76 -> 0x06544974 (buf0 @ 0x08E20F74) -> 0x06543fc8 -> 0x06543cfe (dtq 0x115) -> TCB#284 (uiTSK285) -> 0x06642d22` (raw->cooked table `0x08AA89E4`; poller ~4 Hz in TCG, 3-poll debounce -> `keys.py --hold 1500`).

### ADC Channels (`0x0659ED98`)
- **Block 0 `0x7F030000`**: ch 1 (`+0x18`) Left Drive Mode Dial (real S5 calibrated: `Single=670`, `Burst I=490`, `Burst II=319`, `Time Lapse=160`, `Self-Timer=0`); ch 5 (`+0x28`) AF Joystick (`kp_4/8/6/2`, idle `1023`); ch 11 (`+0x40`) Main Battery (`0x380` > `0x35e` full; `< 0x255` shutdown, table `0x06319100`).
- **Block 1 `0x7F031000`**: ch 1 (`+0x18`) `AF_AE_LOCK` (`f`, `300`/idle `1023`); ch 4 (`+0x24`) Right Mode Dial (`0` valid); ch 6 (`+0x2C`) **`DISP` (`p`, `<=341`) / `DELETE/BACK` (`e`, `>=682`)** / idle `512`.
- **Block 2 `0x7F032000`**: ch 0 (`+0x14`) Rear D-pad (`0`=LEFT, `184`=UP, `387`=RIGHT, `602`=DOWN, idle `1023`); ch 3 (`+0x20`) aux temp/batt (`1023`).

### GPIO Button Pads (`0x7F08xxxx`)
| GPIO Address | Polarity | Raw Bit | Real DC-S5 Function | QMP / `keys.py` |
|---|---|---|---|---|
| `0x7F081000` | active-low | — | Power Lever | Default ON (`PVC03V_POWER_OFF=1`) |
| `0x7F082814` | active-low | `0x08000` | `MENU/SET` (`KEY_CENTER`) | `enter` / `ret` |
| `0x7F080050` | active-low | `0x00400` | `PLAY` | `d` |
| `0x7F08106C` | active-low | `0x00800` | `Q_MENU` | `esc` |
| `0x7F08103C` | **active-high** | `0x00001` | `SHUTTER_HALF` | `back` / `del` |
| `0x7F081038` | active-low | `0x00002` | `SHUTTER_FULL` | `a` |
| `0x7F080420` | active-low | `0x02000` | `AF-ON` | `tab` |
| `0x7F08101C` / `1018` / `2C3C` | active-low | `0x80` / `0x100` / `0x80000` | `ISO` / `Fn5` / `Fn1` | `i` / `f5` / `f1` |
| Sub-MCU SPI `0x08AA0976` | active-low | bit 12 -> `0x40` | Legacy `SHUTTER_FULL` bit | `space` (idle `0xFFFF`) |

---

## 6. Known Unmodelled Peripherals (Future Research Scope)
1. Block-level SDHI controller (`0x7C300000` / `0x7C302000`) for native FAT32/exFAT SD card image mounting inside L3 boot.
2. Core-3 Linux full bring-up + shared-memory ICC ring (currently stubbed offline by `PVC03V_LINUX_HS_STUB`).
3. Live sensor frame injection into IPU/CDU pipeline & USB-C DWC3 device controller.
