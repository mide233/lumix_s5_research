# Luminol — LUMIX DC-S5 Resident SD Modloader & SDK

极简绿区常驻 SD 自定义二进制加载器（Stub 仅 **1,314 字节**，`data=0, bss=0`）。一次性经官方菜单装入后，开机自动从 `a:\LUMINOL.BIN`（或槽 2 `b:\LUMINOL.BIN`）加载并校验 `LMNL` 模块执行，实现运行时热修改原厂固件与功能拓展；**拔卡重启**或**开机按住 `Q.MENU`** 即可 1 秒回到纯净原厂状态。

完整架构设计与 Phase 0 逆向定址总账见 [`notes/SD_MODLOADER_PLAN.md`](../notes/SD_MODLOADER_PLAN.md)。

## 目录结构

| 文件 | 作用 |
|---|---|
| `luminol_api.h` | 公开 ABI 头文件：`LMNL` 64 字节容器头、诊断区 `luminol_diag_t`（`0x8F300000`）、上下文 `luminol_ctx_t` |
| `luminol_stub.c` / `luminol_stub.ld` | 常驻绿区加载器 Stub（链接于 `0x06351000`，含 3 槽入口向量、模式守卫、`Q.MENU` 跳过键、VFS 流式读取、IEEE CRC32、BSS 清零、4 核 ARMv7 清缓存与热补丁原语） |
| `mod_hello.c` / `luminol_mod.ld` | 最小参考模块 `LUMINOL.BIN`（链接于 `0x06371000`，验证入口、BSS 清零、诊断槽与 `cache_flush`） |
| `luminol_ram_dryrun.c` / `luminol_ram_dryrun.ld` | Phase 3 真机零刷机 RAM 预演触发器（链接于 `0x06370800`，通过快门半按单次触发 `luminol_try_drive`） |
| `Makefile` | 一键构建 `output/luminol/{luminol_stub.bin,LUMINOL.BIN,luminol_ram_dryrun.bin}` |

## 快速命令

```sh
# 1. 编译 Stub、示例 LUMINOL.BIN 与真机 RAM 预演触发器
make -C luminol

# 2. 打包官方菜单安装包（Plan B + Luminol Stub，机身显示 Ver.2.0 + 菜单「原神，启动!」，外壳版本 0x0281 兼容从 Ver.2.8 直刷）
python3 tools/mk_custom_upd.py --body-ver 0x0200 --pkg-ver 0x0281 --plan-b \
  --luminol output/luminol/luminol_stub.bin --menu-text "原神，启动!" \
  --save-prog output/luminol/program_v20_luminol.bin \
  -o output/luminol/S5___V20_luminol.bin

# 3. 运行 Phase 2 QEMU 三道门禁（红区审计 + Cortex-A7 7 用例 + UI/OSD 回归）
python3 tools/luminol_qemu_test.py

# 4. 检查任意 LUMINOL.BIN 头与 CRC32
python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN
```

## Phase 3 真机上机流程（先零刷机预演，通过后再装机）

1. **零刷机 RAM 预演（0 次 NAND 写入，拔电池 100% 复原）**：
   - 将 `output/luminol/LUMINOL.BIN` 拷入 SD 卡根目录；
   - 相机拨盘「单拍」+ 按住 `AF-ON + PLAY` 进服务模式接 USB 2.0：
     ```sh
     sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py push
     ```
   - 关机（**不要拔电池**），插入 SD 卡正常开机，半按快门 **1 次**，随后切回服务模式核对结果：
     ```sh
     sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py status
     # 预期：Status = 0x4c4d4f4b (LMOK), Module RC = 0x20261127, Mod Diag[0] = 0x314f4c48 ("HLO1")
     sudo /opt/venv/bin/python3 tools/luminol_dryrun_ctrl.py restore
     ```
2. **一次性官方菜单装机**：
   - 预演通过后，将 `output/luminol/S5___V20_luminol.bin`（`Ver.2.0` + `原神，启动!`）与新版 `output/luminol/LUMINOL.BIN`（`min_ver=0x0200`）拷到 SD 卡根目录，通过相机 **`MENU → 扳手 → 其他 → 版本显示 → 固件更新`** 刷入；
   - 此后正常开机即自动加载 `a:\LUMINOL.BIN`（按住 **`Q.MENU`** 开机可跳过），不再需要刷机。
