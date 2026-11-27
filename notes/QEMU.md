# QEMU `pvc03v` 机器模型 — Panasonic LUMIX DC-S5 固件模拟技术参考

> 目标：在本地 QEMU 8.2.2 自定义机器 `pvc03v`（SoC `panasonic,pvc03v`，4× Cortex-A7）上端到端运行未修改的官方 Panasonic LUMIX DC-S5 V2.90 固件，实现官方 UI/OSD 合成、完整菜单、回放与硬件按键交互。
>
> **当前状态（2026-11-27，已达成目标并通过全部回归验收）**：官方 `loader1 → loader2 → image3 → program` 全链与 567 个真实 NAND 资源块在 `pvc03v` 上零异常运行；DMP SMAPH-H OpenVG GPU 与完整硬件 ADC/GPIO 按键矩阵已完备建模，支持首次开机时区/时钟向导、实时取景 HUD、全分类主菜单（照片/视频/自定义/设置/版本显示）与回放模式交互；正常开机与工厂 OSD 自检回归全部通过。

---

## 1. 机器模型与硬件映射

源码：`qemu/pvc03v.c`（须与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 保持逐字节一致）。

### 1.1 内存与外设地址空间

| 区域 | 物理地址 | 大小 | 说明 |
|---|---|---|---|
| DDR Bank 0 | `0x80000000..0xBFFFFFFF` | 1 GiB | 主 RAM（固件窗口表 `0x06FF11B0`）；`program.bin` 加载于 `0x86280000` |
| DDR Bank 1 | `0xC0000000..0xFFFFFFFF` | 1 GiB | 高位 1 GiB DDR（满足 REC 模式 YUV 池分配，消除 `0x06735ce2` Data Abort） |
| 低地址 DDR 别名 | `0x00000000..0x3FFFFFFF` | 1 GiB | Bank 0 别名（对应硬件 bit31 忽略；VA `0x06280000` 恒等映射落入 `0x86280000`） |
| 高地址 DDR 别名 | `0x40000000..0x6FFFFFFF` | 768 MiB | **默认不映射**：固件表 `0x06FF11B0` 的 Bank 1 行带 `0x0000dead`，无低地址别名；`PVC03V_BANK1_LOW_ALIAS=1` 可恢复旧行为 |
| 低 SRAM | `0x00000000` | 1 MiB | 覆盖别名最低 1 MiB；异常向量、延时指针表、loader 低拷贝 |
| 系统 SRAM | `0x70000000` | 4 MiB | 从核邮箱 `0x70029CE0`、引导窗 `0x70028000`、RTOS 消息环 `0x70100Axx` |
| GIC-400 (GICv2) | Dist `0x70001000` (+`i*0x8000`)；CPUIF `0x70002000` (+`i*0x8000`) | 4 核代理 | `num-irq=544`，独立每核 GICD/GICC 代理窗，支持跨核 SGI-0 重调度 |
| NAND 控制器 | Reg `0x70021000`；DMA IPC `0x7F000D00`；后端 `0x100000000` | 132 MiB | 2112 B 物理页（4×512 数据 + spare），4-quarter FIFO、奇偶块位与 BCH 尾过滤、扇区 DMA 拷贝 |
| Media DSP 窗 | `0x7B000000` | 1 MiB | DSP#0 (`0x7B004000`) 与 DSP#1 (`0x7B044200`) 启动握手模型 |
| 系统控制 / DMP GPU | `0x7C000000`（DMP 位于 `0x7C168000`，大小 `0x3000`） | 4 MiB | `0x7C160000..0x7C16013F` 电源域请求/应答寄存器；`0x7C168000` DMP SMAPH-H OpenVG GPU |
| 外设窗底座 | `0x7F000000` | 2 MiB | RAM 底座 + 精确外设 overlap |
| SP804 定时器 ×26 | `0x7F020000 + (ch/2)*0x1000 + (ch%2)*0x20` | 26 通道 | 严格匹配固件表 `0x06FF2A50` / IRQ 映射 `0x06FF1240`，逐路连至 **GIC INTID `36..61`**（`ch=0` INTID 36 为 RTOS Tick，`ch=6` INTID 42 为传感器上电序列器） |
| 自由运行计数器 | `0x7F02F000` | 4 KiB | 1 MHz 虚拟时钟 `qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)/1000` |
| 硬件 ADC ×3 | `0x7F030000` / `0x7F031000` / `0x7F032000` | 3 块 | 模式旋钮、主电池电压（Block 0 ch 11）、AF 摇杆、PLAY/LVF、后背四向键梯形电阻 |
| 硬件 GPIO 焊盘 | `0x7F081000`（电源拨杆）+ 10 个按键焊盘 `0x7F08xxxx` | 按地址 | 电源拨杆默认 ON（低有效）；物理按键由固件轮询器 `0x06544974` 原生读取 |
| 系统控制器 | `0x7F038000` | 4 KiB | `+0x78=0xf`、`+0x7c=3`、`+0x32c` bit9 恒 1（PLL ready）；`PVC03V_SYSCON_TRACE=1` 可跟踪 |
| 虚拟测试按键（旧） | `0x7F03F000` | 4 KiB | 保留给 `qemu/demo/` 自检程序使用（官方固件不读此地址） |
| SSP PL022 ×7 | `0x7F040000 + i*0x1000` | 7 通道 | 默认使用真实 `TYPE_PL022`；通道 3 挂 RTC/备份寄存器 peer，其它通道为空总线（MISO=0）。旧字节锁存模型可用 `PVC03V_SSP_FWUART=1` 恢复 |
| RTC/备份寄存器 peer | SSP3 + CS 桥 `0x7F081C0C` | 3 字节协议 | 两字节大端寄存器地址（bit0=读）+ 一字节数据；前两字节返回 `0xFF`，冷复位值按原厂调用重建，`PVC03V_RTC_TRACE=1` 可跟踪 |
| I2C 控制器 ×5 | `0x7F058000 + i*0x100` | 5 通道 | GIC INTID `282..286`；START 置 status bit3 / control bit4，进入原厂 generic-controller-error 路径；`PVC03V_I2C_NO_ERROR=1` 关闭错误注入，`PVC03V_I2C_TRACE=1` 跟踪 |
| PL011 UART ×5 | `0x7F050000 + i*0x1000` | 5 通道 | GIC INTID 85/86/294/295/296（SPI 输入 53/54/262/263/264）+ `+0x30` 通道中止收尾 shim |

### 1.2 CPU 与周期中断

- **4× `cortex-a7`**（`-smp 4`）：RTOS 在 core 0..2 上调度（512 优先级队列 `0x200d8`，`tcb+0x98` 低 3 位反相亲和掩码）；core 3 留给 Linux（启动阶段在 `0x384` 等待邮箱，由 `PVC03V_LINUX_HS_STUB` 报告 IPC 离线）。
- Reset 时开启每核 VFP（`CPACR=0x00F00000`、`FPEXC.EN=1`）。
- **周期显示/传感器 VD 中断**（默认开启，16 ms 交替半帧 ~31 Hz 满帧）：
  - **AVIO VD**：GIC INTID **196**（VD start `0x0648fdd8`）、**230 / 232**、**231 / 233**（VD0/VD1 end `0x0648fc8c`），`PVC03V_VD_IRQ=0` 可关闭。
  - **Sensor/IPU SOF/EOF VD**：GIC INTID **192 / 193**，`PVC03V_SENSOR_VD_IRQ=0` 可关闭。
- **SP804 虚拟计数补丁**（`qemu/patches/0003-hw-timer-sp804-virtual-counter.patch`）：当固件只开 IE 不置 `ENABLE` 时仍递减返回虚拟微秒计数，使 `0x6745B5E` 超时循环能正常结束。
- **SP804 单次定时器 LOAD 重触发**：新增 `load-rearms-oneshot` 属性并默认用于 26 路；原厂启动代码只写 LOAD 来重装已到期的 one-shot，QEMU 原生 ptimer 在这种写法下会停止。时钟仍为 1 MHz（`PVC03V_SP804_27MHZ=1` 可试 27 MHz；当前会在 core 3 触发 UDEF，暂不作默认）。

---

## 2. 启动链、资源分区与 Bring-up 开关

### 2.1 官方全链启动与 NAND 镜像

`qemu/mk_flash_full.py` 基于真机只读转储（`output/s5_flash_A_0_2MB.bin`、`output/qemu/resource_real.bin`、`output/qemu/stage6_pairs.bin`、`output/qemu/feed_all.bin`）和 `output/decrypted/` 合成 132 MiB 镜像 `output/qemu/flash_full.bin`，完整编码 `L=0..566` 全部 567 个 128 KiB 逻辑资源块（含 `postboot1..5`、`dram_sleep`、`eep_*`、`osdover` 字库、`osddata`、`menu_save`）。官方固件原文件**完全不修改**；仅在生成的 `flash_full.bin` 中写入 3 处极小补丁：

| 物理偏移 | 原内容 | 补丁 | 作用 |
|---|---|---|---|
| `0x005C20` | `0a000003` (loader2 `beq`) | `e1a00000` (`nop`) | 强制读取 image3 |
| `0x006CA0` | `fee7` (loader2 `b .`) | `00bf` (`nop`) | 跳过未建模硬件的平台探测死循环 |
| `0x013F6C` | image3 NAND probe 入口 | `00 20 70 47` (`movs r0,#0; bx lr`) | image3 NAND 初始化直接成功 |

`program.bin` 通过 `-device loader,file=output/decrypted/program.bin,addr=0x86280000` 预载至物理 DDR。

### 2.2 标准运行环境变量（`BASE_ENV`）

`tools/s5_qemu_run.py` 与 `qemu/run_full.sh` 均默认启用以下 bring-up 开关：

| 环境变量 | 默认值 | 说明 |
|---|---|---|
| `PVC03V_BOOT=loader1` | 必需 | 从 `loader1.bin` 开始官方全链引导 |
| `PVC03V_FLASH=.../flash_full.bin` | 必需 | 挂载 132 MiB 全量资源 NAND 镜像 |
| `PVC03V_TICKLE_11C=1` | `run_full.sh` 默认 1 | 仅在 worker `0x11c` 发布 `0x090EDB04` 前限制早期调度 tickle，保护 NAND 装载 |
| `PVC03V_SKIP_MEDIA_INIT=1` | 默认 1 | 跳过未建模媒体外设同步等待 |
| `PVC03V_SKIP_RES_SVC=1` | 默认 1 | 跳过远端资源服务等待 |
| `PVC03V_SKIP_PARK=1` | 默认 1 | 跳过启动停驻检查 |
| `PVC03V_SKIP_CONSOLE=1` | 默认 1 | 跳过串口控制台阻塞 |
| `PVC03V_SKIP_SVC_WAIT=1` | 默认 1 | 跳过 4 处 `0x810c`/`0x810e` Core-3 远端 RPC 等待 |
| `PVC03V_LINUX_HS_STUB` | 模型内默认开 (`=0` 关) | 报告 Core-3 IPC 离线，预置 `*0x06F498F0=0x3F`，并通过 `*0x06F498B4=0x1F` 触发 `TCB#253` 原生加载 5 个 NAND 资源段（加载完毕后原生置位 `*0x06F498B8=0x7FFFFFFF` 唤醒 `TCB#284`；**切勿**直接预置 `*0x06F498B8`） |
| `PVC03V_DMP_TRACE=1` | 默认关 | 输出 DMP 渲染作业与扫描条带日志 |
| `PVC03V_DMP_PC_TRACE=1` | 默认关 | 在 DMP kick 寄存器（`0x10D0/0x10E0/0x20F0/0x0C18/0x001C`）写入时输出 guest `PC/LR` 与 l1/l2 命令缓冲范围，用于定位固件侧 OpenVG/字体绘制链 |
| `PVC03V_KEY_TRACE=1` | 默认关 | 输出 QMP 按键事件与固件 GPIO 读取日志 |
| `PVC03V_OSD_SELFTEST=1` | 默认关 | 触发 `L=4` 官方工厂 OSD 自检图案（用于回归验收） |
| `PVC03V_POWER_OFF=1` | 默认关 | 模拟电源拨杆置 OFF |

---

## 3. DMP SMAPH-H OpenVG GPU 与 OSD 扫描输出

### 3.1 GPU 寄存器与中断（`0x7C168000`, 大小 `0x3000`）

- **GIC 中断**：`INTID 256`（render 完成，ack `0x1020=0`）、`INTID 257`（`irq surf` 硬件清屏 `0x0010..0x001c`）、`INTID 258`（2D BitBLT `0x0C18`）。
- **双命令列表锁步执行**：`0x10D4`/`0x10DC`（`cmd1` 几何流，长度单位 8 B）与 `0x10E4`/`0x10EC`（`cmd2` 着色与合成流，长度单位 8 B）以 `cmd1[0x007c]=1 <-> cmd2[0x01a6]=1` 同步触发执行。
- **`cmd1` 几何操作码**（已完整覆盖开机、取景 HUD、全菜单与回放）：
  - `0x40`（8 B）：带 4-bit 字节掩码的寄存器写（`0x0040..0x0048` 列主序 3×3 24-bit 浮点矩阵 `s1e7m16` 偏置 63；`0x0060` bit1=4×AA、bit8=1 填充/0 描边；`0x0069` 描边半宽；`0x0083` 条带尺寸）。
  - `0x28`（12 B）：`MOVE_TO (x, y)`。
  - `0x29`（12 B）：`LINE_TO (x, y)`。
  - `0x30`（20 B）：`QUAD_TO (cx, cy, x, y)`。
  - `0x31`（28 B）：从当前光标出发的 3 点 `CUBIC_TO (x1,y1, x2,y2, x3,y3)`（填充与描边，负责所有曲线图标与字体如 `STD.`、`ISO AUTO`、`3:2`、`24M`、`OFF`/`ON`、相机/视频/齿轮/扳手/语言/夏令时图标）。
  - `0x33`（36 B）：4 点 `CUBIC (x0,y0, x1,y1, x2,y2, x3,y3)`。
  - `0x2a..0x2c`（12 B）：描边切线/封口元数据。
- **`cmd2` 着色与合成寄存器**（逐条由固件 OpenVG 驱动 `0x064fd35a`、`0x064f39ee`、`0x0660bcb0` 反汇编核实）：
  - **裁剪**：`r2[0x0115] bit 0` = `VG_SCISSORING` 总开关；`r2[0x0100] & 0xff` = 激活裁剪矩形数（0..32）；`r2[0x00c0 + 2*i]` / `r2[0x00c1 + 2*i]` = 第 `i` 个裁剪框 `(max<<16)|min`。
  - **混合**：`r2[0x01a5] bit 0` = 目标读/混合使能（`0` = `VG_BLEND_SRC` / `vgClear` 直接覆盖；`1` = `VG_BLEND_SRC_OVER` Alpha 混合）。
  - **掩码目标过滤**：`r2[0x01a0] bit 8` 或 `r2[0x0184] bit 8` 置位时表示目标为 OpenVG 掩码表面，跳过不写可见颜色缓冲；普通 `vgClear`（含主菜单 `solid=0xff010101` 背景清屏）正常执行。
  - **填充模式（`r2[0x0184] & 0xf`）**：`8`=纯色（`r2[0x0185]` ARGB8888）、`2`=纹理采样（`0x0155` PA、`0x0158`/`0x0152` 宽高与步长、`0x010c..0x0114` 行主序 UV 矩阵；因离屏图标纹理表面同样按顶向下 `fb_y = fb_h - 1 - y` 光栅化到 DDR，`dmp_sample_tex()` 同步执行 `ty = tex_h - 1 - ty` 翻转以保证位图图标正向显示）、`0`=256 项线性渐变 LUT（`0x016b`/`0x016c`、`0x0103..0x010b` 渐变矩阵）。
  - **硬件表面清屏（`irq surf`）**：写 `0x001c` 时按 `r10`..`r14` 范围用 32-bit 字 `r18` 填充清屏（消除双缓冲切换残影）。

### 3.2 OSD 扫描输出（`pvc03v_osd_refresh`）

- 正常官方 UI 使用双缓冲 DMP 颜色缓冲 `0x8DA0A800` / `0x8DD0A800`（1024×768 中有效视口为 **DDR 顶向下 `row 0..639, x 0..959`**，格式 `0xRRGGBBAA` / 小端字节 `[A,B,G,R]`，与实机 DDR 及 Plane A 完全一致；DMP 硬件写入时自动将 OpenVG `y=128..767` 翻转为 DDR `row=0..639`，并把 `0xAABBGGRR` 寄存器色转换为 `0xRRGGBBAA`）。
- `pvc03v_dmp_raster_strip` 仅在 `fb_w >= 960 && fb_h >= 640` 时更新 `s->dmp_fb_pa`，防止 48×40 离屏图标缓存覆盖显示扫描指针。
- 当启用 `PVC03V_OSD_SELFTEST=1` 时，由于 DMP 缓冲与 Plane A (`0x8DC00000`) 物理重叠，模型跳过 DMP 渲染并直接扫描 Plane A（1024×720，stride 4096，`[A,B,G,R]`），保证工厂自检逐字节一致。

---

## 4. 硬件 ADC 与 GPIO 按键矩阵

### 4.1 电池与拨盘 ADC（`0x0659ED98`，`0x7F030000`/`1000`/`2000`）

| 块 / 通道 | 寄存器偏移 | 功能 | 建模值 |
|---|---|---|---|
| Block 0 ch 1 | `+0x18` | 模式旋钮 (`0x065439EA`) | `0`（有效档位；`1023` 会触发“模式旋钮不在正确位置”） |
| Block 0 ch 5 | `+0x28` | AF 摇杆梯形电阻 | `0x3ff`（空闲） |
| **Block 0 ch 11** | **`+0x40`** | **主电池电压**（`0x06777978`，表 `0x06319100`：关机 `< 0x255`，满电 `> 0x35e`） | **`0x380`**（满电 5 格；此前为 `0` 导致开机 6 秒后触发低电关机锁死按键） |
| Block 1 ch 1 | `+0x18` | `AF_AE_LOCK` (`f`) | `300` 按下 / `0x3ff` 空闲 |
| Block 1 ch 4 | `+0x24` | 驱动模式拨盘 | `0`（有效档位） |
| Block 1 ch 6 | `+0x2C` | `PLAY` (`p`) / `LCD_EVF` (`e`) | `0`=PLAY (`evt 9`) / `850`=LCD_EVF (`evt 0xa`) / `512`=空闲 |
| Block 2 ch 0 | `+0x14` | 后背四向键 (`0x06545554`) | **`0`=LEFT (`evt 3`)、`184`=UP (`evt 5`)、`387`=RIGHT (`evt 4`)、`602`=DOWN (`evt 6`)**、`0x3ff`=空闲 |
| Block 2 ch 3 | `+0x20` | 辅助电池/温度 | `0x3ff` |

### 4.2 物理 GPIO 焊盘与 `0x08AA89E4` 映射表

| GPIO 地址 | 有效电平 | raw 位 | cooked 位 | UI 事件 | QMP / `keys.py` |
|---|---|---|---|---|---|
| `0x7F081000` | 低有效 | — | — | 电源拨杆 | 默认 ON (`PVC03V_POWER_OFF=1` 关) |
| `0x7F082814` | 低有效 | `0x08000` | `0x00010` | `evt 7` (`MENU/SET`) | `enter` / `ret` |
| `0x7F080050` | 低有效 | `0x00400` | `0x00020` | `evt 8` (`DISP`) | `d` / `display` |
| `0x7F08106C` | 低有效 | `0x00800` | `0x04000` | `evt 0x19` (`Q_MENU`) | `esc` |
| `0x7F08103C` | **高有效** | `0x00001` | `0x00100` | `evt 0` (`DELETE/BACK`) | `back` / `backspace` / `del` |
| `0x7F081038` | 低有效 | `0x00002` | `0x00200` | `evt 1` (`SHUTTER_HALF`) | `a` |
| `0x7F080420` | 低有效 | `0x02000` | `0x00400` | `MOVIE` | `tab` / `movie` |
| 子 MCU SPI `0x08AA0976` | 低有效 | bit 12 → `0x40` | `0x00800` | `SHUTTER_FULL` | `space`（空闲 `0xFFFF`） |

> **防抖时长说明**：固件轮询器 `0x06544974` 在 TCG 下约 4 Hz 运行，防抖按键需连续采样 3 次，因此 `qemu/keys.py` 默认 `--hold 1500` ms。

---

## 5. 构建、运行与验收回归

### 5.1 同步源码并编译
```sh
cp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c
ninja -C tools_re/qemu-build qemu-system-arm
# 首次构建请直接运行 ./qemu/build_qemu.sh
```

### 5.2 交互运行
```sh
PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart
# 等待约 20 s 启动完成后：
./qemu/screen.py /tmp/shot.png
./qemu/keys.py enter    # 进入时区地图 -> 再按进入时钟设置
./qemu/keys.py right    # 切换时区（Beijing -> Seoul/Tokyo）
./qemu/keys.py back     # 退出向导 / 关闭“无记忆卡”弹窗进入实时取景 HUD
./qemu/keys.py enter    # 打开主菜单（支持 up/down/left/right/enter/back 全层级导航）
./qemu/keys.py p        # 切换至回放模式
```

### 5.3 已验证视觉证据（`output/qemu/`）

| 截图 | 验证内容 |
|---|---|
| `ui_verified_boot.png` | 首次开机“请设置时区”+“设置”按钮 + 右上角 5 格满电图标 |
| `ui_verified_timezone.png` | 蓝色世界地图（Beijing/Hong Kong/Kuala Lumpur/Singapore，`GMT + 8:00`，夏令时太阳+时钟图标） |
| `ui_verified_live_hud.png` | 实时取景 HUD（`STD.`、`FINE L`、`P`、`10s`、`C2 P`、测光、`±0`、`ISO AUTO`、双卡槽、5 格电池） |
| `ui_verified_menu_setup.png` | 主菜单“其他”页（橙色扳手、全部 6 个大类图标、语言说话人图标、零残影） |
| `ui_verified_menu_photo.png` | 主菜单“画质 1”页（`STD.`、测光、`3:2`、`FINE`、`L 24M`、`OFF`、`ON`） |
| `ui_verified_version.png` | 版本显示页（`固件更新`、`软件信息`、`机身固件 Ver.2.9`、`镜头固件 -.-`） |
| `ui_verified_playback.png` | 回放模式（`p` 键切换，纯黑底“无记忆卡”+ 双卡槽叉号 + 5 格电池） |

### 5.4 回归测试套件（2026-11-27 全通过）

1. **源码一致**：`cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 返回 `0`。
2. **正常开机 UI 回归（45 s）**：
   `./tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1`
   → `rc=0`，除右上角新渲染的 5 格电池图标（`x=867..927, y=20..58`）外，其余 612,330 像素与 `output/qemu/ui_normal_boot.png` 差值 >10 为 **0**。
3. **工厂 OSD 自检回归（45 s）**：
   `./tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1 --pmem 0x8DC00000:0x2D0000:planeA.bin`
   → `rc=0`、`stderr=0`，Plane A 前 2,949,120 字节与 `output/qemu/osd_final_planeA.bin` **0 字节差异**。

---

## 6. 调试方法

- **GDB 远程调试**：运行 `./tools/run_gdb.sh` 后，使用 `gdb-multiarch -ex 'target remote :1234'` 连接。
- **QMP 交互**：保持单个 Unix socket 连接打开（`-qmp unix:/tmp/pvc03v.qmp,server,nowait -monitor none`），先发 `qmp_capabilities`，支持 `screendump`、`send-key`/`input-send-event`、`pmemsave`、`human-monitor-command` 与 `quit`。
- **硬件跟踪开关**：`PVC03V_DMP_TRACE=1`（GPU 作业与条带）、`PVC03V_DMP_PC_TRACE=1`（DMP 提交 PC/LR 与命令缓冲）、`PVC03V_KEY_TRACE=1`（按键与 GPIO 读取）、`PVC03V_NAND_TRACE=1`（NAND 控制器）、`PVC03V_SYSCON_TRACE=1`（系统控制器）、`-trace enable=gic_*,file=/tmp/gic.log`（GIC 中断）。

---

## 7. 已知边界与后续可扩展项

- **已达标主线**：官方全链启动、DMP OpenVG 渲染、时区/时钟向导、实时取景 HUD、全菜单交互与回放切换均已就绪。
- **尚未建模的外设（按需扩展）**：
  1. SDHCI / 虚拟 SD 卡控制器（目前相机正常报告“无记忆卡”；接入后可测试卡内照片回放与 exFAT 侧载仿真）；
  2. Core-3 Linux 启动与核间共享内存 IPC（目前由 `PVC03V_LINUX_HS_STUB` 保持离线，用于后续 Wi-Fi/`psm` 联合仿真）；
  3. 传感器图像帧注入与 IPU Live View 背景流（目前 Live View 背景为深色底 + 官方 HUD）；
  4. `image3` 直接从 NAND 读取 `program.bin`（去掉 `-device loader` 预载）。

---

## 8. 相关文件

| 路径 | 内容 |
|---|---|
| `qemu/pvc03v.c` | `pvc03v` 机器模型源码（须与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 相同） |
| `qemu/patches/` | QEMU 8.2.2 meson/Kconfig 注册、SP804 虚拟计数与 LOAD 重触发补丁 |
| `qemu/build_qemu.sh` | 安装源码、打补丁并编译 `arm-softmmu` |
| `qemu/mk_flash_full.py` | 合成含 567 个真实资源块的 132 MiB `output/qemu/flash_full.bin` |
| `qemu/run_full.sh` | 启动官方全链并进入交互 UI（支持 QMP/VNC） |
| `qemu/screen.py` / `qemu/keys.py` | QMP 截图与按键注入工具（默认 `--hold 1500` ms） |
| `qemu/README.md` | 快速上手与开关速查 |
| `qemu/run_demo.sh` / `qemu/demo/` | 独立显示/按键硬件自检 Demo |
| `qemu/mk_flash.py` / `qemu/mk_shims.py` / `qemu/run.sh` | 早期 loader3 直启对照脚本（保留作兼容对照） |
| `tools/s5_qemu_run.py` / `tools/run_gdb.sh` | 定时回归驱动与 GDB 调试入口 |
| `HANDOFF.md` | 项目级当前状态与交接总览 |
