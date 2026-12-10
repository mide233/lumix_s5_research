# START HERE — 研究仓库上手卡与当前基线（2026-12-10）

> 本页由 `make doctor` 与 `make docs-check` 自动校验。
> **读文档规则**：按 §4 路由表只读对应 1 篇的指定章节，不要通读全库。

## 1. 仓库定位与分工

| 仓库 | 本地路径 | 远端 | 职责 |
|---|---|---|---|
| **研究仓库（本仓库）** | `/work` | `mide233/lumix_s5_research` | **DC-S5 V2.90 底层逆向知识库（精简 10 篇）、14 模块 C 参考源码 (`src/`)、全系统 QEMU `pvc03v` (`qemu/`)、Service-USB 取证工具 (`tools/`) 与只读真机转储 (`output/`)** |
| **正式产品仓库** | `/work/playground/Luminol` | `LumiMod/Luminol` | **正式 Luminol 固件（已阶段性验收）：Safe-Updater v2.1、ABI v3 `S5_DK.BIN`、`16 MiB` 官方 DRAM 堆、USB-C PTP DevLink、CPU3 无线/BLE 栈、OpenVG 控制面板与 16 插件套件** |

> 旧版单片原型与阶段性实验目录（`luminol/`、`tools/af_sim/`、`output/af_sim/`、`.py_deps/` 等）均已清理，本仓精简为**纯底层研究参考库 + QEMU `pvc03v` 仿真实验室**。**固件与插件开发请直接在 `playground/Luminol/` 进行。**

## 2. 铁律（违反即停）

1. **严禁修改** `official_firmware/` 与 `output/decrypted/`；**严禁删除** `output/` 中的唯一真机 RAM/NAND 转储（`s5_*_ram.bin`、`s5_flash_*.bin`、`output/qemu/resource_real.bin`）。
2. **严禁刷写** `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`；严禁在 SD 卡放置 `MC801e.upd`；变更固件前必读 [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md)。
3. `qemu/pvc03v.c` 必须与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **逐字节一致**（`make doctor` 强检）；修改 `pvc03v.c` 后请同步至 `playground/Luminol/qemu/pvc03v.c`。
4. 仅本地提交（未经明确授权不 `git push`）；所有结论标注证据等级（**【已实测】/【反汇编】/【QEMU】/【待验证】**）。

## 3. 当前同步基线与剩余纯研究面

- **正式仓库同步点**：`LumiMod/Luminol` `main @ cfb5296`（阶段性验收：ABI v3 + Safe-Updater v2.1 + 97 符号 SSOT + 16 插件套件 + CPU3 WPA3-SAE/BLE/ICC 无线栈 + 抖动防断层 LUT + OpenVG 控制面板/HUD）。
- **`qemu/pvc03v.c` 一致性**：`/work/qemu/pvc03v.c` == `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` == `playground/Luminol/qemu/pvc03v.c`（逐字节一致，`make doctor` 8/8 PASS）。
- **已同步回流实证与历史勘误**（详见 [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) §13–§14 & [`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) §16）：已修正 6 处历史误判（`0x0F000000` 为 `20_osdover.bin` 禁写、`0x08AB0EB4` 为机械快门 MSHUT、`keyevent_tbl` 实始于 `0x06F1003C`、PL022 SPI / I²C / Cortex-M0 / CEVA-XM4 DSP / μITRON OSAL、严禁 `MC801e.upd`、48 kHz 音频）。
- **剩余未开发的底层研究面（可供后续按需立项反哺正式仓）**：
  - **P1**：官方 64-bit VFS（`0x0685C661..C905`）+ `unlink (0x065C6CD2)`、非阻塞 `twai_sem (0x0677BAE2)`、音频主动停止 API (`0x064783DA`) 与 `koutei` 硬件 JPEG 解码 (`0x067C0F7A`) 的接入评估；
  - **P1**：QEMU `pvc03v` 块级 SDHI（`0x7C300000`）建模、传感器帧注入与 USB 设备控制器建模；
  - **P2**：CPU3 Wi-Fi STA 客户端（`wpa_supplicant`）、`psm` 238 项控制总线与 LVDP 无水印实时流、RTOS 侧 OpenGL ES 1.1 符号表（`0x070D58E4`）、HDMI-CEC 与 EVM 工程参数；
  - **P3**：CEVA-XM4 DSP（`41_hm_c_ddr @ 0x84268000`）与 CDNN（`hm_d_nw`）自定义检测权重研究。

## 4. 常用命令与任务路由

```sh
make doctor         # <1 s 静态体检（pvc03v 一致性 / 核心转储 / 文档完整性 / git 卫生）
make docs-check     # 校验全部活跃文档断链与孤儿文档
make qemu-build     # 编译 tools_re/qemu-build/qemu-system-arm (pvc03v)
make qemu-smoke     # 45 s 全启动链 QEMU UI 冒烟
make test-svc       # QEMU 带外服务通道 PVC03V_SVC=1 自检
```

| 我要… | 读这个 | 章节 |
|---|---|---|
| 开发 / 调试正式 Luminol 固件、DevLink 或 `.s5p` 插件 | `playground/Luminol/AGENTS.md` | 全文（短） |
| 查真机与反汇编实证总账（冲突以此为准） | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) | §0–§14（**§13–§14 为最新同步与历史勘误**） |
| 查固件架构、内存所有权与子系统地址 | [`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) | §0、§4–§5、§8 & **§16** |
| 查 NAND 控制器、稀疏 FTL 与擦写路径 | [`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md) | §0、§2、§5、§7 |
| 查官方设置持久化与 `eep_ow` 刷盘机制 | [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) | §0、§2、§14 |
| 查刷机红线与四通道救砖 | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) | **全文必读** |
| 改 / 跑 QEMU `pvc03v` 与外设硬件事实 | [`qemu/README.md`](qemu/README.md) + [`notes/QEMU_HW_MODEL_FACTS.md`](notes/QEMU_HW_MODEL_FACTS.md) | 对应外设章节 |
| 查 boot 链 / program / exFAT / PSM / Linux 逆向细节 | [`notes/RE_SUBSYSTEMS.md`](notes/RE_SUBSYSTEMS.md) | 按目录跳节 |
| 查 48 分区解密逐项结构 | [`notes/DECRYPTED_PRODUCTS_ANALYSIS.md`](notes/DECRYPTED_PRODUCTS_ANALYSIS.md) | 按分区查表 |
| 查全部 10 篇文档目录与高频地址速查 | [`notes/INDEX.md`](notes/INDEX.md) | 全文 |
| 查 Service-USB / 离线逆向工具 | [`tools/README.md`](tools/README.md) | 按风险分级查表 |
