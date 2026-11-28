# Luminol 文档一致性审计（2026-11-29）

> 审计基线：`main @ 1d6a67e5e9dff3e421c32f0cbd83fbfb8bbb8dc4`（Phase 6 已本地提交，未 push）
> 审计对象：`HANDOFF.md`、`luminol/README.md`、`notes/INDEX.md`、`notes/LUMINOL_PHASE6_HANDOFF.md`、`notes/LUMINOL_PHASE6_LUT_PLAN.md`、`notes/LUMINOL_STABILITY_PLAYBOOK.md`、`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`
> 方法：逐行阅读 + 与当前源码/ELF/测试脚本/构建产物对照。**原始审计为只读；2026-11-29 按用户指示修复了高风险项，修复状态见 §6。** 表中行号是审计时（修复前）版本，修复后可能漂移，以文字定位为准。
> 范围：Luminol/S5 衍生开发的文档卫生；只审计列出的 Luminol 文档，不涉及固件二进制或官方文档。未重跑 QEMU 测试；测试结论引用 `1d6a67e` 交付记录与任务说明。
> 证据标签：【已实测】= 本次用 `arm-none-eabi-nm`、`mk_luminol.py --inspect`、`grep`、`sha256sum` 复核；【代码推导】= 读源码/链接脚本得出；【文档对照】= 两处文档互相矛盾；【待验证】= 需要真机或额外实验。

---

## 1. 结论摘要

本次共记录 **37 条** 不一致，按风险分级：

| 级别 | 数量 | 含义 |
|---|---:|---|
| 高 | 13 | 可能让下一个 modder 写坏内存、错误 hook、误判测试通过，或把未验证项当成已验证 |
| 中 | 21 | 过期构建号/地址/架构描述，足以造成误判或重复调试 |
| 低 | 3 | 历史章节未标注、行号漂移、表述不精确 |

**审计时最危险的 6 条（处置见 §6）**：

1. `notes/LUMINOL_PHASE6_HANDOFF.md:19` 把 `eep_ow` 标成 ✅，但 QEMU 测试没有启用 `PVC03V_FLASH_ALLOW_WRITE`，实际只验证了 `0x062BA000` 的 RAM 影子/CRC/哨兵，**没有验证 NAND 落盘**。
2. `notes/LUMINOL_PHASE6_HANDOFF.md:78` 说壁纸“在 DMP 提交作业前 blend”，但当前代码的 pre-composite 分支已禁用（`feat_menu_bg.c:1053-1059`），实际是 `orig()` 之后 `vgFinish()` 再 blend（`:1063-1089`）。
3. `notes/LUMINOL_STABILITY_PLAYBOOK.md:1199` 说 Phase 5 测试“当前会在 wallpaper 可见性断言处失败”；实际 canonical 3/3 PASS（`p5_8d` mean 61.68/61.70/64.19）。这条会让人忽略真正的回归。
4. `notes/LUMINOL_PHASE6_LUT_PLAN.md:47,50` 仍把 `g_lut_work` 写成 WIN0 `.bss`、并称“58 KiB / 240 KiB 空间极其充裕”；最终 BSS 只剩 7,693 B 余量，照此实现会直接越 `0x06380000`。
5. `HANDOFF.md:27,41` 与 `notes/INDEX.md:24` 把 Phase 4 的 3,640 B 模块写成“当前”，而仓库 HEAD 已是 Phase 6 的 34,216 B；真机安装版与仓库 HEAD 必须分开写。
6. `notes/LUMINOL_STABILITY_PLAYBOOK.md:1153,1182` 引用 `tools/precommit_luminol.sh` 与 grep 门禁，但该脚本不存在，门禁未落地。

> **处置结果见 §6**：高风险 13 条中 12 条已修复；F10（测试脚本条件复制）因约束只做文档标注，保留待修；F13（hook 恢复表）保留待修。

---

## 2. 逐文件审计表

### 2.1 `HANDOFF.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| A01 | 1, 14 | 标题 `(2026-11-27)`；`Current state (verified 2026-11-27)` | Phase 6 已在 2026-11-29 完成并提交，标题/状态日期停留在 Phase 4 | 标题改为 `… — handoff (2026-11-29)`；第 14 行改为 `## Current state (repo HEAD 2026-11-29; real-hardware install still Phase 4 @ 2026-11-27)` | 中 |
| A02 | 27, 41 | “Current real S5 state … Phase 4 Control Center (3,640 B `LUMINOL.BIN`, CRC32 `0x7f225f4c`)” | 把真机当前安装版与仓库 HEAD 混在一起；读者会以为 `main` 仍是 3,640 B | 第 27 行改为 `真机当前仍运行 Phase 4 Control Center（3,640 B LUMINOL.BIN，CRC32 0x7f225f4c）；仓库 HEAD 已到 Phase 6（34,216 B，CRC32 0x03f3209e），尚未上真机`；第 41 行前加 `（Phase 4 历史值）` | 高 |
| A03 | 51 | “fixed 22 s boot wait … three subsequent fresh-flash runs passed without changing it” | 22 s 仍是固定 `sleep`；`fresh-flash` 是人工删除目录的结果，脚本仍是条件复制；未提 `p5_8d` 就绪轮询 | 追加：`注意：22 s 仍是固定 sleep；p5_8d 另有 3 s/150 ms 有界就绪轮询；“fresh-flash”需手动删除 /tmp/p5_verify，脚本本身仍是条件复制（luminol_phase5_qemu_test.py:246-249）。` | 中 |
| A04 | 79 | Phase 5 功能 1 仍描述为 “3-site 4-byte Thumb-2 BL eglSwapBuffers hook … BG-Blend” | Phase 6 已改为 page-compositor/present hook；三处 eglSwap 只保留 pass-through。照此调 eglSwap blend 会回到“写错 buffer/被 DMP 覆盖”的老路 | 在该条末尾追加：`Phase 6 已改为 page-compositor/present hook（0x072895F8/0x0728962E/0x0728A3B8）；三处 eglSwap 站点保留但 pass-through，见 feat_menu_bg.c:913-924, 991-1091。` | 中 |

### 2.2 `luminol/README.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| B01 | 23 | `feat_menu_bg.c` = “JPG/BMP + eglSwap Hook” | 最终实现不是 eglSwap blend；会误导新 modder 去改 eglSwap 站点 | 改为 `Phase 5/6 功能 1：官方主菜单半透明写真壁纸（JPG/BMP；page-compositor/present Hook，eglSwap 站点 pass-through）` | 中 |
| B02 | 50-53, 58, 97 | 当前 34,216 B 却称“Phase 5 的 4 项功能”；测试清单没有 Phase 6；SD 目录注释仍写“Phase 5 控制中心模块” | 构建号与功能页数量不一致；新读者会漏跑 Phase 6 测试 | 第 57 行改为 `提供 Phase 5 四项 + Phase 6 LUT 直出，共 5 个功能页`；第 50-52 行加 `python3 tools/luminol_phase6_lut_qemu_test.py # Phase 6：3D LUT 直出 + eep/哨兵`；第 96 行改为 `Luminol Phase 5+6 控制中心模块` | 中 |
| B03 | 21 | “模块链接脚本（0x06374000，240 KiB 绿区窗口，避开 Resource L=4）” | 从模块基址 `0x06374000` 到 `0x063B0000` 是 240 KiB；到官方运行期红线 `0x06380000` 实际只有 48 KiB。照 240 KiB 规划 BSS 会越界 | 改为 `模块链接脚本（基址 0x06374000；到官方运行期红线 0x06380000 仅 48 KiB，当前 .text+.data 34,152 B + BSS 7,307 B，余量 7,693 B）` | 高 |

### 2.3 `notes/INDEX.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| C01 | 24 | “当前 main … Phase 4 控制中心 … 3,640 B LUMINOL.BIN” | `main` 已是 Phase 6；3,640 B 是 Phase 4/真机安装版，不是仓库 HEAD | 改为 `当前 main 为 Phase 6（34,216 B LUMINOL.BIN，CRC32 0x03f3209e）；真机仍为 Phase 4 3,640 B @ 104d994（2026-11-27）` | 高 |
| C02 | 44 | “luminol/README.md … Phase 4 控制中心与 QEMU 门禁指南” | README 已覆盖 Phase 5/6 | 改为 `Phase 5/6 控制中心与 QEMU 门禁指南` | 中 |
| C03 | 92 | `LUMINOL.BIN (mod_luminol_menu, 32,956 B = 64 B 头 + 32,892 B payload)` | 过期构建号 | 改为 `LUMINOL.BIN（mod_luminol_menu，34,216 B = 64 B 头 + 34,152 B payload，BSS 7,307 B）` | 中 |
| C05 | 126 | `## 6. 后续扩展方向（Phase 4）` | Phase 4 之后已完成 Phase 5/6，标题过期 | 改为 `## 6. 后续扩展方向（Phase 7+）` | 低 |

### 2.4 `notes/LUMINOL_PHASE6_HANDOFF.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| D01 | 19 | `eep_ow ✅ LMCF v1 64 B、CRC 正确、0xDF19、LUT 五个 slot 哨兵保留` | 测试未设 `PVC03V_FLASH_ALLOW_WRITE`，`0x068324CB` 的 NAND 写会静默失败；只验证了 RAM 影子。把“NAND 持久化”标成已验证是过度声明 | 追加：`（QEMU 未启用 PVC03V_FLASH_ALLOW_WRITE，仅验证 0x062BA000 RAM 影子/CRC/哨兵；NAND 落盘与掉电未验证）` | 高 |
| D02 | 64-66 | “JPEG 解码器低 `.bss` 与官方运行期内存重叠” | 机制描述不准确：`g_jdec/g_jblk/g_jmcu_*` 是模块 `.bss` 中的静态状态，其体积把 `__bss_end` 推过 `0x06380000`，不是数组本身位于官方低地址 | 改为 `JPEG 解码器静态状态（g_jdec/g_jblk/g_jmcu_*）增大模块 .bss，使 __bss_end 越过 0x06380000 进入官方运行期区；改为栈上 jpeg_dec_t 后消失` | 中 |
| D03 | 62 | “已把 `g_lut_work` 固定到 `0x8F0C0000`、`g_slot_snap` 到 `0x8F0D0000`” | 数值对，但没说这两段仍属官方 8 MiB 音频池；只说“固定”会让人以为可以随便用 | 追加：`（两段已登记进 ui_gfx.c:62-68 注册表；SFX first-fit 从 0x8F200000 起，故不再分配到这里。仍属官方音频池，真机需复测）` | 中 |
| D04 | 78 | “把壁纸合成前移到官方 page compositor `0x072890D8` 的两个调用点 … 在 DMP 提交作业前 blend” | 与当前代码矛盾：pre-composite 分支被显式禁用（`feat_menu_bg.c:1053-1059`），实际顺序是 `orig()` → `vgFinish()` → blend（`:1063-1089`）。“pre-DMP”是设计意图，不是执行路径 | 改为 `在 page compositor 调用点 0x072895F8/0x0728962E 挂钩：先调用原 compositor，再 vgFinish() 后 blend（feat_menu_bg.c:1053-1089；pre-composite 分支已禁用）；eglSwap 三站点保留 patch 但 pass-through；present hook 0x0728A3B8 补足高亮重绘` | 高 |
| D05 | 122 | “22 s boot 等待 … 随后三次 fresh-flash 均通过” | 与 A03 同类：固定 sleep + 条件复制，`fresh` 未由代码强制 | 追加：`注意：22 s 仍是固定 sleep；fresh-flash 需手动清理 /tmp/p5_verify，脚本仍是条件复制。` | 中 |
| D06 | 123 | “仅适用于当前 V2.90 基线（`0x0281`/`0x0290` body 范围）” | 模块头实际接受 `0x0200..0x0290`（`mk_luminol.py --inspect` 输出）；`0x0281` 不是下界。把 body 版本与官方代码版本混为一谈 | 改为 `仅适用于 V2.90 program 代码基线；Luminol 头 min/max body_ver=0x0200..0x0290（不是 0x0281..0x0290）` | 中 |

### 2.5 `notes/LUMINOL_PHASE6_LUT_PLAN.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| E01 | 47 | `static uint32_t g_lut_work[2673] 位于 WIN0 内 .bss` | 最终实现已移到 PA `0x8F0C0000`，不占 `.bss`；照此会多占 10,692 B，直接越红线 | 改为 `final: g_lut_work 固定于 PA 0x8F0C0000（WIN1 别名，属 8 MiB 池；已在 ui_gfx.c 注册），不占 .bss` | 高 |
| E02 | 50 | “总占用约 58 KiB / 240 KiB（仅占 WIN0 24%），空间极其充裕” | 最终 `.text+.data` 34,152 B + BSS 7,307 B，距 `0x06380000` 只剩 7,693 B；“极其充裕”会诱导继续加静态数组 | 改为 `final: .text+.data 34,152 B + BSS 7,307 B；__bss_end=0x0637E1F3，距 0x06380000 仅 7,693 B，BSS 余量不再充裕` | 高 |
| E03 | 84 | “首次改写任意槽位前在 BSS 快照原内容” | 最终快照在 PA `0x8F0D0000`，不在 `.bss`；照此会再占 11,680 B | 改为 `首次改写任意槽位前快照到 PA 0x8F0D0000（4×2,920 B，已注册），不占 .bss` | 中 |
| E04 | 44-48 | 表格标题/描述称 Luminol 方案“零冲突” | 相对 `Lumix_Tool` 的三处硬编码冲突是解除了，但 `0x0F0C0000/0x0F0D0000` 仍是官方 8 MiB 池别名，必须注册并避让；“零冲突”是过度声明 | 改为 `相对 Lumix_Tool 的 3 处硬编码冲突已解除；但 0x0F0C0000/0x0F0D0000 仍是官方 8 MiB 池别名，必须注册并由 SFX 分配器避让，不能称为“零冲突”` | 中 |

### 2.6 `notes/LUMINOL_STABILITY_PLAYBOOK.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| F01 | 3 | “基线 `e2eb0d9` + 未提交 Phase 6” | Phase 6 已提交为 `1d6a67e` | 改为 `基线 e2eb0d9..1d6a67e（Phase 6 已提交，2026-11-29）` | 低 |
| F02 | 62-64, 157 | `.text+.data 32,892 B`、`.bss 14,147 B`、`__bss_end=0x0637F7BF`、余量 2,113 B | 最终构建是 34,152 B / 7,307 B / 0x0637E1F3 / 7,693 B；与 §12 `:1405` 自相矛盾 | 改为 `【最终 1d6a67e】.text+.data=34,152 B（0x06374000..0x0637C568），.bss=7,307 B（0x0637C568..0x0637E1F3），__bss_end=0x0637E1F3，余量 7,693 B。上文 32,892/14,147/0x0637F7BF/2,113 B 是 Phase 5 诊断期历史值。` | 高 |
| F03 | 106-108, 285-289 | LUT `0x8F0C0000/0x8F0D0000` 标“未登记”；MemDiag `g_blk_kind` 8 KiB @ `0x8F0E0000` | 最终 LUT 两段已登记（`ui_gfx.c:62-68`）；MemDiag 已改为栈上 2 KiB map，不再使用 `0x8F0E0000` | 改为 `LUT work 0x8F0C0000..0x8F0D0000（已注册）；LUT snap 0x8F0D0000..0x8F0E0000（已注册）；MemDiag 不再使用 0x8F0E0000，2 KiB 2-bit map 在栈上（feat_mem_diag.c:90）` | 中 |
| F04 | 402 | “当前地址必须废弃 … 迁移到 `0x8F3F0000`” | 最终没有迁移；保留 `0x8F0C/0D` 并注册，SFX 改从 `0x8F200000` 起分配。照本节做会引入不必要重构 | 改为 `final 未采用 0x8F3F0000 迁移：保留 0x8F0C0000/0x8F0D0000 并在 ui_gfx.c:62-68 注册；SFX first-fit 从 0x8F200000 起（feat_sfx.c:204），避免池头碰撞。` | 高 |
| F05 | 521-538 | “现状：g_blk_kind = 8,192 B @ 0x8F0E0000，每次扫描全量重写” | 已被 Phase 6 修复；仍写成现状会误导 | 改为 `【已修复 1d6a67e】g_blk_kind 不再放 0x8F0E0000；feat_mem_diag_scan() 在栈上使用 uint8_t blk_kind[2048]（2-bit/块），并跳过 live SFX 范围（feat_mem_diag.c:87-155）。` | 中 |
| F06 | 696-725 | 引用 `mod_luminol_menu.c:342-346`，要求 `repaint()` 后再 `set_suspended(0)` | 行号和顺序都过期。最终是 `:379-385`：`set_suspended(0)` → `ui_wait_release` → `ui_sleep_ticks(30)` → return；这是 page/present hook 架构的要求 | 改为 `final（mod_luminol_menu.c:379-385）为 set_suspended(0) → ui_wait_release → ui_sleep_ticks(30) → return；该顺序只适用于 page-compositor/present hook。eglSwap 时代的“repaint → 1 帧 → un-suspend”不再适用。` | 中 |
| F07 | 798-824, 855-873 | “三处 BL、唯一有效挂点 0x07290378”“blend 写了又被 DMP 覆盖” | Phase 5 eglSwap 时代的结论；Phase 6 已改为 page-compositor/present hook，eglSwap pass-through | 在两节开头加 `【历史·Phase 5】`，并追加 `Phase 6 final 使用 page-compositor/present hook；eglSwap 三站点仅保留 patch，blend 已移走（feat_menu_bg.c:913-924, 991-1091）。不要按本节调 eglSwap blend。` | 中 |
| F08 | 933-940 | Phase 5 测试硬编码 `0x8637D444`/`0x8637D44A`（`:389-390`） | 已修复；Phase 5 现在用 `nm_symbols()`（`:222-230`），读取在 `:497-499` | 改为 `【已修复】tools/luminol_phase5_qemu_test.py:222-230 nm_symbols()；:497-499 读 g_swap_hits/g_bg_enabled，不再硬编码 0x8637D444/0x8637D44A。` | 中 |
| F09 | 994-1001, 1144-1184 | 要求 `tools/precommit_luminol.sh` + grep 门禁 | 该脚本不存在；grep 门禁未实现。文档读起来像已有提交门禁 | 在 §6.6 标题下加 `【未落地】tools/precommit_luminol.sh 不存在；5 步脚本与 CI 门禁尚未接入。临时门禁：grep -nE "0x86(37/38/39/3[AB])[0-9A-Fa-f]{4}" tools/luminol_*_test.py（应无输出）。` | 高 |
| F10 | 1091-1113 | 说 Phase 5 只在文件不存在时 copy，建议无条件 copy | 建议正确，但截至 `1d6a67e` 仍未修：`luminol_phase5_qemu_test.py:246-249`、`luminol_phase6_lut_qemu_test.py:613-616` 仍是条件复制 | 加 `【仍未修复】phase5:246-249 / phase6:613-616 仍是 if not exists: copy；canonical 3/3 是手动删除目录后的结果。修法：shutil.copyfile(SRC,DST); assert DST.startswith("/tmp/"); assert DST != SRC。` | 高 |
| F11 | 1199, 1417 | “R2 当前会在 wallpaper 可见性断言处失败”；“干净 mean≈26.7” | 实际 Phase 5 canonical 3/3 PASS，`p5_8d` mean 61.68/61.70/64.19；mean 26.7 是无壁纸官方菜单的基线 | 第 1199 行改为 `Phase 5 canonical 3/3 PASS；p5_8d mean 61.68/61.70/64.19，p5_9 壁纸可见，Live View (22,25,30)，无系统错误`；第 1417 行改为 `带壁纸 clean mean≈61.7–64.2；无壁纸官方菜单≈26.7；错误对话框≈5.0` | 高 |
| F12 | 1274-1289 | 检查清单第 3 项要求 `lmn_scratch_registry_ok()==0`；第 9 项要求 R1–R12 全绿 | 当前没有 `lmn_scratch_registry_ok()` 函数（只有 `lmn_regions`/`lmn_region_overlaps`）；R8/R9/R11/R12 未在 `tools/` 实现 | 第 3 项改为 `lmn_regions() 表无重叠（当前无 registry_ok()；需新增或宿主侧断言）`；第 9 项改为 `R1–R7 全绿；R8/R9/R11/R12 截至 1d6a67e 尚未实现，需补测` | 中 |
| F13 | 321-322 | hook 恢复表只列 `0x07290378/0x07299282/0x072994D4` 与 `0x068A35A6` | 最终新增 `0x072895F8/0x0728962E/0x0728A3B8` 三个站点，同样没有 restore；表不完整 | 在表中增加三行：`0x072895F8/0x0728962E`（page compose，原 `f7ff fd6e`/`f7ff fd53`）、`0x0728A3B8`（present，原 `f005 ffd7`），恢复状态标 `⚠️ 无 restore`；`0x068243C0/0x066AE770` 由 `feat_lut_apply(...,0)` 恢复 | 中 |
| F14 | 1142 | “`0x9000` 与 `0xD000` … 两者都是合法 T4 形式” | 技术错误：`0x9000` 是 `B.W` T4 的第二半字基值；`0xD000` 是 `BL` T1 的第二半字基值。它们对应不同指令类，不能混用 | 改为 `0x9000 = B.W T4；0xD000 = BL T1。两者不是同一指令类的两种写法；测试计算器必须与站点原指令类型一致：0x068243C0 用 B.W/0x9000，0x072895F8/0x0728962E/0x0728A3B8/0x07290378 等 BL 站点用 BL/0xD000。` | 高 |
| F15 | 49 | “WIN0：`0x06371000..0x063B0000`（模块加载窗，240 KiB）” | 算术错误：该区间是 252 KiB（`0x3F000`）；240 KiB 是模块基址 `0x06374000..0x063B0000`（`0x3C000`）。两个口径混用会误导窗口预算 | 改为 `WIN0：0x06371000..0x063B0000（252 KiB）；模块链接窗 0x06374000..0x063B0000（240 KiB，LENGTH=0x3C000）；安全上限 0x06380000` | 中 |

### 2.7 `notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`

| # | 行 | 现有表述（摘要） | 问题/风险 | 建议替换（可直接粘贴） | 级别 |
|---|---|---|---|---|---|
| G01 | 64-69 | `mod_luminol_menu.elf 45,152 B`、`mod_luminol_menu.bin 32,892 B`、`LUMINOL.BIN 32,956 B` | 最终产物是 ELF 47,424 B、payload 34,152 B、`LUMINOL.BIN` 34,216 B | 改为 `mod_luminol_menu.elf 47,424 B；mod_luminol_menu.bin 34,152 B；LUMINOL.BIN 34,216 B = 64 B 头 + 34,152 B payload（BSS 7,307 B）` | 低 |

---

## 3. 交叉文档矛盾（不是单文件笔误）

| # | 矛盾 | 证据 | 建议 | 状态 |
|---|---|---|---|---|
| X01 | `PHASE6_HANDOFF.md:19` 说 `eep_ow` ✅，`DEV_HARNESS:319` 说 Phase 4/5/6 测试都没设 `FLASH_ALLOW_WRITE`，只验证 RAM 影子 | 两份文档直接冲突；测试脚本 grep 无 `FLASH_ALLOW_WRITE` | 统一写成“RAM 影子已验证；NAND 落盘待 `PVC03V_FLASH_ALLOW_WRITE=1` 实验” | 已修复 |
| X02 | `PHASE6_HANDOFF.md:14/122` 说 3/3 fresh-flash，`DEV_HARNESS:461-465` 说 Phase 5/6 仍是条件复制 | 代码 `luminol_phase5_qemu_test.py:246-249`、`luminol_phase6_lut_qemu_test.py:613-616` | 要么改成无条件复制并断言 `/tmp`，要么把“fresh”改成“手动清理后 3/3” | 保留待修（代码） |
| X03 | `PHASE6_HANDOFF.md:78` 说 pre-DMP blend，`feat_menu_bg.c:1053-1059` 说 pre-composition disabled | 执行路径以代码为准：`orig()` 后 `vgFinish()` 再 blend | 文档改为“post-composite after vgFinish”，不要再叫 pre-DMP | 已修复 |
| X04 | `PLAYBOOK:157` 与 `PLAYBOOK:1405` 的 `__bss_end`/余量不同 | 0x0637F7BF/2,113 B vs 0x0637E1F3/7,693 B | 保留最终值，历史值加“历史”标签 | 已修复 |
| X05 | `HANDOFF:27/41`、`INDEX:24` 的 3,640 B 与 `README:57`、`HANDOFF:46` 的 34,216 B 并存 | 真机安装版 vs 仓库 HEAD 未区分 | 所有“当前”必须注明是“真机安装版”还是“仓库 HEAD” | 已修复 |

---

## 4. 复现命令（本次审计实际使用）

```bash
cd /work
git log --oneline --stat e2eb0d9..1d6a67e
arm-none-eabi-size output/luminol/mod_luminol_menu.elf
arm-none-eabi-nm -n output/luminol/mod_luminol_menu.elf | grep -E '__bss_start|__bss_end|g_slot_snap_valid'
python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN
sha256sum qemu/pvc03v.c
grep -n 'getenv("PVC03V_' qemu/pvc03v.c | wc -l
grep -n 'FLASH_ALLOW_WRITE' tools/luminol_phase5_qemu_test.py tools/luminol_phase6_lut_qemu_test.py
grep -n 'if not os.path.exists' tools/luminol_phase5_qemu_test.py tools/luminol_phase6_lut_qemu_test.py
```

本次复核到的硬事实：

- `LUMINOL.BIN` 34,216 B；payload 34,152 B；BSS 7,307 B；`__bss_end=0x0637E1F3`；CRC32 `0x03f3209e`。
- `.text+.data` 范围 `0x06374000..0x0637C568`；`.bss` 范围 `0x0637C568..0x0637E1F3`。
- `qemu/pvc03v.c` SHA-256 `c5854abeae54896eb34ccda294bd34e2509f73aca0cea02e27db98395559a921`，与 `PHASE6_HANDOFF.md:27` 一致。
- `PVC03V_*` 环境变量唯一名 58 个，与 `DEV_HARNESS:296` 的“58 个”一致。
- 三个 Luminol 测试脚本均未设置 `PVC03V_FLASH_ALLOW_WRITE`。

---

## 5. 审计边界

- 未审计 `notes/QEMU_PHASE5_READONLY.md`（未跟踪、只读调研记录）、`notes/PROGRAM_RAM_IMAGE_DELTA.md`、`notes/VERIFIED_FACTS.md`、`src/` 下的模块文档。
- 未对 `official_firmware/`、`output/decrypted/` 做任何写入。
- 本审计原始版本只报告；2026-11-29 按用户指示修复了高风险项，状态见 §6。修复建议中的代码片段是“建议”，不是已落地代码。
- 标记【待验证】的项不要当成结论；尤其是 NAND 落盘、真机 24 MP 时序、DMP 实际 drain 时序。
- 原审计曾把 `notes/INDEX.md:106` 的 `0x06371000..0x063AFFFF (252 KiB)` 误判为区间/长度不符；复核后该区间确为 252 KiB（`0x3F000`），该项已从发现表移除，**C04 编号留空**，不计入 37 条。

---

## 6. 修复状态（2026-11-29）

> 原始发现保留在上表；本节只记录处置结果。行号仍为审计时版本。

### 6.1 高风险项（13 条）

| ID | 状态 | 实际修改 / 说明 |
|---|---|---|
| A02 | **已修复** | `HANDOFF.md:27,41` 区分“真机当前安装 Phase 4 3,640 B”与“仓库 HEAD Phase 6 34,216 B”；标题/状态日期同步到 2026-11-29 |
| B03 | **已修复** | `luminol/README.md:21` 改为“基址 0x06374000；到红线 0x06380000 仅 48 KiB，余量 7,693 B” |
| C01 | **已修复** | `notes/INDEX.md:24` 明确真机 Phase 4 3,640 B / 仓库 HEAD Phase 6 34,216 B |
| D01 | **已修复** | `notes/LUMINOL_PHASE6_HANDOFF.md:19` 注明 QEMU 未开 `FLASH_ALLOW_WRITE`，仅验证 RAM 影子/CRC/哨兵；NAND 落盘需真机 |
| D04 | **已修复** | 同文件 `:78` 改为实际 post-composite 路径：`orig()` → `vgFinish()` → blend；pre-composite 已禁用；eglSwap pass-through |
| E01 | **已修复** | `notes/LUMINOL_PHASE6_LUT_PLAN.md:47` 改为 `g_lut_work` 固定 PA `0x8F0C0000`，不占 `.bss` |
| E02 | **已修复** | 同文件 `:50` 删除“58 KiB / 240 KiB 极其充裕”，改为 34,152 B / 7,307 B / 余量 7,693 B |
| F02 | **已修复** | `PLAYBOOK` §1.1/§2.1 的 `.text+.data`、`.bss`、`__bss_end`、余量统一为 34,152 B / 7,307 B / 0x0637E1F3 / 7,693 B |
| F04 | **已修复** | `PLAYBOOK` §3.1 增加“final 未采用 0x8F3F0000 迁移；保留 0x8F0C/0D 并注册，SFX 从 0x8F200000 起” |
| F09 | **已修复** | `PLAYBOOK` §6.6/R7/§9/Q29 改为现有 `make doctor`（`tools/luminol_test_doctor.py`），删除 `tools/precommit_luminol.sh` 失效引用 |
| F10 | **保留待修（代码）** | phase5:246-249 / phase6:613-616 仍是条件复制；本次只在 `PHASE6_HANDOFF` §5.4 标注“fresh 需手动清理 /tmp/p5_verify”，未改测试代码 |
| F11 | **已修复** | `PLAYBOOK` R2 改为 canonical 3/3 PASS；§12/Q17 的 mean 基线改为 61.7–64.2（带壁纸）/26.7（无壁纸）/5.0（错误） |
| F14 | **已修复** | `PLAYBOOK` §6.5 与 T16 改为 `0x9000=B.W T4`、`0xD000=BL T1`，不可混用 |

### 6.2 其他已修复项（中/低风险，附带修正）

- A01（标题/状态日期）、A03（22 s + p5_8d poll + fresh 条件复制说明）、A04（Phase 5 eglSwap 历史标注）。
- B01（`feat_menu_bg` page/present hook）、B02（Phase 5+6 / Phase 6 测试命令 / SD 注释）。
- C02（README Phase 5/6）、C03（34,216/34,152/BSS 7,307）、C05（Phase 7+）。
- D02（JPEG 静态状态推高 BSS）、D03（LUT scratch 注册/官方池说明）、D05（22 s/fresh 说明）、D06（body_ver 0x0200..0x0290）。
- E03（快照在 PA 0x8F0D0000）、E04（“零冲突”改为“相对 Lumix_Tool 冲突已解除，仍是官方池别名”）。
- F01（手册基线改为 1d6a67e）、F03（LUT 已登记/MemDiag 栈上 map）、F05（§3.5 标记已修复）、F06（Save & Exit 实际顺序）、F07（§5.1/§5.4 标历史 + final 说明）、F08（§6.1 标已修复）、F12（§9 改 `make doctor`，R8/R9/R11/R12 标未实现）、F15（WIN0 252 KiB / 模块窗 240 KiB）。
- G01（ELF 47,424 B / payload 34,152 B / LUMINOL.BIN 34,216 B）。

### 6.3 仍保留待修

| ID | 状态 | 原因 / 建议 |
|---|---|---|
| F10 | **保留待修（代码）** | 测试脚本条件复制未改；本次只做文档标注，避免与基础设施线的测试改动冲突 |
| F13 | **保留待修** | `PLAYBOOK` §2.4 hook 恢复表仍只列旧 eglSwap 站点；建议补 `0x072895F8/0x0728962E/0x0728A3B8` 与 `0x068243C0/0x066AE770` 的 restore 状态 |

> 未修项不会影响本次高风险修复；F10 需要测试代码改动，按用户约束不在本轮处理。

### 6.4 与基础设施线改动的关系

- 本次只编辑文档；**未修改**根 `README.md`、`luminol/Makefile`、`luminol/mod/Makefile`、`tools/README.md`、`tools/luminol_phase5_qemu_test.py`、`tools/luminol_phase6_lut_qemu_test.py`、`tools/luminol_menu_qemu_test.py`。
- `notes/INDEX.md` 中基础设施线新增的 `LUMINOL_DEV_INFRA_AUDIT.md` / `LUMINOL_LESSONS_LEARNED.md` / `DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` / `LUMINOL_DOCS_AUDIT_2026-11-29.md` 索引行已保留，只改了本审计涉及的旧状态行。
- 未触碰 `notes/QEMU_PHASE5_READONLY.md`、`opencode.json`、`official_firmware/`、`output/decrypted/`。
- 未 commit、未 push。
