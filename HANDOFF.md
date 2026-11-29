# HANDOFF — 当前交接(精简版,2026-11-29)

> 先读 [`START_HERE.md`](START_HERE.md)(铁律/命令/路由)。排错 → [`notes/DEBUG_CARDS.md`](notes/DEBUG_CARDS.md)。完整文档地图 → [`notes/INDEX.md`](notes/INDEX.md)。
> 本文只放**会变的东西**:现状、未决项、下一步。稳定的硬件/QEMU 事实在 [`notes/QEMU_HW_MODEL_FACTS.md`](notes/QEMU_HW_MODEL_FACTS.md);本文精简前的 32 KB 全文在 [`notes/archive/HANDOFF_FULL_2026-11-29.md`](notes/archive/HANDOFF_FULL_2026-11-29.md)。

## 1. 目标与里程碑

1. 在本地 QEMU `pvc03v` 中端到端运行官方 DC-S5 固件(UI/菜单/回放/按键)。**已完成**。
2. 安全、可重复、QEMU 验证的自定义固件流程(官方菜单刷机 + 可回滚到官方 V2.90)。**已完成并真机验证(2026-11-27)**:方案 B 4 字节验签补丁、官方菜单零 USB 刷入、四条救砖通道均真机实测,见 [`notes/RECOVERY_AND_SAFETY.md`](notes/RECOVERY_AND_SAFETY.md)。
3. Luminol 常驻 SD 加载器 + 控制中心。**加载器与 Phase 4 已真机验收;Phase 5/6/SD+AUTO 仅 QEMU 验证**。

## 2. 真机现状 vs 仓库 HEAD(必须分开写)

| | 真机当前 | 仓库 HEAD |
|---|---|---|
| 固件 | `Ver.2.0` + 方案 B + 1,382 B 常驻 stub(`CRC32=0x3d402b2f`,`output/luminol/S5___V20_luminol.bin`) | 同(stub 未改,无需重刷) |
| `LUMINOL.BIN`(SD 根目录) | **Phase 4**,3,640 B | **34,488 B**,`CRC32=0xc8eddded`,5 功能 + 调试报告 |
| 持久化 | 旧版直调 `0x068324CB`(会污染 `lens_hist`,已弃用) | **SD-only**:64 B `\LUMINOL\LUMINOL.CFG`,退出即存,**0 NAND 写、不碰 `eep_ow` 影子** |

> 换 `LUMINOL.BIN` 只需拷贝到 SD 卡根目录(无需刷机);按住 `Q.MENU` 或拔 SD 卡即回到原厂行为。

## 3. 更早一轮(2026-11-29)已完成并提交

- **官方设置持久化研究**【已实测】:官方改时区/语言**0 次 NAND 写**(只改 RAM `eep_ow` 影子),关机 `0x066BFE9A` 才一次性刷盘;官方 FTL 每次会话关闭都补齐整 64 页块并擦旧块 → 任何单次 512 B NAND 写都≈64 页编程+1 擦除。详见 [`OFFICIAL_SETTINGS_PERSISTENCE.md`](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) §14。
- **`SD + AUTO`(`persist_mode=2`,默认)**:瞬时写 `\LUMINOL\LUMINOL.CFG` + 同步 RAM 影子,0 直接 NAND 写;`BACK` 有未保存改动时自动保存(不碰 NAND);启动 `cfg_load_best()` 取 SD 与 `eep_ow` 中 `save_count` 较大者。
- **缺陷修复**:`ui_sd_open()` 写模式误用 `disp=2`(应为 `1=CREATE_ALWAYS`)→ 真机无法新建配置文件;退出 Hub 后残留 `SET` 事件导致立即重入 → 加 1 s 冷却。
- **历史版本安全审计**【已实测】:所有 Luminol 历史版本**从未触碰**出厂校准数据(`eep_adj`/`eep_fix`/`ninsho_db`/`wifi_info`/`loader*`/`dram_sleep`);只有 `lens_hist` 被污染过,真机原值全 `0x00`,可 100% 恢复。
- **测试基础设施**:`commit-lite` 扩为 4 例(含 Cortex-A7 内存 VFS mock);`gdb_call` 保存恢复 `r12`;mock 夹具移出活跃音频池;Hub 导航抗回绕;phase6 去固定 sleep。根因记录见 [`DEBUG_CARDS.md`](notes/DEBUG_CARDS.md) C2–C5。
- **验证**:`make doctor` 全 PASS;`make test-qemu` 5/5 PASS(phase2 90 s / commit-lite 17 s / menu 56 s / phase5 102 s / phase6 63 s)。

## 4. 未决项与下一步(按优先级)

| P | 事项 | 说明 |
|---|---|---|
| **P0** | **真机验证 SD-only** | 按 [`REAL_HARDWARE_TEST_PLAN.md`](notes/REAL_HARDWARE_TEST_PLAN.md) Batch 1:拷 34,488 B `LUMINOL.BIN` → 改一个选项按 BACK 退出 → 看 SD 上是否生成 `\LUMINOL\LUMINOL.CFG`(64 B,失败应回退 `\LUMINOL.CFG`)→ 拔电池冷启动确认设置恢复 → 正常关机后再冷启动,确认设置**仍然**在(证明没丢、也没依赖 NAND)。**这是唯一没被 QEMU 覆盖的主路径**(QEMU 无 SDHI,只有 VFS mock) |
| P1 | QEMU 虚拟 SD(块级 SDHI,`0x7C300000`) | 让 SD 路径、`REPORT.TXT`、壁纸/WAV/LUT 文件加载在 QEMU 中走真实 VFS,而非 mock |
| P1 | 验证官方关机刷 RAM 影子 | QEMU 虚拟电源开关(`0x7F03E010=2`)在 `PVC03V_SKIP_PARK=1` 下不触发 `0x066BFE9A`;需另想办法观测关机路径是否把 `0x062A0000` 刷到 NAND |
| P1 | 真机 Batch 2/3 | 壁纸开关、SFX、Spec Unlocker、Debug Report 导出、24 MP LUT 耗时 |
| P2 | NAND 剩余未知 | 芯片 ID(`0x08AA6E33/34`)等,见 [`NAND_CONTROLLER_AND_LAYOUT.md`](notes/NAND_CONTROLLER_AND_LAYOUT.md) §8 |
| P2 | Phase 7+ | 配置驱动热补丁框架、OSD 叠层/快捷菜单、录像/按键增强;QEMU 外设深化;深层 RE 待办(见 INDEX §7) |

## 5. 已知注意事项

- `menu`/`phase5` 对时序敏感;已内置有界等待与重试,**不要加固定 sleep**。
- QEMU 约 100 s 后会弹"请关闭相机再打开"(缺 SDHI 媒体事件),模块在 QEMU 模式下已绕过;**真机无此问题**。
- `output/` 内的真机转储(`s5_*_ram.bin`、`s5_flash_*.bin`)是**唯一数据**,不可再生。
- 大文件(`output/`、`tools_re/`、`official_firmware/`)均 gitignore;不要入库。

## 6. 构建 / 运行速查

```sh
make doctor && make module && make test-commit-lite     # 日常迭代
make test-qemu                                           # 提交前全量(~5.5 min)
cp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c && (cd tools_re/qemu-build && ninja qemu-system-arm)   # 改了模拟器后
tools/s5_qemu_run.py --tag ui --seconds 45 --env PVC03V_DMP_TRACE=1                                       # 正常 UI 冒烟
./qemu/run_full.sh /tmp/s5.uart                          # 交互会话(QMP /tmp/pvc03v.qmp;PVC03V_VNC=:1)
```
