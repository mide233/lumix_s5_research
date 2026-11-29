# Luminol — LUMIX DC-S5 常驻 SD 自定义二进制加载器设计与实施计划

> **文档状态:历史**。常驻加载器的架构设计与 Phase 0 地址总账,**已实现**;可作设计依据,但大小/默认值/当前状态以 [`HANDOFF.md`](../HANDOFF.md) 与 [`luminol/README.md`](../luminol/README.md) 为准。

> 创建时间：2026-11-27（Phase 0 逆向定址已于 2026-11-27 全部实证冻结）  
> 项目代号：**Luminol（鲁米诺）** —— 极微量的绿区常驻核（`< 2 KiB`），在开机瞬间点亮 SD 卡自定义模块 `LUMINOL.BIN`，让黑盒相机向用户敞开。  
> 前置里程碑：方案 B 官方菜单直刷（`Ver.2.8`）与四通道救砖（含通道 4 自拍计时 SD 盲刷）均已在真实 S5 上实测闭环（见 [`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md) 与 [`CUSTOM_FW_AND_SD_EXPLORATION.md`](CUSTOM_FW_AND_SD_EXPLORATION.md)）。

---

## 1. 终极目标与验收标准

### 1.1 我们要达到的体验
1. **优雅无感**：
   - 未插卡或 SD 卡根目录无 `LUMINOL.BIN` 时，开机路径零可见开销，100% 表现如原厂相机；
   - 插卡且存在合法 `LUMINOL.BIN`（槽 1 `a:\LUMINOL.BIN` 优先，自动支持槽 2 `b:\LUMINOL.BIN`）时，在原厂 SD 挂载完成的瞬间自动完成校验、加载、4 核清缓存并执行 `luminol_main(&ctx)`，随后无缝进入**已经被热修改/功能拓展过的原厂固件**。
2. **迅速迭代**：
   - 后续修改原厂函数、安装运行时 Hook、定制 UI/OSD/音效、扩展按键或拍摄功能，只需重新编译 `LUMINOL.BIN` 拷到 SD 卡根目录并重开相机（~5 秒一轮），**零 USB、零刷机**。
3. **绝对安全（零变砖）**：
   - 任何时候**拔掉 SD 卡 + 重启**或**开机按住安全跳过键（`Q.MENU`）**，1 秒恢复纯净原厂状态；
   - Stub 严格驻留在 `program.bin` 绿区且**不触碰红区（`0x06280004..0x063C8C50`）与引导/校准分区**，通道 1（官方菜单回滚 `S5___V29.bin`）、通道 3（`单拍 + AF-ON + PLAY` 服务 USB）与通道 4（`自拍计时 + AF-ON + PLAY` 早启动 SD 盲刷）100% 永久完好。
4. **可诊断、可扩展**：
   - 固定内存诊断区 `0x8F300000..0x8F30007F`（服务 USB / QEMU `PVC03V_SVC` 随时可读），精确记录每步状态与错误码；
   - 向 `LUMINOL.BIN` 传入标准化的 `luminol_ctx_t`（机身版本、4 核缓存同步、指令热补丁/Hook 辅助、完整官方 VFS 读写 API、声音表/按键表指针）。

### 1.2 硬性成功标准（Definition of Done）
- [ ] 无卡 / 无 `LUMINOL.BIN` / 按住 `Q.MENU` 跳过键：正常开机、拍照、录像、回放、菜单、通道 3 服务模式、通道 4 SD 盲刷全部与原厂无异。
- [ ] 损坏文件 / 错魔数 / 错 CRC32 / 错机身版本区间 / 越界加载地址：Stub 安全拒绝、清零缓冲并继续正常开机，不死机、不卡顿。
- [ ] 合法 `LUMINOL.BIN`：开机自动执行并对原厂固件完成可验证的运行时修改，随后相机正常拍照录像无异常。
- [ ] QEMU `pvc03v` 全链回归（正常 UI + 工厂 OSD 自检 + 通道 4 + Stub 全分支 Cortex-A7 实机指令测试）100% PASS。

---

## 2. Phase 0 实证冻结的地址与架构总账（100% `program.bin == s5_program_ram.bin`）

> 全部地址已在 `output/decrypted/program.bin` 与真机装机转储 `output/s5_program_ram.bin` 上逐字节核验一致（0 字节差异），且经 `output/mmu_l1_table.bin` 核实全段 `XN=0, AP=3`（RWX）。

### 2.1 内存地图（关键避坑实证）

| 区域 | 虚拟地址范围 | 大小 | 实证性质与用途 |
|---|---|---:|---|
| **Luminol 常驻 Stub ROM 洞 & 锁存槽** | **`0x06351000..0x0635F000`** | **56 KiB** | `program.bin` 与真机 RAM 均为全 `0xFF`，全镜像 **0 处引用**，MMU RWX。Stub 固定链接于 **`0x06351000`**（**1,382 B**）；**`once_flag` / `mount_calls` 锁存槽位于 `0x06351FF0`**（NAND 中恒为 `0xFFFFFFFF`，随每次冷启/完全下电重载 `program.bin` 自动复位，彻底避免 `0x06370000` 跨 `dram_sleep` 残存导致不重载的问题）。 |
| **Luminol 运行时 `ctx` 页** | **`0x06370000..0x06370FFF`** | **4 KiB** | 真机实证：该稀疏零区在 `dram_sleep`/完全下电后可能保留旧内容，因此**仅作运行时 `luminol_ctx_t` 存放页（禁止放跨冷启锁存标志）**。 |
| **`LUMINOL.BIN` 主加载窗口** | **`0x06371000..0x063AFFFF`** | **252 KiB** | 开机清零后全程空闲、不被媒体池覆盖、MMU RWX，作为 `LUMINOL.BIN` 默认加载地址（`0x06371000`）。 |
| **`LUMINOL.BIN` 扩展加载窗口** | **`0x0F000000..0x0F1EFFFF`** | **1,984 KiB** | 大模块可选扩展窗口（MMU RWX）。 |
| **Luminol 独立安全栈** | **`0x0F1F0000..0x0F200000`** | **64 KiB** | Stub 入口切换至 `SP = 0x0F200000`（与真机已实测的 `s5_upd_dryrun/flash` 同款），返回前恢复原任务 `SP`。 |
| **诊断标记槽（Uncached）** | **`0x8F300000..0x8F30007F`** | **128 B** | 记录状态魔数、错误码、挂载槽位、模块名与返回值，服务模式 USB / QEMU `PVC03V_SVC` 直接可读。 |

### 2.2 绿区 Hook 点与官方原语（全部已反汇编验证）

| 符号 | V2.90 虚拟地址 | 原字节（`prog==ram`） | 作用与安全论证 |
|---|---:|---|---|
| **Hook 点 #1** | **`0x0646F8DC`** | `64 f1 6d fb` (`bl 0x65d3fba`) | 正常模式存储任务挂载卷处。改为 `bl 0x06351000` (`luminol_mount_hook`)。 |
| **Hook 点 #2** | **`0x0646FE98`** | `64 f1 8f f8` (`bl 0x65d3fba`) | 正常模式 SD 卡槽 1/2 自动挂载处（`r1=0` `a:\` / `r1=1` `b:\`）。改为 `bl 0x06351000`。 |
| `vfs_mount` | `0x065D3FBB` | `ff b5 04 46 …` | 同步 IPC(`0x29`) 向 FS 任务挂载卷，返回 `0` 时驱动器已注册至 `0x065d3e76` 表且**无调用者持锁**（零死锁风险）。注：通道 4 直接调 `0x065D4084`，绝不经过上述两处 Hook。 |
| `s5_file_open` | `0x0685C661` | `2d e9 f0 47 …` | `u32 open(s5_file_t *f, const char *path, int share=2, int mode)`（`mode=0` 只读、`1` 写、`2` 读写）；原生支持 FAT32 + exFAT + `a:\` / `b:\`。 |
| `s5_file_close` | `0x0685C813` | `10 b5 01 79 …` | `u32 close(s5_file_t *f)` |
| `s5_file_read` | `0x0685C821` | `0e b5 03 79 …` | `u32 read(s5_file_t *f, void *buf, u32 len)`（返回已读字节数；`>= 0x80000000` 表示错误） |
| `s5_file_write` | `0x0685C851` | `0e b5 03 79 …` | `u32 write(s5_file_t *f, const void *buf, u32 len)`（可供模块写 SD 日志） |
| `s5_file_seek` | `0x0685C881` | `70 b5 86 b0 …` | `int64_t seek(s5_file_t *f, int64_t off, int whence)` |
| `s5_file_size` | `0x0685C905` | `1c b5 01 79 …` | `int64_t size(s5_file_t *f)` |
| `s5_dcache_clean` | `0x0640FF3D` | `08 b5 ef f3 …` | 原厂 D-Cache Clean（64B 步长 `DCCMVAC` + `DMB`）；Luminol 自身再补 4 核 `ICIALLUIS` + `BPIALLIS` + `DSB ISH` + `ISB`。 |
| **安全跳过键 GPIO** | **`0x7F08106C`** | bit 4 active-low | 机身背面 **`Q.MENU`** 键（按下时 `(*(volatile u32*)0x7F08106C & 0x10) == 0`），不与官方 6 组组合键冲突，单手开机极易按住。 |
| **模式守卫** | `0x062B5C26` / `0x08AA96F4` | u16 / u8 | 若 `*(u16*)0x062B5C26 == 2`（服务模式）或 `*(u8*)0x08AA96F4 != 0`（镜头救砖），Stub 立即返回。 |

---

## 3. 容器规范（`LMNL` Header，64 字节）

由 [`tools/mk_luminol.py`](../tools/mk_luminol.py) 自动封装，文件头定义在 [`luminol/include/luminol_api.h`](../luminol/include/luminol_api.h)：

| 偏移 | 大小 | 字段 | 说明 |
|---|---:|---|---|
| `+0x00` | 4 | `magic` | 固定 `"LMNL"`（小端 `0x4C4E4D4C`） |
| `+0x04` | 2 | `hdr_ver` | 格式版本（当前 `1`） |
| `+0x06` | 2 | `flags` | 标志位（保留，当前 `0`） |
| `+0x08` | 2 | `min_body_ver` | 允许运行的最小机身版本（如 `0x0280`，`0` 表示不限） |
| `+0x0A` | 2 | `max_body_ver` | 允许运行的最大机身版本（如 `0x0290`，`0` 表示不限） |
| `+0x0C` | 4 | `load_addr` | 目标加载地址（须在 `0x06371000..0x063AFFFF` 或 `0x0F000000..0x0F1EFFFF` 内且 4 字节对齐） |
| `+0x10` | 4 | `entry_offset` | 相对 `load_addr` 的入口偏移（Thumb 入口含 bit 0 = 1） |
| `+0x14` | 4 | `payload_size` | 有效载荷字节数（须 `> 0` 且与 `bss_size` 合计不越界） |
| `+0x18` | 4 | `bss_size` | 加载后自动清零的 BSS 字节数 |
| `+0x1C` | 4 | `crc32` | 覆盖 `payload[0..payload_size)` 的标准 IEEE 802.3 CRC32 |
| `+0x20` | 32 | `name` | NUL 结尾可读模块名（如 `"luminol_hello"`），写入 `0x8F300040` 便于诊断 |

---

## 4. 总体执行流

```text
开机 -> loader1 -> loader2 -> image3 -> program.bin
  ├── 0x063C8BE2 早启动组合键判定（红区，100% 原厂不改动！）
  │     ├── 单拍 + AF-ON + PLAY     -> 通道 3：USB 服务模式 (04da:2370)
  │     ├── 自拍计时 + AF-ON + PLAY -> 通道 4：早启动 SD 盲刷 (MC801.upd)
  │     └── 连拍 II + AF-ON + PLAY  -> L 卡口镜头强制救砖
  └── 正常模式运行 -> 存储任务挂载 SD 卡 (0x0646F8DC / 0x0646FE98)
        └── bl luminol_mount_hook (0x06351000, ~1.5 KiB)
              ├── 1. 先调用原厂 vfs_mount(r0, r1, r2, r3)；若 ret!=0 或 drive>1 立即返回 ret
              ├── 2. 模式守卫（服务模式/镜头救砖）& once_flag (0x06370000) 去重
              ├── 3. 读取 Q.MENU GPIO (0x7F08106C bit4==0) -> 按住则置 once_flag、写 LSKP、返回 0
              ├── 4. 切换独立安全栈 SP=0x0F200000，尝试 s5_file_open("a:\LUMINOL.BIN" 或 "b:\LUMINOL.BIN")
              │      (文件不存在时不置 once_flag，从而允许槽 1 无文件时由槽 2 继续加载！)
              ├── 5. 置 once_flag，读取 64B LMNL 头并校验魔数/版本/窗口边界/大小
              ├── 6. 读取 payload 至 load_addr，关闭文件，全量 IEEE CRC32 校验（失败则清零退出）
              ├── 7. 清零 BSS，执行 4 核 ARMv7 Cache Sync (DCCMVAC + DSB + ICIALLUIS + BPIALLIS + DSB + ISB)
              └── 8. 调用 luminol_main(&ctx) -> 记录返回值至 0x8F300000 -> 恢复原 SP -> 返回 0
```

---

## 5. 分阶段实施进度

| 阶段 | 状态 | 交付物与门禁 |
|---|---|---|
| **Phase 0：定址与契约冻结** | ✅ 完成 | 锁定 `0x06351000` 56 KiB 零引用 ROM 洞、`0x0646F8DC`/`0x0646FE98` 绿区挂载 Hook、`0x0685C661..0x0685C905` 完整 VFS API、4 核清缓存与 `Q.MENU` GPIO。 |
| **Phase 1：工具链与核心实现** | ✅ 完成 | [`luminol/include/luminol_api.h`](../luminol/include/luminol_api.h)、[`luminol/firmware/luminol_stub.c`](../luminol/firmware/luminol_stub.c)（**1,314 B**（Phase 4 升级至 1,382 B）, `data=0, bss=0`）、[`luminol/mod/mod_hello.c`](../luminol/mod/mod_hello.c)（`LUMINOL.BIN` 164 B, `min_ver=0x0200..0x0290`, CRC `0xd1910bd2`）、[`luminol/firmware/luminol_ram_dryrun.c`](../luminol/firmware/luminol_ram_dryrun.c)、[`tools/mk_luminol.py`](../tools/mk_luminol.py)、[`tools/mk_custom_upd.py`](../tools/mk_custom_upd.py) `--luminol`（产出初版安装包 `output/luminol/S5___V20_luminol.bin`：`N=2` `program`+`osdover`，机身 `Ver.2.0` / `0x0200`、外壳 `0x0281`、菜单项「`原神，启动!`」，CRC `0x1d63cf85`）。 |
| **Phase 2：QEMU `pvc03v` 全链门禁** | ✅ 完成 | [`tools/luminol_qemu_test.py`](../tools/luminol_qemu_test.py) **全三道门禁 100% PASS**：红区零改动审计 PASS；Gate C Cortex-A7 实机指令级 7/7 用例 PASS（合法 `mod_hello` `LMOK`/BSS 清零/4 核清缓存、损坏 CRC 清零目标内存、错魔数、版本不匹配、红区越界拒绝、截断载荷、`Q.MENU` 安全跳过 `LSKP`）；Gate A 正常 UI 回归 0 像素差 PASS；Gate B 工厂 OSD 自检 2,949,120 B 字节一致 PASS。 |
| **Phase 3：真机 RAM 预演 → 一次装机** | ✅ 完成（2026-11-27 真机全自动冷启 PASS！） | **Step 3A 零刷机 RAM 预演 PASS** + **Step 3B 一次性官方菜单装机 PASS**：真实 S5 已通过原厂菜单刷入 `output/luminol/S5___V20_luminol.bin`（`Ver.2.0 / 0x0200` + 菜单项「`原神，启动!`」+ Plan B + 1,314 B（Phase 4 升级至 1,382 B）Luminol 绿区常驻核）。随后在**零 USB 注入、零按快门、原厂纯净 focus hook（`f0b591b00d460446`）**条件下正常开机，**第 1 次 SD 挂载（`mounts=1`）即自动从 `a:\LUMINOL.BIN` 校验、清 BSS、4 核清缓存并执行 `luminol_main(&ctx)`**：`Status=0x4c4d4f4b (LMOK)`、`Module RC=0x20261127`、`body_ver=0x0200`、`name='luminol_hello'`、`Mod Diag=['0x314f4c48' ("HLO1"), '0x10200', '0x1' (bss_ok=1), '0xcafebabe']`；后续 5 次挂载（`mount_calls=6`）均由 `once_flag` 自动去重零重复执行。至此 **Luminol SD 热加载底座正式闭环，彻底告别反复刷写 NAND！** |
| **Phase 4：控制中心与实用功能生态** | ✅ 控制中心真机验收通过 | **4A（`main @ 104d994` 真机验收 PASS）**：`luminol/` 拆分为 `firmware/`、`include/`、`mod/`；Stub 升级至 **1,382 B**（`once_flag @ 0x06351FF0` 修复完全下电/`dram_sleep` 锁存问题，`S5___V20_luminol.bin` `CRC32=0x3d402b2f`）；实现 `mod_luminol_menu.c`（3,640 B，`0xRRGGBBAA` 顶向下渲染 + 真机 BACK/电源开关 + 官方 `eep_ow` A/B 双槽持久化 `0x062BA000` / `0x068324CB`），真机冷启与配置持久化全通过。 |
