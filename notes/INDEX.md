# S5 项目文档索引

> 最后更新：2026-11-29
> 仓库总入口：`README.md` ｜ 当前交接总览：`HANDOFF.md` ｜ 容器与工具重建：`.devcontainer/README.md`

---

## 1. 推荐阅读顺序

1. **[`HANDOFF.md`](../HANDOFF.md)** — 当前状态、关键硬件地址、构建/测试命令与约束（新会话/交接首选）。
2. **[`notes/RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md)** — **自定义固件防砖铁律、四级故障边界与四条恢复/回滚通道**（刷机/改固件前必读）。
3. **[`notes/LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)** — **Luminol 稳定性工程手册**：权威内存地图、四道门禁、Scratch 预留、Save & Exit、陷阱清单（动内存前必读）。
4. **[`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md)** — **开发/测试基础设施**：SVC/GDB 协议、`read_diag()`、`PVC03V_*` 开关、产物清单（写新测试前必读）。
5. **[`notes/QEMU.md`](QEMU.md)** — QEMU `pvc03v` 机器模型、DMP SMAPH-H GPU、硬件 ADC/GPIO 按键与回归套件技术参考。
6. **[`notes/VERIFIED_FACTS.md`](VERIFIED_FACTS.md)** — 真机实证事实总账（MMU/地址镜像/NAND/SD ABI/密钥/方案 B 实证；文档冲突时以此为准）。
7. **[`notes/PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md)** — `program.bin` 与真机 RAM 的 182 页差异、Stub 洞真实边界。
8. **[`src/README.md`](../src/README.md)** — 14 模块固件重建源码树导航。
9. **[`tools/README.md`](../tools/README.md)** — 工具目录与风险分级清单。

---

## 2. 当前状态（一句话）

- **🎉 Luminol 常驻 SD 加载器（`Ver.2.0`）+ Phase 4 控制中心 & 官方 `eep_ow` 持久化真机验收通过（真机验收 @ `104d994`，2026-11-27；真机当前安装 Phase 4 3,640 B，仓库 HEAD 已到 Phase 6 34,216 B）**：真实 LUMIX DC-S5 已运行 `output/luminol/S5___V20_luminol.bin`（1,382 B 绿区常驻核，`once_flag` 迁至随 NAND 同步复位的 `0x06351FF0` 彻底解决完全下电/`dram_sleep` 后不重载问题，`CRC32=0x3d402b2f`）+ `mod_luminol_menu.c`（3,640 B `LUMINOL.BIN`，`0xRRGGBBAA` 顶向下渲染 + 真机 BACK/电源开关 + 官方 `eep_ow` A/B 双槽持久化 `0x062BA000` / `0x068324CB`）；冷启自动加载与配置持久化真机全通过。详见 [`notes/SD_MODLOADER_PLAN.md`](SD_MODLOADER_PLAN.md) 与 [`luminol/README.md`](../luminol/README.md)。
- **分支决策（2026-11-27）**：官方风格原生菜单实验 `feat/native-menu-tab` 已放弃；仅保留 QEMU 离屏纹理 V-flip（`fa9b5a9`）与主基线文档修正（`82635f7`）。实验 PoC、计划与 `mod_luminol_native_menu.c` 已移出主线，当前主线为 `main` 的自定义控制中心。
- **🎉 真机官方菜单自刷 + 四通道防砖救砖全闭环（2026-11-27）**：已在真实 LUMIX DC-S5 上完成 4 字节方案 B 验签补丁（`program.bin @ 0x6470A4` / `VA 0x068C70A4`）实装，并**零 USB 经原厂菜单（`版本显示 → 固件更新`）成功刷入自打包 `output/custom_v28/S5___V28.bin`（`Ver.2.8` + `原神启动`）**；同时在 QEMU 变砖场景与真实 S5 上双双实测跑通**通道 4 早启动应急 SD 盲刷救砖**（左肩「自拍计时」+ `AF-ON + PLAY` + SD `MC801.upd`，黑屏蓝灯慢闪约 30 秒自动重启，`min_ver=0` 无视版本号），并破案了左肩「连拍 II」对应的 **L 卡口镜头强制救砖模式**（`0x08AA96F4=1`）。完整防砖与救砖手册见 [`notes/RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md)。
- **QEMU `pvc03v` 全链交互达标（2026-11-27）**：官方 `loader1 → loader2 → image3 → program` 与 567 个真实资源块零异常运行；DMP SMAPH-H OpenVG GPU（含 `0x31` 三次贝塞尔、硬件裁剪/混合、`irq surf` 清屏）+ 主电池 ADC ch 11 (`0x380`) + 完整硬件按键矩阵全部打通，并已用于定制固件开机 UI 与密码学三用例刷前离线验收。
- **QEMU 外设保真度提升（2026-11-27）**：与 `playground/s5-emulator` 全量比对后，修复 Bank 1 低地址别名、以真实 PL022 + SSP3 RTC peer 替换简化 `fwuart`、增加 5 路 I2C generic-controller-error 模型，并为 26 路 SP804 启用 one-shot LOAD 重装；正常 UI、工厂 OSD 与 Luminol 回归全部通过。详见 [`notes/QEMU_COMPARISON.md`](QEMU_COMPARISON.md)。
- **Luminol 菜单 UI / 原厂固件字体（2026-11-27）**：Phase 1（移除自定义颜色，固定 Cyan，`MENU_ITEM_COUNT` 7→6，保留 `menu_theme` v1 兼容占位）与 Phase 2（方案 A：运行时调用原厂全局 FDL 矢量字体 `0x0B14BF4C` / `0x072A09B7` / `0x072A09F1` + OpenVG/DMP，`LUMINOL.BIN` 缩减至 3,072 B，天然支持抗锯齿 ASCII/UTF-8 中文）均已完成并在 QEMU 全量回归通过。详见 [`notes/LUMINOL_UI_FONT.md`](LUMINOL_UI_FONT.md)。
- **固件解密与逆向主干收官**：V2.90 5 轮 AES-128-CBC 密钥已恢复（槽 `0x88AB4E88`），全 48 分区明文已落地 `output/decrypted/`（47/47 SHA 复验），14 模块重建源码树已入库 `src/`；同时证实原厂 V2.90 无零改机原生 SD 二进制加载器，后续自定义功能开发可直接基于**方案 B 最小安全 UPD + QEMU 离线验收**闭环推进。

---

## 3. 文档总表

| 文件 | 角色与核心内容 |
|---|---|
| `README.md` | 仓库总入口：快速上手、目录地图、硬约束 |
| `HANDOFF.md` | 当前交接总览：状态、关键地址、构建与验收命令 |
| `.devcontainer/README.md` | 开发容器、USB 2.0 透传与重型逆向工具（Ghidra 12.2 / QEMU 8.2.2）一键恢复指南 |
| `qemu/README.md` | QEMU `pvc03v` 构建、运行、显示/按键与开关速查 |
| `tools/README.md` | `tools/` 脚本用途与风险分级（QEMU / 离线 / 只读 USB / 易失 RAM） |
| `src/README.md` | 14 模块固件重建源码树导航（`boot`/`updater`/`sound`/`storage`/`koutei`/`input`/`psm`/`upnp`/`transfer`/`sysutil`/`platform`/`coproc`/`system`/`map`） |
| `luminol/README.md` | **Luminol 常驻 SD 自定义二进制加载器与 SDK**（1,382 B 绿区 Stub、Phase 5/6 控制中心与 QEMU 门禁指南） |
| `notes/QEMU.md` | QEMU `pvc03v` 完整技术参考（2 GiB 内存图、26 SP804、PL022/SSP3 RTC、I2C、VD IRQ、DMP GPU、按键矩阵、回归与调试） |
| `notes/QEMU_COMPARISON.md` | **`playground/s5-emulator` 全量对比与取舍记录**（问题清单、已采纳修复、明确拒绝的 HLE/Linux 路径、剩余差距与回归结果） |
| `notes/LUMINOL_UI_FONT.md` | **Luminol 菜单 UI 优化与固件字体调研**（移除颜色方案、FDL 矢量字体 → OpenVG/DMP 链路地址、文本对象实测与方案 A 落地记录） |
| `notes/LUMINOL_PHASE5_PLAN.md` | **Luminol Phase 5 功能扩展实施计划与进度记录**（官方菜单半透壁纸、28 项自定义 WAV 提示音、6K/5.9K 片门全开与不限时录制解锁、8 MiB 内存可视化诊断，已完成并回归通过） |
| `notes/LUMINOL_PHASE6_HANDOFF.md` | **Phase 6 最终交接说明**（已完成/最终构建/验收结果/集成期关键修复/真机注意） |
| `notes/LUMINOL_PHASE6_LUT_PLAN.md` | **Luminol Phase 6：机内实时 3D LUT 直出（LUT Direct）实施计划与最终验收**（`0x068243C0` CDU Hook、Fast/Lossless/黑白三通道、回放防二次叠加 `0x066AE770`、板载 `.CUBE`/`.VLT` 解析与内置预设） |
| `notes/LUMINOL_STABILITY_PLAYBOOK.md` | **Luminol 稳定性工程手册**（权威内存地图、四道门禁、Scratch 预留 API、Save & Exit 状态机、Wallpaper 管线、测试框架规范、回归矩阵、20+ 陷阱、Q1–Q35 逐条索引）——**新功能动内存之前必读** |
| `notes/HANDOFF_2026-11-29_NEXT_AGENT.md` | **给下一个 agent 的交接说明**（当前构建/提交、真机 Save & Exit 风险、RAM ONLY 安全改动、NAND/lens_hist 调查、未闭合项、下一步顺序）——**接手先读** |
| `notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md` | **开发/测试基础设施与构建产物手册**（SVC `0x5C`/`0x9C` 帧协议、GDB `0x0F180000` 蹦床、`read_diag()` 96 B 结构、`PROG_LUM` 陷阱、58 个 `PVC03V_*` 开关、产物清单、端口分配、eep_ow 分区布局）——**写新测试前必读** |
| `notes/LUMINOL_DEV_INFRA_AUDIT.md` | **开发/测试基础设施审计与分层工作流**（doctor 24 项门禁、minimal vs canonical 边界、failure bundle、45/60/30 min 时间盒、P0/P1/P2 差距、QEMU vs 真机复测清单）——**定位 P5/P6 问题前必读** |
| `notes/LUMINOL_LESSONS_LEARNED.md` | **Phase 5/6 经验教训与调试规范**：时间盒、决策树、常见反模式、提交前检查清单 —— 调试前必读 |
| `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` | **DC-S5 固件/RAM 知识地图**：启动链、内存所有权、11 个子系统、24 条常见误判、15 条可验证假设 —— 逆向与衍生项目共用 |
| `notes/LUMINOL_DOCS_AUDIT_2026-11-29.md` | **2026-11-29 文档一致性审计**：过期状态、冲突表述、索引缺口与修复建议 |
| `notes/EXP01_06320000_CONSUMERS.md` | **`0x06320000..0x06350400` 所有权实测**：`0x06320000..0x06320400` 是 `eep_act` A/B 影子（稳定 readers `0x066B941E/+0x02`、`0x066BAF22/+0x00`、postboot `0x0B26229E/+0x02`、updater `0x06832138`）；`0x06320400..0x06350400` 是 `history` DMA staging（updater `0x068321F4`，`0x30000` B）；不是通用 scratch |
| `notes/EXP02_PAGE_COMPOSITOR_FB.md` | **page compositor / FB 所有权实测**：`surf+0x0E` 预测目标 FB（0→A `0x0DA0A800`，1→B `0x0DD0A800`；3/3、5/5）；post-`vgFinish` blend 可见；剩余严格菜单判据/hook 生命周期（`g_swap_blend_ok=1` vs `no=6/7`） |
| `notes/EXP03_AUDIO_POOL_MAP.md` | **8 MiB 池音频映射实测**：官方 28 个 sound-table PCM 全在程序镜像 `0x06A82500..0x06BB8500`，QEMU 不写池；`0x8F200000` SFX first-fit canary 有效；`0x8F0E0000..0x8F1F0000` 非官方音频；录像音频未知 |
| `notes/EXP04_SDHCI_MEDIA_TIMEOUT.md` | **QEMU media timeout 静态分析**：`0x067AFE58` 等 `0x08AB0EB4` 媒体事件对象（`+0x01` pending、`+0x09` done）、`0x657A476` consumer；QEMU 无 SDHCI 模型，`0x7C30A000` 不是 SDHCI；E1–E3 待做 |
| `notes/EXP04B_SDHCI_PROBE.md` | **EXP-04 动态续作**：E1 对 `0x08AB0EB5` 的写观察点为负（含正控制）；E2 确认 DTB 三个 `panasonic,sdhci` 节点与 RTOS SDHI 表 `0x06A17F14`；E3 私有 QEMU media-event stub 在 stock program 上消除 `0x067B0064` 假错误（对照仍弹） |
| `notes/EXP02B_MENU_PREDICATE_HOOK.md` | **壁纸菜单判据与 hook 生命周期修复实测**（page marker + 双蓝线；`surf+0x0E` 目标 FB 单次 blend；5/5 blended、no=0；canonical 2/2 PASS） |
| `notes/EXP_FOLLOWUPS_2026-11-29.md` | **EXP-01b/06/08/09/10/05 静态续作**（eep_act 布尔标志、`0x068324CB` 128 KiB shadow flush、RAM/flash 方向修正、postboot 28 B LOAD 头） |
| `notes/NAND_CONTROLLER_AND_LAYOUT.md` | **raw parallel NAND 控制器与完整布局**（`0x70021000`、2048+64 OOB、64 page/128 KiB erase block、128 MiB、FTL log-structured+COW、48 分区/aperture 表、`lens_hist`） |
| `notes/OFFICIAL_SETTINGS_PERSISTENCE.md` | **官方设置持久化与 `0x068324CB` 深挖**（640 KiB eep/history/lens flush、menu_save 512 B 日志、A/B/`0xDF19`、Luminol `lens_hist` 污染与安全改造建议） |
| `notes/REAL_HW_SAVE_EXIT_INVESTIGATION.md` | **真机 Save & Exit 重启/死机调查**（官方 commit 调用链、watchdog/mutex/NAND 假设、T1/T2/T3 安全测试矩阵） |
| `notes/REAL_HARDWARE_TEST_PLAN_2026-11-29.md` | **DC-S5 真机测试清单**（Batch 1 启动/8 行 Hub/持久化，Batch 2 壁纸/SFX/Spec/MemDiag，Batch 3 LUT，Batch 4 压力/回滚，停止条件与记录模板） |
| `notes/PROGRAM_RAM_IMAGE_DELTA.md` | **`program.bin` 镜像 vs 真机 RAM 的 182 页差异实测**（5 个差异簇、官方 `0x068321B2` 装载器定位、Stub 洞真实下界 `0x06350400`、构建戳差异、待验证 D1–D6） |
| `notes/CUSTOM_FW_AND_SD_EXPLORATION.md` | **定制固件（`Ver.2.7`→方案 B→官方菜单直刷 `Ver.2.8`）与零注入 SD 侧载完整实录**（含 QEMU 实拍、48 分区审计、真机全流程验收） |
| `notes/SD_MODLOADER_PLAN.md` | **Luminol 常驻 SD 自定义二进制加载器（`LUMINOL.BIN` / `LMNL`）架构设计与实施计划**（Phase 0 实证地址总账、绿区挂载 Hook、VFS API、4 核清缓存与 `Q.MENU` 安全跳过键） |
| `notes/RECOVERY_AND_SAFETY.md` | **刷机失败/坏固件回滚与防砖安全手册**（boot 链零恢复实证、四级故障边界、四条恢复通道、五条防砖铁律） |
| `notes/VERIFIED_FACTS.md` | **真机已验证事实总账**（冲突时以此为准） |
| `notes/DECRYPTION_WORKLOG.md` | UPD 容器、48 分区、5 轮 AES-CBC、ECDSA 与密钥破案记录 |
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
| `output/luminol/` | Luminol 产物 | `luminol_stub.bin` (1,382 B)、`LUMINOL.BIN` (`mod_luminol_menu`, 34,216 B = 64 B 头 + 34,152 B payload；BSS 7,307 B)、`program_v20_luminol.bin` (16,674,816 B，**所有 Luminol 测试加载这个，不是 `decrypted/program.bin`**)、`S5___V20_luminol.bin`（真机已验收 `Ver.2.0`, `CRC32=0x3d402b2f`） |
| `output/custom_v27/` / `custom_v28/` | 历史定制产物 | 早期 `Ver.2.7` / `Ver.2.8` 验证包与 QEMU 截图（留档对照） |

> 可按需重建的中间展开目录（迁移时未保留）：`output/decrypted_extracted/`（解包 rootfs/vmlinux/音频）、`output/decompiled/`（Ghidra 导出 `.c`）、`output/rea/`（符号化 `vmlinux`）。

---

## 5. 关键地址速查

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
Luminol eep_ow 持久化   0x062BA000..0x062BA1FD (哨兵 0x062BA1FE=0xDF19；提交 0x068324CB)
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

## 6. 后续扩展方向（Phase 7+）

1. **Luminol 实用功能模块（纯 SD 卡 `LUMINOL.BIN` 热迭代，零刷机）**：基于 [`luminol/luminol_api.h`](../luminol/luminol_api.h) 开发配置驱动的运行时热补丁框架、自定义 OSD 叠层与快捷工具菜单、自定义快门/对焦音效、录像/按键功能增强等。
2. **QEMU 外设深化**：松下专有 SDHI 控制器（`0x7C300000`）真机级建模、Core-3 Linux 启动与 IPC、传感器图像帧注入。
3. **深层 RE 待办**：`postboot1/3/5` 压缩算法、协处理器私有流编码（`src/coproc/coproc_family.md`）、`psm` 遥控 API 实测（`analysis/psm_type_table.json`）。
