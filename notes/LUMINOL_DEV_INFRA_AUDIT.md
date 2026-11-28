# Luminol / S5 开发测试基础设施审计

> 日期：2026-11-29
> 范围：`tools/`、`qemu/`、`luminol/`、根 Makefile、文档与提交卫生
> 性质：**低风险基础设施审计 + 本轮已落地的代码/文档**。不修改 Phase 6 行为代码，不改 QEMU 或测试时序，不提交、不 push。
> 配套：[`LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md)（协议/产物/地址）、[`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)（内存所有权与失效模式）。

---

## 0. 第一目标：不再用一个 P5/P6 问题盲试 20+ 小时

本审计的第一目标不是“把 CI 做全”，而是**把定位成本压到可预算的范围**。基础设施必须让开发者在任何一次失败后立刻拿到：

1. 失败发生在哪一层（静态/最小复现/canonical/真机）；
2. 当前假设对应的最小输入；
3. 失败瞬间的 guest 状态、像素统计、符号、flash 路径和 SHA-256；
4. 一条可重复执行的命令，而不是“再跑一遍看看”。

### 0.1 时间盒（硬性建议）

| 阶段 | 预算 | 超时动作 |
|---|---:|---|
| 首次定位 | **45 min** | 停止改参数；保存 failure bundle；写一条可检验的假设 |
| 最小复现 | **60 min** | 停止盲试；把现场、bundle、已排除项写入交接 |
| 修复验证 | **30 min** | 只跑最小复现 + doctor；不跑 canonical |
| canonical 回归 | **2 次完整跑** | 最小复现通过后才允许；两次结果都记录 |

超过预算仍没有“单一变量”的结论，必须停止，不允许继续扫参数、改魔数、反复重启 QEMU。

### 0.2 分层测试模型

| 层 | 命令 | 验证什么 | 是否可作为验收 | 典型耗时 |
|---|---|---|---|---|
| L0 静态 | `make doctor` | 产物、BSS/红线、cfg、scratch、hook、flash、资产、卫生 | 前置门禁，不是功能验收 | <2 s |
| L1 最小复现 | `make repro` / `make repro PHASE=p5` | **只验证当前一个假设** | **否** | 40–90 s |
| L2 canonical QEMU | `make test-qemu`（或单个 `test-phaseN`） | 完整功能/回归 | **是（仅 QEMU 层）** | 数分钟到数十分钟 |
| L3 真机 | 文档化清单（§6） | 真实硬件、掉电、NAND、SD、面板 | **是（最终）** | 人工 |

**边界规则**：

- `make repro` 是默认迭代入口；它通过**不代表**功能通过，必须在报告中明确写“minimal only”。
- `make test-qemu` 是 canonical，必须在最小复现通过后运行；失败时 runner 自动生成 failure bundle 并停止。
- canonical 不得退化成“只跑最小复现”；最小复现也不得替代 canonical。
- 任何 QEMU 结论都必须标注“QEMU 通过 ≠ 真机通过”（§6）。

---

## 1. 入口清单（构建 / 测试 / 维护）

### 1.1 构建与打包

| 入口 | 作用 | 副作用/前置 |
|---|---|---|
| `make module`（根）→ `make -C luminol/mod clean all` | 零警告重建 `LUMINOL.BIN`；`-Werror`；链接脚本 `0x06374000`、BSS 红线 | 写 `output/luminol/`；需 `arm-none-eabi-gcc` |
| `make -C luminol/firmware` | 1,382 B resident stub + RAM dry-run | 写 `output/luminol/` |
| `make -C luminol/firmware upd` / `make package` | 生成 V2.0 UPD + `program_v20_luminol.bin` | 写 `output/luminol/`；不刷机 |
| `./qemu/build_qemu.sh` | 打 patch、安装 `pvc03v.c`、构建 `qemu-system-arm` | 写 `tools_re/`；首次较慢 |
| `qemu/mk_flash_full.py` | 从真机只读转储合成 132 MiB `flash_full.bin` | 写 `output/qemu/`；只读官方源 |
| `tools/mk_luminol.py` | LMNL 64 B 头 + payload + CRC32；`--inspect` | 写目标文件；`--elf` 自动取地址 |
| `tools/mk_custom_upd.py` | Plan B UPD 重打包（CRC32+SHA-256） | 写 `output/custom_*`；不碰官方文件 |
| `tools/mk_sfx_bin.py` / `mk_custom_v27.py` | 独立 SFX / V2.7 衍生包 | 历史工具，保持可用 |

### 1.2 测试入口

| 入口 | 覆盖 | 私有 flash / 端口 | 备注 |
|---|---|---|---|
| `tools/luminol_test_doctor.py` | 24 项静态/治理检查 | 不启动 QEMU | 失败拒绝跑 QEMU |
| `tools/luminol_minimal_repro.py` | P6 hook/bake/restore；P5 Save & Exit 帧 | 每次无条件 `/tmp` 新副本；12397/12398 | 默认迭代入口，非 canonical |
| `tools/luminol_test_runner.py` | doctor 门禁 + 单套/全套 + failure bundle | 继承各测试 | canonical 失败即停 |
| `tools/luminol_qemu_test.py` | Phase 2 三关：red-zone / stub 7 例 / UI+OSD | 继承 `BASE_ENV`（只读基线） | 45 s UI + 45 s OSD |
| `tools/luminol_menu_qemu_test.py` | Phase 4 菜单 + eep LMCF | `/tmp/p5_menu_verify`（条件复制） | 12369 |
| `tools/luminol_phase5_qemu_test.py` | Phase 5 四功能 + eep + 零渗透 | `/tmp/p5_verify`（条件复制） | 12379 |
| `tools/luminol_phase6_lut_qemu_test.py` | Phase 6 LUT + 跳过条件 + 哨兵 | `/tmp/p6_lut_verify`（条件复制） | 12381 |
| `tools/s5_qemu_run.py` | 定时跑 + 截图 + `--pmem` | 默认基线 `output/qemu/flash_full.bin` | 只读；不要加 `FLASH_ALLOW_WRITE` |
| `tools/s5_svc_selftest.py` | SVC 端到端 + 基线 SHA | 基线只读 | 与 Luminol 无关的通用 QEMU 自测 |
| `tools/run_gdb.sh` | 停在 reset 人工调试 | 基线只读，端口 1234 | `ROOT=/work` 硬编码 |

### 1.3 维护/文档

| 入口 | 作用 |
|---|---|
| `make doctor` / `make check` | 本地快速门禁（不启动 QEMU） |
| `tools/luminol_test_support.py` | guest 状态快照、图片统计、hook 站点快照、SHA-256 |
| `notes/INDEX.md`、`HANDOFF.md`、`notes/LUMINOL_*` | 知识固化与交接 |
| `.gitignore` | 忽略 `output/`、`official_firmware/`、`playground/`、`tools_re/` 等 |
| `git status --porcelain` | 敏感未跟踪文件卫生（doctor 检查） |

---

## 2. 失败自动取证（failure bundle）

### 2.1 触发方式

- `make repro`、`make test-phase6/5/menu/2`、`make test-qemu` 全部经 `luminol_test_runner.py`；**任何非零退出**自动创建：
  `/tmp/luminol_failures/<timestamp>_<suite>_<rc>/`
- 直接运行测试脚本时，`phase5/phase6/menu` 的 `finally` 会调用 `capture_guest_state()`，现场仍在测试自己的 `/tmp/.../guest/`；runner 会把它复制进 bundle。
- runner 先跑 doctor；doctor 失败直接退出码 2，**不启动 QEMU**。

### 2.2 bundle 内容

| 文件/目录 | 内容 |
|---|---|
| `SUMMARY.md` | suite、退出码、是否超时、p5_8d 统计、flash SHA、下一步 |
| `test.log` / `key_lines.txt` | 完整输出 + 断言/EEP/hook/mean 关键行 |
| `doctor.txt` | 失败前 doctor 全文 |
| `guest/<suite>/eep_64.bin` | 失败瞬间 guest EEP 64 B（`0x862BA000`） |
| `guest/<suite>/eep_sentinel_2.bin` | `0x062BA1FE` 哨兵 |
| `guest/<suite>/diag_96.bin` | `luminol_diag_t` 96 B |
| `guest/<suite>/cfg_64.bin` | `g_cfg` 64 B（若有符号） |
| `guest/<suite>/guest_state.json` | EEP 解码、CRC、ctx、hook 字节、`g_swap_hits/g_bg_*/g_lut_*` |
| `images/*.png` | run dir、`/tmp/p5_verify`、`/tmp/p6_lut_verify`、`/tmp/s5_lmn_*` 等截图 |
| `images/image_stats.json` | 每张图 mean、unique colors、关键像素 `(480,300)/(60,355)/(820,24)/(650,520)/(650,440)/(480,320)` |
| `logs/*.err/*.uart/*.gdb` | QEMU stderr、UART、GDB 脚本；单文件上限 8 MiB 并标注截断 |
| `nm.txt` / `nm_key.txt` | ELF 全符号 + `__bss_end/g_cfg/g_ctx/g_lut/g_swap/g_bg/feat_*` |
| `hook_sites.json` | stock `program.bin` 8 个 + `postboot1.bin` 6 个原始 anchor，以及 Luminol 镜像的 version/mount 补丁 |
| `flash.json` | 基线/私有 flash 的路径、大小、SHA-256（不复制 132 MiB 文件） |
| `eep_ow_a_stock_64.bin` / `eep_stock.json` | 出厂模板 `eep_ow_a.bin +0x1A000` 64 B；**明确标注不是运行时 EEP** |
| `git.txt` / `env.txt` | HEAD、status、diffstat、`PVC03V_*`/`LUMINOL_*` 环境 |
| `repro.txt` | 推荐的最小复现/canonical 命令 |

### 2.3 已知边界

- 若失败发生在 SVC 建立之前（QEMU 启动失败、boot 超时），没有 guest 快照；bundle 会写 `guest/<suite>/MISSING.txt` 并保留日志。
- `phase2` 目前只走 runner 的日志/截图取证；guest EEP/diag 捕获尚未接入（P1）。
- 运行时 EEP 只在测试 `finally` 执行到捕获时存在；QEMU 默认 `FLASH_ALLOW_WRITE=0`，NAND 文件本身不会包含运行时 eep 影子。bundle 同时保留“出厂模板”并明确标注，避免把模板误当现场。
- 截图统计使用 Pillow（测试已依赖）；doctor 本身仍是纯 Python stdlib。

---

## 3. `luminol_test_doctor.py` 检查项

### 3.1 逐项说明

| # | 检查 | 类型 | 失败含义 |
|---|---|---|---|
| 1 | `artifacts.mod_elf` | 通用 | `mod_luminol_menu.elf` 缺失/空 |
| 2 | `artifacts.mod_hello` | Luminol Phase 2 | `mod_hello.bin` 缺失（Gate C 需要） |
| 3 | `artifacts.luminol_bin` | 通用 | `LUMINOL.BIN` 缺失/空 |
| 4 | `artifacts.program_luminol` | Luminol | Luminol program 缺失，或与 stock 长度不等（red-zone 比较会失真） |
| 5 | `container.lmnl` | 通用（LMNL） | magic/版本/CRC/payload/BSS/入口/窗口不合法；与 ELF `.text`/`.bss` 不一致 |
| 6 | `bss.margin` | 通用 | `__bss_end >= 0x06380000`，模块 BSS 侵入固件 overlay |
| 7 | `load.redline` | 通用 | `load_addr + payload + BSS` 跨过 `0x06380000` |
| 8 | `cfg.size` | Luminol | `g_cfg` 不是 64 B（LMCF v1/eep 兼容性） |
| 9 | `scratch.registry` | Luminol | 固定 scratch 未登记、超出 8 MiB 池或区间重叠 |
| 10 | `hooks.anchors` | Luminol | 官方 hook 站点被意外修改，或 Luminol 镜像缺 version/mount 补丁 |
| 11 | `qemu.pvc03v_sync` | 通用 QEMU | `qemu/pvc03v.c` 与 vendored 副本不一致 |
| 12 | `tests.flash_tmp` | 通用 | 测试显式 `PVC03V_FLASH` 不在 `/tmp`，或开了 `FLASH_ALLOW_WRITE` 却无私有覆盖 |
| 13 | `assets.focfx_wav` | Luminol Phase 5 | SFX 素材缺失 |
| 14 | `assets.lut_cinewarm` | Luminol Phase 6 | CINEWARM `.cube` 缺失 |
| 15 | `assets.lut_bw_hc` | Luminol Phase 6 | BW_HC `.cube` 缺失 |
| 16 | `assets.loader1` | 通用 QEMU | 启动链 loader1 缺失 |
| 17 | `assets.flash_full` | 通用 QEMU | 132 MiB NAND 镜像缺失 |
| 18 | `assets.ui_baseline` | Luminol Phase 2 | Gate A UI 基线缺失 |
| 19 | `assets.osd_baseline` | Luminol Phase 2 | Gate B OSD 基线缺失 |
| 20 | `tree.no_tmp_scripts` | 通用 | 残留 `tools/_p5_*_tmp.py` / `_p6_*_tmp.py` |
| 21 | `notes.phase5_readonly` | 仓库卫生 | 该文件被 tracked/staged（必须保持 untracked） |
| 22 | `opencode.unstaged` | 仓库卫生 | `opencode.json` 进入 index |
| 23 | `toolchain.arm_none_eabi` | 通用 | gcc/objcopy/nm/readelf/size 缺失 |
| 24 | `env.qemu_binary` | 通用 | `tools_re/qemu-build/qemu-system-arm` 缺失/不可执行 |

### 3.2 当前实测结果（2026-11-29）

```text
24 PASS, 0 SKIP, 0 FAIL
__bss_end=0x0637e1f3 < 0x06380000, margin=7,693 B (7.5 KiB)
g_cfg size=64 B at 0x0637c568
scratch: 5 registered ranges, no overlap, fixed buffers covered
hooks: 8 program anchors stock; postboot1 anchors checked
pvc03v.c: byte-identical
```

### 3.3 符号/地址纪律

- BSS/`g_cfg`/`g_ctx`/`g_swap_*`/`g_bg_*`/`g_lut_*` 必须从 ELF `nm` 动态取；doctor 不硬编码这些地址。
- doctor 里保留的绝对地址只有**官方 V2.90 指令 anchor**（hook 站点、版本槽、哨兵）和**协议/窗口常量**；它们是逆向事实，不是模块 `.bss` 符号。
- 新测试禁止硬编码模块 `.bss` 地址；`LUMINOL_DEV_HARNESS_AND_ASSETS.md` §2.4 的 `syms_from_elf()` 是标准写法。

---

## 4. 统一入口（根 Makefile）

| 命令 | 作用 | 前置 | 耗时/说明 |
|---|---|---|---|
| `make module` | `clean all` 重建 `LUMINOL.BIN`，零警告 | arm-none-eabi 工具链 | <10 s |
| `make doctor` / `make check` | 静态门禁 | 已构建模块/资产 | <2 s |
| `make repro` | 最小复现，默认 P6 | doctor 通过 | 40–90 s |
| `make repro PHASE=p5` | P5 Save & Exit 帧探针 | doctor 通过 | 60–120 s |
| `make test-phase6` | Phase 6 canonical | 最小复现已理解 | 数分钟 |
| `make test-phase5` | Phase 5 canonical | 同上 | 数分钟 |
| `make test-menu` | Phase 4 canonical | 同上 | 数分钟 |
| `make test-phase2` | Phase 2 三关（UI/OSD/stub） | 同上 | 数分钟 |
| `make test-qemu` / `make test-canonical` | phase2 → menu → phase5 → phase6，失败即停 | 最小复现通过 | 数十分钟 |
| `make package` | stub + V2.0 UPD | arm 工具链 + 官方只读源 | 不刷机，只写 `output/luminol/` |

`make test-qemu` 不是迭代循环；它的价值是“最后一次完整回归”，不是“每次改一行就跑”。

---

## 5. 差距分析（P0/P1/P2）

### P0（会直接造成长时间盲试/错误结论）

| # | 差距 | 风险 | 工作量 | 建议 |
|---|---|---|---|---|
| P0-1 | canonical Phase 5/6/menu 仍是**条件复制**私有 flash：第二次跑继承上次 eep 状态 | 高：同一代码两次结果不同，极易误判“偶发” | 1 h | 改为无条件 `copyfile` + 断言 `/tmp` + 断言不等于基线；最小复现已这样做 |
| P0-2 | canonical 仍固定 `time.sleep(22.0)` 等待 boot | 中高：慢机器假失败，快机器时序漂移 | 1–2 h | 逐步替换为 Phase 2 式 body_ver 轮询 + 3 s settle；最小复现已用 readiness poll，canonical 暂不改 |
| P0-3 | `PVC03V_FLASH_ALLOW_WRITE` 只做源码扫描，无运行时基线保护 | 高：一次误加 env 就可能改 `output/qemu/flash_full.bin` | 1 h | 在 `s5_qemu_run.py`/测试启动处断言“若 ALLOW_WRITE 则 FLASH 必须在 /tmp 且不是基线” |
| P0-4 | `phase2` 失败没有 guest EEP/diag 快照 | 中：基础回归失败时现场不足 | 2 h | 把 `capture_guest_state()` 接入 Phase 2 gate C 的 `with Service` 生命周期 |
| P0-5 | `ROOT="/work"` 硬编码（`s5_qemu_run.py`、`s5_svc_selftest.py`、`run_gdb.sh`） | 中：迁移/CI 直接失败 | 30 min | 改为 `os.path.dirname(__file__)` / `dirname $0`；不改测试语义 |

### P1（明显降低效率，但不立即导致错误结论）

| # | 差距 | 建议 |
|---|---|---|
| P1-1 | `qmp_connect`、`nm_symbols`、`send_key`、`screendump_png`、flash 复制逻辑在多脚本重复 | 抽到 `luminol_test_support.py`/共享 testlib；先迁移最小复现，再迁 canonical |
| P1-2 | canonical 测试是单体脚本，不能 `--only` 单检查 | 增加“检查名过滤”或把每个 feature 拆成函数；最小复现已覆盖 P6 hook/P5 save-exit 两条高频路径 |
| P1-3 | 端口/套接字分散硬编码（1234/12345/12369/12379/12381/12391–12398） | 建中央端口表 + doctor 检查重复；最小复现已用 12397/12398 并做 bind 预检 |
| P1-4 | `luminol_qemu_test.py` docstring 仍写 `program_v281_luminol.bin` / `0x0281`，代码是 `program_v20` / `0x0200` | 低风险文档修正；本轮未改，避免扩大 diff |
| P1-5 | `tools/README.md` 缺 Phase 5/6/menu、doctor、minimal/canonical 分层 | 本轮已补“Recommended workflow” |
| P1-6 | `playground/focfx.wav`、LUT `.cube` 在 `.gitignore` 下，干净克隆不可复现 | doctor FAIL + 文档声明素材来源；长期放 `tools/fixtures/` 或 LFS/外部清单 + SHA-256 |
| P1-7 | eep 运行时原始 64 B 仅在测试 finally 捕获；phase2 无 | P0-4 一并解决 |

### P2（体验/长期维护）

| # | 差距 | 建议 |
|---|---|---|
| P2-1 | 无 CI；QEMU/132 MiB/gdb 依赖使公共 CI 不现实 | 自托管 runner 跑 `make doctor` + 每夜 canonical；PR 只跑 doctor |
| P2-2 | doctor 只有文本输出 | 增加 `--json` 供 CI/面板消费；保留文本默认 |
| P2-3 | 无资产 manifest/构建 provenance | 生成 `doctor_assets.sha256` + git HEAD + QEMU 版本；bundle 已记录 SHA |
| P2-4 | QEMU 源码/构建产物无版本 pin | `build_qemu.sh` 记录 tarball SHA-256 到 `tools_re/qemu-8.2.2.sha256` |
| P2-5 | 测试重试/并行策略缺失 | 明确“不自动重试”；失败先 bundle，禁止用重跑掩盖 |
| P2-6 | `make package` 不与 module/doctor 联动 | 增加 `package: doctor` 或文档化“先 module 再 package” |

---

## 6. QEMU 通过 ≠ 真机通过

### 6.1 差异清单

| 维度 | QEMU `pvc03v` | 真机 DC-S5 |
|---|---|---|
| 显示/DMP | 近似 SMAPH-H 光栅器；合成扫描输出 | 真实面板、背光、时序、色彩管理 |
| 启动链 | `mk_flash_full.py` 合成 resource 分区 + 3 处 bring-up shim | 真实 NAND resource、坏块、掉电时序 |
| CDU/JPEG | 测试直接调用 `0x068243C0`，输入合成 NV16 | 真实 sensor/ISP、JPEG 质量、缩略图、回放 |
| eep_ow | 默认 RAM 影子；`FLASH_ALLOW_WRITE=0` 不落 NAND | 真实 A/B NAND commit、掉电、磨损 |
| 按键 | QMP 注入 → 模型 ADC/GPIO → 固件轮询 | 真实 debounce、连击、拨盘/摇杆 |
| SD/VFS | 宿主机模拟文件，挂载时序理想化 | 真实卡、exFAT/FAT32、拔卡/坏卡 |
| USB Service | Unix socket 模拟 `0x5C/0x9B/0x9C` | 真实 `04da:2370`、USB 2.0 限制 |
| 时间 | TCG 墙钟；`sleep`/轮询与负载相关 | 真实 RTOS tick、中断、热/功耗 |

### 6.2 真机复测清单（QEMU 通过后必做）

1. **构建与留档**：`make module`、`make package`；记录 `LUMINOL.BIN`/UPD 的 SHA-256；保留原厂 V2.90 UPD 与 eep 备份。
2. **SD 加载**：`LUMINOL.BIN` 放 SD 根；冷启动（拔电池）验证自动加载；Q.MENU 按住应 100% stock；无卡/坏卡应回退 stock。
3. **菜单/Control Center**：官方菜单入口文案、8 行 Hub、返回/退出、DPAD 全方向；不卡死、不黑屏。
4. **eep 持久化**：Save & Exit → 断电 → 重启；验证 `save_count`、CRC、`0xDF19` 哨兵；A/B 两槽都能恢复。
5. **Phase 5 逐项**：壁纸（仅官方菜单，Live View 零渗透）、28 槽 SFX 实际播放、规格解锁/还原、MemDiag 只读（不要盲目写 8 MiB 池）。
6. **Phase 6 逐项**：V-Log View Assist ON、照片/视频 JPEG 直出、回放不二次叠加、黑白通道、OFF 后 hook 恢复；模式拨盘/回放/缩略图切换不崩。
7. **异常路径**：拍摄中拔卡、休眠/唤醒、低电关机、USB 插入、长按 Q.MENU。
8. **回滚**：官方菜单 V2.90 UPD / 通道 4 盲刷；确认版本、签名路径、SD 启动恢复。
9. **长时间**：菜单/回放/录像各 30 min，观察内存、发热、卡顿、漏帧。
10. **证据**：真机无 UART 时用 Service USB 只读 marker/内存 dump、屏幕照片、版本页；不要把 QEMU 截图当硬件证据。

---

## 7. 本轮已实现（代码 vs 文档）

### 7.1 代码

| 文件 | 变更 | 风险 |
|---|---|---|
| `tools/luminol_test_doctor.py` | 重写为 24 项风险导向检查（产物/容器/BSS/红线/cfg/scratch/hook/pvc03v/flash/资产 SHA/卫生/工具链/QEMU） | 低：只读，不改产物 |
| `tools/luminol_test_support.py` | 新增：guest EEP/diag/cfg/hook/telemetry 快照、图片统计、hook anchor 快照、SHA-256 | 低：失败不抛出 |
| `tools/luminol_test_runner.py` | 新增：doctor 门禁、minimal/canonical 调度、失败自动 bundle、超时/退出码 | 低：不改测试内部时序 |
| `tools/luminol_minimal_repro.py` | 新增：P6 hook/bake/restore（内置 CINEWARM，不 staging 132 KB cube）；P5 Save & Exit 帧探针；readiness poll；无条件私有 flash；端口 bind 预检 | 低：独立进程，不改 canonical |
| `Makefile`（根） | 新增 `module/doctor/repro/test-qemu/test-phase2/5/6/test-menu/package/check/help` | 低：只调用既有命令 |
| `tools/luminol_phase5_qemu_test.py` | 仅在 `finally` 增加 guest 快照调用 | 低：不改 key/时序；失败不抛出 |
| `tools/luminol_phase6_lut_qemu_test.py` | 同上 | 低 |
| `tools/luminol_menu_qemu_test.py` | 同上 + `OUT_DIR` 常量 | 低 |
| `tools/README.md` | Recommended workflow + 新命令/分层说明 | 文档 |

### 7.2 文档

- 本文件：分层模型、时间盒、failure bundle、doctor 表、P0/P1/P2、QEMU vs 真机清单。
- `tools/README.md`：推荐工作流、doctor、minimal/canonical、failure bundle、真机提醒。
- 根 `Makefile` 注释：每个命令的前置/耗时。

### 7.3 本轮明确未改

- 未改 Phase 6 行为代码（`luminol/mod/feat_lut.c` 等）。
- 未改任何 QEMU 机器模型、测试 key 序列/等待时序、canonical 断言。
- 未改 `official_firmware/`、`output/decrypted/`、`notes/QEMU_PHASE5_READONLY.md`、`opencode.json`、`qemu/pvc03v.c`。
- 未提交、未 push。
- 未把 canonical 的条件 flash 复制改成无条件（P0-1，需单独验证重复跑语义）。
- 未接入 Phase 2 guest 快照（P0-4）。
- 未新增 CI（P2-1，需自托管 runner）。

---

## 8. 验证记录

```text
$ python3 tools/luminol_test_doctor.py
Summary: 24 PASS, 0 SKIP, 0 FAIL
Doctor OK — preflight passed.

$ python3 tools/luminol_test_runner.py --suite minimal --phase p6
MINIMAL_REPRO_PASS phase=p6
  - preset CINEWARM -> slot1 ret=0, sentinel 0x717f unchanged
  - hook install: 0x068243C0 patched, play=0xE013
  - frame telemetry magic=0x4C55543B, calls=1, baked=1
  - restore: hook=0xE92D/0x43F0, play=0xD013

$ python3 tools/luminol_test_runner.py --suite minimal --phase p5
MINIMAL_REPRO_PASS phase=p5
  - p5_8d mean≈25.76, unique_colors=14, panel=(220,220,220), top/side=(1,1,1)
```

> 注：P5 最小复现只验证“Save & Exit 回到官方菜单帧”的合成/像素路径，**不**验证壁纸、SFX、规格解锁、MemDiag；这些仍以 Phase 5 canonical + 真机为准。P6 最小复现只验证 hook/bake/restore 与 telemetry，**不**验证 `.cube` 解析、Fast/Lossless/BW 全通道、回放补丁、UI；这些仍以 Phase 6 canonical + 真机为准。

---

## 9. 相关文件

| 路径 | 内容 |
|---|---|
| `tools/luminol_test_doctor.py` | 静态门禁（24 项） |
| `tools/luminol_test_runner.py` | 统一入口 + failure bundle |
| `tools/luminol_minimal_repro.py` | P6/P5 最小复现 |
| `tools/luminol_test_support.py` | guest 快照/图片统计/hook 快照 |
| `Makefile` | `module/doctor/repro/test-qemu/...` |
| `tools/README.md` | 推荐工作流 |
| `notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md` | SVC/GDB/产物/地址手册 |
| `notes/LUMINOL_STABILITY_PLAYBOOK.md` | 内存所有权、门禁、陷阱 |
| `notes/RECOVERY_AND_SAFETY.md` | 真机刷机/回滚安全 |
