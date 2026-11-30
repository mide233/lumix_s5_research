# START HERE — 研究仓库上手卡与当前基线（2026-11-30）

> 本页由 `make doctor` 与 `make docs-check` 自动校验。
> **读文档规则**：按 §4 路由表只读对应 1 篇的指定章节，不要通读全库。

## 1. 仓库定位与分工

| 仓库 | 本地路径 | 远端 | 职责 |
|---|---|---|---|
| **研究仓库（本仓库）** | `/work` | `mide233/lumix_s5_research` | **DC-S5 V2.90 底层逆向知识库（精简 10 篇）、14 模块 C 参考源码 (`src/`)、全系统 QEMU `pvc03v` (`qemu/`)、Service-USB 取证工具 (`tools/`) 与只读真机转储 (`output/`)** |
| **正式产品仓库** | `/work/playground/Luminol` | `LumiMod/Luminol` | **正式 Luminol 固件、Safe-Updater v2.1 底座、`S5_DK.BIN` 核心运行时、`16 MiB` 官方动态 DRAM 堆 (`s5_heap`)、USB-C PTP DevLink、`.s5p` 插件套件与 5-Gate 自动化测试** |

> 旧版单片原型（`luminol/`、`tools/luminol_*.py`、旧定制打包器、`notes/archive/` 及 `output/` 中 285 MiB 废弃构建产物）均已清理（历史留存于 git log）。**固件与插件开发请直接在 `playground/Luminol/` 进行。**

## 2. 铁律（违反即停）

1. **严禁修改** `official_firmware/` 与 `output/decrypted/`；**严禁删除** `output/` 中的唯一真机 RAM/NAND 转储（`s5_*_ram.bin`、`s5_flash_*.bin`、`output/qemu/resource_real.bin`）。
2. **严禁刷写** `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`；严禁在 SD 卡放置 `MC801e.upd`；变更固件前必读 [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md)。
3. `qemu/pvc03v.c` 必须与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **逐字节一致**（`make doctor` 强检）；修改 `pvc03v.c` 后请同步至 `playground/Luminol/qemu/pvc03v.c`。
4. 仅本地提交（未经明确授权不 `git push`）；所有结论标注证据等级（**【已实测】/【反汇编】/【QEMU】/【待验证】**）。

## 3. 当前同步基线与研究待办

- **正式仓库同步点**：`LumiMod/Luminol` `main @ 34dd9f2`（PR #10 合并：三层内存架构 + `16 MiB` 官方 1.75 GiB DRAM 堆实机验收）。
- **`qemu/pvc03v.c` 一致性**：`/work/qemu/pvc03v.c` == `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` == `playground/Luminol/qemu/pvc03v.c`（逐字节一致）。
- **已同步回流实证**（详见 [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) §13 & [`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) §16）：官方 1.75 GiB DRAM 分配器（`0x067E2E80` 族）、48 kHz 音频时钟（`0x064C034A`）、CDU JPEG（`0x06890D38`）、RTOS `ter_tsk`/`0x0640308A`、VFPv4-D32/NEONv2、USB-C PTP（`0x07F6943E`）、`07_postboot3` `4.92 MiB` 尾洞、6K Open Gate / 400M ALL-I。
- **后续纯研究待办（反哺正式仓库）**：
  - **P1**：QEMU `pvc03v` 块级 SDHI（`0x7C300000`）建模，使 L3 全启动链可直接挂载真实 FAT32/exFAT SD 镜像；
  - **P1**：Core-3 Linux 3.18.18 核间 IPC 与无线/网络子系统逆向（Wi-Fi / BLE / PTP-IP）；
  - **P2**：`07_postboot3` VCL 视频内存池（`0x0773E3A0`）与 NAND 剩余芯片 ID / 协处理器私有流分析；
  - **P3**：QEMU 传感器帧注入与 USB 设备控制器建模。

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
| 查真机与反汇编实证总账（冲突以此为准） | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) | §0–§13（**§13 为最新同步**） |
| 查固件架构、内存所有权与子系统地址 | [`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) | §0、§4–§5、§8 & **§16** |
| 查 NAND 控制器、稀疏 FTL 与擦写路径 | [`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md) | §0、§2、§5、§7 |
| 查官方设置持久化与 `eep_ow` 刷盘机制 | [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) | §0、§2、§14 |
| 查刷机红线与四通道救砖 | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) | **全文必读** |
| 改 / 跑 QEMU `pvc03v` 与外设硬件事实 | [`qemu/README.md`](qemu/README.md) + [`notes/QEMU_HW_MODEL_FACTS.md`](notes/QEMU_HW_MODEL_FACTS.md) | 对应外设章节 |
| 查 boot 链 / program / exFAT / PSM / Linux 逆向细节 | [`notes/RE_SUBSYSTEMS.md`](notes/RE_SUBSYSTEMS.md) | 按目录跳节 |
| 查 48 分区解密逐项结构 | [`notes/DECRYPTED_PRODUCTS_ANALYSIS.md`](notes/DECRYPTED_PRODUCTS_ANALYSIS.md) | 按分区查表 |
| 查全部 10 篇文档目录与高频地址速查 | [`notes/INDEX.md`](notes/INDEX.md) | 全文 |
| 查 Service-USB / 离线逆向工具 | [`tools/README.md`](tools/README.md) | 按风险分级查表 |
