# Luminol（鲁米诺）— LUMIX DC-S5 Resident SD Modloader & Modules

极简绿区常驻 SD 自定义二进制加载器（Stub 仅 **1,382 字节**，`data=0, bss=0`，`once_flag` 锁存槽位于随 NAND 同步复位的 `0x06351FF0`）。一次性经官方菜单装入后，开机自动从 `a:\LUMINOL.BIN`（或槽 2 `b:\LUMINOL.BIN`）加载并校验 `LMNL` 模块执行，实现运行时热修改原厂固件、自定义控制中心菜单与官方级持久化设置；**拔卡重启**或**开机按住 `Q.MENU`** 即可 1 秒回到纯净原厂状态。

完整架构设计与逆向定址总账见 [`notes/SD_MODLOADER_PLAN.md`](../notes/SD_MODLOADER_PLAN.md)。

## 目录结构（固件构建与模块开发分离）

```
luminol/
├── Makefile                 # 顶层编排：一键构建 firmware + mod
├── include/                 # 公共 ABI 与配置持久化头
│   ├── luminol_api.h        #   LMNL 64B 容器头、诊断区 0x8F300000、luminol_ctx_t
│   └── luminol_cfg.h        #   Luminol 设置结构（LMCF + CRC32，SD-only：\LUMINOL\LUMINOL.CFG）
├── firmware/                # 固件侧构建（刷机包 / 常驻 Stub / 零刷机预演）
│   ├── Makefile             #   all (stub + dryrun) / upd (打包 S5___V20_luminol.bin)
│   ├── luminol_stub.c/.ld   #   1,382 B 绿区常驻加载器（0x06351000，once_flag @ 0x06351FF0）
│   └── luminol_ram_dryrun.c/.ld # Phase 3A 零刷机 RAM 预演触发器（0x06370800）
└── mod/                     # SD 卡可热插拔模块开发（输出 output/luminol/LUMINOL.BIN）
    ├── Makefile             #   默认 MOD=mod_luminol_menu（多文件编译，可指定 MOD=mod_hello）
    ├── luminol_mod.ld       #   模块链接脚本（基址 0x06374000；到官方运行期红线 0x06380000 仅 48 KiB，当前余量 5,157 B）
    ├── ui_gfx.c/.h          #   DMP 960x640 图元、原厂 FDL 矢量字体、按键/电源轮询与 VFS 封装
    ├── feat_menu_bg.c/.h    #   Phase 5/6 功能 1：官方主菜单半透明写真壁纸（按需挂钩 + 6/6 原半字恢复）
    ├── feat_sfx.c/.h        #   Phase 5 功能 2：28 槽位自定义 WAV 提示音管理与 LMXTSLOT 分配器
    ├── feat_spec_unlock.c/.h#   Phase 5 功能 3：6K 3:2 片门全开 / 5.9K 16:9 / 不限时录制解锁
    ├── feat_debug_report.c/.h # Phase 5 功能 4：调试报告（STATUS/SOUND TABLE，导出 REPORT.TXT）
    ├── feat_lut.c/.h        #   Phase 6：机内实时 3D LUT 直出（.CUBE/.VLT → 0xBEEF，CDU Hook）
    ├── mod_luminol_menu.c   #   多页控制中心主入口 + 开机自动应用 + SD-only 持久化
    └── mod_hello.c          #   最小参考验证模块
```

## 快速命令

```sh
# 1. 一键编译 firmware（Stub + dryrun）与默认模块 LUMINOL.BIN（mod_luminol_menu）
make -C luminol

# 仅编译 LUMINOL.BIN（修改模块后热迭代，无需重编固件）
make -C luminol/mod
# 或切换编译最小测试模块：
make -C luminol/mod MOD=mod_hello

# 2. 打包官方菜单固件安装包（Plan B + Luminol Stub + Ver.2.0 + 菜单「原神，启动!」）
make -C luminol/firmware upd

# 3. 检查任意 LUMINOL.BIN 头与 CRC32
python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN

# 4. 静态门禁与 QEMU 端到端验证（推荐经根 Makefile 入口运行）
make doctor                  # 静态门禁（BSS 红线、64 B g_cfg、scratch、hook、pvc03v 双份一致）
make repro                   # 最小 P6 复现探针（默认迭代入口）
make test-commit-lite        # 512 B commit-lite vs RAM ONLY NAND 写入验证
make test-phase5             # Phase 5：4 大扩展功能 + 壁纸 6/6 hook 恢复 + 零渗透验证
make test-phase6             # Phase 6：3D LUT 直出 + eep 哨兵
make test-menu               # Phase 4：控制中心菜单 Hook + eep_ow 校验
make test-phase2             # Phase 2：红区审计 + Cortex-A7 7 用例 + UI/OSD 回归
```

## Phase 5：多页 Luminol Control Center 四大运行时功能

当前 `output/luminol/LUMINOL.BIN`（**34,488 B**，payload 34,420 B + BSS 9,575 B，`__bss_end=0x0637EBDB`，距红线余量 5,157 B，`CRC32=0xc8eddded`，加载基址 `0x06374000`，纯 SD 卡热加载、**零 NAND 重刷**，保持 64 B v1 `LMCF` 布局与 `0x062BA1FE == 0xDF19` 哨兵兼容）提供 Phase 5 四项 + Phase 6 LUT 直出，共 5 个功能页（Phase 5 详述见 [`notes/LUMINOL_PHASE5_PLAN.md`](../notes/LUMINOL_PHASE5_PLAN.md)，Phase 6 见 [`notes/LUMINOL_PHASE6_LUT_PLAN.md`](../notes/LUMINOL_PHASE6_LUT_PLAN.md)，持久化研究与设计见 [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](../notes/OFFICIAL_SETTINGS_PERSISTENCE.md)）：
- **SD-only 持久化（0 NAND 写）**：配置只写 SD 卡 `\LUMINOL\LUMINOL.CFG`（64 B v1 `LMCF` + IEEE CRC32）；**不写 NAND，也不写 `eep_ow` 内存影子**（官方关机路径 `0x066BFE9A` 会把那块 640 KiB 刷进 NAND）。BACK / `Q.MENU` / 电源开关任一方式退出时，若有改动即保存；Hub 里不再有"保存"行。启动优先级：SD 文件 → 只读一次旧影子（升级迁移）→ 出厂默认。详见 [`notes/OFFICIAL_SETTINGS_PERSISTENCE.md`](../notes/OFFICIAL_SETTINGS_PERSISTENCE.md) §16。

1. **官方菜单美化（Menu Wallpaper）**：
   - 将任意基线 `.JPG`（或 24-bit `.BMP`）放入 SD 卡 **`\LUMINOL\MENU_BG.JPG`**（或 `MENU_BG.BMP`），在子页点击 **Reload** 并开启开关即可在官方主菜单叠加半透明照片（支持 15%/25%/35%/50% 透明度、默认 `BG-BLEND` 保留锐利文字与图标 / `UNIFORM` 全局半透两种模式，内置 150×100 实时预览缩略图；实时取景与回放零污染）。
2. **相机提示音自定义（Custom SFX）**：
   - 将 16-bit PCM `.WAV`（单/立体声，8–96 kHz，板载自动混缩并重采样至 44.1 kHz 单声道，最长 3 秒）放入 **`\LUMINOL\SFX\00.WAV` ~ `27.WAV`**（或通用 **`\LUMINOL\SFX\CUSTOM.WAV`**），支持 28 个槽位独立/批量替换（兼容 `Lumix_Tool` `LMXTSLOT` + 2 KiB 全零静音尾）、真机实时试听（右方向键）及单项/全部无损还原原厂音效。
3. **拍摄 / 录制规格解锁（Spec Unlocker）**：
   - 严格校验 MC801 V2.90 特征锚点后在易失性 RAM 中热打入补丁，解锁 **Open Gate 6K 3:2（5952×3968 23.98p 10-bit HEVC MOV）**、**5.9K 16:9（5888×3312 23.98p 10-bit HEVC MOV）** 以及 **全受限模式不限时录制**（`0x068261B6` 经 4 核缓存同步）；支持一键还原原厂与开机自动应用。
4. **调试报告（Debug Report，取代原内存诊断页）**：
   - STATUS 标签：构建标识、模块加载地址/大小/来源盘、机身版本、保存次数、全部设置项、LUT 状态与烘焙计数、规格解锁锚点校验、壁纸状态、重入抑制遥测；SOUND TABLE 标签：哪些音效槽指向 Luminol 内存及其地址/长度。按 `SET` 导出 → **`\LUMINOL\REPORT.TXT`**，用户可直接把该文件附在反馈里。原 8 MiB 热力图仅服务开发者调内存分配，已删除（扫描函数随之移除）。

## Phase 6：机内实时 3D LUT 直出

在 Phase 5 的 4 项功能之上，当前模块新增第 5 个功能页 **`LUT 直出 / 3D LUT Direct`**（Hub 第 5 行，共 6 行）：

- **三种渲染引擎**：
  - `FAST YUV`：9×9×33 预烘焙 YUV 表 + 三角/四面体插值，适合实时取景；
  - `LOSSLESS`：9³ RGB 查找 + BT.601 转换，保留最高色阶精度；
  - `BW`：当 LUT 对角线为灰度时自动走 256 级亮度表，UV 直接清零。
- **导入格式**：SD 卡 `\LUMINOL\LUT\SET1.CUBE` ~ `SET4.CUBE`（也支持 `.CUB`/`.VLT`），或使用内置 `CINEWARM`、`BW_HC` 预设；写入严格限制为 2,920 B `0x0001BEEF` 硬件格式，不触碰每个槽位 `+0xBFE` 的 eep_ow 哨兵。
- **运行时 Hook**：将 CDU 入口 `0x068243C0` 替换为 4 B Thumb-2 `B.W` 到 Luminol trampoline，处理 NV16 后在 `0x068243C5` 回到原函数；关闭开关即恢复原指令。
- **回放防二次叠加**：`0x066AE770` 的 `13D0 → 13E0` 补丁，避免回放 JPEG 再次套用 LUT。
- **持久化**：`lut_enable/lut_mode/lut_playback_fix` 位于 64 B `LMCF` 的 `+0x20..+0x22`，随退出保存写入 SD（旧版写在官方 eep_ow 影子，已弃用）。

QEMU 专项验证：

```bash
python3 tools/luminol_phase6_lut_qemu_test.py
# 期望最后一行：PHASE6_LUT_TEST_PASS
```

覆盖 `.cube → 0xBEEF` 逐字节对照、Fast/Lossless/BW 像素级 oracle、跳过条件、缩略图去重、Playback Fix 切换、UI 截图与 eep CRC/`0xDF19` 哨兵。

## 真机使用说明

- 相机已刷入 Luminol `Ver.2.0` 后，只需将 `output/luminol/LUMINOL.BIN` 拷贝到 SD 卡根目录（无需重刷固件），**拔电池冷启动**即可自动加载。
- SD 卡可选资源目录结构：
  ```text
  SD 卡根目录/
  ├── LUMINOL.BIN                 # 必需：Luminol Phase 5+6 控制中心模块
  └── LUMINOL/
      ├── MENU_BG.JPG             # 可选：官方菜单背景图（基线 JPG，或 MENU_BG.BMP）
      ├── REPORT.TXT              # 第 5 行按 SET 导出：调试报告
      └── SFX/
          ├── 01.WAV              # 可选：对焦提示音 1（00.WAV..27.WAV 对应 28 槽位）
          └── CUSTOM.WAV          # 可选：未放置专属编号时的通用自定义提示音
  ```
- 进入方式：**`MENU → 扳手 → 其他 → 原神，启动!`**。
- 安全兜底：开机按住 **`Q.MENU`** 跳过加载，或拔掉 SD 卡重启立即恢复原厂行为；随时可通过官方 `S5___V29.bin` 回滚。
