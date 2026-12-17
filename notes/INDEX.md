# S5 固件与硬件全栈研究档案索引（18 篇，无死角接管级工程资料库）

> 最后更新：2026-12-17 ｜ **总入口 [`START_HERE.md`](../START_HERE.md)**（双轨分工 / 铁律 / 环境 / 任务路由）
> 校验：`make docs-check`（断链 / 孤儿文档）已并入 `make doctor`。**新增 `notes/*.md` 必须在本文登记，否则 doctor FAIL。**
> 正式固件与 `.s5p` 插件开发文档见 [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)（本地 `playground/Luminol/docs/`）。

---

## 1. 接管级全栈深度工程手册（8 篇硬件/固件手册 + 1 篇双仓 49 项勘误总账）

冲突仲裁优先级：**[`ERRATA_AND_CROSS_AUDIT.md`](ERRATA_AND_CROSS_AUDIT.md)** & 以下 8 篇全量二进制实证手册 > [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) > 其它专题档案。

### 第一波：芯片、内核、模块与平台骨架（4 篇）

| 文件 | 定位与覆盖深度 | 核心内容速览 |
|---|---|---|
| **[`SOC_HARDWARE_AND_MMIO_MANUAL.md`](SOC_HARDWARE_AND_MMIO_MANUAL.md)** | **SoC 硬件与 MMIO 完整手册** | `panasonic,pvc03v` 全芯片规范：MMU L1 全 4,096 项精确解码、GIC-400 全 448 INTID / 189 活跃 ISR（AMP 路由）、`0x70000000..0x7FFFFFFF` 全量外设孔径、232 引脚 GPIO/Pinmux/24 EXTI/按键矩阵、3-Bank 23 路 ADC、26 路 SP804、7 路 PL022 SPI、5 路 I²C（含 MMA8451Q / RPR-0521RS / Cypress TrueTouch / 竖拍手柄 GPIO 扩展）、5 路 PL011 UART、8 路 PWM (`0x7F039000`)、启动/复位/LPDDR4/`dram_sleep` |
| **[`RTOS_KERNEL_TASKS_AND_IPC.md`](RTOS_KERNEL_TASKS_AND_IPC.md)** | **RTOS 内核、287 任务与 IPC 权威手册** | ThreadX SMP G5.6.1.5.1 + μITRON 4.0 OSAL、IRQ (`d0..d31`) vs 主动切换 (`d8..d31`) NEON 保护、低 RAM 每核区 (`0x00020000..0x000209CC`)、~90 OSAL 系统调用与错误码（`E_TMOUT=-50`）、**符号执行导出全部 287 个 RTOS 任务 (`uiTSK001..287`)**、1.75 GiB DRAM 分配器 / `0x06FF11B0` 翻译核、`TID 254` `LOAD` 加载器、788 项 `postboot1` veneer 岛、运行时 **SGI 14** ICC |
| **[`POSTBOOT_IMAGING_VIDEO_LENS.md`](POSTBOOT_IMAGING_VIDEO_LENS.md)** | **`postboot1/3/5` 全景与影像/视频/快门/闪光灯手册** | 零压缩 `postboot1/3/5` 全分段地图（含 526 个 C++ RTTI 类）与尾洞；全 28 项照片风格、IMX410 双原生 ISO (`0x063029D0`)、AVIO 9³ 3D-LUT、Still DAG / CDU JPEG / RW2 EXIF+XMP / 10-bit `.HSP` (`yc_compress`)；243 项 `rec_mode` (`0x06E3B180`) / RCP / `rc12` / `setInitVideoParam` (`0x077C95B4`) / 录制限时 / HDMI；`MSHUT` 机械快门与热靴闪光灯（UART3 `0x7F053000`） |
| **[`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md)** | **显示 GPU/OSD/音频/存储/USB/Linux/协处理器总览** | DMP SMAPH-H GPU **全部 126 项 `eglGetProcAddress` 符号**（36 EGL + **83 OpenGL ES 1.1** + 7 OpenVG DMP）、`20_osdover`（7 FDL + 29 语种）与 `21_osddata`（23,560 项预编译 OpenVG 图标）、`keyevent_tbl` (`0x06F1003C` 129 项 + 消费 `0x0664BF94`)；28 槽 48 kHz 音频 / `19_music.bin`；SDHI / **64-bit VFS 完整 ABI**；USB-C DWC3 与 **全部 64 项 PTP 操作码**；Core-3 Linux `vmlinux` (28,401 `kallsyms`) + `rootfs1/2` + MT6630 无线栈；CEVA-XM4 全家族与 STM32L0 `usbcharge` |

### 第二波：实时相机态、镜头马达、传感器/ISP/实时取景与私有协议（4 篇）

| 文件 | 定位与覆盖深度 | 核心内容速览 |
|---|---|---|
| **[`CAMERA_STATE_TELEMETRY_AND_TOUCH.md`](CAMERA_STATE_TELEMETRY_AND_TOUCH.md)** | **实时相机态、曝光遥测、温控、屏态与触摸屏手册** | 完整曝光/拍摄 RAM 地图（Tv/Av/ISO/AE 偏差/EV/WB/照片风格 7 项微调/测光/剩余张数与录像时长）、3 路 NTC 温控阈值与过热状态机、电池化学查表与百分比接口、回放当前 DCF 路径构造、253 态 GUI 屏态机与 `OSDMD` (`0x066C1958` 实为 `gui_get_screen_state`)、626 项原生 `OSDMSG` 弹窗 API (`0x068147B8..49DA`)、**Cypress TrueTouch (`I2C2 0x48` + `EXTI4`) 实时 `(x,y)` 结构 (`0x090CD4F4`) 与单指令拦截 Hook (`0x067F3BC4`)** |
| **[`LENS_AF_MOTOR_AND_XM4_BOXES.md`](LENS_AF_MOTOR_AND_XM4_BOXES.md)** | **L 卡口镜头、马达/光圈直控、AF 与 XM4 实时框手册** | `0x090C5D30` 全部 503 偏移镜头字段表 + 17 项厂商表 (`0x06F4B4DC`) + 镜头名/MC-21/M 转接环；真正 L 卡口总线 **`0x7B040000` (`0x7B` Core #1 `"LDAFR"`)**；**对焦马达步进/绝对定位/停止 (`0x065932E4/3280/33DC`)、光圈直控 (`0x065932C8`)、5 轴 IBIS 陀螺仪读出/移轴 (`0x0663A74C/6A`)**；AF/DFD 与原生峰值 API (`AVIO_PLANE_SetPeaking @ 0x0659833C`)；**CEVA-XM4 实时 40 框检测结果 (`0x08D0E488`) + 当前锁定目标 (`0x08D30714`) + 6/2 类切换 (`0x08A9FE78`)** |
| **[`SENSOR_ISP_RAW_AND_LIVEVIEW.md`](SENSOR_ISP_RAW_AND_LIVEVIEW.md)** | **IMX410 传感器、ISP 寄存器、RAW/96MP 与 Live View/视频流手册** | `0x06FB0770` 22 子表 / 24 档 IMX410 读出模式全解（含 5.4K OG 缺键 `0x2E` 根因）；`0x7B19`/`0x7C00`/`0x7C18`/`0x7C19` ISP 寄存器模型与 3A/直方图 SRAM；RAW `.RW2` 缓冲 (`0x08FAC7C4`)；**96MP 手持高像素 `HandHeldModeSW` (`*(u8*)0x08CC57C8 = 1`) 实证未阉割（仅软隐藏 UI）**；Live View YUV 环 (`0x09117788` FBDC 警告 vs `ccd_mon_out->sMon8x8YcInfo` 线性帧)；**视频录播实时 3D-LUT 硬件终判（不可行，但 ISP 3×3 矩阵 + 16 色相 + 28 点 Gamma 100% 可行）**；2 通道音频电平表 RAM (`0x08A94FDE/94/A4`) |
| **[`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md)** | **CDNN 格式、`usbcharge`↔`UART2` 协议、双核 `0x7B` 与 `DYC0` 手册** | **CDNN v3 (`hm_d_nw` 117 层 / `hm_d_nw_sng` 97 层) 零字节误差全解析**（无 CRC/签名，可自制模型）；**STM32L0 `usbcharge` ↔ SoC `UART2` 全部 19 条二进制协议指令** + `I2C1 0x32` 充电 IC + 双配置 USB HID `04DA:2381`；**双核 `0x7B` DSP 集群（Core #0 IBIS + Core #1 L 卡口）**指令集画像与邮箱布局；**`koutei_kao` (`DYC0`) 实为 320×240 未压缩灰度人脸图**（推翻 `0x00F00140` 虚拟地址误读）；`I2C2/3/4` 与 `SPI0/2/5` 全拓扑闭环 |

### 专题逆向、配套 App 协议与故障取证（3 篇）

| 文件 | 定位 | 核心内容 |
|---|---|---|
| **[`ERRATA_AND_CROSS_AUDIT.md`](ERRATA_AND_CROSS_AUDIT.md)** | **双仓 49 项实证勘误总账** | 汇总 **30 项本仓库已推翻修正的错误**（R-01..R-30）与 **19 项正式仓 `LumiMod/Luminol` 勘误**（L-01..L-19，已全部在 `Luminol fix/hw-audit-hardening` 与 `/work a2361af` 落地闭环，含 `pvc03v.c` 48 kHz、`0x066C1958` 实为 `gui_get_screen_state`、`twai_sem=-50`、`psnd_dtq`、ICC SGI 14、`0x00F00140` 非虚拟地址等） |
| **[`LUMIX_LAB_GEOTAGGING_ANALYSIS.md`](LUMIX_LAB_GEOTAGGING_ANALYSIS.md)** | **LUMIX Lab v3.1.0 Android 分析环境与「地理标记」全栈手册** | `make lab-setup` 可复现 JADX 1.5.7 / `libllc.so` 分析环境；BLE GATT（`GPS_ACTION_START_CMD` / `GPS_ACTION_NOTIFICATION 0x01/0x02/0x03` / 16B `GPS_INFORMATION` + `1980-01-06` 纪元 / 120 s 心跳 / `LocationForegroundService`）与 USB-C PTP（`0x940A`/`0x940B` `0x0800001C` + `0x9411` `0x01000021` 30B）；**DC-S5 原生一站式 GPS/EXIF 入口 `0x066F0D72(pkt16)`**、无锁双缓冲 `0x08D0B800`、`0x067ADFF0` EXIF GPS 生成器与 `lumixlab.s5p` 落地蓝图 |
| **[`DEVLINK_RACE_AND_USB_HW_INCIDENT.md`](DEVLINK_RACE_AND_USB_HW_INCIDENT.md)** | **DevLink / Hook 并发缓存取证与 USB 硬件击穿复盘** | 2026-12-10 真机送修事件取证（USB 高压击穿主板、外部 STM32L0 `04da:2381` 与 Power-Path 隔离证明、排除 `sd_fix`、DC-S5 无仓盖传感器勘误、更新器根目录扫描上限），以及反汇编实锤的 **4 项潜伏于 `Luminol main` 的高危 Bug**（`TID 254` 本地 `DCCISW` 钉死 CPU0 L1、`poll_heal` 无锁双核并发 + `s5_hook` 缺防重复致 `s_next` 自环栈溢出、`s_hw_ms_init` 待机 80 ms 狂刷、缺 `"LOAD"` 门禁）与硬件防护清单 |

---

## 2. 原有基础专题档案（6 篇，已同步全部勘误）

| 文件 | 定位 | 何时读 / 关键章节 |
|---|---|---|
| [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) | 权威实证演进总账 | 真机里程碑实测与保留底层地址（§13–§14 同步 `LumiMod/Luminol`） |
| [`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md) | 防砖与救砖手册 | 刷机/改固件前**必读**：四级故障边界、四条救砖通道（含通道 4 盲刷与 L 卡口镜头强刷）、不可刷分区红线 |
| [`NAND_CONTROLLER_AND_LAYOUT.md`](NAND_CONTROLLER_AND_LAYOUT.md) | NAND 与 FTL | 控制器寄存器 `0x70021000`、稀疏 FTL、`lens_hist` 簇、读写擦路径 |
| [`OFFICIAL_SETTINGS_PERSISTENCE.md`](OFFICIAL_SETTINGS_PERSISTENCE.md) | 官方持久化机制 | `eep_ow` RAM 影子、关机刷盘 `0x066BFE9A`、FTL 64 页整块写放大实证、64-bit VFS & `twai_sem` |
| [`RE_SUBSYSTEMS.md`](RE_SUBSYSTEMS.md) | 子系统逆向合集 | 合并原 boot 链、`03_program`、exFAT、PSM/CGI、Core-3 Linux 五篇逆向笔记（已同步勘误） |
| [`DECRYPTED_PRODUCTS_ANALYSIS.md`](DECRYPTED_PRODUCTS_ANALYSIS.md) | 48 分区结构表 | 官方 V2.90 全部解密分区逐项分析与映射（已同步勘误） |

其它入口文档：[`../README.md`](../README.md)、[`../START_HERE.md`](../START_HERE.md)、[`../qemu/README.md`](../qemu/README.md)、[`../tools/README.md`](../tools/README.md)、[`../src/README.md`](../src/README.md)。

---

## 3. 关键本地只读取证数据（`output/` 与 `official_firmware/`，已 gitignore）

| 路径 | 内容 | 保护等级 |
|---|---|---|
| `official_firmware/S5___V29.bin` / `G100_V13.bin` | 官方原始固件包（`S5___V29.bin` SHA-256 `b2ec4aee…`） | **严格只读** |
| `output/decrypted/` | 官方 V2.90 全 48 分区明文 + `manifest.json`（47/47 SHA 复验） | **严格只读** |
| `output/s5_loader_region_ram.bin` / `s5_program_ram.bin` / `s5_postboot_ram.bin` / `s5_flash_*.bin` | 相机实机活体 RAM（`0x00000000+`、`program`、`postboot1..5`）与 NAND 转储（**唯一不可再生**；注：`s5_low_ram.bin` 为未初始化噪声） | **永久保留** |
| `output/mmu_l1_table.bin` / `output/s5_aes_key_region.bin` | 真机 L1 页表（16 KiB，4,096 section）与 5 轮 AES 密钥槽区取证 | **永久保留** |
| `output/qemu/` | 132 MiB QEMU 全链 NAND 镜像（`flash_full.bin`）与 567 块真实资源分区/FTL 映射 | **保留** |
| `output/lumix_lab/` | LUMIX Lab v3.1.0 APK 原件（`377 MiB`）、JADX 反编译 Java/资源树（`jadx_src/`）与 `libllc.so` 符号/反汇编（`make lab-setup` 一键重建） | **可重建** |

---

## 4. 高频固件地址速查（V2.90 终极全栈核验版）

```text
program / postboot1/3/5   0x06280000 / 0x07267000 / 0x07707000 / 0x07F07000 (均零压缩!)
21_osddata / 20_osdover   0x07FE7000..0x08A66FFF (10.5M) / 0x0F000000..0x0F9FFFFF (10M 禁写!)
L1 页表 (TTBR0)           0x86270000 (00..3F WBWA, 40..7F Device AP=0+DACR=FF..FF, 80..FF NC-Normal)
ThreadX 低 RAM 每核区     0x00020040 (curr[3]) / 0x00020940 (spinlock) / 0x000209C0 (irq_nest[3])
1 ms SYSTIM / preempt_dis 0x08AB6394 (ISR 0x068E8060) / 0x08AB6398 (_tx_thread_preempt_disable)
官方 1.75 GiB DRAM 分配器 0x067E2E80(alloc) / 2F40(free) / 30C8(addr) / 310C(size), ready=0x08AB0F98
RTOS 队列/信号量/任务     0x0657B7F4(psnd_dtq) / 0x06738DE4(snd_dtq) / 0x066EE184(rcv_dtq) / 0x066F2716(tsnd_dtq)
                          0x066C23AC(wai_sem) / 0x0677BAE2(twai_sem, 超时返 -50) / 0x066C2558(sig_sem)
                          0x063BF4AC(cre_tsk) / 0x06479F66(set_tsk_aff) / 0x0647ED1C(sta_tsk) / 0x0658E418(ter_tsk)
RTOS <-> Linux 运行时 ICC 0x068DA728(icc_write) / 0x068DA7B0(icc_reg_cb) — SGI 14 (0x0008000E), 仅用 0x8001<->0xC001
GUI 屏态 / 原生弹窗       0x066C1958(gui_get_screen_state -> 0x08A9288C, 非机型码!) / 0x068147B8..49DA (OSDMSG)
触摸屏 (I2C2 0x48 EXTI4)  0x090CD4F4 / 0x08DBD28C (22B 实时坐标), 单指令拦截 Hook 0x067F3BC4 (bl 0x0681D5FC)
实时曝光 / 电平 / 96MP    Tv 0x08B44318 / ISO 0x08B446F8 / Av 0x090C6078 / 音频电平 0x08A94FA4 / 手持96MP 0x08CC57C8=1
双核 0x7B & IMX410 串口   Core#0 IBIS 0x7B000000 (SPI2) / Core#1 L卡口 0x7B040000 / IMX410 串口 0x7B193400 (0x067091F2)
镜头/马达/光圈/IBIS API   0x090C5D30 (主结构) / 对焦 0x065932E4,3280,33DC / 光圈 0x065932C8 / IBIS 0x0663A74C,A76A
CEVA-XM4 实时 AI 检测框   0x08D0E488 (40×14B 框) / 锁定目标 0x08D30714 / 6vs2类 0x08A9FE78 / 峰值 0x0659833C
视频 rec_mode / VCL init  0x06E3B180 (243 项 × 60B) / 0x077C95B4 (setInitVideoParam) / HDMI 0x06598978
DMP GPU / 126 符号表      0x7C168000 / 0x070D58E4..0x070D7A43 (36 EGL + 83 GLES 1.1 + 7 OpenVG DMP)
声音表 (28 项, 48 kHz)    0x06E35100 (SP804 Timer #3 @ 0x064C034A, 主动停 0x064783DA)
按键表 (129 项) & 消费    0x06F1003C ({u32 code, char* name}, 池 0x0664C04C -> 消费者 0x0664BF94 -> Q#0x115)
64-bit VFS / unlink       0x0685C660(open) / C812(close) / C820(read) / C850(write) / C880(seek64) / C904(size64) / 0x065C6CD2(unlink)
原生 BLE GPS / EXIF GPS   0x066F0D72(apply_16b_pkt, 传NULL清除) / 0x066F0C58(16B->432B) / 0x0679740E(publish) / 0x067ADFF0(build_exif)
                          双缓冲 0x08D0B800 (控制 0x08AA78B0) / 有效标志 0x08CC1E7E / BT位图 0x08CC5F00(bit1=BT,bit5=GPS,bit6=Time)
```
