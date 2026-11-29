# Luminol Phase 6：机内实时 3D LUT 直出（LUT Direct）实施计划

> **文档状态:历史**。Phase 6 3D LUT Direct 的设计与验收记录,**已完成**;LUT 算法/hook 地址仍有效,`LUMINOL.BIN` 大小等数字已过期,以 [`HANDOFF.md`](../HANDOFF.md) 为准。

> **创建日期**：2026-11-28  
> **适用基线**：`main @ e2eb0d9`（Luminol Phase 5 四大功能全通，23,116 B `LUMINOL.BIN`，加载基址 `0x06374000`）  
> **交付方式**：纯 SD 卡热加载 `LUMINOL.BIN`（**零 NAND 重刷、零改官方固件、零改 `qemu/pvc03v.c`**；完全保留 `Q.MENU` 安全跳过与拔卡秒回原厂）  
> **参考实现**：`playground/Lumix_Tool/{payloads/lut/cdu_lut_fast.c, payloads/lut/cdu_lut_lossless.c, app/python/s5focus.py, app/src/tools/lut/vltConverter.mjs, app/src/tools/lut/LutDirect.jsx}`

---

## 1. 功能定位与能力边界（实机与固件已核验）

1. **适用范围**：**照片直出（JPEG / RAW+JPEG）**。
   - 拍摄时实时在硬件 JPEG 编码器（`CDU`）入口将相机当前激活的 **V-Log 查看助手 3D LUT** 烘焙进成片 JPEG 与机内缩略图；**RAW（`.RW2`）完全保留原始 V-Log 数据**，实现「LUT 成片直出 + V-Log RAW 无损备份」双得。
   - **实时取景所见即所得（WYSIWYG）**：取景/EVF 继续复用松下原厂硬件 AVIO 60fps V-Log View Assist 实时预览，按下快门即按同一份 LUT 烘焙直出。
   - **视频边界说明**：视频编码管线（`postboot3`）无硬件 3D LUT 阶段，4K30/60 无法用单核 CPU 软算 3D LUT，因此视频仍使用原厂硬件 View Assist 监看预览，不拦截视频编码流。
2. **相对 `Lumix_Tool` 的鲁米诺原生增强**：
   - **彻底消除 3 处内存冲突**（见 §2.1），零外置 USB/电脑/手机依赖，开机自动加载、关机拔卡即恢复。
   - **同时支持两种 LUT 来源**：
     - **方式 A（推荐默认，零风险）**：直接使用相机原厂「V-Log 查看助手 → 读取 LUT 文件」导入的 `.VLT`（`Vlog_709` / `Set1`–`Set4`），或原厂自带 `Vlog_709`。
     - **方式 B（板载 SD `.CUBE`/`.VLT` 直导 + 内置预设）**：在 Luminol 控制中心内直接从 SD 卡 `\LUMINOL\LUT\` 解析标准 Adobe `.cube`（9³/17³/33³）或 `.vlt`（9³/17³），板载三线性重采样并打包为原生 2,920 B `0x0001BEEF` 写入机内槽位 `Set1`–`Set4`，并内置 `CINEWARM`（电影暖青橙）与 `BW_HC`（高反差黑白）两套即时测试预设（开机未放文件也能立即体验）。

---

## 2. 固件地址核验与零冲突内存架构

### 2.1 固件锚点核验结果（已逐字节对照 `output/decrypted/program.bin` 与 `eep_ow_a.bin`）

| 符号 / 位置 | 地址（VA） | `program.bin` / `eep_ow_a.bin` 实测原厂值 | 作用与安全边界 |
|---|---:|---|---|
| **CDU JPEG 编码入口** | `0x068243C0` | `2de9 f043` (`stmdb sp!, {r4-r9, lr}`) | 单条 4 B Thumb-2 `B.W` 跳转至 `feat_lut_trampoline`（距 `0x06374000` 约 4.7 MiB < 16 MiB） |
| **CDU 入口锚点 +4** | `0x068243C4` | `0446 0068` (`mov r4, r0; ldr r0, [r0, #0]`) | 强校验锚点；蹦床回跳点（`0x068243C5` Thumb） |
| **回放防二次叠加锚点** | `0x066AE76E` | `0842` (`tst r0, r1`) | 强校验锚点 |
| **回放防二次叠加补丁** | `0x066AE770` | `13d0` (`beq.n 0x066ae79a`) → `13e0` (`b.n`) | 可选（默认开启），防止回放预览已烘焙 JPEG 时再次叠加 View Assist LUT |
| **硬件 9³ 八分体索引表** | `0x06E39EB4` | `0000 0000 0100 0000 ...`（1,458 × `u16`） | 松下 `0x0001BEEF` 8 子表打包/解包官方映射（直接复用 ROM 表，省 3 KB 体积） |
| **uITRON 协作让出** | `0x066C23E9` | `dly_tsk(ticks)`（Thumb） | 全分辨率 24MP 处理时每 64/32 行让出 4 tick，避免取景掉帧与看门狗触发 |
| **View Assist 运行态** | `0x08BDC310` / `0x08BDC330` | `va_mon`（`1`=监看开） / `va_id`（`0..4`） | 实时读取相机当前 View Assist 开关与所选 LUT 槽位号 |
| **5 个机内 LUT 槽指针** | `0x08A9D47C[0..4]` | ROM 初值 `0x070BDE34` → `0x062B6000 + i*0xC00` | `Slot 0=Vlog_709`（默认保护只读），`Slot 1..4=Set1..Set4` |
| **LUT 槽位 `eep_ow` 哨兵** | `+0xBFE`（每槽 `0xC00` 末 2 B） | `0xdbdb` / `0x717f` / `0x76fc` / `0x484f` / `0xd184` | **严禁触碰**！每个 `0x0001BEEF` LUT 严格只写前 `2,920 B`（`+0x000..+0xB67 < 0xBFE`） |

### 2.2 彻底解决 `Lumix_Tool` 与 Luminol 的 3 处地址冲突

`Lumix_Tool` 的独立汇编载荷原本硬编码占用 `0x06370000`、`0x06371000` 和 `0x8F300000`，三处全部与 Luminol 冲突；集成至 Luminol 后**相对 `Lumix_Tool` 的硬编码冲突已解除**。注意：`0x0F0C0000/0x0F0D0000` 仍是官方 8 MiB 池的别名，不是独立安全区；靠 `ui_gfx.c:62-68` 注册表与 SFX 分配器避让来保证不冲突。

| 区域 | `Lumix_Tool` 原占用（冲突） | **Luminol `feat_lut.c` 方案（相对 Lumix_Tool 零冲突；池内别名已注册）** |
|---|---|---|
| Hook 与插值引擎代码 | `0x06370000`（撞 `LUMINOL_STATE_BASE`） | 直接编入 `LUMINOL.BIN`（`0x06374000+`），通过 4 B `B.W` 进入 |
| 预烘焙 LUT 缓存表（10.4 KiB / 2.9 KiB） | `0x06371000`（撞 NAND Resource L=4） | final：`g_lut_work` 固定于 PA `0x8F0C0000`（WIN1 别名，属官方 8 MiB 池；已在 `ui_gfx.c` 注册），`g_slot_snap` 在 `0x8F0D0000`；不占 `.bss` |
| 运行日志 / 诊断计数 | `0x8F300000`（撞 `luminol_diag_t`） | 存于 `feat_lut.c` `.bss`（`g_lut_diag`），同步镜像至 `0x8F300100`（4 KiB 诊断页内高半区） |

> 体积评估（final `1d6a67e`）：Luminol 全模块 `.text+.data` **34,152 B** + BSS **7,307 B**；`__bss_end = 0x0637E1F3`，距 `0x06380000` 仅 **7,693 B**。早期“约 58 KiB / 240 KiB、空间极其充裕”是计划期估算，已废弃；不要把 LUT 大表放回 `.bss`。

---

## 3. 核心算法与模块设计（`luminol/mod/feat_lut.c/.h`）

### 3.1 CDU Hook 与双引擎 + 黑白极速路径

1. **裸蹦床（`feat_lut_trampoline`）**：
   - `push {r0, r1, r2, r3, ip, lr}` → `mov r1, lr` → `bl feat_lut_cdu_hook` → `pop {r0, r1, r2, r3, ip, lr}` → 重放被覆盖的 `stmdb sp!, {r4-r9, lr}` → 跳转 `0x068243C5`（通过 `ldr pc, [pc, #0]` 或精确 `b.w 0x068243C4`）。
   - 安装/卸载均经 `ctx->patch_u16` 做 4 核 ARMv7 D-Cache clean + I-Cache/BP invalidate；卸载即恢复 `0x068243C0 = 2de9 f043` 与 `0x066AE770 = 13d0`。
2. **严格过滤条件（杜绝误伤非照片帧）**：
   - 跳过回放/解码路径：`out_jpeg == 0x10000000`（若 `w >= 3000` 则重置缩略图去重地址 `g_last_thumb_y = 0`）。
   - 仅处理 NV16 照片帧：`ch == 0 && packed == 0 && sampling == 1 && y_addr >= 0x10000000 && uv_addr >= 0x10000000`。
   - 检查运行开关与原厂监看状态：`g_lut_enabled && va_mon == 1 && va_id < 5 && lut_ptr != 0 && *(uint32_t*)(lut_ptr|0x80000000) == 0x0001BEEF`。
   - 缩略图去重：当 `w <= 320` 且 `y_addr == g_last_thumb_y` 时直接跳过，避免同帧二次烘焙。
3. **三大处理引擎（完全对齐 `Lumix_Tool v3.6b` 实机优化）**：
   - **Fast 极速引擎（默认）**：`__attribute__((noinline))` 独立栈帧将 `0x0001BEEF` 解包并预烘焙为 `9×9×33` Direct YUV→YUV 查表（`10,692 B` 存入 L1-cached `g_lut_work`）；按 `(lut_ptr, lut_crc32, mode)` 缓存，连续拍摄/缩略图无需重复烘焙。像素循环采用无分支 2-swap 四面体插值 + 邻域亮度差分近似 + 4 路展开 `DCCIMVAC`/`DCCMVAC` + `PLD` 预取，当 `w >= 2400` 时每 64 行调用 `dly_tsk(4)` 协作让出。
   - **Lossless 无损引擎**：直接解包 729 项 `9³` RGB 查表（`2,916 B`），每像素精确 YUV→RGB→无分支 3-swap 四面体+SWAR→YUV，当 `w >= 1200` 时每 32 行让出 `dly_tsk(4)`，色彩与原厂 AVIO 监看逐点一致。
   - **自动黑白极速通道**：解包时若检测到全部 729 项 `R == G == B`，自动折叠为 256 字节 1D 亮度表 + UV 整行清零（`~0.2 s` 完成 24MP）。
4. **D-Cache 一致性保障**：
   - 每次处理前按 8 行条带执行 `MCR p15, 0, r, c7, c14, 1`（Clean+Invalidate）+ `DSB SY`，写回后每行 `MCR p15, 0, r, c7, c10, 1`（Clean to PoC）+ `DSB SY`，确保硬件 JPEG DMA 编码器读到 100% 烘焙后的像素。

### 3.2 板载 SD 卡 `.CUBE` / `.VLT` 解析与槽位写入

- **SD 目录约定**（自动兼容 `a:\` / `b:\` 卡槽回退）：
  - `a:\LUMINOL\LUT\SET1.CUBE`（及 `.CUB` / `.VLT`）~ `SET4.CUBE`
  - 通用回退：`a:\LUMINOL\LUT\CUSTOM.CUBE` / `CUSTOM.CUB` / `CUSTOM.VLT`
- **零浮点库纯整型解析器**：
  - 流式读取文本文件（4 KiB BSS 行缓冲，支持 9³ / 17³ / 33³ `.cube` 浮点 `0.000000`–`1.000000` 与 9³ / 17³ `.vlt` 12-bit 整型 `0`–`4095`，跳过 `#` 注释与 `TITLE`/`DOMAIN_*`）。
  - 仅在采样网格点（`9×9×9` 所需索引或 17³/33³ 流式三线性插值）计算 6-bit 输出 `(g6<<12)|(b6<<6)|r6`，利用 ROM `0x06E39EB4` 映射表直接打包成 2,920 字节 `0x0001BEEF` 二进制。
  - **内存占用优化**：对于 33³ `.cube`（35,937 条 ≈ 1.1 MB 文本），流式逐条解析仅将 33³ 压缩为 `35,937 × 3 B = 107 KiB` 暂存于 `0x0F660000`（仅加载瞬间临时借用、绝不触碰栈/诊断/壁纸/音效），解析完毕立即三线性重采样至 2,920 B `0x0001BEEF`！
- **槽位安全写入与内置预设**：
  - 默认允许写入 **`Set1`–`Set4`（Slot 1..4）**，保护原厂 `Slot 0 (Vlog_709)` 不被误覆写；写前校验指针范围 `0x062B6000..0x062B9C00` 并校验 `+0xBFE` 哨兵字节完好，严格只写 2,920 B（`+0x000..+0xB67`）+ `ctx->cache_flush`。
  - 首次改写任意槽位前快照到 PA `0x8F0D0000`（4×2,920 B，已注册），不占 `.bss`。
  - 内置 `CINEWARM`（暖调电影青橙）与 `BW_HC`（高反差黑白）两个预设（与 `Lumix_Tool` 同款算法），无需外置文件即可现场一键写入 `Set1`–`Set4` 体验。

---

## 4. `eep_ow` 配置扩展与控制中心 UI 设计

### 4.1 `luminol_cfg.h` 向后兼容扩展（严格保持 64 B v1 `LMCF`）

从 `reserved[32]`（`+0x20..+0x3F`）划出 3 字节，旧配置升级自动零初始化：

```c
/* Phase 6: Real-Time 3D LUT Direct Output (+0x20..+0x22) */
uint8_t  lut_enable;        /* +0x20: 0 = OFF, 1 = ON (hook 0x068243C0) */
uint8_t  lut_mode;          /* +0x21: 0 = Fast 9x9x33 YUV, 1 = Lossless 9^3 RGB */
uint8_t  lut_playback_fix;  /* +0x22: 0 = Playback Fix ON (default), 1 = OFF */
uint8_t  reserved[29];      /* +0x23..+0x3F */
```

> 设计细节：`lut_playback_fix == 0` 表示开启回放防二次叠加，确保从旧版本升级（该字节默认 0）的用户开启 LUT 直出后自动享受防二次叠加保护，无需额外手动设置。

### 4.2 Control Center 主菜单与 LUT 子页布局

- **主页面（`mod_luminol_menu.c`）**：`MENU_ITEM_COUNT` 由 7 扩为 **8**（行距 55 px，行高 46 px，`y=122..553`，留足底部状态栏间距）：
  - Row 0：`Focus Beep Mute`（保持位置不变，100% 兼容既有回归脚本）
  - Row 1：`菜单背景美化 / Menu Wallpaper`
  - Row 2：`提示音自定义 / Custom SFX`
  - Row 3：`拍摄规格解锁 / Spec Unlocker`
  - Row 4：**`LUT 直出 / 3D LUT Direct`**（徽章显示 `[FAST ON >]` / `[LOSSLESS >]` / `[OFF >]`）
  - Row 5：`内存诊断 / Memory Diagnostics`
  - Row 6：`Persistence Backend`
  - Row 7：`Save to eep_ow & Exit`（仍为末行，从 Row 0 按 `UP` 一次直达，100% 兼容 `luminol_menu_qemu_test.py`）
- **LUT 直出子页（`feat_lut_ui`）**：
  - **顶部信息卡片**：实时显示 `V-Log View Assist: ON/OFF`、`Active Slot: Vlog_709 / Set1..4 (0xBEEF OK / Empty)`、`Anchors: 4/4 OK`、`Baked Shots: N (last WxH)`。
  - **5 行交互项**：
    1. `LUT 直出开关 / Enable LUT Direct`：`[ON / OFF]`（实时热装/热卸 `0x068243C0` 与 `0x066AE770`）
    2. `渲染引擎 / Render Engine`：`[FAST YUV]` / `[LOSSLESS]`（无缝切换，自动清缓存）
    3. `回放防二次叠加 / Playback Fix`：`[ON / OFF]`（实时切换 `0x066AE770` `13d0/13e0`）
    4. `导入目标槽位 / Target LUT Slot`：`[SET1]`..`[SET4]`（左/右切槽位，显示该槽是否已有 `0xBEEF`）
    5. `写入 LUT 到目标槽位 / Load LUT to Slot`（左/右切换来源：`[SD FILE]` / `[CINEWARM]` / `[BW_HC]` / `[RESTORE]`，按 `SET` 立即执行并回显结果）

---

## 5. 分阶段实施与验证门禁

| 阶段 | 内容 | 验收门禁 |
|---|---|---|
| **Stage 1：核心引擎 + Hook + 配置** | 新增 `feat_lut.h/.c`，扩展 `luminol_cfg.h`（64 B `_Static_assert`），接入 `Makefile` 与 `mod_luminol_menu.c`（8 行 Hub + LUT 子页） | `-Wall -Wextra -Werror` 零警告；`LUMINOL.BIN` 位于 `0x06374000`；`0x068243C0` `B.W` 编码距离与蹦床反汇编人工复核 |
| **Stage 2：板载 `.CUBE`/`.VLT` 解析与预设** | 实现固定点 `.cube`/`.vlt` 解析、三线性重采样、`0x06E39EB4` `0x0001BEEF` 打包与内置 `CINEWARM`/`BW_HC` 预设 | 使用真实 `playground/Lumix_Tool/luts/CINEWARM.cube` 与 `BW_HC.cube` 在 QEMU 中生成 2,920 B `0x0001BEEF`，与 `vltConverter.mjs` 参考结果逐项误差 ≤ 1/63，且 `+0xBFE` 哨兵 0 改动 |
| **Stage 3：QEMU Cortex-A7 指令级实跑验证** | 新增 `tools/luminol_phase6_lut_qemu_test.py`：在 QEMU ARMv7 上实际调用被 Hook 的 `0x068243C0(fake_cdu_desc)` 处理合成 NV16 色卡图像 | 验证 Fast（`CINEWARM`）、Lossless（`CINEWARM`）、黑白自动极速通道（`BW_HC`，UV 全 0）、`va_mon==0` 跳过、`out_jpeg==0x10000000` 跳过、缩略图去重、`0x066AE770` 切换与还原、UI 截图目检与 `eep_ow` 持久化 |
| **Stage 4：全量回归与文档收尾** | 跑通 `luminol_phase6_lut_qemu_test.py`、`luminol_phase5_qemu_test.py`、`luminol_menu_qemu_test.py`、45s `s5_qemu_run.py`、`PVC03V_OSD_SELFTEST=1` Plane A 逐字节比对 | 全部 PASS；更新 `HANDOFF.md`、`luminol/README.md`、`notes/LUMINOL_PHASE6_LUT_PLAN.md`、`notes/INDEX.md`；本地 commit（不 `git push`） |

---

## 6. 风险与防护边界

- **严禁触碰**：`official_firmware/`、`output/decrypted/`、`qemu/pvc03v.c`（保持与 `tools_re/` 逐字节一致）；绝不刷写 NAND。
- **严禁破坏 `eep_ow` 哨兵**：写 LUT 槽位严格限制为 `2,920 B`（`+0x000..+0xB67`），绝不碰 `+0xBFE` 槽尾哨兵及 `0x062BA1FE == 0xDF19`。
- **真机使用提示**：
  - 首次上真机建议先用 `CINEWARM` 或官方 `.VLT` + `RAW+FINE` 模式试拍 1 张，核对成片 JPEG 色彩、回放显示正常且 `.RW2` 无损后再投入日常拍摄。
  - 若需随时回到 100% 原厂拍摄链路：在 LUT 子页将开关置 `OFF`（立即恢复 `0x068243C0` 与 `0x066AE770` 原指令），或开机按住 `Q.MENU` 跳过加载。

---

## 7. 最终验收结果（2026-11-29）

**Stage 1–4 全部完成。**

| Stage | 结果 |
|---|---|
| Stage 1：核心引擎 + Hook + 配置 | ✅ 零警告；B.W/trampoline 反汇编与 QEMU 实跑均通过 |
| Stage 2：板载 `.CUBE`/`.VLT` + 预设 | ✅ CINEWARM / BW_HC 生成 2,920 B `0x0001BEEF` 与独立 oracle 逐字节一致 |
| Stage 3：QEMU Cortex-A7 指令级验证 | ✅ `PHASE6_LUT_TEST_PASS`；Fast/Lossless/BW 像素精确；skip/playback/slot 哨兵/eep 全通过 |
| Stage 4：全量回归与文档 | ✅ Phase 5 3/3 PASS、menu PASS、45 s UI PASS、OSD Plane A 逐字节一致、`pvc03v.c` 双份一致 |

最终构建：

- `output/luminol/LUMINOL.BIN` = **34,216 B**
- payload **34,152 B** + BSS **7,307 B**
- 加载 `0x06374000`，`__bss_end = 0x0637E1F3`
- CRC32 **`0x03f3209e`**
- 零警告

Phase 5 最终 3 次 fresh-flash canonical：`p5_8d` mean 61.68 / 61.70 / 64.19，`(820,24)=(20,28,70)`、`(60,355)=(19,15,34)`；`p5_9` 壁纸可见；Live View `(22,25,30)`；无系统错误。

集成期额外修复（详见 `LUMINOL_PHASE6_HANDOFF.md` §3）：

- 模块 BSS 越过 `0x06380000`；
- JPEG 解码器静态状态推高 `.bss`（改为栈上解码）；
- 2.4 MiB cache clean 长循环饥饿；
- MemDiag 读取 live SFX/DMA 缓冲；
- 壁纸 CPU blend 与 DMP framebuffer 所有权冲突（改为 page-compositor/present 合成：`orig()` + `vgFinish()` 后 blend，pre-composite 分支已禁用，eglSwap pass-through）；
- QEMU media-timeout 假错误（`drive==0xFF` + staging magic 双门控 guard）。

真机仍未实测；首次上机建议 `RAW+FINE` + 单张试拍，确认 JPEG 色彩、回放与 `.RW2` 无损。
