# START HERE — 工作区总交接与快速上手卡（2026-12-10）

> 本页由 `make doctor` 与 `make docs-check` 自动校验，是新对话进入 `/work` 的**唯一首读入口**（覆盖 **S5 底层逆向研究** 与 **Luminol 正式固件开发** 双轨）。
> **渐进阅读原则**：先看本页确定轨道与环境，再按 §6 路由表**只读对应 1 篇文档的指定章节**，不要通读全库。

---

## 1. 工作区双轨分工与当前基线

| 轨道 / 仓库 | 本地路径 | 远端 | 当前状态与职责 |
|---|---|---|---|
| **轨 A：S5 底层研究库**（本仓库） | `/work` | `mide233/lumix_s5_research` | `main` — **纯底层研究参考库 + 全系统 QEMU `pvc03v` 实验室**：精简 7 篇底层档案 (`notes/`)、14 模块 C 参考源码 (`src/`)、`qemu/pvc03v.c`、Service-USB 工具 (`tools/`) 与只读真机转储 (`output/` 299 MiB) |
| **轨 B：Luminol 正式产品库** | `/work/playground/Luminol` | `LumiMod/Luminol` | 阶段性实机验收基准 `main @ cfb5296`（当前工作分支 `feat/ui-polish`，OpenVG UI/HUD 重设计已实机验收）— **Safe-Updater v2.1、ABI v3 `S5_DK.BIN`、`16 MiB` 官方 DRAM 堆、USB-C PTP DevLink、CPU3 无线/BLE 栈与 16 插件套件** |

> 清理现状：旧版 Luminol v1 单片原型、`af_sim` / `.py_deps` / `lumix_lab_analysis` / 旧分支 `qemu-fidelity` 均已清退；`output/` 仅保留洁净的官方 V2.90 47 分区明文、现行 QEMU `flash_full.bin` 与唯一真机原始转储。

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

---

## 3. 共享铁律（违反即停）

1. **只读资产红线**：严禁修改 `official_firmware/` 与 `output/decrypted/`；严禁删除 `output/` 中的唯一真机转储（`s5_*_ram.bin`、`s5_flash_*.bin`、`output/qemu/resource_real.bin`）。
2. **刷机与硬件安全红线**：
   - 严禁刷写 `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`；**严禁在 SD 卡放置 `MC801e.upd`**（会跳过 Phase C 永久擦除 `eep_adj` 工厂校准！通道 4 救砖只用 `MC801.upd`）。
   - **严禁写入 `0x0F000000..0x0F9FFFFF`**（实为 `20_osdover.bin` 实时映射）；动态内存统一走官方 `0x067E2E80` (`tag=1`, Bank 0)。
   - Luminol FAT32 严格 ASCII `8.3` 文件名；Core 与默认插件 Zero-FPU (`-mfloat-abi=soft`) 且单函数栈 `<= 1,024 B`；不得触碰 `s5_redlines.h` 49 条红线。
3. **真机写入与 Git 纪律**：
   - 未经用户明确指令，**严禁 `git push`**，也**严禁向真机 SD 写入**（`s5_dev.py put`）；每次推送真机后必须做 **SHA-256 回读核验**。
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

正式仓已消化 ABI v3、Safe-Updater v2.1、1.75 GiB DRAM 堆、CDU/LUT 抖动、48 kHz 音频、机械快门 MSHUT、CPU3 WPA3-SAE/BLE/ICC 与 OpenVG UI；本仓库仍保留以下**高价值未开发面**供后续按需反哺：

- **P1（低成本高收益 SDK 增强）**：64-bit VFS（`0x0685C661..C905`）突破 4 GiB 传输限制 + `unlink (0x065C6CD2)`；非阻塞 `twai_sem (0x0677BAE2)`；音频主动停止 API (`0x064783DA`) 与 Bank B；原生 `koutei` 硬件 JPEG 解码 (`0x067C0F7A`)；`0x06320400` 快门/开机数镜像与 `0x08AF57C8` SD 卡速度等级；`0x066BFE9A` 关机前 EEPROM 刷盘时序加固。
- **P1（QEMU 仿真保真）**：已在 `pvc03v.c` 内置但 Luminol 尚未接入测试脚本的 **M3b 音频 WAV 抓取** / **M3c 虚拟面板休眠关机** / **M5a Live View 测试图**；以及新建模块级 SDHI（`0x7C300000`）、传感器帧注入与 USB-C DWC3。
- **P2（新子系统与协议）**：CPU3 Wi-Fi STA 客户端（`wpa_supplicant`）、`psm` 238 项控制总线（`127.0.0.1` 免配对）、LVDP 无水印实时流、RTOS 侧 OpenGL ES 1.1 符号表（`0x070D58E4`）、HDMI-CEC、EVM 工程菜单与 129 项隐藏事件（`0x06F1003C`）。
- **P3（长期探索）**：CEVA-XM4 DSP（`41_hm_c_ddr @ 0x84268000`）与 CDNN（`hm_d_nw`）自定义目标检测模型。

---

## 6. 按任务文档路由（只读命中行）

| 我要… | 去这里读 | 说明 |
|---|---|---|
| **开发 Luminol Core / 插件 / 工具 / CPU3 无线** | `playground/Luminol/AGENTS.md` | 正式仓总路由（再按需只读 `core/` `plugins/` `tools/` `linux/` 对应 `AGENTS.md`） |
| **查真机实证总账、6 处历史勘误与核心底层地址** | [`notes/VERIFIED_FACTS.md`](notes/VERIFIED_FACTS.md) | 冲突最高仲裁源（**§13–§14 为最新验收同步、总勘误与保留地址**） |
| **查刷机红线、四通道救砖与 L 卡口镜头强刷** | [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md) | **变更固件前全文必读** |
| **查 QEMU `pvc03v` 内存图、DMP 寄存器与调试开关** | [`qemu/README.md`](qemu/README.md) | 单一合并版 QEMU 技术参考（含 M3b/M3c/M4a/M5a/SVC） |
| **查 NAND 控制器、稀疏 FTL 与坏块/擦写路径** | [`notes/NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md) | §0、§2、§5、§7 |
| **查官方 `eep_ow` 持久化、关机刷盘与 64-bit VFS/`twai_sem`** | [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) | §0、§2、§14 |
| **查 boot 链 / `03_program` / exFAT / PSM / Linux 逆向** | [`notes/RE_SUBSYSTEMS.md`](notes/RE_SUBSYSTEMS.md) | 按目录跳节 |
| **查官方 V2.90 全部 48 分区结构表** | [`notes/DECRYPTED_PRODUCTS_ANALYSIS.md`](notes/DECRYPTED_PRODUCTS_ANALYSIS.md) | 按分区查表 |
| **查 14 个固件子系统重建 C 参考源码** | [`src/README.md`](src/README.md) | `boot/ system/ sound/ storage/ koutei/ input/ updater/ psm/ upnp/ transfer/ map/` |
| **查 7 篇研究文档索引与高频地址速查** | [`notes/INDEX.md`](notes/INDEX.md) | 全文 |
| **查 Service-USB / 离线逆向脚本** | [`tools/README.md`](tools/README.md) | 按风险分级查表 |
