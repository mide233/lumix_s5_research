# Luminol（鲁米诺）— LUMIX DC-S5 Resident SD Modloader & Modules

极简绿区常驻 SD 自定义二进制加载器（Stub 仅 **1,382 字节**，`data=0, bss=0`，`once_flag` 锁存槽位于随 NAND 同步复位的 `0x06351FF0`）。一次性经官方菜单装入后，开机自动从 `a:\LUMINOL.BIN`（或槽 2 `b:\LUMINOL.BIN`）加载并校验 `LMNL` 模块执行，实现运行时热修改原厂固件、自定义控制中心菜单与官方级持久化设置；**拔卡重启**或**开机按住 `Q.MENU`** 即可 1 秒回到纯净原厂状态。

完整架构设计与逆向定址总账见 [`notes/SD_MODLOADER_PLAN.md`](../notes/SD_MODLOADER_PLAN.md)。

## 目录结构（固件构建与模块开发分离）

```
luminol/
├── Makefile                 # 顶层编排：一键构建 firmware + mod
├── include/                 # 公共 ABI 与配置持久化头
│   ├── luminol_api.h        #   LMNL 64B 容器头、诊断区 0x8F300000、luminol_ctx_t
│   └── luminol_cfg.h        #   Luminol 设置结构（LMCF + CRC32，映射官方 eep_ow +0x1A000）
├── firmware/                # 固件侧构建（刷机包 / 常驻 Stub / 零刷机预演）
│   ├── Makefile             #   all (stub + dryrun) / upd (打包 S5___V20_luminol.bin)
│   ├── luminol_stub.c/.ld   #   1,382 B 绿区常驻加载器（0x06351000，once_flag @ 0x06351FF0）
│   └── luminol_ram_dryrun.c/.ld # Phase 3A 零刷机 RAM 预演触发器（0x06370800）
└── mod/                     # SD 卡可热插拔模块开发（输出 output/luminol/LUMINOL.BIN）
    ├── Makefile             #   默认 MOD=mod_luminol_menu（可指定 MOD=mod_hello）
    ├── luminol_mod.ld       #   模块链接脚本（0x06371000，16 KiB 绿区窗口）
    ├── luminol_font8x8.h    #   可选 8x8 ASCII 位图字体（遗留备用，控制中心已改用原厂 FDL 矢量字体）
    ├── mod_luminol_menu.c   #   Phase 4 控制中心菜单（原厂 FDL 矢量字体 + 官方 eep_ow 持久化）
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

# 4. QEMU 端到端验证
python3 tools/luminol_menu_qemu_test.py   # Phase 4：控制中心菜单 Hook + 官方 eep_ow 持久化
python3 tools/luminol_qemu_test.py        # Phase 2：红区审计 + Cortex-A7 7 用例 + UI/OSD 回归
```

## Phase 4：Luminol Control Center 菜单与官方 `eep_ow` 持久化

`mod_luminol_menu.c`（**3,072 B** `LUMINOL.BIN`，固定 Luminol Cyan 6 项菜单，运行时调用原厂 FDL 矢量字体，保留 v1 `LMCF` 布局兼容）实现了：

1. **官方菜单入口 Hook（`0x068A35A6` `OnlineManual_Enter`）**：
   - 通过 `ctx->hook_thumb_ldr` 10 字节 Thumb-2 补丁接管官方菜单 **`MENU → 扳手（设置）→ 其他 → 原神，启动!`**（原「在线使用手册」条目）。
   - 点击后进入原生 **960×640 `0xRRGGBBAA` 顶向下**鲁米诺控制中心：CPU 直接绘制双缓冲界面布局并调用原厂 **FDL 矢量字体 + DMP OpenVG**（`*(void **)0x0B14BF4C` / `0x072A09B7` / `0x072A09F1` / `0x072A09BF` + `vgFinish` `0x065D92CB`）渲染抗锯齿中英文文本并自动同步 `FB0`/`FB1`；支持真机方向键、左/右/`MENU/SET`、`Block 1 ch 6` `BACK` 键与 `0x7F081000` 电源开关即时响应、`Focus Beep Mute` 实时静音（修改 `0x06E35100` 音频表），退出后完整恢复 OpenVG 状态并无损返回原厂菜单。
2. **与原厂设置完全一致的持久化机制（官方 `eep_ow` A/B 双槽 NAND）**：
   - 复用官方 `eep_ow_a` / `eep_ow_b` 128 KiB A/B 乒乓用户设置区中完全未使用的空闲扇区 **`+0x1A000`**（RAM 镜像 `0x062BA000..0x062BA1FD`，510 字节），**严格保留扇区尾 `+0x1FE` 官方哨兵魔数 `0xDF19`**。
   - 保存时写入带 `"LMCF"` 魔数与 IEEE CRC32 的 `luminol_cfg_t`，随后直接调用官方提交函数 **`s5_eep_ow_commit_save()`（`0x068324CB`）**，通过官方互斥锁、198 扇区哨兵校验与 A/B 乒乓写入机制安全落盘至 NAND，重启与拔电池后自动恢复。

## UI 优化进展（2026-11-27）

- **Phase 1（已完成并回归通过）**：移除 `Menu Accent Theme` 行，固定 Luminol Cyan；`MENU_ITEM_COUNT` 7→6，保存行索引 6→5；`luminol_cfg_t.menu_theme` 保留为 deprecated 兼容字段，不改 v1 `LMCF` 布局/CRC、不触碰 `0x062BA1FE == 0xDF19` 哨兵。
- **Phase 2（已完成并回归通过 — 方案 A）**：成功打通原厂全局 FDL 矢量字体与 OpenVG/DMP 渲染链（`0x0B14BF4C` / `0x065DAAB5` / `0x072A09B7` / `0x072A09F1` / `0x072A09BF`），去除编译期 8×8 字体表，`LUMINOL.BIN` 缩减至 3,072 B 且天然支持抗锯齿 ASCII/UTF-8 中文。详见 [`notes/LUMINOL_UI_FONT.md`](../notes/LUMINOL_UI_FONT.md)。

## 真机使用说明

- 相机已刷入 Luminol `Ver.2.0` 后，只需将 `output/luminol/LUMINOL.BIN` 拷贝到 SD 卡根目录，**拔电池冷启动**即可自动加载。
- 进入方式：**`MENU → 扳手 → 其他 → 原神，启动!`**。
- 安全兜底：开机按住 **`Q.MENU`** 跳过加载，或拔掉 SD 卡重启立即恢复原厂行为；随时可通过官方 `S5___V29.bin` 回滚。
