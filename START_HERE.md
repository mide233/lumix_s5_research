# START HERE — 5 分钟上手卡

<!-- facts: luminol_bin_size=34488 luminol_bin_crc32=0xc8eddded -->
> 本页由 `make doctor`(`docs.integrity`)自动校验:上面的 facts 标记必须与 `output/luminol/LUMINOL.BIN` 一致,重编译后忘改本页会直接 FAIL。
> **读文档的规则**:一次只读一个文件的指定章节(见 §5 路由表),不要通读 `notes/`(共 ~740 KB)。

## 1. 这是什么

**Luminol** = 松下 LUMIX **DC-S5**(V2.90)的自定义固件研究项目:
- 一个 1,382 B 常驻 **SD 模组加载器**(`0x06351000`)+ 从 SD 卡加载的 `LUMINOL.BIN` 控制中心(壁纸/自定义音效/规格解锁/3D LUT/调试报告)。
- 一个全系统 **QEMU `pvc03v`** 模拟器(跑官方固件链),用来在不碰真机的情况下做回归。
- 完整解密 + 重建的参考源码、防砖/救砖手册。

## 2. 铁律(违反即停,先问人)

1. **不改** `official_firmware/`、`output/decrypted/`;**不刷 NAND**(`loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`);**不 `git push`**。
2. `qemu/pvc03v.c` 必须与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **逐字节一致**(doctor 检查)。
3. `notes/QEMU_PHASE5_READONLY.md` 保持**未追踪**(doctor 检查)。
4. 不要调用官方 `0x068324CB`(640 KiB 提交,曾污染 `lens_hist` 并致真机重启);持久化只走 SD / RAM 影子 / 512 B `commit-lite`。
5. 不动 `luminol_cfg_t`:`sizeof==64`、`version==1`、哨兵 `0x062BA1FE==0xDF19`。
6. 模块 `__bss_end < 0x06380000`;固定 scratch 地址必须登记;**`0x0F000000..` 与 `0x8F000000..` 是同一块 DRAM**,且 `0x8F000000..0x8F800000` 是官方活跃音频池,**不能随便当测试内存用**。
7. 测试只用 `/tmp` 下的私有 flash 副本(`prepare_private_flash()`);测试里不得硬编码模块 `.bss` 地址(用 `elf_symbols()`)。
8. 只做本地 commit;结论必须带证据标签:**【已实测】/【代码推导】/【待验证】**。

## 3. 当前状态(仓库 HEAD)

| 项 | 值 |
|---|---|
| `LUMINOL.BIN` | 34,488 B,payload 36,444 + BSS 7,335,`CRC32=0xc8eddded`,`__bss_end=0x0637EB03`,余量 5,373 B |
| 持久化(默认) | `persist_mode=2` **SD + AUTO**:瞬时写 `\LUMINOL\LUMINOL.CFG` + 官方 `eep_ow` RAM 影子,**0 次直接 NAND 写**;`1`=RAM ONLY;`0`=显式 512 B EEP LITE(仅 `L=109/110`) |
| 回归 | `make doctor` 全 PASS;`make test-qemu` 5/5 PASS(phase2/commit-lite/menu/phase5/phase6) |
| 真机 | 真机安装的是 **Phase 4(3,640 B)**;Phase 5/6/SD+AUTO 真机测试中(已发现并修复 1 个 Hub 重入锁死,见 DEBUG_CARDS C4) → 见 [REAL_HARDWARE_TEST_PLAN.md](notes/REAL_HARDWARE_TEST_PLAN.md) |
| 未决 | 真机验证 SD+AUTO(首次建目录/拔电池恢复/关机同步);QEMU 无 SDHI,SD 路径仅用 Cortex-A7 内存 VFS mock 验证 |

## 4. 六条命令(在 `/work`)

```sh
make doctor           # <2 s 静态预检,必须先全 PASS
make module           # 零警告重建 LUMINOL.BIN
make repro            # 最小复现(PHASE=p6|p5),调试迭代用这个
make test-commit-lite # 持久化 NAND 迹证明(~16 s)
make test-wallpaper   # 壁纸解码器:JPEG 各采样格式 + BMP + 拒绝用例(~150 s,首跑)
make test-qemu        # 全部 5 套规范回归(~5.5 min;不是迭代循环,失败即停)
make docs-check       # 文档链接/孤儿/facts 校验
```
失败会生成 `/tmp/luminol_failures/<ts>_<suite>_<rc>/`,先看其中的 `SUMMARY.md`。

## 5. 任务路由表(只读右列的指定章节)

| 我要… | 读这个 | 章节 |
|---|---|---|
| **排错 / 某测试挂了** | [DEBUG_CARDS.md](notes/DEBUG_CARDS.md) | 按症状找卡片 |
| 跑/写测试、理解 SVC/GDB 协议 | [LUMINOL_DEV_HARNESS_AND_ASSETS.md](notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md) | §1 工作流、§3 协议 |
| 新增功能、需要内存/scratch | [LUMINOL_STABILITY_PLAYBOOK.md](notes/LUMINOL_STABILITY_PLAYBOOK.md) | §0.3 六铁律、§1 内存图、§12 速查、§9 提交清单 |
| 改保存/配置/持久化 | [OFFICIAL_SETTINGS_PERSISTENCE.md](notes/OFFICIAL_SETTINGS_PERSISTENCE.md) | §0 结论、§14 SD+AUTO |
| 改模块代码/ABI | [luminol/README.md](luminol/README.md) + `luminol/include/luminol_api.h` | 全文(短) |
| 刷机/改固件/救砖 | [RECOVERY_AND_SAFETY.md](notes/RECOVERY_AND_SAFETY.md) | **全文必读** |
| **使用某功能 / 准备真机测试**(壁纸、自定义音、LUT…) | [LUMINOL_USER_GUIDE.md](notes/LUMINOL_USER_GUIDE.md) | 对应功能章节 |
| 真机验证 | [REAL_HARDWARE_TEST_PLAN.md](notes/REAL_HARDWARE_TEST_PLAN.md) | Batch 1 起 |
| 查某个固件地址/子系统 | [DC_S5_FIRMWARE_KNOWLEDGE_MAP.md](notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) | §0 排障清单、§8 地址索引 |
| 查 NAND/FTL/擦写 | [NAND_CONTROLLER_AND_LAYOUT.md](notes/NAND_CONTROLLER_AND_LAYOUT.md) | §0、§5、§7 |
| 两文档冲突时 | [VERIFIED_FACTS.md](notes/VERIFIED_FACTS.md) | 以它为准 |
| 找任何其它文档 | [notes/INDEX.md](notes/INDEX.md) | 分层目录 |

## 6. 仓库地图

| 目录 | 内容 |
|---|---|
| `luminol/` | **主产品代码**:`firmware/`(常驻 stub)、`mod/`(控制中心,6 个 C 模块)、`include/`(ABI/cfg) |
| `tools/` | 测试基础设施(`luminol_test_{support,doctor,runner}.py` + 6 个套件)、打包器 `mk_*.py`、相机 USB 工具;见 [tools/README.md](tools/README.md) |
| `qemu/` | `pvc03v.c` 模拟器源与构建/运行脚本;见 [qemu/README.md](qemu/README.md) |
| `notes/` | 全部知识库(`INDEX.md` 为入口;`archive/` 为历史) |
| `src/` | 14 模块固件重建参考源码 |
| `payloads/` | Service-USB 暂存载荷(`s5_upd_*.c`) |
| `analysis/` | 分区/psm 类型表 JSON |
| `output/`(gitignore) | 构建产物、解密分区、QEMU flash、真机转储(**唯一数据,勿删**) |
| `official_firmware/`(gitignore) | 官方包(**只读**) |
| `playground/`、`third_part_information/`、`tools_re/` | 外部参考仓库/截图/QEMU 源码与 Ghidra(**不要在其中开发**) |

## 7. 给小上下文模型的工作方式

1. 开工先 `make doctor`;不过就先修它,**不要**启动 QEMU。
2. 一个假设一次实验;**连续两次假设失败 → 停止改代码**,加 telemetry 或读反汇编。
3. 先落盘证据再断言;失败现场在 `/tmp/luminol_failures/`。
4. 改了模块 → `make module && make doctor`;改了测试 → 先单跑该套件再跑 `make test-qemu`。
5. 收尾:`make doctor`、`make docs-check`、`git status`(确认只含预期文件)。
6. 新增知识 **写进现有文档对应章节**,并在 `notes/INDEX.md` 登记;不要新建"交接/审计/总结"类散文。
