# START HERE — 工作区总交接与快速上手卡（2026-12-17）

> 本页由 `make doctor` 与 `make docs-check` 自动校验，是新对话进入 `/work` 的**唯一首读入口**（覆盖 **S5 底层逆向研究** 与 **Luminol 正式固件开发** 双轨）。
> **渐进阅读原则**：先看本页确定轨道与环境，再按 §6 路由表**只读对应 1 篇文档的指定章节**，不要通读全库。

---

## 1. 工作区双轨分工与当前基线

| 轨道 / 仓库 | 本地路径 | 远端 | 当前状态与职责 |
|---|---|---|---|
| **轨 A：S5 底层研究库**（本仓库） | `/work` | `mide233/lumix_s5_research` | `main` — **无死角接管级 DC-S5 全栈工程资料库 + 全系统 QEMU `pvc03v` 实验室 + LUMIX Lab Android 分析环境**：8 篇全量二进制实证工程手册 + 49 项双仓勘误总账 + LUMIX Lab v3.1.0 地理标记/自动校时逆向手册 + DevLink 并发缓存取证与 USB 硬件事件复盘 + 6 篇专题档案 (`notes/`, 共 18 篇)、14 模块 C 参考源码 (`src/`)、`qemu/pvc03v.c`、Service-USB 工具 (`tools/`) 与只读真机转储 (`output/`) |
| **轨 B：Luminol 正式产品库** | `/work/playground/Luminol` | `LumiMod/Luminol` | 当前切回并同步至最新 **`main @ f1a00ce`**（含 i18n、统一调试日志、机内插件管理、nroff 合并与延时摄影）；事故当时活跃的 **`fix/stage1-auto-boot`**（`ec99a23` + 2 项文档更新）已**暂停保留**待相机修回及主分支 4 项 DevLink/Hook 并发缓存 Bug 加固后再续（另保留 `feat/lumixlab-geotagging` 本地领先 1 提交及远端同步分支）。**当前实机因 USB 处疑串高压击穿主板已送修，脱离实机阶段仅做离线代码/QEMU 开发** |

> 清理现状：旧版 Luminol v1 单片原型、`af_sim` / `.py_deps` / 旧分支 `qemu-fidelity` 均已清退；`output/` 保留洁净的官方 V2.90 47 分区明文、现行 QEMU `flash_full.bin`、唯一真机原始转储，以及 `make lab-setup` 生成的可重建 `output/lumix_lab/`（APK + JADX 反编译源码）。

---

## 2. 本机关键环境与工具速查（新对话免探测）

- **共享 QEMU `pvc03v` 二进制**：`/work/tools_re/qemu-build/qemu-system-arm`
  - 在 `playground/Luminol` 运行构建/测试/体检时传入 `S5_QEMU=/work/tools_re/qemu-build/qemu-system-arm` 即可启用全部 L2/L3 QEMU 回归。
  - `qemu/pvc03v.c` == `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` == `playground/Luminol/qemu/pvc03v.c`（三方逐字节一致）。
- **USB 真机连接（Panasonic DC-S5 V2.90）**：
  - Python 环境：**`/opt/venv/bin/python3`**（已装 `pyusb` 等依赖）。
  - **正常模式 DevLink PTP（`04da:2382`）**：本机已装 udev 规则（`/etc/udev/rules.d/99-lumix-s5.rules`），可直接执行 `/opt/venv/bin/python3 tools/s5_dev.py ping|ledger|put|get|screen`。
  - **服务模式 USB（`04da:2370`）**：`单拍 + AF-ON + PLAY` 开机，**务必使用 USB 2.0 线/口**（USB 3.0 SuperSpeed 会反复复位服务模式栈）。
- **Ghidra（按需恢复）**：本地 `tools_re/ghidra_install/` 已清理省空间；需要离线反编译时执行 `./tools_re/reinstall_ghidra.sh`。
- **LUMIX Lab Android APK 逆向环境（已就绪）**：JADX `1.5.7` 安装于 `tools_re/jadx/bin/jadx`，LUMIX Lab v3.1.0 APK 原件与完整反编译源码/资源/原生库索引已落地在 `output/lumix_lab/`（可用 `make lab-setup` 一键重建；用 `rg --no-ignore` 检索）。

---

## 3. 共享铁律（违反即停）

1. **只读资产红线**：严禁修改 `official_firmware/` 与 `output/decrypted/`；严禁删除 `output/` 中的唯一真机转储（`s5_*_ram.bin`、`s5_flash_*.bin`、`output/qemu/resource_real.bin`）。
2. **刷机与硬件安全红线**：
   - 严禁刷写 `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`；**严禁在 SD 卡放置 `MC801e.upd`**（会跳过 Phase C 永久擦除 `eep_adj` 工厂校准！通道 4 救砖只用 `MC801.upd`）。
   - **严禁写入 `0x0F000000..0x0F9FFFFF`**（实为 `20_osdover.bin` 实时映射）；动态内存统一走官方 `0x067E2E80` (`tag=1`, Bank 0)。
   - Luminol FAT32 严格 ASCII `8.3` 文件名；**Core 与全部 `.s5p` 插件默认启用硬件 VFPv4/NEON (`-mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=softfp`，严禁 `-mfloat-abi=hard`；仅 Stage-1 Loader `@ 0x070FA000` 与 CPU3 内核模块 `s5_sae.ko` 保持 Zero-FPU)**，`-nostdlib` 下平方根用内联 `vsqrt.f32/f64`、避免 64-bit 整型与浮点直转；单函数栈 `<= 1,024 B`；不得触碰 `s5_redlines.h` **55 条红线**（53 固件/内核/MMU/OSD + 门禁 + Stage-1）；High-VA 非缓存写前必对 Low-VA 别名 `dcache_clean_inv`。
3. **真机写入、USB 电气安全与 Git 纪律**：
   - 未经用户明确指令，**严禁 `git push`**，也**严禁向真机 SD 写入**（`s5_dev.py put`）；每次推送真机后必须做 **SHA-256 回读核验**。
   - **USB 电气与刷机防线**：长期连 PC 调试前务必核查主机三脚接地与线缆健康，建议串接 USB 2.0 电气隔离器（ADuM3160/4160）与测电表；高风险底层改动首测先纯电池离线验证；松下原厂固件更新器仅扫描根目录靠前有限条目，刷机卡须保持根目录简洁；实机出现任何非预期异常（如 `rc=0x2005`）立即停机排查（详见 [`notes/DEVLINK_RACE_AND_USB_HW_INCIDENT.md`](notes/DEVLINK_RACE_AND_USB_HW_INCIDENT.md)）。
   - 修改相机 `A:\MODS\LIST.TXT` 移除插件会触发 Strategy-A KV 剪枝——临时精简前必须先备份 `A:\S5_UD_A.BIN` 与 `A:\S5_UD_B.BIN`。
   - Luminol 提交/PR 前必须按 `playground/Luminol/docs/guides/ai-code-review.md` 完成 AI Code Review。
   - 研究仓库修改 `qemu/pvc03v.c` 后须同步至 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 与 `playground/Luminol/qemu/pvc03v.c`（`make doctor` 强检）。

---

## 4. 双轨快速启动命令

### 轨 A：S5 底层研究 & QEMU `pvc03v`（在 `/work` 执行）

```sh
make doctor         # <1 s 静态体检（pvc03v 三方一致 / 核心转储 / 文档完整性 / git 卫生）
make docs-check     # 校验全部活跃文档断链与孤儿文档
make qemu-build     # 重编 tools_re/qemu-build/qemu-system-arm
make qemu-smoke     # 45 s 全启动链 QEMU UI 冒烟
make test-svc       # QEMU 带外服务通道 PVC03V_SVC=1 自检
make lab-setup      # 安装 JADX 并将 LUMIX Lab APK 反编译到 output/lumix_lab/
```

### 轨 B：Luminol 正式固件 / Core / `.s5p` 插件开发（在 `/work/playground/Luminol` 执行）

```sh
# 1. 必读简报（<80 行）+ 对应子目录 AGENTS.md (core/ plugins/ tools/ linux/)
cat AGENTS.md

# 2. 修改 registry/s5_v29.json 后重新生成 SDK 头文件
python3 tools/sdkgen.py

# 3. 5-Gate 快速构建 + 静态审计 + Host ASan/UBSan + Gate 5 QEMU（零 NAND 刷写）
S5_QEMU=/work/tools_re/qemu-build/qemu-system-arm python3 tools/build_devkit.py --mod-only --sanitize-host

# 4. 指定插件/专题 QEMU 回归（如 lut17 / allplg / fdl_cjk / menubg）
S5_QEMU=/work/tools_re/qemu-build/qemu-system-arm python3 tools/run_qemu_suite.py --only allplg,lut17

# 5. 全量体检（12 项）与文档门禁
S5_QEMU=/work/tools_re/qemu-build/qemu-system-arm python3 tools/doctor.py
python3 tools/check_docs.py

# 6. 真机 DevLink 诊断（读操作安全；写操作需用户授权 + SHA-256 核验）
/opt/venv/bin/python3 tools/s5_dev.py ping
/opt/venv/bin/python3 tools/s5_dev.py ledger
```

---

## 5. 尚未被正式仓吸收的高价值底层研究面（下一阶段立项池）

正式仓已消化 ABI v3、Safe-Updater v2.1、统一 `DEVKIT_NET` 底座、55 区间防火墙、1.75 GiB DRAM 堆、CDU/LUT 抖动、48 kHz 音频、机械快门 MSHUT、`0x066BFE9A` 关机前落盘、`dualiso` 4 点 `eep_fix` 守卫、CPU3 WPA3-SAE/BLE/ICC 与 OpenVG UI；本仓库仍保留以下**高价值未开发面**供后续按需反哺：

- **P1（立即可落地的高价值 Luminol 新插件/功能池，接口已 100% 实证）**：
  - **LUMIX Lab「地理标记 (Geotagging)」原生接入 (`lumixlab.s5p`)**：已 100% 逆向 Android BLE（`GPS_ACTION_START_CMD` / `GPS_ACTION_NOTIFICATION 0x01/02/03` / 16 B `GPS_INFORMATION`）与 USB-C PTP（`0x0800001C` + `0x9411` `0x01000021`）协议，并实证 DC-S5 原生一站式入口 **`0x066F0D72(const uint8_t pkt[16])`**（自动写 `0x08CC1E7E` + 刷新 OSD + 发布到 EXIF 双缓冲 `0x08D0B800`），详见 [`notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md`](notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md)；
  - **96MP 手持高像素解锁验证**：`*(uint8_t*)0x08CC57C8 = 1`（`HandHeldModeSW` 未阉割，16 帧池 + 调校表 `0x06FD0C04` + 原厂字串 `0x0B9E` 全在，仅软隐藏 UI）；
  - **视频内录自定义色彩科学**：通过 ISP 3×3 矩阵 (`0x7C190000`) + 16 色相 5×17 表 (`0x7C19D0D8`) + 28 点 1D Gamma (`0x7C180000`) 零 CPU 开销内录定制电影风格（注意硬件 9³ 3D-LUT 仅在 AVIO 监看层，不可直接注入录像）；
  - **跟焦 / 拉焦 A-B 点 / 焦点堆栈插件**：直接调用对焦马达 API (`0x065932E4/3280/33DC`) + 光圈直控 (`0x065932C8`) + CEVA-XM4 实时 40 框 AI 识别 (`0x08D0E488`) + 原生峰值 API (`0x0659833C`)；
  - **全屏触控 UI & 实时音频电平/曝光 HUD**：直读 Cypress 触摸屏 (`0x090CD4F4`，拦截 Hook `0x067F3BC4`)、2 通道音频电平 (`0x08A94FA4`)、线性 Live View YUV (`ccd_mon_out->sMon8x8YcInfo`) 与 3A/直方图 SRAM (`0x7C18B900`/`0x7C196500`)；
  - **SDK 基础增强**：64-bit VFS (`0x0685C660..C904`) 句柄层大文件流式传输（突破 `file_seek` 4 GiB 上限）；音频主动停 (`0x064783DA`) 开放至公共 SDK；原生 `koutei` HW JPEG 解码 (`0x067C0F7A`)；自定义 CDNN AI 检测模型打包（零 CRC/签名校验）。 *(注：`twai_sem=-50`、`snd_dtq`/`psnd_dtq`、`0x066BFE9A` 关机刷盘加固、48 kHz WAV 及 55 区间红线已在 `Luminol fix/hw-audit-hardening` 落地。)*
- **P1（QEMU 仿真保真）**：已在 `pvc03v.c` 内置但 Luminol 尚未接入测试脚本的 **M3b 音频 WAV 抓取** / **M3c 虚拟面板休眠关机** / **M5a Live View 测试图**；以及新建模块级 SDHI（`0x7C300000`）、传感器帧注入与 USB-C DWC3。
- **P2（新子系统与协议）**：CPU3 Wi-Fi STA 客户端（`wpa_supplicant`）、`psm` 238 项控制总线（`127.0.0.1` 免配对）、LVDP 无水印实时流、RTOS 侧 OpenGL ES 1.1 符号表（`0x070D58E4`）、HDMI-CEC、EVM 工程菜单与 129 项隐藏事件（`0x06F1003C`）。
- **P3（长期探索）**：CEVA-XM4 DSP（`41_hm_c_ddr @ 0x84268000`）与 CDNN（`hm_d_nw`）自定义目标检测模型。

---

## 6. 按任务文档路由（只读命中行）

| 我要… | 去这里读 | 说明 |
|---|---|---|
| **开发 Luminol Core / 插件 / 工具 / CPU3 无线** | `playground/Luminol/AGENTS.md` | 正式仓总路由（再按需只读 `core/` `plugins/` `tools/` `linux/` 对应 `AGENTS.md`） |
| **查 LUMIX Lab v3.1.0 Android 分析环境、BLE/PTP 地理标记协议与 S5 原生 GPS/EXIF 管线** | [`notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md`](notes/LUMIX_LAB_GEOTAGGING_ANALYSIS.md) | `make lab-setup` 环境、16 B BLE / 30 B PTP 格式、120 s 心跳、DC-S5 `0x066F0D72` 一站式入口与 `lumixlab.s5p` 实施蓝图 |
| **查 DevLink / Hook 4 项并发缓存根因、2026-12-10 USB 硬件击穿复盘与测试台防线** | [`notes/DEVLINK_RACE_AND_USB_HW_INCIDENT.md`](notes/DEVLINK_RACE_AND_USB_HW_INCIDENT.md) | `TID 254` 本地 `DCCISW`、`poll_heal` 无锁并发 + `s5_hook` 自环、`s_hw_ms_init` 节流失效、送修取证与防护清单 |
| **查双仓 49 项实证勘误（30 项研究仓 + 19 项 Luminol 均已闭环）** | [`notes/ERRATA_AND_CROSS_AUDIT.md`](notes/ERRATA_AND_CROSS_AUDIT.md) | **开发或纠偏前必看**：含 `0x066C1958` 实为 `gui_get_screen_state`、`pvc03v.c` 48 kHz、`twai_sem=-50`、ICC SGI 14、`0x00F00140` 非虚拟地址等（19 项 Luminol 勘误已在 `fix/hw-audit-hardening` 全部同步） |
| **查 SoC 硬件手册、MMU 4096 项、448 GIC 中断、全 MMIO/GPIO/ADC/SPI/I²C/UART** | [`notes/SOC_HARDWARE_AND_MMIO_MANUAL.md`](notes/SOC_HARDWARE_AND_MMIO_MANUAL.md) | 接管级硬件数据手册（含 189 活跃 ISR、232 GPIO、23 ADC、26 SP804、全 I²C/SPI 器件拓扑） |
| **查 ThreadX SMP + μITRON OSAL、全部 287 任务、内存分配器与 ICC** | [`notes/RTOS_KERNEL_TASKS_AND_IPC.md`](notes/RTOS_KERNEL_TASKS_AND_IPC.md) | ~90 系统调用、符号执行导出全部 287 任务、1.75 GiB 分配器、`TID 254`、788 项 veneer 岛、SGI 14 ICC |
| **查 `postboot1/3/5` 地图、影像/照片风格/LUT/视频/快门/闪光灯** | [`notes/POSTBOOT_IMAGING_VIDEO_LENS.md`](notes/POSTBOOT_IMAGING_VIDEO_LENS.md) | 3 大无压缩 `postboot` 分段图、243 项 `rec_mode`、`MSHUT`、UART3 闪光灯与全套影像管线 |
| **查 126 项 GPU(EGL/OpenVG/GLES1.1)、`osdover`/`osddata`、音频、VFS64、64 项 PTP、Core-3 Linux** | [`notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) | 含 83 项 GLES 1.1、129 项 `keyevent_tbl`、`vmlinux` 28,401 符号、MT6630、XM4 与 STM32L0xx |
| **查实时相机态/曝光遥测/温控/回放路径/GUI 屏态/原生弹窗与触摸屏坐标** | [`notes/CAMERA_STATE_TELEMETRY_AND_TOUCH.md`](notes/CAMERA_STATE_TELEMETRY_AND_TOUCH.md) | Tv/Av/ISO/WB/照片风格微调、NTC 温控、626 项 `OSDMSG`、Cypress 触摸屏 `0x090CD4F4` & 拦截 Hook `0x067F3BC4` |
| **查 L 卡口 `0x090C5D30`、对焦马达/光圈/IBIS 直控、AF 与 XM4 实时检测框** | [`notes/LENS_AF_MOTOR_AND_XM4_BOXES.md`](notes/LENS_AF_MOTOR_AND_XM4_BOXES.md) | 503 偏移镜头表、`0x7B040000` `"LDAFR"`、对焦/光圈/IBIS API、峰值 `0x0659833C`、XM4 实时 40 框 `0x08D0E488` |
| **查 IMX410 传感器模式、ISP 寄存器、RAW/96MP 手持解锁、Live View YUV 与音频电平** | [`notes/SENSOR_ISP_RAW_AND_LIVEVIEW.md`](notes/SENSOR_ISP_RAW_AND_LIVEVIEW.md) | 24 档 IMX410 模式、ISP 3×3/16 色相/Gamma、96MP `HandHeldModeSW`、线性 LV YUV、2 路音频电平 `0x08A94FA4` |
| **查 CDNN 117/97 层格式、`usbcharge`↔`UART2` 19 指令、双核 `0x7B` 与 `DYC0`** | [`notes/COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](notes/COPROC_CDNN_USBCHARGE_AND_FORMATS.md) | CDNN 零校验打包规范、STM32L0↔SoC 协议、双核 `0x7B` 邮箱/ISA、`koutei_kao` 320×240 灰度图 |
| **查真机实证演进总账与历史对比** | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) | 真机里程碑与保留底层地址 |
| **查刷机红线、四通道救砖与 L 卡口镜头强刷** | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) | **变更固件前全文必读** |
| **查 QEMU `pvc03v` 内存图、DMP 寄存器与调试开关** | [`qemu/README.md`](qemu/README.md) | 单一合并版 QEMU 技术参考（含 M3b/M3c/M4a/M5a/SVC） |
| **查 NAND 控制器、稀疏 FTL 与 `eep_ow` 持久化** | [`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md) / [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) | NAND 控制器 `0x70021000`、FTL 64 页写放大、关机刷盘 `0x066BFE9A` |
| **查 48 分区结构表 / 早期子系统逆向合集 / C 参考源码 / 工具** | [`notes/INDEX.md`](notes/INDEX.md) / [`src/README.md`](src/README.md) / [`tools/README.md`](tools/README.md) | 全 16 篇索引、14 模块 C 源码与高频地址速查 |
