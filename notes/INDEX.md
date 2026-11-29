# S5 项目文档索引

> 最后更新:2026-11-29 ｜ **总入口 [`START_HERE.md`](../START_HERE.md)**(5 分钟上手卡 + 任务路由) ｜ 排错 [`DEBUG_CARDS.md`](DEBUG_CARDS.md) ｜ 当前交接 [`HANDOFF.md`](../HANDOFF.md)
> 校验:`make docs-check`(断链 / 孤儿文档 / START_HERE facts)已并入 `make doctor`。**新增 `notes/*.md` 必须在本文登记,否则 doctor FAIL。**

## 1. 怎么读(小上下文模型必看)

- **不要通读 `notes/`(~740 KB)**。先读 `START_HERE.md`,再按其 §5 路由表只读目标文档的**指定章节**。
- 状态列含义:**活** = 持续维护且反映当前仓库 HEAD;**参考** = 稳定的大型参考,只查不读全文;**历史** = 阶段计划/过程记录,已落地,**数字以活文档为准**;**归档** = `notes/archive/`。
- 两文档冲突时:`VERIFIED_FACTS.md`(真机实证)> 活文档 > 参考 > 历史。

## 2. 活文档(当前、先读)

| 文件 | 大小 | 状态 | 何时读 / 关键章节 |
|---|---:|---|---|
| [`../START_HERE.md`](../START_HERE.md) | 6 KB | 活 | 任何任务的第一站;铁律、命令、路由、仓库地图 |
| [`../HANDOFF.md`](../HANDOFF.md) | — | 活 | 当前状态/未决项/下一步(精简版;旧全文在 `archive/`) |
| [`LUMINOL_USER_GUIDE.md`](LUMINOL_USER_GUIDE.md) | — | 活 | **使用/真机测试者**:SD 文件准备、进入方式、每个功能(壁纸/自定义音/规格解锁/LUT/内存诊断/保存方式)的操作与验收、反馈模板 |
| [`DEBUG_CARDS.md`](DEBUG_CARDS.md) | — | 活 | 任何失败/异常:按症状查卡片 |
| [`LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md) | — | 活 | 写/跑测试:§1 分层工作流与时间盒、§2 基础设施、§3 SVC/GDB 协议、§5 产物与 `PVC03V_*` 开关 |
| [`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md) | — | 活(部分小节标【历史】) | 动内存前:§0.3 六铁律、§1 权威内存图、§2 门禁、§3 scratch、§8 陷阱、§9 提交清单、§12 速查 |
| [`OFFICIAL_SETTINGS_PERSISTENCE.md`](OFFICIAL_SETTINGS_PERSISTENCE.md) | — | 活 | 改保存逻辑:§0 结论、§2 官方 NAND/FTL、§14 SD+AUTO(**最新**);§7/§13 为早期方案记录 |
| [`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md) | — | 活 | 真机验证批次、停止条件、记录模板 |
| [`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md) | — | 活 | 刷机/改固件前**必读**:四级故障边界、四条救砖通道、防砖铁律 |
| [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) | — | 活 | 真机实证事实总账(冲突时以此为准) |
| [`../luminol/README.md`](../luminol/README.md) | 9 KB | 活 | 模块 SDK/ABI/构建 |
| [`../tools/README.md`](../tools/README.md) | 8 KB | 活 | 工具目录与风险分级 |
| [`../qemu/README.md`](../qemu/README.md) | — | 活 | QEMU 构建/运行/开关 |

## 3. 参考手册(大,只查章节)

| 文件 | 大小 | 状态 | 查什么 → 章节 |
|---|---:|---|---|
| [`DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) | 112 KB | 参考 | §0 10 分钟排障、§4 内存所有权、§5 危险/安全区、§7 常见误判、§8 地址索引;§14/§15 为 EXP 实验结果 |
| [`NAND_CONTROLLER_AND_LAYOUT.md`](NAND_CONTROLLER_AND_LAYOUT.md) | 54 KB | 参考 | §0 摘要、§2 寄存器、§5 存储布局、§6 `lens_hist` 簇、§7 读写擦路径 |
| [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) | 18 KB | 参考 | `program.bin` vs 真机 RAM 的 182 页差异、Stub 洞真实边界 |
| [`QEMU.md`](QEMU.md) | 19 KB | 参考 | `pvc03v` 机器模型/GPU/ADC/按键/回归 |
| [`QEMU_HW_MODEL_FACTS.md`](QEMU_HW_MODEL_FACTS.md) | 12 KB | 参考 | `pvc03v` 内存图/GPU 寄存器与 opcode/ADC·GPIO 按键流水线的逐项已验证事实(自旧 HANDOFF 拆出) |
| [`QEMU_COMPARISON.md`](QEMU_COMPARISON.md) | 8 KB | 参考 | 与 `playground/s5-emulator` 的取舍记录 |
| [`LUMINOL_UI_FONT.md`](LUMINOL_UI_FONT.md) | 16 KB | 参考 | 官方 FDL 矢量字体链路与地址 |
| [`CUSTOM_FW_AND_SD_EXPLORATION.md`](CUSTOM_FW_AND_SD_EXPLORATION.md) | 28 KB | 参考 | 方案 B 验签补丁、官方菜单直刷全过程 |
| [`DEV_ASSIST_FINDINGS.md`](DEV_ASSIST_FINDINGS.md) | 18 KB | 参考 | DTB 硬件地址、按键/音效/路径、kallsyms |
| [`DECRYPTED_PRODUCTS_ANALYSIS.md`](DECRYPTED_PRODUCTS_ANALYSIS.md) | 18 KB | 参考 | 47 个解密产物逐项分析 |
| [`RE_BOOTCHAIN.md`](RE_BOOTCHAIN.md) / [`RE_PROGRAM.md`](RE_PROGRAM.md) / [`RE_PSM_CGI.md`](RE_PSM_CGI.md) / [`RE_VMLINUX.md`](RE_VMLINUX.md) / [`RE_EXFAT.md`](RE_EXFAT.md) | 4–16 KB | 参考 | boot 链 / 主固件(验签开关、音效链) / psm 协议 / Linux 内核 / exFAT 驱动 逆向 |

## 4. 历史与已落地的计划(数字以活文档为准)

| 文件 | 状态 | 说明 |
|---|---|---|
| [`SD_MODLOADER_PLAN.md`](SD_MODLOADER_PLAN.md) | 历史(设计依据) | 常驻加载器架构与 Phase 0 地址总账;已实现 |
| [`LUMINOL_PHASE5_PLAN.md`](LUMINOL_PHASE5_PLAN.md) | 历史 | Phase 5 四功能计划;壁纸 hook 方案已被 Phase 6 的 page-compositor 方案取代 |
| [`LUMINOL_PHASE6_LUT_PLAN.md`](LUMINOL_PHASE6_LUT_PLAN.md) | 历史(含最终验收) | 3D LUT Direct 设计与验收;LUT 原理仍有效 |
| [`DECRYPTION_WORKLOG.md`](DECRYPTION_WORKLOG.md) | 历史 | UPD 容器、5 轮 AES-CBC、ECDSA 破案记录 |
| [`archive/README.md`](archive/README.md) | 归档 | 13 篇实验日志/审计/旧交接(`EXP01..04B`、`LUMINOL_LESSONS_LEARNED`、`HANDOFF_2026-11-29_NEXT_AGENT`、`HANDOFF_FULL_2026-11-29` 等,后者为精简前的 32 KB 完整交接) |

> 未入库的本地笔记 `QEMU_PHASE5_READONLY.md` 保持**未追踪**(doctor 检查),不要提交。

> **外部参考仓库（未入库，按需单独克隆）**：
> `Lumix_Tool`（`https://github.com/USER-HFC/Lumix_Tool`，服务 USB / `exfat_load.c` 源码归宿）、
> `lumix-firmware-research`（`https://github.com/flickering-star/lumix-firmware-research`，5 轮 AES 参考）、
> `doomgeneric`（`https://github.com/ozkl/doomgeneric`）。

---

## 5. 关键本地数据（`output/` 与 `official_firmware/`，已 gitignore）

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
| `output/luminol/` | Luminol 产物 | `luminol_stub.bin` (1,382 B)、`LUMINOL.BIN` (`mod_luminol_menu`, 36,392 B = 64 B 头 + 36,328 B payload；BSS 7,343 B，`__bss_end=0x0637EA97`，`CRC32=0x9ef5fb8b`)、`mod_hello.bin` (100 B)、`program_v20_luminol.bin` (16,674,816 B，**所有 Luminol 测试加载这个，不是 `decrypted/program.bin`**)、`S5___V20_luminol.bin`（真机已验收 `Ver.2.0`, `CRC32=0x3d402b2f`） |
| `output/custom_v27/` / `custom_v28/` | 历史定制产物 | 早期 `Ver.2.7` / `Ver.2.8` 验证包与 QEMU 截图（留档对照） |

> 可按需重建的中间展开目录（迁移时未保留）：`output/decrypted_extracted/`（解包 rootfs/vmlinux/音频）、`output/decompiled/`（Ghidra 导出 `.c`）、`output/rea/`（符号化 `vmlinux`）。

---

## 6. 关键地址速查

```
program 虚拟基址        0x06280000    (物理 0x86280000；硬件忽略 bit31)
文件偏移 = 虚拟 - 0x06280000
L1 页表 (TTBR0)         0x86270000    (4 GiB 平铺恒等映射，XN=0)
签名开关                0x8631801A    (u16，==1 跳过 ECDSA)
机身版本                0x863B0000 / 0x863181E2
focus hook              0x8647994C    (原厂纯净；Luminol 不占用)
Luminol Stub ROM 洞     0x06351000    (56 KiB 全 0xFF，常驻 1,382 B；once_flag 锁存槽 0x06351FF0)
Luminol 挂载 Hook       0x0646F8DC / 0x0646FE98 (bl 0x06351000)
Luminol ctx/加载窗      0x06370000 (4 KiB) / 0x06371000..0x063B0000（252 KiB WIN0；模块基址 0x06374000 起 240 KiB；0x06380000 以上为官方运行期区）
Luminol 诊断槽          0x8F300000    (Uncached，LMOK=0x4C4D4F4B)
Luminol eep_ow 持久化   0x062BA000..0x062BA1FD (哨兵 0x062BA1FE=0xDF19；512B commit-lite 经 0x06809784 写 0x40DBA000/0x40DDA000，禁用 640K 0x068324CB)
官方 VFS 文件 API       0x0685C661(open) / C813(close) / C821(read) / C851(write) / C905(size)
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

## 7. 后续扩展方向（Phase 7+）

1. **Luminol 实用功能模块（纯 SD 卡 `LUMINOL.BIN` 热迭代，零刷机）**：基于 [`luminol/include/luminol_api.h`](../luminol/include/luminol_api.h) 开发配置驱动的运行时热补丁框架、自定义 OSD 叠层与快捷工具菜单、自定义快门/对焦音效、录像/按键功能增强等。
2. **QEMU 外设深化**：松下专有 SDHI 控制器（`0x7C300000`）真机级建模、Core-3 Linux 启动与 IPC、传感器图像帧注入。
3. **深层 RE 待办**：`postboot1/3/5` 压缩算法、协处理器私有流编码（`src/coproc/coproc_family.md`）、`psm` 遥控 API 实测（`analysis/psm_type_table.json`）。
