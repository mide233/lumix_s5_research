# S5 项目文档索引

> 最后更新：2026-11-27  
> 仓库总入口：`README.md` ｜ 当前交接总览：`HANDOFF.md` ｜ 迁移清单：`MIGRATION.md`

---

## 1. 推荐阅读顺序

1. **[`HANDOFF.md`](../HANDOFF.md)** — 当前状态、关键硬件地址、构建/测试命令与约束（新会话/交接首选）。
2. **[`notes/QEMU.md`](QEMU.md)** — QEMU `pvc03v` 机器模型、DMP SMAPH-H GPU、硬件 ADC/GPIO 按键与回归套件技术参考。
3. **[`notes/VERIFIED_FACTS.md`](VERIFIED_FACTS.md)** — 真机实证事实总账（MMU/地址镜像/NAND/SD ABI/密钥；文档冲突时以此为准）。
4. **[`src/README.md`](../src/README.md)** — 14 模块固件重建源码树导航。
5. **[`tools/README.md`](../tools/README.md)** — 工具目录与风险分级清单。

---

## 2. 当前状态（一句话）

- **QEMU `pvc03v` 全链交互达标（2026-11-27）**：官方 `loader1 → loader2 → image3 → program` 与 567 个真实资源块零异常运行；DMP SMAPH-H OpenVG GPU（含 `0x31` 三次贝塞尔、硬件裁剪/混合、`irq surf` 清屏）+ 主电池 ADC ch 11 (`0x380`) + 完整硬件按键矩阵全部打通，实测通过首次开机向导、世界地图时区、时钟设置、实时取景 HUD、全分类主菜单、版本显示（`Ver.2.9`）与回放模式；正常开机与工厂 OSD 自检回归全部通过。
- **QEMU 真机级能力扩展（进行中，2026-11-27）**：分支 `qemu-fidelity`；M1a NAND 可写/擦除/持久化、M1b 坏块/OOB/ECC/掉电语义均已通过 `tools/nand_selftest.py`；M1c SDHCI + 虚拟 FAT32 卡硬件层自检通过（CMD0/8/55/41/2/3/7/16/17、MBR `0xaa55`），但固件正常启动尚未访问控制器，FAT 挂载被 RTOS media/SD 服务阻塞；M1d 官方更新器已能跑完 45 项并返回 0，但更新后镜像尚未启动到 UI（program 槽激活/真实资源 staging 待做）；M2 服务协议已通过 chardev 打通，`s5_status.py`/`s5_load_program.py` 经 `S5_SVC_BACKEND=qemu` 原样可用，`tools/s5_svc_selftest.py` PASS；M3a 完整输入矩阵/拨盘/卡门/电池已通过 `tools/input_selftest.py`（官方 UI 导航 + 控制面板读写 + 键位 trace）；M3b 音频捕获已通过 `tools/audio_selftest.py`（UI 队列消息 #17 → 消费线程 → 声音表 → AVIO/DMA，捕获 44.1 kHz 单声道 WAV，14,464 帧/4,957 非零样本）；M3c 电源/休眠/掉电已通过 `tools/power_selftest.py --nand`（QMP stop/cont 休眠唤醒、虚拟电源杆关机黑屏、新进程冷上电、NAND 写入中 SIGKILL 不落盘）；M4a 无 host program loader 的 NAND 冷启动已通过 `tools/nand_boot_selftest.py`（`PVC03V_NAND_BOOT=1` 模拟 boot ROM 从 page 256 预载 program，恢复 image3 真实 NAND 扫描后启动到 960×640 UI）；M4b 自建 V2.7 镜像冷启动已通过 `tools/custom_boot_selftest.py`（读回版本字 `0x0270`），官方更新器产物的激活/坏块映射仍待 M1d 闭环；M5a 取景测试图已通过 `tools/liveview_selftest.py`（`PVC03V_LIVEVIEW_TEST_PATTERN=1` 在 DMP 背景绘制彩条+灰阶，官方 HUD 保留），真实 sensor/IPU 帧流与 Core-3 Linux 仍未开始。计划与验收见 [`notes/QEMU_FIDELITY_ROADMAP.md`](QEMU_FIDELITY_ROADMAP.md)。
- **固件解密与逆向主干收官**：V2.90 5 轮 AES-128-CBC 密钥已恢复（槽 `0x88AB4E88`），全 48 分区明文已落地 `output/decrypted/`（47/47 SHA 复验），14 模块重建源码树已入库 `src/`。
- **真机侧载（相机健康、2.90、零 flash 写入）**：SD 侧载改为 **exFAT-only**（`notes/RE_EXFAT.md`，`output/exfat_load.bin` 已离线通过 Unicorn 7 用例），待真机 exFAT 卡实测闭环；`psm` 已重定性为 238 类型遥控 API（待联网实测）。

---

## 3. 文档总表

| 文件 | 角色与核心内容 |
|---|---|
| `README.md` | 仓库总入口：快速上手、目录地图、硬约束 |
| `HANDOFF.md` | 当前交接总览：状态、关键地址、构建与验收命令 |
| `MIGRATION.md` | 工作区迁移与重型工具（Ghidra / QEMU）恢复清单 |
| `qemu/README.md` | QEMU `pvc03v` 构建、运行、显示/按键与开关速查 |
| `tools/README.md` | `tools/` 脚本用途与风险分级（QEMU / 离线 / 只读 USB / 易失 RAM） |
| `src/README.md` | 14 模块固件重建源码树导航（`boot`/`updater`/`sound`/`storage`/`koutei`/`input`/`psm`/`upnp`/`transfer`/`sysutil`/`platform`/`coproc`/`system`/`map`） |
| `notes/QEMU.md` | QEMU `pvc03v` 完整技术参考（2 GiB 内存图、26 SP804、VD IRQ、DMP GPU、按键矩阵、回归与调试） |
| `notes/QEMU_FIDELITY_ROADMAP.md` | **QEMU 真机级能力扩展计划与进度**（NAND 写入/持久化、SDHCI、官方更新闭环、服务 USB、输入/音频/电源、冷启动；含 M1-M5 验收口径） |
| `notes/CUSTOM_FW_AND_SD_EXPLORATION.md` | **V2.9→2.7 定制固件（“我要玩原神”）与零注入 SD 侧载双主题探索记录**（含 QEMU 实拍验收、48 分区 SD 审计终判、单机安全分阶段刷写与回滚方案） |
| `notes/VERIFIED_FACTS.md` | **真机已验证事实总账**（冲突时以此为准） |
| `notes/PROJECT_GOAL_AND_PLAN.md` | 相机 SD 侧载顶层目标、路线对比与阶段状态 |
| `notes/CANDIDATE_PATHS_CHECKLIST.md` | SD 侧载 / 最小改机候选取证清单（含各路线当前判定） |
| `notes/DECRYPTION_WORKLOG.md` | UPD 容器、48 分区、5 轮 AES-CBC、ECDSA 与密钥破案记录（历史工作日志） |
| `notes/KEY_AND_UPDATE_ASSESSMENT.md` | 固件密钥与更新包离线评估及历史勘误 |
| `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` | 47 项解密产物逐项分析（类型、program diff、CDNN、rootfs、vmlinux、28 音效） |
| `notes/DEV_ASSIST_FINDINGS.md` | 开发辅助资源地图（DTB 硬件地址、RTOS 按键/音效/路径、Linux psm、kallsyms） |
| `notes/RE_BOOTCHAIN.md` | boot 链逆向（loader1/2/3 多核 bring-up、NAND 原语、zboot） |
| `notes/RE_PROGRAM.md` | 主固件 `program.bin` 逆向（更新器四阶段、验签开关 `0x0631801A`、音效链、koutei、按键表） |
| `notes/RE_PSM_CGI.md` | `psm` / `cam.fcgi` 协议全链审计与 238 类型遥控 API 重定性 |
| `notes/RE_VMLINUX.md` | Linux 3.18.18 内核与 `pvc` 板级 SMP bring-up 逆向 |
| `notes/RE_EXFAT.md` | 固件原生 exFAT 驱动逆向与 `exfat_load` 侧载方案 |

> **外部参考仓库（未入库，按需单独克隆）**：
> `Lumix_Tool`（`https://github.com/USER-HFC/Lumix_Tool`，服务 USB / `exfat_load.c` 源码归宿）、
> `lumix-firmware-research`（`https://github.com/flickering-star/lumix-firmware-research`，5 轮 AES 参考）、
> `doomgeneric`（`https://github.com/ozkl/doomgeneric`）。

---

## 4. 关键本地数据（`output/` 与 `official_firmware/`，已 gitignore）

| 路径 | 大小 / 地址 | 说明 |
|---|---|---|
| `official_firmware/S5___V29.bin` | SHA-256 `b2ec4aee…` | 官方 V2.90 固件包（只读） |
| `official_firmware/G100_V13.bin` | SHA-256 `6c726fe0…` | 参考固件包（只读） |
| `output/decrypted/` | 48 项 + `manifest.json` | 官方 V2.90 全分区明文（47/47 SHA 复验，含 `loader1.bin`、`program.bin`、`music.bin`、`rootfs1/2.bin`、`zimage.bin` 等，只读） |
| `output/qemu/flash_full.bin` | 132 MiB | QEMU 全链 NAND 镜像（567 个真实资源块，`mk_flash_full.py` 生成） |
| `output/qemu/resource_real.bin` / `stage6_pairs.bin` / `feed_all.bin` | 21.6 MiB / 1.6 MiB / 3.5 KiB | 真机资源分区只读转储与 `L->P` 物理块映射 |
| `output/qemu/ui_verified_*.png` | 7 张 960×640 PNG | QEMU 端到端交互验证截图（开机/时区/HUD/菜单/版本/回放） |
| `output/qemu/ui_normal_boot.png` / `osd_final_planeA.bin` | 基准回归物 | 正常开机 UI 与工厂 OSD 自检回归对照 |
| `output/s5_*_ram.bin` / `output/s5_flash_*.bin` | 相机只读转储 | 真机安装版 RAM 与 NAND boot/flash 转储（唯一数据，保留） |
| `output/mmu_l1_table.bin` / `output/s5_aes_key_region.bin` | 16 KiB / 256 B | 真机 L1 页表与密钥槽区取证 |
| `output/exfat_load.bin` / `output/exfat_load_sfx.bin` / `output/LUMIX*.BIN` | 侧载产物 | exFAT SD 侧载加载器与 demo/自定义音效二进制 |

> 可按需重建的中间展开目录（迁移时未保留）：`output/decrypted_extracted/`（解包 rootfs/vmlinux/音频）、`output/decompiled/`（Ghidra 导出 `.c`）、`output/rea/`（符号化 `vmlinux`）。

---

## 5. 关键地址速查

```
program 虚拟基址        0x06280000    (物理 0x86280000；硬件忽略 bit31)
文件偏移 = 虚拟 - 0x06280000
L1 页表 (TTBR0)         0x86270000    (4 GiB 平铺恒等映射，XN=0)
签名开关                0x8631801A    (u16，==1 跳过 ECDSA)
机身版本                0x863B0000 / 0x863181E2
focus hook              0x8647994C    (payload 洞 0x86370000..0x863B0000)
容器 AES key 槽         0x88AB4E88    (5 轮 AES-128-CBC)
DMP SMAPH-H GPU         0x7C168000    (颜色缓冲 0x8DA0A800 / 0x8DD0A800)
OSD 平面 A / B          0x8DC00000 / 0x8DF00000
声音表 (28 项)          0x86E35100
按键事件表 (129 项)     0x86F10040    (硬件 raw->cooked 表 0x08AA89E4)
更新 worker             0x068C6DFA
AES set-IV / key / dec  0x068550D4 / 0x068550EC / 0x068551A4
ECDSA wrapper / SHA     0x068C08C6 / 0x068C32FA
```

---

## 6. 后续可选扩展方向

1. **QEMU 外设扩展**：接入虚拟 SDHCI/SD 卡（测试卡内回放与离线 exFAT 侧载仿真）、Core-3 Linux 启动与 IPC、传感器图像帧注入。
2. **真机 exFAT SD 侧载闭环**（待用户上机）：使用 `output/exfat_load.bin` + `output/LUMIX.BIN` 验证，随后验证 `output/exfat_load_sfx.bin` + `output/LUMIX_SFX.BIN` 自定义对焦音。
3. **真机 `psm` 遥控 API 实测**（待联网）：以只读 `getstate`/`getinfo` 验证 238 类型协议表（`analysis/psm_type_table.json`）。
4. **深层 RE 待办**：`postboot1/3/5` 压缩算法、协处理器私有流编码（`src/coproc/coproc_family.md`）。
