# Luminol / DC-S5 交接说明（2026-11-29，给下一个 agent）

> 先读这一页，再读 `notes/LUMINOL_LESSONS_LEARNED.md` 和 `notes/LUMINOL_STABILITY_PLAYBOOK.md`。  
> **最重要：真机上不要使用 EEP_OW Save & Exit，直到 512 B commit-lite 完成并验证。** 当前默认已是 RAM ONLY，但 NAND 里可能残留旧的 `persist_mode=0` 配置；每次冷启动都要在 Hub 第 6 行确认显示 `RAM ONLY`。

---

## 1. 当前交付状态

### 1.1 仓库

- 分支 `main`，HEAD `7245398`。
- 最近提交：
  - `7245398` docs：NAND、持久化、真机调查笔记
  - `8546de8` fix：默认 RAM ONLY + 删除 BACK 自动保存
  - `44f87ad` docs：EXP-02B/04B + flash 方向修正
  - `79652b2` fix：壁纸菜单判据与 target-FB blend
  - `38c1e2b` test：runner 可移植性、guest capture、flash guard
  - `f592edc` docs：EXP-01..04
  - `322c4c3` test：fresh private flash + hook 站点文档
  - `35609e0` feat：test doctor、minimal repro、S5 知识库
  - `1d6a67e` feat：Phase 6 in-camera 3D LUT
- 工作区只剩两个未跟踪文件，均**不得提交**：
  - `notes/QEMU_PHASE5_READONLY.md`
  - `opencode.json`
- 所有提交均未 push。

### 1.2 当前构建

- `output/luminol/LUMINOL.BIN`：**33,864 B**
- payload：**33,800 B**
- BSS：**7,307 B**
- `.text`：`0x06374000`，size `0x8408`（到 `0x0637C408`）
- `.bss`：`0x0637C408`，size `0x1C8B`，止 **`0x0637E093`**
- 距 `0x06380000` 红线：**7,981 B**
- CRC32：**`0x19849c3a`**
- 零警告；`make doctor`：**24 PASS / 0 SKIP / 0 FAIL**

关键符号（当前 ELF）：

| 符号 | 地址 |
|---|---|
| `g_cfg` | `0x0637c408` |
| `g_ctx` | `0x0637c448` |
| `g_swap_hits` | `0x0637d82c` |
| `g_bg_enabled` | `0x0637d7d4` |
| `g_bg_ready` | `0x0637d7d5` |
| `g_bg_suspended` | `0x0637d7d6` |

### 1.3 已验证的 QEMU 验收

- Phase 6：`PHASE6_LUT_TEST_PASS`
  - `.cube/.VLT -> 0xBEEF` 字节精确
  - Fast 9×9×33 / Lossless 9³ / BW 三种 NV16 引擎
  - 跳过条件、缩略图去重、Playback Fix、slot 快照/恢复
  - eep RAM shadow / CRC / `0xDF19` 哨兵
- Phase 5 canonical：PASS
  - `p5_8d mean=64.53`
  - `(480,300)=(220,220,220)`、`(60,355)=(19,15,34)`、`(820,24)=(20,28,70)`
  - 壁纸可见，Live View `(22,25,30)`，无系统错误
- 菜单测试、45 s UI、`PVC03V_OSD_SELFTEST=1` Plane A、`qemu/pvc03v.c` 双份一致：此前均 PASS。
- `make doctor` 24 PASS。

> QEMU 不能证明真实 NAND 写入：未设置 `PVC03V_FLASH_ALLOW_WRITE=1` 时，NAND PROGRAM 只是确认并忽略。Phase 5/6 的 eep 测试只验证 RAM shadow `0x062BA000`。

---

## 2. 真机现状与最高优先级风险

### 2.1 真机环境

- DC-S5，官方 V2.90 基线。
- 已安装 **Luminol Resident SD Modloader Ver.2.0**：
  - 1,382 B 常驻 stub @ `0x06351000`
  - 挂在 normal-mode SD mount `0x0646F8DC` / `0x0646FE98`
  - 开机自动从 `a:\LUMINOL.BIN`（fallback `b:\LUMINOL.BIN`）加载
  - 零 USB、零 NAND 重刷
- 安全兜底：
  - 开机按住 **Q.MENU**，或拔掉 SD 卡重启 → 原厂行为
  - 官方 `S5___V29.bin` 可回滚
- 真机当前可能仍运行旧版 Phase 4/Phase 5 模块；需要把当前 `LUMINOL.BIN` 拷到 SD 根目录并冷启动，才是本构建。

### 2.2 真机 Save & Exit 现象（未解决）

用户实测：

- EEP_OW Save & Exit 会让相机**重启**；小概率**彻底死机**，电源开关无效，只能拔电池。
- 同一构建在 QEMU 中不复现；Phase 5 canonical 2/2 PASS。

调查结论（`notes/REAL_HW_SAVE_EXIT_INVESTIGATION.md`、`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`）：

- `0x068324CB` 是官方 `s5_eep_ow_commit_save`，不是 64 B 写入。
- 一次 commit 实际写约 **640 KiB**：
  - eep_ow A `0x062A0000 -> NAND 0x1FE0000`，128 KiB，或
  - eep_ow B `0x062C0000 -> NAND 0x2000000`，128 KiB
  - history `0x06320400 -> NAND 0x20A0000`，192 KiB
  - `lens_hist` `0x06360000..0x063B0000 -> NAND 0x20E0000`，320 KiB
- A/B 选择：`0x08AA0952 == 0xAA` 选 B，否则 A。
- **`0x20E0000` 是 `lens_hist`，不是匿名零区。**
- `0x06360000..0x063B0000` 与 Luminol 模块窗口重叠：
  - `.text` `0x06374000..0x0637C408`
  - `.bss` `0x0637C408..0x0637E093`
  - 每次 EEP_OW commit 都会把 Luminol 代码/BSS 写进 `lens_hist` 的 `0x20F4000..0x20FE093`。
- 这是确凿的数据损坏；它是否是重启/死机的直接原因仍未完全证明，但 640 KiB 写入 + lens_hist 污染 + 官方看门狗/GC 停顿是当前最强嫌疑。
- 官方 `0x068324CA` 及可见调用者没有主动 reset；重启更像看门狗/MCU 复位或存储路径崩溃。
- `0x068324CB` 直接 BL 调用点只有 3 个：
  - `0x0647502C`（state 17）
  - `0x066BFF1E`（关机/退出）
  - `0x0682342A`（更新器）
- 官方快速路径：
  - eep 侧是异步命令状态机：`0x06474FBC` 投递，`0x06474FDA` 分发。
  - 命令 17 = 640 KiB 全量提交；15 = 预擦除；1–7/16 = 整页保存。
  - UI 改设置通常只改 RAM shadow。
  - `menu_save` 512 B 追加日志在 NAND `0x3AE0000`，写满 128 KiB 才擦一次。

### 2.3 当前安全改动（已提交 `8546de8`）

- `cfg_set_defaults()`：`persist_mode = 1u`（RAM ONLY）。
- `BTN_BACK`：**不再自动保存**；`dirty=0; break;`。
- Save & Exit：
  - `persist_mode==1` 时只写 64 B LMCF 到 RAM shadow `0x062BA000`，不调用 `0x068324CB`。
  - 提示 `Saved to RAM! Returning...`。
  - `persist_mode==0` 时仍调用官方 640 KiB commit。
- 显式 Save & Exit 在 RAM ONLY 下仍会更新 64 B LMCF/CRC/哨兵，但重启后设置丢失（预期）。

### 2.4 真机测试指引（当前）

1. 把当前 `output/luminol/LUMINOL.BIN`（33,864 B / CRC `0x19849c3a`）拷到 SD 根目录。
2. 冷启动，进入官方菜单 Setup → Other → `原神，启动!`。
3. **先看 Hub 第 6 行 Persistence**：
   - 显示 `RAM ONLY`：可以 Save & Exit，预期不写 NAND。
   - 显示 `EEP_OW A/B`：先切到 `RAM ONLY`。NAND 里可能残留旧配置的 `persist_mode=0`，每次冷启动都要确认。
4. 观察：
   - 是否仍重启
   - 正常重启还是断电式
   - 是否死机/电源开关失效
   - 设置是否本次开机内保留
5. 若 RAM ONLY 仍重启/死机 → 问题不在 NAND commit，而在退出路径/DMP hook/看门狗；若干净 → NAND commit 是触发点，下一步做 commit-lite。
6. 死机先等 10–15 秒再拔电池。
7. 不要尝试手工清除 NAND 旧配置；不要用 EEP_OW Save & Exit 来“测试是否能清掉”。

---

## 3. 必须继续修复的问题

### P0：真机持久化安全

**目标**：让 Luminol 保存 64 B 配置时，不写 640 KiB、不污染 `lens_hist`、不触发看门狗。

候选方案（按优先级）：

1. **512 B commit-lite**
   - 只写 eep_ow page 208 的 A/B 两份各 512 B（LMCF 64 B + 保留 `0xDF19`）。
   - 不调用 `0x068324CB`；不写 history / lens_hist。
   - 需要确认 NAND sector 写入 API、ECC、A/B sequence、掉电原子性。
   - 风险：绕过官方 commit 可能破坏 A/B 校验；需 QEMU 私有 flash + 真机单次验证。
2. **Patch commit 的 mode 7**
   - 保留 128 KiB eep + 192 KiB history，但不写 lens_hist。
   - 仍是 320 KiB 级写入，不能根治写放大。
3. **专用 Luminol 配置扇区**
   - 在 NAND 中找未使用/保留扇区，只写 64 B–512 B。
   - 需要完整分区/坏块/FTL 证据，风险最高。
4. **保持 RAM ONLY**
   - 不作为最终方案，但可作为所有真机测试的默认。
   - 设置不持久化；用户需明确接受。

辅助改动：

- 检查 `cfg_load_from_eep()`：如果 NAND 里仍是 `persist_mode=0`，是否要在启动时强制 RAM ONLY 或显示醒目警告。
- 增加保存前确认/警告：EEP_OW 模式提示“将写约 640 KiB NAND，并写入 lens_hist”。
- 考虑删除 `persist_mode` 的 EEP_OW 选项，直到 commit-lite 完成。

### P0：壁纸 hook 完整 restore

- 当前 `feat_menu_bg.c` 有 `feat_menu_bg_install_hook()`，但**没有 `feat_menu_bg_restore_hook()`**。
- 需要恢复的站点：
  - `0x072895F8`（page compositor call 0，原 `f7ff fd6e`）
  - `0x0728962E`（page compositor call 1，原 `f7ff fd53`）
  - `0x0728A3B8`（menu present，原 `f005 ffd7`）——当前是否仍 patch 需确认；EXP-02B 后 present hook 已 pass-through，但站点可能仍 patch。
  - `0x07290378/0x07299282/0x072994D4`（eglSwap，当前 pass-through；需恢复原 BL）
  - `0x068A35A6`（菜单入口 hook，需按模块生命周期恢复）
- 在关闭壁纸、Luminol 退出、错误回滚时必须恢复；否则官方 UI 可能长期走 trampoline。
- 验收：关闭壁纸后逐个读回原半字；Live View/Playback 不再经过 hook；重启原厂正常。

### P1：真机功能测试矩阵

按 `notes/REAL_HARDWARE_TEST_PLAN_2026-11-29.md` 执行，当前优先 RAM ONLY：

- Batch 1：模块加载、8 行 Hub、Focus Beep、RAM ONLY Save & Exit、重启/原厂兜底。
- Batch 2：壁纸（JPG/BMP、透明度、模式、长导航、Live View 无残留）、SFX（2–3 个 WAV、替换/试听/恢复、28 槽高水位）、Spec Unlocker（6K 3:2、5.9K 16:9、unlimited、Restore）、MemDiag（Overview/Runs、live SFX、SD 导出）。
- Batch 3：LUT（SET1 CINEWARM、SET2 BW_HC、Fast/Lossless/BW、RAW+FINE、24 MP 计时、playback fix、slot restore）。
- Batch 4：2–3 分钟 Hub 导航、连续 Save & Exit（RAM ONLY）、拍照/录像/回放切换、拔 SD/Q.MENU 原厂、官方 V2.90 回滚（本轮不主动刷写）。
- 记录：屏幕照片/视频、计时、错误对话框、死机/重启、SD 文件系统、`LUMINOL.BIN` SHA-256。

### P1：开发基础设施剩余项

- canonical 固定 `time.sleep(22.0)`：冷 fresh flash 曾失败一次（guest 仍在 1024×720 pre-UI 帧）。可加有界轮询，但不改 canonical 时序语义。
- Phase 2 Gate C fixture 期望 `mod_hello`，但默认 `make module` 产物是 menu 模块；需要单独生成/保留 `mod_hello.bin`，不能弱化测试。
- helper 重复：`qmp_connect`/`nm_symbols`/`send_key`/截图/flash 复制在多个测试中重复；可抽到 `luminol_test_support.py`。
- gitignored fixtures：`playground/focfx.wav`、LUT `.cube` 干净 clone 不可复现；需要 asset manifest 或下载/生成脚本。
- CI、doctor `--json`、QEMU pin、retry policy、package/doctor 联动。
- 块级虚拟 SD（3 天限时）：宿主镜像/FAT32/exFAT、mount/read/write/插拔；不要直接追 SDHI 协议级仿真。
- media event 真实生产者：EXP-04B 已证明 `0x08AB0EB4` 是 media IPC 对象，QEMU 私有 media-event stub 可消除 2:38 对话框；纯 SDHI 状态桩未证明有效。保留 `0x067B0064` guard 作为 fallback。

### P2：NAND / 固件研究未知

- 真实 NAND maker/device ID：Service RAM 读 `0x08AA6E33/0x08AA6E34`。
- NAND erase 命令/预擦策略、坏块策略、ECC 算法/强度。
- FTL GC/wear 阈值、erase-count 表、L2P 缺失的 287 个逻辑块。
- `program` 是 raw 还是 FTL；`program` 后 1.9 MiB gap。
- image3 → loader3/program 精确交接；安装启动用 image3 @ `0xD800`，不是 loader3 @ `0xA800`。
- `history`/`lens_hist` 掉电原子性；块头/尾 `0xC9/0xBB` 与修复例程 `0x06404688`。
- `eep_act +0x00/+0x02` 精确语义；A/B 序号 `0x62B5C16` 何时写回 NAND。
- 官方“恢复默认设置”是否清 Luminol 64 B：静态代码未找到整页 memset/memcpy 路径，推测保留；需真机验证。
- CDU 完整描述符矩阵与 `+0x44/+0x4C`。
- `0x06380000` 清零来源/日常复用者；`dram_sleep` 后 ctx/BSS。

---

## 4. 关键地址/布局速查

### 4.1 Luminol 配置

| 项 | 值 |
|---|---|
| LMCF RAM shadow | `0x062BA000..0x062BA03F` |
| sentinel | `0x062BA1FE == 0xDF19` |
| magic | `0x46434D4C` ("LMCF") |
| version | 1 |
| size | 64 B |
| CRC | 覆盖 `+0x10..+0x3F` |
| LUT fields | `+0x20` enable, `+0x21` mode, `+0x22` playback_fix |
| eep A NAND | `0x1FE0000`（LMCF at `0x1FFA000`） |
| eep B NAND | `0x2000000`（若镜像 LMCF at `0x201A000`） |
| history NAND | `0x20A0000`，192 KiB |
| lens_hist NAND | `0x20E0000`，320 KiB |
| A/B select | `0x08AA0952 == 0xAA` -> B，否则 A |
| commit | `0x068324CB`（Thumb `0x068324CA`） |
| RAM->flash | `0x06809784` |
| flash->RAM | `0x068099B6` |

### 4.2 内存

- 模块加载：`0x06374000`；BSS 止 `0x0637E093`；`0x06380000` 仍是硬红线。
- `0x06320000..0x06320400`：`eep_act` A/B shadow。
- `0x06320400..0x06350400`：`history` staging。
- `0x06360000..0x063B0000`：`lens_hist` staging；包含 Luminol 代码/BSS，危险。
- 8 MiB 池：`0x8F000000..0x8F800000`；WIN1 `0x0F000000..` 是它的低地址别名。
- LUT work：`0x8F0C0000`；LUT snap：`0x8F0D0000`；stack：`0x8F1F0000..0x8F200000`；diag：`0x8F300000`；wallpaper：`0x8F400000..0x8F660000`。
- SFX 分配器从 `0x8F200000` 起。

### 4.3 Hook 站点

| 站点 | 用途 | 当前状态 |
|---|---|---|
| `0x068243C0` | LUT CDU hook（B.W） | `54f7…` -> trampoline，`feat_lut_apply` 可恢复 `e92d 43f0` |
| `0x066AE770` | LUT playback fix | `D013`/`E013` |
| `0x072895F8` | page compositor call 0 | 壁纸，原 `f7ff fd6e`，**无 restore** |
| `0x0728962E` | page compositor call 1 | 壁纸，原 `f7ff fd53`，**无 restore** |
| `0x0728A3B8` | menu present | 原 `f005 ffd7`，**无 restore** |
| `0x07290378/0x07299282/0x072994D4` | eglSwap | pass-through；需按生命周期恢复 |
| `0x068A35A6` | 官方菜单入口 | Luminol Hub 入口 |

---

## 5. 构建/测试命令

```sh
cd /work

# 模块（当前 33,864 B / CRC 0x19849c3a）
make module

# 静态门禁（24 PASS）
make doctor

# 最小复现（P6；默认迭代入口，不是验收）
make repro

# 单个 canonical
make test-phase6
make test-phase5
make test-menu
make test-phase2

# 全 canonical（几十分钟，不要拿来做迭代）
make test-qemu
```

注意：

- `make module` <10 s；`make doctor` <2 s；`make repro` 约 40–60 s；单个 canonical 几分钟。
- QEMU 测试必须使用 `/tmp` 私有 flash；`prepare_private_flash()` 已强制 fresh copy 并拒绝共享基线。
- 失败时 `make test-*` 会生成 `/tmp/luminol_failures/<timestamp>_<suite>_<rc>/` 现场包。
- 不改 `qemu/pvc03v.c`；若必须实验，复制到 `/tmp` 私有 QEMU。

---

## 6. 文档索引（先读哪些）

1. `notes/LUMINOL_LESSONS_LEARNED.md` — 调试时间盒、决策树、反模式、提交前检查清单。
2. `notes/LUMINOL_STABILITY_PLAYBOOK.md` — 内存地图、scratch、Save & Exit、Wallpaper 管线。
3. `notes/OFFICIAL_SETTINGS_PERSISTENCE.md` — 官方 eep 保存、lens_hist、快速路径、恢复默认、建议矩阵。
4. `notes/NAND_CONTROLLER_AND_LAYOUT.md` — NAND 控制器、FTL、分区、掉电安全、未闭合项。
5. `notes/REAL_HW_SAVE_EXIT_INVESTIGATION.md` — 真机 Save & Exit 重启/死机调查与测试矩阵。
6. `notes/REAL_HARDWARE_TEST_PLAN_2026-11-29.md` — 真机 Batch 1–4 测试步骤。
7. `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` — 固件/RAM 全景、危险区、实验表。
8. `notes/EXP02B_MENU_PREDICATE_HOOK.md` — 壁纸判据/FB 选择修复。
9. `notes/EXP04B_SDHCI_PROBE.md` — QEMU media timeout 与 SDHI 证据。
10. `notes/EXP_FOLLOWUPS_2026-11-29.md` — eep_act、0x068324CB、postboot 头、方向修正。

---

## 7. 绝对不要做

- 不要在真机上使用 **EEP_OW Save & Exit**，直到 commit-lite 完成并验证。
- 不要手工盲目写/擦 NAND；不要刷 NAND；不要尝试“整页清除 Luminol”。
- 不要修改 `official_firmware/`、`output/decrypted/`。
- 不要破坏 `0x062BA1FE == 0xDF19`。
- 不要改 `luminol_cfg_t` 的 64 B v1 布局。
- 不要让 `qemu/pvc03v.c` 与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 不一致。
- 不要提交 `notes/QEMU_PHASE5_READONLY.md`、`opencode.json`。
- 不要 push。

---

## 8. 建议的下一步顺序

1. **真机 RAM ONLY 验证**：确认 Hub 第 6 行是 RAM ONLY；Save & Exit 是否仍重启/死机。结果决定 NAND commit 是否为唯一触发点。
2. **实现 512 B commit-lite**：只写 eep_ow page 208 的 A/B 两份，保留 `0xDF19`；QEMU 私有 flash + 真机单次验证。
3. **补 `feat_menu_bg_restore_hook()`**：恢复 page compositor / present / eglSwap / 菜单入口站点。
4. **真机 Batch 2/3**：壁纸、SFX、Spec、MemDiag、LUT；全部 RAM ONLY，先不持久化。
5. **块级虚拟 SD**：3 天限时；FAT32/exFAT、挂载/读写/插拔；不追 SDHI 协议级。
6. **NAND 未知项**：真机读 chip ID、erase/坏块/ECC、image3 交接、FTL GC/wear。
7. 更新 `HANDOFF.md`、`luminol/README.md`、`notes/INDEX.md`；本地 commit，不 push。

---

## 9. 一句话交接

Phase 6 功能与 QEMU 回归已完成；真机目前唯一 P0 是 **EEP_OW Save & Exit 的 640 KiB 写入 + lens_hist 污染 + 重启/死机**。当前默认 RAM ONLY、BACK 不自动保存，已把真机风险降到最低。下一步先确认真机 RAM ONLY 是否干净，再实现 512 B commit-lite 和壁纸 hook restore，然后继续真机功能测试与块级虚拟 SD。**
