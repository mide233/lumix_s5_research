# Luminol 真机测试计划（DC-S5，2026-11-29）

> 目标：在真实 DC-S5 上验证 Phase 4/5/6 模块、SD-only 持久化、壁纸、SFX、规格解锁、调试报告与 3D LUT。
> 原则：**只走 SD 卡 + 冷启动，不刷 NAND**；任何异常先拔 SD/按 Q.MENU 回原厂，再记录证据。

## 0. 测试前准备

- [ ] 确认相机型号与固件版本（目标基线 V2.90；在相机菜单中记录实际版本）。
- [ ] 电池电量 > 50%，准备备用电池。
- [ ] 备份 SD 卡全部内容到电脑。
- [ ] 确认官方 `official_firmware/S5___V29.bin` 可用的回滚方式（仅应急，不在本轮刷写）。
- [ ] 使用当前仓库构建：`output/luminol/LUMINOL.BIN`（**34,488 B，CRC32 `0xc8eddded`**，含 **SD-only 持久化**（0 NAND 写、不写 `eep_ow` 影子）、调试报告页、6 行 Hub、已修复的 SD `CREATE_ALWAYS` VFS 写入、退出重入防抖与壁纸按需 6/6 hook 恢复）。
  - 不要使用旧文档中的 34,348 B / 34,216 B / 33,848 B / 33,864 B；以当前产物为准。
- [ ] SD 根目录放置 `LUMINOL.BIN`。
- [ ] 准备素材目录：
  - `LUMINOL/MENU_BG.JPG`（或 `MENU_BG.BMP`）
  - `LUMINOL/SFX/00.WAV`（可再加 01/02…）
  - `LUMINOL/LUT/SET1.CUBE`、`SET2.CUBE`、`SET3.CUBE`、`SET4.CUBE`
- [ ] 记录 SD 文件系统（exFAT/FAT32）、容量、卡型。

**停止条件**：出现“请关闭相机，然后重新打开”、死机、花屏、持续异响、无法返回原厂界面。
→ 立即拔 SD 卡或按住 Q.MENU 冷启动，拍照/录像并记录最后一步操作。

---

## 1. Batch 1：启动、Hub、持久化

### 1.1 模块加载

1. 插入 SD，冷启动（装电池/开机）。
2. 进入官方菜单 → 设置/Setup → 其他/Other → **原神，启动!**。
3. 预期：出现 Luminol Control Center，标题 `S5 v2.6`，**6 行**菜单：
   Focus Beep / Wallpaper / SFX / Spec Unlocker / LUT Direct / Debug Report。
4. 逐行上下移动，确认高亮、文字、图标正常；按 BACK 返回官方菜单。

记录：是否进入 Hub、是否 6 行、标题版本、任何卡顿/花屏。

### 1.2 Focus Beep 与 SD-only 持久化验证

**模型（2026-11-30 起）：只写 SD 卡，不写 NAND，也不写 `eep_ow` 内存影子。**

1. 在 Hub 第 0 行开启 Focus Beep Mute → **直接按 `BACK`** 退出。
   - 预期：立刻返回官方菜单，**无重启、无死机、无系统错误**（Hub 里已无"保存"行，退出即保存）。
2. 取出 SD 卡，在电脑上确认生成 **`\LUMINOL\LUMINOL.CFG`**，大小 **64 字节**。
3. **拔电池冷启动**，再进 Hub：Focus Beep Mute 应仍为 **ON**（证明 SD 持久化在冷启下生效）。
4. **零 NAND 验证**：重复保存 3 次后关机重启，相机无异常；`eep_ow` 第 208 页残留不应影响任何行为。
5. **无卡行为**：拔出 SD 卡冷启动（仅保留 `LUMINOL.BIN` 无法加载，故此步改为"进 Hub 前拔卡"）→ 保存时应提示 `No SD card: this change is RAM-only!`，关机后设置丢失（预期）。

> 旧的 `SD + AUTO` / `RAM ONLY` / `EEP LITE` 三档与 `Persistence Backend` 行已删除，不要再测。

### 1.3 原厂兜底

1. 关机，拔出 SD 卡，开机 → 确认原厂行为。
2. 或开机时按住 Q.MENU → 确认跳过 Luminol。

---

## 2. Batch 2：Phase 5 功能

### 2.1 壁纸

1. 确认 `LUMINOL/MENU_BG.JPG` 存在。
2. Hub → Wallpaper → Reload from SD → 确认 `Decoded photo ... OK`。
3. 打开 Enable，测试 Opacity 25/15/35/50%、Mode 0/1。
4. 返回官方菜单：确认壁纸可见；上下移动 5–10 次，确认每帧都可见、无闪烁/黑屏/系统错误。
5. 退出到 Live View：确认取景画面干净，无壁纸残留。
6. 再进官方菜单：确认壁纸仍可见。
7. BACK 退出 → 关机重启 → 确认壁纸设置保留。

### 2.2 自定义 SFX

1. 在 `LUMINOL/SFX/` 放 2–3 个 WAV（建议 48 kHz/16-bit/单/双声道）。
2. Hub → SFX：替换 Slot 1/2，试听预览。
3. 检查对焦/快门提示音是否变为自定义音效；确认无爆音、无断音。
4. 测试 Restore/Stock 恢复。
5. 测试 28 槽高水位：尽量填满，确认不越界、不影响录像音频。

### 2.3 规格解锁

1. Hub → Spec Unlocker → Enable。
2. 检查照片模式是否出现 6K 3:2 / 5.9K 16:9；视频是否出现 unlimited rec。
3. 各录一段 10–20 秒，确认可正常写入 SD。
4. Restore 回原厂规格，确认菜单恢复。

### 2.4 Debug Report

1. Hub → Debug Report：左/右切 STATUS 与 SOUND TABLE 两个标签。
2. 在自定义 SFX 生效时看 SOUND TABLE，应列出该槽的 VA 与长度。
3. 按 **SET** 导出，确认 SD 上出现 `\LUMINOL\REPORT.TXT`，内容包含 build / load / SAVES / mute / bg / LUT / SPEC / WALL / reentry 等字段。
4. 把该文件作为真机测试记录的附件留存（它本身就是反馈模板）。

---

## 3. Batch 3：3D LUT

1. `LUMINOL/LUT/SET1.CUBE` 放 CINEWARM，`SET2.CUBE` 放 BW_HC。
2. Hub → LUT Direct → 选择 Slot 1，Load from SD，Enable，Mode=Fast。
3. 拍照（RAW+FINE）：
   - 确认照片色调变化符合 CINEWARM；
   - 确认取景/Live View 不被 LUT 污染（LUT 只作用于 JPEG 直出）。
4. 切换 Slot 2 + BW 模式：确认照片为黑白。
5. 切换 Lossless 模式，重复拍照；记录 24 MP 单张处理时间（秒表/相机写入时间）。
6. 回放照片，确认 playback fix 生效；关闭 playback fix 对比。
7. 测试 Restore/Stock，确认原色恢复。
8. BACK 退出 → 关机重启 → 确认 LUT 设置与 slot 保留。
9. 记录任何卡顿、写入失败、系统错误、颜色异常。

---

## 4. Batch 4：压力与回滚

- [ ] Hub 内连续导航 2–3 分钟，反复进出子页。
- [ ] 连续进出 Hub 3 次（每次改一项设置后 BACK），确认无系统错误、设置逐次保留。
- [ ] 拍照/录像/回放/菜单之间反复切换 5 次。
- [ ] 拔 SD 卡/按 Q.MENU 回原厂，确认原厂功能正常。
- [ ] 如需回滚：使用官方 V2.90 流程（本轮不主动刷写）。

---

## 5. 结果记录模板

| # | 测试 | 预期 | 实际 | 证据 |
|---|---|---|---|---|
| 1.1 | 模块加载/8 行 Hub | 进入 Hub，8 行 |  | 照片 |
| 1.2 | BACK 退出 / 冷启 | 无错误，设置保留，SD 上有 64 B CFG |  | 照片/视频 |
| 2.1 | 壁纸长导航 | 每帧可见，无残留 |  | 视频 |
| 2.2 | SFX | 自定义音效正常 |  | 视频/录音 |
| 2.3 | 规格解锁 | 6K/5.9K/unlimited |  | 照片/视频 |
| 2.4 | MemDiag | 扫描正常，无错误 |  | 照片 |
| 3 | LUT Fast/Lossless/BW | 颜色/BW 正确，可恢复 |  | 照片/计时 |
| 4 | 压力/回滚 | 稳定，可回原厂 |  | 记录 |

**每次异常必须记录**：相机固件版本、SD 文件系统、最后 3 步操作、屏幕照片/视频、是否插 SD、电池电量。
