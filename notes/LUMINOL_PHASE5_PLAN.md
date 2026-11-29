# Luminol Phase 5 功能扩展实施计划与进度记录

> **文档状态:历史**。Phase 5 的计划与进度记录,**已完成**。壁纸 hook 方案已被 Phase 6 的 page-compositor + `vgFinish()` 后混合取代;数字以 [`HANDOFF.md`](../HANDOFF.md) 为准,内存规则以 [`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md) 为准。

> **创建日期**：2026-11-28  
> **适用基线**：`main @ 1eba971`（Luminol `Ver.2.0` 1,382 B 常驻 Stub + 原厂 FDL 矢量字体 Control Center + 官方 `eep_ow` A/B 持久化）  
> **交付方式**：纯 SD 卡热加载 `LUMINOL.BIN`（**零 NAND 重刷、零改官方固件、零改 `qemu/pvc03v.c`**；仍完全保留 `Q.MENU` 安全跳过与拔卡秒回原厂）  
> **参考实现**：`playground/Lumix_Tool/app/{python/s5focus.py, memory.mjs, src/tools/sounds/catalog.js, src/tools/OpenGate.jsx, src/tools/memory/Memory.jsx}`

---

## 1. 总体架构与内存/持久化预算

### 1.1 模块化源码拆解（`luminol/mod/`）

为避免单文件膨胀并保持 `LUMINOL.BIN` 精简（预计全 4 项功能 + TJpgDec 编译后 `< 32 KiB`，远小于 252 KiB 的 `WIN0` 窗口 `0x06371000..0x063AFFFF`），将 `luminol/mod/` 拆分为清晰模块并更新 `luminol/mod/Makefile`：

| 模块文件 | 职责 |
|---|---|
| `mod_luminol_menu.c` | 模块入口 `luminol_main`、开机自动应用、`eep_ow` 持久化、多页 Control Center 路由 |
| `ui_gfx.c/.h` | DMP `0xRRGGBBAA` 图元、原厂 FDL UTF-8 矢量字体渲染（`0x072A09B7/09F1/09BF`）、按键与电源开关轮询、VFS 卡槽回退辅助 |
| `feat_menu_bg.c/.h` | **功能 1**：SD 卡 `.JPG`/`.BMP` 解码缩放（内嵌精简 TJpgDec）+ 官方菜单帧提交前 Hook + 半透明背景合成 |
| `feat_sfx.c/.h` | **功能 2**：28 项音效表管理（修正为真实 32 B 步长）、SD `.WAV`/`.PCM` 解析与 44.1 kHz 单声道重采样、受保护 `LMXTSLOT` 分配器、真机试听与原厂恢复 |
| `feat_spec_unlock.c/.h` | **功能 3**：13 处 MC801 V2.9 特征锚点校验 + 19 个 RAM 半字热补丁（6K 3:2 片门全开 / 5.9K 16:9 / 全模式不限时录制） |
| `feat_mem_diag.c/.h` | **功能 4**：只读扫描 `0x8F000000..0x8F800000`（8 MiB，1 KiB 粒度）、可视化分布图与统计页、SD 报告导出 |

### 1.2 8 MiB Scratch RAM 统一分区地图（杜绝互相踩踏）

兼容 `Lumix_Tool` 的 `[0x8F000000, 0x8F800000)` 规则，同时严格避开 Luminol 自身常驻区：

| 物理地址范围 | 大小 | 归属与用途 | 保护策略 |
|---|---:|---|---|
| `0x8F000000..0x8F1EFFFF` | 1,984 KiB | **自定义音效池 A**（`LMXTSLOT` + PCM + 2 KiB 静音尾） | 1 KiB 对齐，写前检查 `LMXTSLOT` 冲突 |
| `0x8F1F0000..0x8F1FFFFF` | 64 KiB | **Luminol 安全栈（保留禁写）** | 分配器硬排除，诊断页标注 `Luminol Stack` |
| `0x8F200000..0x8F2FFFFF` | 1,024 KiB | **自定义音效池 B** | 1 KiB 对齐 |
| `0x8F300000..0x8F300FFF` | 4 KiB | **Luminol 诊断槽（保留禁写）** | 分配器硬排除，诊断页标注 `Luminol Diag` |
| `0x8F301000..0x8F3FFFFF` | 1,020 KiB | **自定义音效池 C** | 1 KiB 对齐 |
| `0x8F400000..0x8F65FFFF` | 2,432 KiB | **官方菜单背景图缓冲**（`960×640×4 = 2,400 KiB`） | 仅开启背景美化时占用，诊断页标注 `Menu Wallpaper` |
| `0x8F660000..0x8F7FFFFF` | 1,664 KiB | **自定义音效池 D** | 1 KiB 对齐 |

> 可用自定义音效池总计约 **5.5 MiB**，按单条 3 秒 44.1 kHz s16le 约 261 KiB 计算，可同时安全承载 **20+ 条满时长自定义音效**，且完全不触碰 Luminol 栈、诊断槽和菜单壁纸区。

### 1.3 官方 `eep_ow` 配置向后兼容扩展（`luminol_cfg.h`）

严守 **不改 `sizeof(luminol_cfg_t) == 64`、不改 `LUMINOL_CFG_VER == 1`、不碰哨兵 `0x062BA1FE == 0xDF19`**，直接复用结构体末尾的 43 字节 `reserved[]`（旧真机配置自动零初始化为 OFF，零迁移成本）：

```c
/* 位于 luminol_cfg_t 偏移 +0x15 起（原 reserved[43]） */
uint8_t  menu_bg_enable;      /* 0 = OFF, 1 = ON */
uint8_t  menu_bg_opacity;     /* 0 = 25%, 1 = 15%, 2 = 35%, 3 = 50% */
uint8_t  menu_bg_mode;        /* 0 = 背景像素融合(保留锐利文字), 1 = GPU 全局半透 */
uint8_t  sfx_enable;          /* 0 = OFF, 1 = ON */
uint32_t sfx_slot_mask;       /* 28-bit 掩码：bit i=1 表示开机自动加载/替换槽位 i */
uint8_t  spec_unlock_enable;  /* 0 = 原厂, 1 = 解锁 6K 3:2 / 5.9K 16:9 + 不限时录制 */
uint8_t  reserved[34];        /* 保留给未来 Phase 6（如 3D LUT 直出） */
```

### 1.4 Control Center 多页 UI 结构（原厂 FDL 中英文矢量字体）

- **主页面（Luminol Control Center）**：
  1. `菜单背景美化`（状态 `[ON 25% / OFF]` → 按 `SET`/`RIGHT` 进入子页）
  2. `提示音自定义`（状态 `[N/28 已替换]` → 进入音效管理子页）
  3. `拍摄规格解锁`（状态 `[已解锁 6K / 原厂]` → 进入规格解锁子页）
  4. `内存诊断`（状态 `[8 MiB 扫描]` → 进入可视化诊断子页）
  5. `基础设置`（对焦音静音、持久化模式、恢复默认）
  6. `保存至 eep_ow 并退出`

---

## 2. 四大功能详细技术方案（已确认）

### 功能 1：官方菜单美化（半透明用户照片背景）

- **SD 卡文件约定**（优先 `ctx->drive` 当前卡槽，缺失自动回退另一卡槽）：
  - `a:\LUMINOL\MENU_BG.JPG`（优先，支持任意常见分辨率基线 JPEG）
  - `a:\LUMINOL\MENU_BG.BMP`（备选，24-bit 无压缩 Windows BMP）
- **解码与预烘焙**：
  - 集成精简公有领域 JPEG 解码器（TJpgDec，~3 KiB Thumb-2，零动态内存）+ 24-bit BMP 解析器。
  - 加载时居中裁切（Cover 比例保持不变形）并双线性缩放至 `960×640` `0xRRGGBBAA` 缓冲（`0x8F400000`），避免每帧重解码。
- **官方菜单拦截点与条件守卫**：
  - 挂钩 `postboot1` 统一换帧包装 `0x0729036A`（由 `0x0728A3B8` 调用，`0x07290378` 调 `eglSwapBuffers @ 0x064C3CDA`）。
  - 严格检查官方主菜单激活状态标志且 `!g_in_luminol_ui`，确保绝不在实时取景、回放或控制中心画面误叠背景。
- **两种合成模式（控制中心可选，含透明度 15%/25%/35%/50%）**：
  1. **背景融合模式（默认）**：在 `eglSwapBuffers` 前对 DMP 活跃帧缓冲（缓存别名 `0x0DA0A800`/`0x0DD0A800` + `s5_dcache_clean`）做暗部像素融合——仅对菜单黑/深灰背景像素按设定透明度混入照片，白色文字、蓝色图标与黄色高亮条保持 100% 锐利。
  2. **GPU 全局半透模式**：使用 OpenVG `vgCreateImage`（`0x065DA992`）+ `vgDrawImage` 在 DMP 硬件上直接做 `SRC_OVER` 半透贴图。

### 功能 2：相机提示音自定义（28 项全支持）

- **首要修复**：修正 `0x06E35100` 声表步长为真实 **32 字节（8×u32）**：`+0x00=id`、`+0x04=pcm_virt`、`+0x08=addr2`、`+0x14=pcm_bytes`、`+0x18=cfg`、`+0x1C=1`。开机自动快照全部 28 项原厂条目供随时还原。
- **SD 卡文件约定**：
  - 按槽位独立替换：`a:\LUMINOL\SFX\00.WAV` ~ `27.WAV`。
  - 通用文件批量替换：`a:\LUMINOL\SFX\CUSTOM.WAV`（勾选槽位无专属 `XX.WAV` 时自动回退 `CUSTOM.WAV`）。
- **板载 WAV 解码与重采样（纯整型 C）**：
  - 解析标准 RIFF/WAVE（`fmt ` + `data`，跳过 `LIST`/`JUNK` 等附加块），支持 16-bit 单/立体声（自动混缩），线性重采样至 **44,100 Hz 单声道 s16le**，超过 3.0 秒（`132,300` 样本 / `264,600` 字节）自动截断。
- **安全写入与 `LMXTSLOT` 兼容**：
  - 1 KiB 对齐，前写 16 B `LMXTSLOT` 头（`magic + idx + samples`），后补 **2,048 B 全零静音保护尾**，`ctx->cache_flush()` 后更新声表 `+0x04` 与 `+0x14`，立即生效。
- **控制中心音效管理子页**：
  - 置顶常用快捷组（`#1 对焦音`、`#20–22 电子快门单张`、`#11–13 电子快门连拍`、`#0 自拍倒计时`），支持切换常用/全 28 项、多选应用、实时试听（`0x0647994C`）、单项/全部恢复原厂。

### 功能 3：相机拍摄 / 录制规格解锁（片门全开 + 不限时）

- **复用 `Lumix_Tool` / `rileydeacon/s5-unlocker`（V2.90 已核验 11/11 ROM 锚点与 9/9 ROM 半字全吻合）**：
  - 写入前强制校验 13 处特征锚点，任一不符拒绝写入并显示地址。
  - 热打入 19 个易失性 RAM 半字（NTSC 白名单、MOV 主模板、运行源表、实时 UI 菜单表及代码段 `0x068261B6: 0x4628→0x2000` 经 `ctx->patch_u16` 4 核同步）。
  - 解锁 **6K 3:2 片门全开（5952×3968 23.98p 10-bit HEVC MOV）**、**5.9K 16:9（5888×3312 23.98p 10-bit HEVC MOV）** 及 **全模式不限时录制**，支持随时一键还原与开机自动应用。

### 功能 4：内存诊断可视化视图（只读）

- 本地毫秒级只读扫描 `[0x8F000000, 0x8F800000)` 全部 8,192 个 1 KiB 块（`< 15 ms`），分类为 `Free (0x55)`、`Zero (0x00)`、`Luminol/SFX`、`Other Data`。
- 960×640 FDL 矢量 UI 展示横向分段彩色分布条、空间概览统计、活跃音效与 Luminol 关键区状态、可滚动合并区段表，并支持一键导出报告至 `a:\LUMINOL\MEM_DIAG.TXT`。

> **【已移除·2026-11-30】** 该热力图对真机排障价值有限，已换成**调试报告**页：`STATUS` + `SOUND TABLE` 两个标签，按 `SET` 导出 `\LUMINOL\REPORT.TXT`。见 [`LUMINOL_USER_GUIDE.md`](LUMINOL_USER_GUIDE.md) §8、[`DEBUG_CARDS.md`](DEBUG_CARDS.md) C15。

> **【已移除·2026-11-30】** 该热力图对真机排障价值有限（用户看不懂，开发者也拿不到现场），已换成**调试报告**页：`STATUS` + `SOUND TABLE` 两个标签，按 `SET` 导出 `\LUMINOL\REPORT.TXT`。见 [`LUMINOL_USER_GUIDE.md`](LUMINOL_USER_GUIDE.md) §8、[`DEBUG_CARDS.md`](DEBUG_CARDS.md) C15。

---

## 3. 分阶段实施进度跟踪

| 阶段 | 状态 | 内容与门禁 |
|---|---|---|
| **Stage 0：基础重构与定址** | ✅ 已完成 | 拆分 `luminol/mod/` 多文件构建；将模块链接基址迁至 `0x06374000`（避开原厂 NAND Resource L=4 `0x0633E700..0x06372xxx`）；修正 32 B 声表步长；扩展 64 B v1 `luminol_cfg_t`；搭建 7 行 FDL 多页 Control Center Hub |
| **Stage 1：内存诊断 + 规格解锁** | ✅ 已完成 | 实现 `feat_mem_diag.c`（8 MiB 热力图 + KPI + Runs 滚动 + SD 导出）与 `feat_spec_unlock.c`（13 锚点三区校验 + 19/13 半字解锁与无损恢复），QEMU 端到端验证通过 |
| **Stage 2：提示音自定义** | ✅ 已完成 | 实现 `feat_sfx.c`（RIFF/WAVE 解析 + 立体声下混 + 44.1 kHz 重采样 + 1 KiB 对齐 `LMXTSLOT` + 2 KiB 全零静音尾 + 试听 `0x0647994D`），使用 `playground/focfx.wav`（254 KB 立体声）验证通过并与内存诊断联动 |
| **Stage 3：官方菜单美化** | ✅ 已完成 | 实现 `feat_menu_bg.c`（零依赖 Baseline JPEG / 24-bit BMP 解码 + Cover 裁切至 `0x8F400000` + 150×100 实时缩略图 + 全固件 3 处 `BL eglSwapBuffers` 热补丁 `0x07290378/0x07299282/0x072994D4` + 蓝线/黑底主菜单识别与右下角 `alpha=0xFE` 防重复叠加），QEMU 验证主菜单清晰叠图且退出 Live View 零污染 |
| **Stage 4：全量回归与交付** | ✅ 已完成 | `tools/luminol_phase5_qemu_test.py`、`tools/luminol_menu_qemu_test.py`、`tools/s5_qemu_run.py` 45s UI 与 `PVC03V_OSD_SELFTEST=1` Plane A 逐字节一致回归全通过，文档更新并本地提交 |

### 3.1 实测记录与关键工程修正（2026-11-28）

- **最终构建产物**：`output/luminol/LUMINOL.BIN` = **23,116 B**（Payload `23,052 B` + BSS `18,172 B`，加载于 `0x06374000`，`CRC32=0xc0e1a907`，`-Wall -Wextra -Werror` 零警告）。
- **关键修正 1（WIN0 避让 Resource L=4）**：QEMU 与真机启动阶段会从 NAND 块 220/221 加载 Resource L=4 至 `0x0633E700..0x06372xxx`（含 `0x06372000` 工厂显示自检）。将 `luminol_mod.ld` 迁至 `0x06374000`（仍位于 Stub 允许的 `WIN0 [0x06371000, 0x063B0000)`，无需重刷 Stub），彻底避免大模块与 Resource L=4 重叠。
- **关键修正 2（全固件 3 处 `eglSwapBuffers` 拦截）**：`postboot1` 存在 3 处 `BL 0x064C3CDA`（`0x07290378`、`0x07299282`、`0x072994D4`），原厂主菜单走 `0x072994D4` 路径；距 `0x06374000` 均小于 16 MiB，使用单条 4 字节 Thumb-2 `BL` 通过 `ctx->patch_u16` 4 核同步转发至 `luminol_egl_swap_hook()`，无任何序言破坏。
- **关键修正 3（MP4 默认模式下的规格解锁兼容）**：出厂默认 MP4 模式时实时 UI 表 `0x08A6844C` 为 MP4 表（`0x00FC`）而非 NTSC MOV 表（`0x00CE`）。改为 3 区独立校验（11 ROM 锚点 + `0x08A68C4C` NTSC MOV 源模板 + `0x08A6844C` 实时 UI 表），开机无论 MP4 还是 MOV 模式均可安全解锁，切换 Rec Format 为 MOV 后立即生效。
- **验证截图归档（gitignored）**：`output/qemu/p5_verify/p5_{0_hub,1_mem_tab0,2_mem_tab1,3_spec_stock,4_spec_unlocked,5_sfx_stock,6_sfx_custom,7_mem_after_sfx,8_bg_ui,9_mainmenu_wallpaper,10_liveview_clean}.png`。

---

## 4. 风险与防护边界

- 绝不修改 `official_firmware/` 或 `output/decrypted/`；绝不刷写 NAND；保持 `qemu/pvc03v.c` 与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 逐字节一致。
- `luminol_cfg_t` 保持 64 B v1 布局，保存前强制校验 `*(uint16_t *)0x062BA1FE == 0xDF19`。
- 代码段热补丁（`0x068261B6`、`0x0729036A` 等）一律通过 `ctx->patch_u16` / `ctx->hook_thumb_ldr` 做 4 核缓存同步。
- 本地 commit，不 `git push`。
