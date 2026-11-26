# 工作区迁移清单

本文档用于把当前工作区迁移到另一台电脑。原则：**源码/文档/小体积证据入库或单独复制；
大体积原始数据与可重建产物不入库**。

## 1. 必须随工作区复制（不可重建）

| 路径 | 内容 | 备注 |
|---|---|---|
| `official_firmware/` | 官方固件原始包 | 只读，gitignored |
| `output/decrypted/` | 47 项解密产物与 `program.bin` | 只读，gitignored |
| `output/qemu/flash_full.bin` | 132 MiB 全链 NAND 镜像（567 个资源块） | 运行必需 |
| `output/qemu/resource_real.bin` | 真机资源分区只读转储 | 溯源用 |
| `output/qemu/stage6_pairs.bin`、`feed_all.bin` | 资源块映射与真机样本 | 溯源用 |
| `output/qemu/ui_normal_boot.png`、`ui_after_enter.png` | 正常 UI 参考截图 | 验收对照 |
| `output/qemu/osd_final.png`、`osd_final_planeA.bin` | 工厂 OSD 自检证据 | 回归对照 |
| `output/` 根目录下的真机只读转储 | 相机 RAM/资源抓取 | 唯一数据，保留 |
| `third_part_information/` | 个人资料 | gitignored，按需复制 |

## 2. 随 Git 迁移（已入库）

`HANDOFF.md`、`notes/`（不含 `notes/repos/`）、`qemu/`、`tools/`、`payloads/`、
`src/`、`analysis/` 中的文本与脚本、`.devcontainer/`。

检查：

```sh
git status --short
git log --oneline -5
```

当前 HEAD 应包含 `747db8b`（DMP 执行器/2 GiB DDR/26 路 SP804/VD IRQ/硬件按键）
以及本次迁移文档提交。

## 3. 可删除 / 可重建（不要复制）

| 路径 | 原因 |
|---|---|
| `.pylib/`、`.pylib2/` | vendored Python 库；改用容器 venv（含 pyelftools、unicorn） |
| `notes/repos/` | 外部克隆仓库，可重新 clone |
| `analysis/k32/`、`analysis/s5_rootfs*_ram/` | gitignored 解包产物 |
| `output/decrypted_extracted/` | 可重建解包 |
| `output/rea/`、`output/emu/`、`output/decompiled/` | 中间分析产物 |
| `output/qemu/osd_final.ppm` | PNG 已足够（2.2 MiB） |
| `tools_re/qemu-build/` | `qemu/build_qemu.sh` 可重建 |
| `tools_re/qemu-8.2.2.tar.xz` | 可从 qemu.org 下载 |
| `tools_re/ghidra*.zip`、`ghidra_install/`、`ghidra_projects/`、`jdk*/` | 逆向工具链；建议改用容器内 openjdk-21 + 现场下载 Ghidra |
| `/tmp/*` 会话抓取 | 一次性调试产物 |

`tools_re/qemu-8.2.2/` 源码树保留（含 QEMU 补丁），也可从 tar 包重建。

## 4. 新机器重建步骤

```sh
# 1) 进入容器/安装依赖（Dockerfile 已包含 QEMU 构建依赖）
cd /work

# 2) 构建 QEMU（首次会复制 pvc03v.c、打 3 个补丁、configure）
./qemu/build_qemu.sh

# 3) 正常 UI 回归
tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1

# 4) 工厂 OSD 自检回归
tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1
```

## 5. 迁移后检查

- `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 无输出。
- `git status --short` 干净。
- 正常 UI 截图与 `output/qemu/ui_normal_boot.png` 逐像素一致。
- 工厂自检 Plane A 前 2,949,120 字节与 `output/qemu/osd_final_planeA.bin` 一致。

## 6. 当前已知问题

正常 UI 已逐像素渲染；QMP `enter` 已被 guest 按键轮询器读到（中心键
`pressed=1/0`），但“请设置时区”弹窗尚未前进。下一步见 `HANDOFF.md`
“Still open / next work”。
