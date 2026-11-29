# Luminol 开发、排错、诊断与测试权威手册

> 更新日期：2026-11-29 ｜ 适用对象：Luminol（Phase 6+ / 7+）与 DC-S5 二次开发者及 agent
> **症状速查请先看 [`DEBUG_CARDS.md`](DEBUG_CARDS.md)**。配套：[`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)（内存所有权与稳定性不变量）、[`OFFICIAL_SETTINGS_PERSISTENCE.md`](OFFICIAL_SETTINGS_PERSISTENCE.md)（512 B `commit-lite` 与 SD-only 持久化模型）、[`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md)（真机验证清单）、[`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md)（镜像 vs 真机 RAM 差异）
> 证据标签：**【已实测】**= 仓库内有可复跑命令/实测输出；**【代码推导】**= 源码/链接脚本/反汇编必然推出；**【待验证】**= 明确缺真机或附加实验。

---

## 1. 分层工作流、命令速查与调试时间盒

### 1.1 四层验证门禁（禁止用 `make test-qemu` 当日常迭代循环）

| 层 | 命令 | 验证内容 | 验收效力 | 典型耗时 |
|---|---|---|---|---|
| **L0 构建** | `make module` | `-Werror` 零警告重建 `LUMINOL.BIN` + `mod_hello.bin`，链接器 `ASSERT(__bss_end <= 0x06380000)` 硬门禁 | 前置构建 | <5 s |
| **L0 静态门禁** | `make doctor`（或 `make doctor-json`） | **29 项静态预检**（产物/LMNL/BSS/链接断言/64 B `g_cfg`/scratch/禁调 `0x068324CB`/anchor/`pvc03v.c` 双份/端口唯一/`/tmp` 私有 flash/无硬编码 `.bss`/资产/卫生） | **启动 QEMU 前必过** | <2 s |
| **L1 最小复现** | `make repro` / `make repro PHASE=p5` | 单假设探针（P6 LUT hook+bake+restore；P5 Save & Exit 帧统计）；无条件 `/tmp` 私有 flash | **否（minimal only）** | 30–60 s |
| **L2 规范回归** | `make test-commit-lite` / `test-wallpaper` / `test-phase2` / `test-menu` / `test-phase5` / `test-phase6` / `test-qemu` | 完整 QEMU 回归；失败即停并自动打包 `/tmp/luminol_failures/<ts>_<suite>_<rc>/` 现场包 | **仅 QEMU 层** | 25 s–数分钟 |
| **L3 真机验收** | 见 [`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md) | 真实 NAND/ECC/掉电/看门狗/面板/SD 卡实测 | **最终验收** | 人工 |

### 1.2 常用命令一页速查

```sh
cd /work
make module                 # 重建 LUMINOL.BIN + mod_hello.bin（链接器强校 BSS <= 0x06380000）
make doctor                 # 29 项静态预检（0 FAIL 方可跑 QEMU）；make doctor-json 输出 JSON
make repro                  # 默认 P6 最小复现；make repro PHASE=p5 测 Save & Exit 帧
make test-commit-lite       # SD-only 持久化:无卡/VFS 桩/优先级/迁移/重入/静音（0 NAND 写证明）
make test-wallpaper         # 壁纸解码器:JPEG 4:2:0/4:2:2/4:4:4/灰度 + BMP 逐像素对拍 + 拒绝用例
make test-phase5            # Phase 5 四功能 + 6/6 壁纸按需挂钩与原半字恢复 + Live View 零渗透
make test-phase6            # Phase 6 3D LUT 直出（Fast/Lossless/BW/跳过/回放修复/哨兵）
make test-menu              # 控制中心 FDL 矢量字 + BACK 保存后 g_cfg 校验（影子不变）
make test-phase2            # Phase 2 三关：红区审计 + Cortex-A7 7 用例 + UI/OSD 回归
make test-qemu              # 全套 6 项规范回归（phase2 -> commit-lite -> wallpaper -> menu -> phase5 -> phase6）
python3 tools/luminol_test_runner.py --only commit-lite,phase5  # 运行指定规范子集
make ports                  # 打印中央 QMP/SVC/GDB 端口表
make package                # 通过 doctor 后打包常驻 Stub + V2.0 UPD（只写 output/luminol/）
make clean-runs             # 清理 /tmp/luminol_runs、/tmp/luminol_failures、/tmp/luminol_repro_*
```

### 1.3 调试时间盒与铁律

| 阶段 | 时间预算 | 超时动作 |
|---|---:|---|
| 首次定位 | **45 min** | 停改参数；检查 failure bundle；写出带接受/拒绝判据的单一假设 |
| 最小复现 | **60 min** | 停盲试；增加 guest telemetry（`0x8F300100` / `diag->reserved[]`）或交接 |
| 修复验证 | **30 min** | 只跑 `make doctor` + `make repro`；通过后再进 canonical |
| 规范回归 | **≤2 轮** | 禁止靠反复重跑掩盖偶发失败 |

- **连续两次假设失败即停改代码**，转为加 telemetry、做对照实验（feature on/off、BMP vs JPEG、same-bytes vs zero-bytes）或读反汇编。
- **每次实验必须先写盘/存证再断言**：任何 `assert` 之前或 `finally` 块内必须落盘 guest 状态与截图，防止失败现场丢失。

---

## 2. 共享测试基础设施架构（单一真相源）

所有测试脚本、runner 与 doctor 均共享 [`tools/luminol_test_support.py`](../tools/luminol_test_support.py)，消除端口漂移、硬编码地址与重复样板：

| 模块 | 职责 | 关键接口 / 保证 |
|---|---|---|
| [`tools/luminol_test_support.py`](../tools/luminol_test_support.py) | 共享常量、协议、会话管理与取证库 | `QemuSession`（私有 `/tmp` flash、端口冲突检查、有界 `wait_svc_ready()` / `wait_ui_ready()`、`load_luminol()`、`enter_live_view()` / `open_official_menu()` / `enter_luminol_hub()`、退出自动回收）、`gdb_call()`、`gdb_invoke_run_mem()`、`PORT_MAP`、`PROGRAM_ANCHORS` / `POSTBOOT1_ANCHORS`、`elf_symbols()`、`decode_lmcf()`、`read_diag()`、`capture_guest_state()`、`image_stats()` |
| [`tools/luminol_test_doctor.py`](../tools/luminol_test_doctor.py) | 29 项 L0 静态预检（`--json` / `-q`） | 校产物、LMNL CRC、`__bss_end < 0x06380000`、`luminol_mod.ld` 链接断言、64 B `g_cfg`、scratch 无重叠、源码零 `0x068324CB` 调用、stock anchor、`pvc03v.c` 双份一致、`PORT_MAP` 唯一性、`/tmp` 私有 flash、测试零硬编码 `.bss` 地址、资产存在、git/工具链卫生 |
| [`tools/luminol_test_runner.py`](../tools/luminol_test_runner.py) | 统一套件调度与自动失败取证 | 强制先跑 doctor（失败退出码 2，拒绝启动 QEMU）；记录单套件耗时；任一失败即停并自动生成 `/tmp/luminol_failures/<ts>_<suite>_<rc>/` |
| [`tools/luminol_minimal_repro.py`](../tools/luminol_minimal_repro.py) | L1 单假设最小探针（`--phase p6\|p5`） | 基于 `QemuSession`，永远使用全新 `/tmp` flash 与独立端口（12397/12398） |

### 2.1 中央端口表（`PORT_MAP` — `make ports`）

| 套件 / 入口 | QMP 套接字 | SVC 套接字 | GDB 端口 |
|---|---|---|---|
| `phase2` | `/tmp/s5_lum_c.qmp` | `/tmp/s5_lum_c.svc` | `12345` |
| `menu` | `/tmp/s5_lmn_menu.qmp` | `/tmp/s5_lmn_menu.svc` | `12369` |
| `phase5` | `/tmp/s5_p5.qmp` | `/tmp/s5_p5.svc` | `12379` |
| `phase6` | `/tmp/p6_lut_verify/qmp.sock` | `/tmp/p6_lut_verify/svc.sock` | `12381` |
| `commit-lite` | `/tmp/luminol_commit_lite_test/cl.qmp` | `/tmp/luminol_commit_lite_test/cl.svc` | `12393` |
| `wallpaper` | `/tmp/luminol_wallpaper_test/qmp.sock` | `/tmp/luminol_wallpaper_test/svc.sock` | `12391` |
| `minimal-p6` | `<run-dir>/qmp.sock` | `<run-dir>/svc.sock` | `12397` |
| `minimal-p5` | `<run-dir>/qmp.sock` | `<run-dir>/svc.sock` | `12398` |
| `run_gdb`（人工） | `/tmp/s5_gdbx.qmp` | — | `1234` |
| `s5_svc_selftest` | `/tmp/s5_m2.qmp` | `/tmp/s5_m2.svc` | — |
| `s5_qemu_run` | `/tmp/s5_<tag>.qmp` | `/tmp/s5_<tag>.svc` | — |

### 2.2 失败现场包（Failure Bundle）排错阅读顺序

当任一 `make test-*` 失败时，打开 `/tmp/luminol_failures/<ts>_<suite>_<rc>/` 按以下顺序排查（通常 5 分钟内定位根因）：
1. **`SUMMARY.md`** — 退出码、是否超时、`p5_8d` 帧统计、flash 路径与 SHA-256。
2. **`key_lines.txt`** — 抽出的断言/EEP/hook/mean 关键行（全量见 `test.log`）。
3. **`guest/<suite>/guest_state.json`** — 失败瞬间的运行时 EEP 64 B 解码与 CRC、`diag_96`、5 处 hook 实时字节、`g_swap_*`/`g_bg_*`/`g_lut_*`/`g_hook_installed`。
4. **`images/image_stats.json` + `images/*.png`** — 看 `mean_all`、`unique_colors` 与关键像素（`(480,300)`、`(60,355)`、`(820,24)`、`(650,520)`）。
5. **`hook_sites.json` + `logs/*.err`** — 核对原始指令 anchor 与 QEMU stderr（NAND/DMP/key 轨迹）。

> 注意：bundle 内的 `eep_ow_a_stock_64.bin` 是**出厂模板对照**，不是运行时 EEP；运行时 EEP 在 `guest/<suite>/eep_64.bin`。

---

## 3. 核心通信协议与符号纪律

### 3.1 Out-of-Band SVC 协议（`PVC03V_SVC=1`，[`tools/s5svc_qemu.py`](../tools/s5svc_qemu.py)）

- 环境变量：`S5_SVC_BACKEND=qemu`、`S5_QEMU_SVC=<sock>`（`s5_status.py` / `s5_load_program.py` 通用）。
- 校验和：`checksum = sum(frame[1:-2]) & 0xFF`（包尾 2 B 为 `[checksum, 0x03]`）。
- **块读 `0x5C`**：1,024 B 对齐块读，单帧 1,030 B，应答头 `0x05`；允许操作码见 `READ_OPCODES`。
- **短读 `0x9B` / 写 `0x9C`**：16 B 帧，单次交互写 1 × `u16`（奇数长度自动补 0 对齐）。
- **物理别名注意**：SVC 直接读物理内存（`phys(va) = (va & 0x7FFFFFFF) | 0x80000000`）；guest D-cache 脏行未回写时读缓存地址可能滞后，诊断数据应写到 uncached `0x8F300000`。
- **禁止用 SVC 扫数 MiB 内存**：8,192 次往返会打乱 boot/UI 时序；大范围转储一律用 QMP `pmemsave`。

### 3.2 GDB `0x0F180000` 蹦床协议（`support.gdb_call()`）

- 蹦床代码写入 `0x0F180000`：`0x47a0`（`blx r4`）+ `0xe7fe`（`b .`）。
- 必须使用 **`hbreak *0x0F180002`**（或指定 `stop_pc`），**禁止软断点 `break`**（会触发 guest Prefetch Abort）。
- 固定约束：`thread 1` + `set scheduler-locking on` + `$cpsr |= 0xE0`（屏蔽 IRQ/FIQ）+ `$sp = 0x0F200000`（64 KiB 安全栈），调用前后完整保存/恢复 `r0..r4, r12, sp, lr, pc, cpsr`(**不可漏 `r12`**),并清 `CPSR.IT` 位;测试夹具(mock/桩)**禁止放进 `0x8F000000..0x8F800000` 活跃音频池**,应放 `__bss_end` 之上的 WIN0 空闲区(见 [`DEBUG_CARDS.md`](DEBUG_CARDS.md) C2)。
- **互斥锁陷阱**：因 `scheduler-locking on` 会冻结其他核/任务，若被调函数需要等另一个 RTOS 任务释放互斥锁（如启动期 FTL 持有的 NAND 锁 `0x11C`），调用会超时卡死；务必等启动完成（`wait_ui_ready()` 或 `settle_s`）后再调用。
- **人工动态调试配方**：启动加 `-S`，经 QMP `cont` 导航到位后再 `stop`，然后 `gdb-multiarch` 挂载设硬件断点，避免启动期中断打乱时序。

### 3.3 `luminol_diag_t`（96 B @ `0x8F300000`，uncached）与动态符号解析

| 偏移 | 字段 | 含义 |
|---:|---|---|
| `+0x00` | `status` | `0x4C4D4F4B` (`"LMOK"`) / `LSKP` / `LNOF` / `ERR_*` |
| `+0x04` | `detail` | 附加码（实算 CRC / 已读字节等） |
| `+0x08` | `mod_rc` | `luminol_main()` 返回值（`0x20261127`） |
| `+0x0C..+0x1C` | `load_addr`, `payload_size`, `drive`, `body_ver`, `boot_count` | `drive`: `0=a:\`, `1=b:\`, **`0xFF=luminol_run_mem`** |
| `+0x20..+0x3F` | `reserved[0..7]` | `mod_hello`: `[0]="HLO1"`, `[1]=api\|ver`, `[2]=drive\|bss_ok`, `[3]=0xCAFEBABE`<br>`mod_luminol_menu`: `[0]="LMNU"`, `[1]=save_count`, `[2]=mute\|theme\|badge\|pmode`, `[3]=bg\|sfx\|spec\|sfx_cnt`, `[4]=loaded`（进菜单后转为进入次数计数）, `[5]=0x068A35A6`, `[6]="QMED"\|patched` |
| `+0x40..+0x5F` | `mod_name[32]` | 模块名 ASCII |

- **符号纪律**：禁止在测试脚本中硬编码模块 `.bss` 地址（`make doctor` 的 `tests.no_hardcoded_bss` 门禁会直接拦截）；一律通过 `support.elf_symbols(support.MOD_ELF)` 动态解析。

---

## 4. 系统化排错与诊断决策树

### 4.1 四类高频症状速查

| 症状 | 首选判别器 | 常见根因 | 立即动作 |
|---|---|---|---|
| **1. 启动卡 `1024×720` 或菜单打不开** | 查 `qemu.err` 是否有 `out of range` / 端口冲突；对比 `ro` vs `rw` | ① `PVC03V_FLASH_ALLOW_WRITE=1` 下 QEMU 伪造 `0x98/0xD3`（8000 块）导致启动期擦 `page 65536` 越界触发 `st[+0x0A]=0x30`；② `PVC03V_NAND_EXTEND=1` 擦 7,500+ 块耗时过长；③ 端口被残留 QEMU 占用；④ 用了固定 `sleep` 而未用 `wait_ui_ready()` | `pgrep -a qemu-system-arm`；用 `QemuSession.wait_ui_ready()`；追踪 NAND 写改用 `PVC03V_NAND_TRACE=1` |
| **2. 弹出系统错误对话框（“请关闭相机，然后重新打开”）** | 截图 `mean_all ≈ 5.0`；查出现时间与 `diag.reserved[6]` | ① 约 100 s 后出现 → QEMU 缺 SDHI 媒体事件（`0x067AFE58`→`0x067B0064`，确认 `QEMU` staging 与 `drive==0xFF`）；② `__bss_end >= 0x06380000` 侵入官方运行期区；③ 未登记 scratch 写坏 8 MiB 池活跃区 | 跑 `make doctor` 查 BSS/scratch；关掉单个 feature 对照；跑 `make repro PHASE=p5` |
| **3. 壁纸不可见 / 双叠 / 渗透到 Live View** | 读 `g_hook_installed`、`g_swap_hits`、`g_swap_blend_ok/no`、`g_bg_enabled/ready/suspended` | ① 壁纸未开启时 6 处 postboot1 站点保持原厂（预期）；② `surf+0x0E` 选错缓冲或未等 `vgFinish()`；③ 菜单判据未同时命中 page marker (`0xFF010101`) + 双蓝线；④ 忘记调用 `feat_menu_bg_restore_hook()` | `make test-phase5`；查 `guest_state.json` 中 6 处站点字节与 `g_swap_*` |
| **4. 配置未保存 / 哨兵坏 / 真机重启** | 读 `0x862BA000` (64 B)、`0x862BA1FE` (`0xDF19`)、`0x862DA1FE`;跑 `make test-commit-lite` | ① 默认 `persist_mode=2` (`SD + AUTO`):写 SD `\LUMINOL\LUMINOL.CFG` + RAM 影子,0 NAND 写;`1`=`RAM ONLY`(重启丢失属预期);`0`=`EEP LITE` 仅写 `L=109/110`;② 若误调用 `0x068324CB` 会触发 640 KiB + `lens_hist` 污染(`doctor` `persist.no_legacy_commit` 已禁止) | `make test-commit-lite`:SD+AUTO/RAM ONLY 应 0 PROGRAM/0 ERASE,EEP LITE 应 `ERASE=2 / PROGRAM=128` 且 `erased_logical==[109, 110]`;真机按 [`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md) 逐批测 |

### 4.2 `p5_8d` 画面亮度/像素判别基准【已实测】

| 状态 | `mean_all` | 关键像素参考 |
|---|---:|---|
| 系统错误对话框 | `≈ 5.0` | 中心深黑 + 居中白字框，无右侧面板 |
| 无壁纸官方主菜单 | `≈ 25.5 – 26.7` | `(480,300)=(220,220,220)`，`(60,355)=(1,1,1)`，`(820,24)=(1,1,1)` |
| 35% 透明度壁纸主菜单 | `≈ 61.7 – 64.5` | `(480,300)=(220,220,220)`，`(60,355)=(19,15,34)`，`(820,24)=(20,28,70)` |
| 干净 Live View | — | 中心 `(480,320) ≈ (22,25,30)`（允许 ±6） |

### 4.3 QEMU 通过 ≠ 真机通过（必须牢记的边界）

| 维度 | QEMU `pvc03v` | 真机 DC-S5 |
|---|---|---|
| NAND / FTL | 瞬时无时序；伪造芯片 ID `0x98/0xD3`；默认 `FLASH_ALLOW_WRITE=0` 仅跟踪命令流 | 真实 128 MiB 2 KiB 页并行 NAND、真实擦写耗时、ECC/坏块、掉电原子性 |
| 电源 / 看门狗 | 无电源 MCU、无看门狗、无 PMIC 复位 | 真实 MCU/看门狗心跳；长阻塞写可能触发复位 |
| Cache 一致性 | TCG 无真实 L1/L2 脏行延迟 | 4 核 Cortex-A7 必须 `FN_DCACHE_CLEAN` + `dsb sy` / `ctx->patch_u16` |
| SD / VFS | 无 SDHI 硬件模型（测试用 `0x8F300080` RAM staging） | 真实 exFAT/FAT32 SD 卡挂载、读写、热插拔 |
| 显示 / ISP / 音频 | 近似 DMP 光栅器 + 合成 NV16 测试帧 | 真实面板时序、24 MP 实拍 CDU 耗时、真实录像音频 DMA |

---

## 5. 构建产物、`eep_ow` 布局与 `PVC03V_*` 开关速查

### 5.1 关键产物（全部位于 `output/`，gitignored）

| 路径 | 当前规格 | 关键说明 |
|---|---|---|
| `output/luminol/LUMINOL.BIN` | **34,488 B**（64 B `LMNL` 头 + 34,420 B payload；BSS 9,575 B；`__bss_end=0x0637EB03`，距红线余量 **5,373 B**；`CRC32=0xc8eddded`） | SD 卡根目录热加载模块（load `0x06374000`，`body_ver 0x0200..0x0290`） |
| `output/luminol/mod_luminol_menu.elf` | 47,556 B | 供 `elf_symbols()` 动态解析 `.bss` 与函数地址 |
| `output/luminol/mod_hello.bin` / `.elf` | 100 B / 4,848 B | Phase 2 Gate C 夹具（load `0x06374000`，BSS 16 B） |
| `output/luminol/program_v20_luminol.bin` | 16,674,816 B（与 stock 等长） | **所有 Luminol QEMU 测试必须加载此文件，不能加载 `output/decrypted/program.bin`**（含版本 `0x0200`、方案 B、常驻 Stub、`原神，启动!` 与两处挂载 Hook） |
| `output/luminol/S5___V20_luminol.bin` | 27,166,208 B（`CRC32=0x3d402b2f`） | 真机已验收 Ver.2.0 固件包（常驻 Stub，一般无需重刷） |
| `output/qemu/flash_full.bin` | 138,412,032 B（65,536 页 × 2,112 B） | 132 MiB 只读基线镜像；**禁止原位写入**，测试必须经 `prepare_private_flash()` 复制到 `/tmp` |

### 5.2 `eep_ow` 精确布局（基址 VA `0x062A0000` / B 影子 `0x062C0000`）

- **5 个 LUT 槽位**（基址 `0x062B6000`，步长 `0xC00`，每槽有效载荷 `LUT_BEEF_BYTES = 2,920 B < 3,070 B`，严禁触碰 `+0xBFE` 哨兵）：
  - Slot 0：`0x062B6BFE == 0xDBDB` ｜ Slot 1：`0x062B77FE == 0x717F` ｜ Slot 2：`0x062B83FE == 0x76FC` ｜ Slot 3：`0x062B8FFE == 0x484F` ｜ Slot 4：`0x062B9BFE == 0xD184`
- **Luminol 配置页 208**（`+0x1A000`）：
  - RAM A：`0x062BA000..0x062BA03F`（64 B `LMCF` v1），**哨兵 `0x062BA1FE == 0xDF19`**
  - RAM B：`0x062DA000..0x062DA03F`（同步镜像），**哨兵 `0x062DA1FE == 0xDF19`**
  - NAND 逻辑地址：`0x40DBA000`（`L=109`, `0x1FFA000`）与 `0x40DDA000`（`L=110`, `0x201A000`）

### 5.3 常用 `PVC03V_*` 环境变量（源码 [`qemu/pvc03v.c`](../qemu/pvc03v.c) 共 58 项，以下为高频项）

| 变量 | 默认 | 用途 |
|---|---|---|
| `PVC03V_BOOT` | `loader1` | 启动链入口（`loader1` 全链启动） |
| `PVC03V_FLASH` | `output/qemu/flash_full.bin` | NAND 镜像路径（测试须指向 `/tmp/...` 私有副本） |
| `PVC03V_SVC` | `0` | 启用 out-of-band Service Unix 套接字（配合 `-chardev socket,id=pvc03v-svc,...`） |
| `PVC03V_NAND_TRACE` | `0` | 打印所有 NAND 控制器 `ERASE`/`PROGRAM` 命令流（`commit-lite` 验证首选） |
| `PVC03V_FLASH_ALLOW_WRITE` | `0` | 允许写回内存 NAND（须配合私有 `/tmp` flash + `PVC03V_FLASH_SAVE`；注意 §4.1 启动期 8000 块 ID 限制） |
| `PVC03V_FLASH_SAVE` | 未设 | QEMU 正常退出时将修改后的 NAND 镜像写盘到新路径（拒绝覆写输入文件） |
| `PVC03V_NAND_EXTEND` | `0` | 将 NAND 窗口扩至 8,192 块（1 GiB）供更新器擦写实验 |
| `PVC03V_DMP_TRACE` / `PVC03V_KEY_TRACE` | `0` | 打印 DMP GPU 作业与硬件按键事件轨迹 |
| `PVC03V_OSD_SELFTEST` | `0` | 工厂 OSD Plane A 自检回归模式（Phase 2 Gate B） |
| `PVC03V_VNC` | 未设 | 交互观察画面（如 `PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart`） |
| `PVC03V_SKIP_MEDIA_INIT` / `SKIP_RES_SVC` / `SKIP_PARK` / `SKIP_CONSOLE` / `SKIP_SVC_WAIT` / `TICKLE_11C` | `BASE_ENV` 开启 | 标准无外设 RTOS bring-up 开关 |
