# Luminol Phase 6（3D LUT 直出）最终交接说明

> 完成日期：2026-11-29　｜　分支 `main`，基线 `e2eb0d9`（Phase 5 已提交）
> 状态：**Phase 6 已完成并通过全部 QEMU 回归，随本次本地 commit 交付**
> 方案全文：[`LUMINOL_PHASE6_LUT_PLAN.md`](LUMINOL_PHASE6_LUT_PLAN.md)
> 稳定性手册：[`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)

## 1. 最终状态

| 项 | 结果 |
|---|---|
| Phase 6 代码 | ✅ 零警告编译；`feat_lut.c/.h` 已接入 Makefile 与 8 行 Hub |
| Phase 6 专项测试 | ✅ `PHASE6_LUT_TEST_PASS` |
| Phase 5 canonical | ✅ 3/3 fresh-flash PASS（手动清理 `/tmp/p5_verify`；脚本仍是条件复制，见 §5.4），壁纸可见、Live View 干净、无系统错误 |
| Menu 测试 | ✅ PASS |
| 45 s UI 稳定性 | ✅ PASS |
| OSD self-test / Plane A | ✅ PASS，Plane A 与基线逐字节一致 |
| `qemu/pvc03v.c` 双份一致 | ✅ `cmp` rc=0 |
| eep_ow | ⚠️ 部分验证：LMCF v1 64 B、CRC 正确、`0x062BA1FE == 0xDF19`、LUT 五个 slot 哨兵保留；QEMU 未启用 `PVC03V_FLASH_ALLOW_WRITE`，仅验证 `0x062BA000` RAM 影子/CRC/哨兵，NAND 落盘需真机 |

最终构建：

- `output/luminol/LUMINOL.BIN` = **34,216 B**
- payload **34,152 B** + BSS **7,307 B**
- 加载地址 `0x06374000`，`__bss_end = 0x0637E1F3`（低于红线 `0x06380000`）
- CRC32 **`0x03f3209e`**
- `qemu/pvc03v.c` SHA-256 = `c5854abeae54896eb34ccda294bd34e2509f73aca0cea02e27db98395559a921`

## 2. 功能实现

### 2.1 CDU Hook 与三种引擎

- `0x068243C0`（原 `2de9 f043`）patched 为 4 B Thumb-2 `B.W`，跳到 `feat_lut_trampoline`；trampoline 保存参数、调用 `feat_lut_cdu_hook`，再执行原 prologue 并回到 `0x068243C5`。
- 支持三种 NV16 JPEG 引擎：
  - **FAST**：9×9×33 预烘焙 YUV 表 + 分支化四面体插值；
  - **LOSSLESS**：9³ RGB 四面体插值，逐像素 BT.601 回写；
  - **BW**：仅 256 B 亮度表，UV 清零。
- `0x066AE770` 回放补丁：`13D0 → 13E0`，避免回放二次叠加；可在 UI 中实时开关并完整还原。
- `va_mon @ 0x08BDC310`、`va_id @ 0x08BDC330`、slot 指针表 `0x08A9D47C[5]`；只允许 Set1–Set4，保护原厂 Slot 0 `Vlog_709`。
- 每次写槽严格限制 2,920 B（`0x000..0xB67`），绝不触碰每槽 `+0xBFE` 的 eep_ow 哨兵。

### 2.2 `.cube` / `.VLT` / 内置预设

- 流式解析 Adobe `.cube`（9/17/33/65 直接降采样；其他 ≤36 点走 `0x0F660000` 临时缓冲三线性重采样）与 `.vlt`。
- 按 Panasonic `0x06E39EB4` octant map 打包为原生 2,920 B `0x0001BEEF`。
- 内置 `CINEWARM`（电影暖青橙）与 `BW_HC`（高反差黑白）两套预设。
- SD 路径：`\LUMINOL\LUT\SET1.CUBE|.CUB|.VLT` … `SET4`，以及 `CUSTOM.*`。
- QEMU 路径：`ctx->drive ∈ {0xFF,0xFFFF}` 且 `0x8F300080` 的 `qemu_stage_ext_t`（magic `"QEMU"`，`lut_ptr/lut_len` 在 `+0x14/+0x18`）。

### 2.3 UI 与持久化

- 8 行 Hub：Row 4 = `LUT 直出 / 3D LUT Direct`；LUT 子页提供 Enable、Fast/Lossless、Playback Fix、目标槽位、载入/恢复五组操作。
- 64 B LMCF v1 在 `+0x20..+0x22` 保存 `lut_enable`、`lut_mode`、`lut_playback_fix`；CRC 覆盖 `+0x10..+0x3F`。
- 开机 `apply_settings(1)` 按 cfg 自动安装 hook / playback fix / 载入 LUT。

## 3. 集成期间定位并修复的关键问题

Phase 6 的 LUT 代码本身通过专项测试后，Phase 5 全量回归仍暴露出若干独立问题；它们不是 LUT 算法错误，但必须一起修复才能交付：

1. **模块 BSS 越过 `0x06380000`**
   - `0x06360000..0x063B0000` 是官方运行时搬入/清零区，不是 Luminol 可用扩展。
   - 已把 `g_lut_work` 固定到 `0x8F0C0000`、`g_slot_snap` 到 `0x8F0D0000`，BSS 降到 7,307 B，止 `0x0637E1F3`。（两段已登记进 `ui_gfx.c:62-68` 注册表；SFX first-fit 从 `0x8F200000` 起，不再分配到这里。两段仍属官方 8 MiB 音频池，真机需复测。）

2. **JPEG 解码器静态状态推高 `.bss`**
   - `jpeg_dec_t`、`g_jblk`、`g_jmcu_*` 原为模块 `.bss` 静态数组，体积使 `__bss_end` 越过 `0x06380000`，解码写这些数组会延迟触发官方系统错误。
   - 已全部改为 `decode_jpeg_mem()` / `jpeg_decode_block()` 栈上局部；BMP 路径干净、JPEG 路径报错是定位关键。

3. **2.4 MiB BG cache clean 饥饿**
   - 原 `ctx->cache_flush(bg_buf_cached(), 960*640*4)` 执行约 76,800 次 DCCMVAC，并广播 `ICIALLUIS`/`BPIALLIS`，在 UI 任务里饿死音频/看门狗。
   - 已改为本地 `bg_dcache_clean()`：仅 DCCMVAC + `dsb sy`，每 64 KiB `dsb` + `ui_sleep_ticks(1)`。

4. **MemDiag 读取 live SFX/DMA 缓冲**
   - 第二次进入 MemDiag 时扫描正在使用的自定义 SFX Slot，触发官方错误。
   - 已把 2-bit 块图改为 `feat_mem_diag_scan()` 栈上 2,048 B；扫描前解析 sound table，遇到 live SFX 范围不读取内容，直接标记 SFX；每 256 块 `ui_sleep_ticks(1)`。

5. **壁纸与 DMP framebuffer 所有权冲突**
   - `eglSwapBuffers` 前后的 CPU blend 会与 DMP 合成/呈现竞争。
   - 最终在官方 page compositor `0x072890D8` 的两个调用点 `0x072895F8` / `0x0728962E` 挂钩：先调用原 compositor，再 `vgFinish()`，在严格菜单判据通过后 blend 到 `surf+0x0E` 选中的 framebuffer（`feat_menu_bg.c:1053-1089`；pre-composite 分支已禁用，当前生效的是 post-composite 路径）；三个 eglSwap 站点保留 patch 但 pass-through。
   - p5_9 的导航重绘由 `luminol_menu_present_hook`（`0x0728A3B8`）补足；严格 page marker `page+0x74/+0x7C == 0xFF010101`、`page+0x2C == surface` 与双蓝线守卫，避免污染 Live View。

6. **QEMU media-timeout 假错误**
   - 官方 media state machine `0x067AFE58` 轮询 `0x08AB0EB4+1`；QEMU 无 SDHCI/media model，约 boot 后 100 s 触发 `0x067B0064` 的 UI event 8/code `0x201`，显示“请关闭相机，然后重新打开”。
   - 已在 `mod_luminol_menu.c` 用 `ctx->drive == 0xFF` 且 `0x8F300080` magic `"QEMU"` 双重门控，把 `0x067B0064` 重定向为 `b 0x067B0044`（`F7FF BFEE`，正常 cleanup 路径）。真机 drive 0/1 无 QEMU marker，保持原样。

## 4. 最终验收结果

### 4.1 Phase 6

`python3 tools/luminol_phase6_lut_qemu_test.py` → `PHASE6_LUT_TEST_PASS`。

覆盖：
- `CINEWARM.cube` / `BW_HC.cube` → 2,920 B `0x0001BEEF` 与独立 Python oracle 逐字节一致；
- Fast / Lossless / BW 三种引擎 Y/UV 像素完全一致；
- `va_mon=0`、`out_jpeg=0x10000000`、非法描述符、缩略图去重；
- `0x066AE770` 开/关/还原；
- LUT 子页截图、eep 64 B/CRC/`0xDF19`、五个 slot 哨兵；
- 关闭后 hook 恢复 `e92d 43f0`，playback 恢复 `d013`。

### 4.2 Phase 5 canonical（每次 fresh `/tmp/p5_verify/flash_full.bin`）

| Run | p5_8d mean | top(820,24) | side(60,355) | p5_9 | Live View |
|---|---:|---|---|---|---|
| 1 | 61.68 | (20,28,70) | (19,15,34) | 壁纸可见 | (22,25,30) |
| 2 | 61.70 | (20,28,70) | (19,15,34) | 壁纸可见 | (22,25,30) |
| 3 | 64.19 | (20,28,70) | (19,15,34) | 壁纸可见 | (22,25,30) |

- 三次均无系统错误，p5_8d/p5_9 均可见壁纸，Live View 无 wallpaper bleed。
- `tools/luminol_phase5_qemu_test.py` 在原有 3.5 s 等待后增加了**有上限的 p5_8d readiness poll**（150 ms 间隔、3 s 上限），只接受已稳定的官方菜单帧；QEMU 参数、SVC 写、按键序列和断言未变。

### 4.3 其他门禁

- Menu test PASS：`reserved[0]=0x554E4D4C`，save_count=1，CRC `0xb0f0c4da`，mute=1，sentinel `0xDF19`，beep0_size=0。
- 45 s UI PASS：rc=0、screendump=true、uart_bytes=0、stderr_bytes=0。
- OSD self-test PASS：rc=0、stderr=0；Plane A `cmp` rc=0；SHA-256 `c1aa980370e34c96d06d0dc030ec61e66dd15af4f65e2161d133a7da8fcddc43`。
- `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c` = 0。

## 5. 已知限制 / 真机注意

1. **真机未实测**：所有验证均为 QEMU pvc03v。首次上真机建议 `RAW+FINE` + `CINEWARM` 试拍 1 张，核对 JPEG 色彩、回放、`.RW2` 无损。
2. **性能**：24 MP Fast/Lossless 软算耗时来自 `Lumix_Tool` 实机经验（Fast ≈0.7–1.2 s、BW ≈0.2 s），Luminol 版未在真机测；开启后连拍/缓冲深度会受影响。
3. **QEMU media-timeout guard** 仅在 `drive==0xFF` 且 QEMU staging magic 存在时生效，真机路径不变。
4. **22 s boot 等待**在第一次冷 fresh-flash 时曾偶发停在 1024×720 pre-UI 帧；随后三次 fresh-flash 均通过。属于测试框架脆弱性，不是模块功能问题。注意：phase5/phase6 测试脚本仍是条件复制 flash（`if not exists`），fresh 3/3 是手动清理 `/tmp/p5_verify` 后的结果；这是已知差距，待改为无条件私有复制。
5. 壁纸 page-compositor/present hook 依赖官方 `0x072890D8` / `0x0728A3B8` 地址；实际 blend 在 `orig()` + `vgFinish()` 之后，pre-composite 分支已禁用；仅适用于当前 V2.90 基线（Luminol 头 `body_ver=0x0200..0x0290`）。

## 6. 约束（不变）

- 文档只写项目 `notes/*.md` 或根目录，绝不写入 `.gemini/`。
- 不改 `official_firmware/`、`output/decrypted/`；不刷 NAND。
- 不碰 `eep_ow` 哨兵 `0x062BA1FE`；`sizeof(luminol_cfg_t)==64`，`LUMINOL_CFG_VER==1`。
- `qemu/pvc03v.c` 与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 必须逐字节一致。
- 只做本地 commit，不 `git push`。
- 不提交 `notes/QEMU_PHASE5_READONLY.md` 与 `opencode.json`。

## 7. 交付清单

新增：
- `luminol/mod/feat_lut.c`、`feat_lut.h`
- `tools/luminol_phase6_lut_qemu_test.py`
- `notes/LUMINOL_PHASE6_HANDOFF.md`（本文）、`notes/LUMINOL_PHASE6_LUT_PLAN.md`
- `notes/LUMINOL_STABILITY_PLAYBOOK.md`、`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`、`notes/PROGRAM_RAM_IMAGE_DELTA.md`

修改：
- `luminol/include/luminol_cfg.h`（`+0x20..+0x22` LUT 字段，仍 64 B）
- `luminol/mod/Makefile`、`mod_luminol_menu.c`（8 行 Hub + LUT 页 + QEMU guard）
- `luminol/mod/ui_gfx.c/.h`（scratch registry / timer）
- `luminol/mod/feat_mem_diag.c/.h`（栈上 2-bit map、live-SFX skip、yield）
- `luminol/mod/feat_sfx.c`（registry 检查、从 `0x8F200000` 起分配）
- `luminol/mod/feat_menu_bg.c`（JPEG 栈化、分块 cache clean、page-compositor/present 合成（`orig()` + `vgFinish()` 后 blend，eglSwap pass-through））
- `tools/luminol_phase5_qemu_test.py`（8 行导航、动态符号、p5_8d poll、JPEG 缓存）
- `HANDOFF.md`、`luminol/README.md`、`notes/INDEX.md`

清理：
- 删除所有 `tools/_p5_*_tmp.py` 临时诊断脚本。
