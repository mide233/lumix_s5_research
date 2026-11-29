# LUMINOL 稳定性工程手册（Stability Playbook）

> 版本：v1.0　｜　建立日期：2026-11-28　｜　最终核对：2026-11-29（`main @ 1d6a67e`，Phase 6 已提交）　｜　适用仓库：`/work`（分支 `main`）
> 定位：**这不是本次 bug 的复盘记录，而是"以后每个新功能都必须遵守"的工程契约。**
> 所有实现代码片段都是可直接落地的模式，不是示意伪码。
>
> 证据等级标签（全文统一）：
> - **【已实测】** 有 QEMU 实跑输出 / 截图 / 内存转储 / 真机 dump 支撑，附命令或路径。
> - **【代码推导】** 由仓库源码、链接脚本、反汇编或容器格式必然推出，未单独实跑。
> - **【推测】** 有间接迹象但未经实验确认；**必须**同时写出"待验证"与所需实验。
>
> 阅读顺序：先读 §0.3 的"六条铁律"，再按需查 §1–§9。**§10 是 Q1–Q35 的逐条索引**，可用于验收本文覆盖率。测试基础设施（SVC/GDB/`read_diag`/`PVC03V_*`）见 [`LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md)；镜像与真机 RAM 的 182 页差异见 [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md)。

---

## 0. 使用说明

### 0.1 本手册解决的失效模式

| 失效模式 | 后果 | 本手册对应章节 |
|---|---|---|
| 模块 `.bss` 越过官方运行时区 | 退出 Hub 后"请关闭相机，然后重新打开" | §2.1、§4（历史） |
| 固定 scratch 地址与官方/其他功能别名 | 静默数据损坏，延后到下次 NAND commit 才炸 | §1、§3 |
| 新功能随手写死一个"看起来空"的地址 | 无人知道谁在用，回归时无法断言 | §3.1、§3.6 |
| 测试硬编码 `.bss` 符号地址 | 重编译后测试读旧地址，全部"通过"但什么都没验证 | §6.1 |
| 测试按 `down` 次数导航 | 增删一行菜单全部错位 | §6.2 |
| 【历史】Save & Exit 非幂等 | 第二次保存/退出状态不一致（该行已删除） | §4.5 |
| 改了 `qemu/pvc03v.c` 忘了同步 | QEMU 与真机行为分叉 | §6.6 |

### 0.2 三条不可谈判的边界（与项目总约束一致）

1. 计划/记录只写在 `notes/*.md` 或仓库根目录，**绝不写入 `.gemini/`**。
2. 不改 `official_firmware/`、`output/decrypted/`；不刷 NAND（`loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`）。
3. 只做本地 commit，**不 `git push`**；不碰 `eep_ow` 哨兵 `0x062BA1FE`（`0xDF19`）。

### 0.3 六条铁律（新功能一律适用）

1. **BSS 铁律**：模块 `__bss_end` 必须 `< 0x063B0000`，且**建议** `< 0x06380000`。前者是硬边界（`0x063B0000` 存 `body_ver`），后者是目前唯一被实证"越界即出错"的经验边界。见 §2.1。
2. **预留铁律**：任何固定 scratch 地址必须登记进统一预留表；**没有登记就没有使用权**。见 §3。
3. **别名铁律**：`0x0F000000..0x0F1FFFFF` 与 `0x8F000000..0x8F1FFFFF` 是**同一块 DRAM**，写前者等于写后者。见 §1.4。
4. **池铁律**：`0x8F000000..0x8F800000` 不是 Luminol 的私有内存；**只写自己分配器返回的区间**，且不得在里面放元数据（块图、位图、索引）。见 §3.5。
5. **符号铁律**：测试里出现任何 `0x0637xxxx` / `0x0F0xxxxx` 字面量（除官方固件地址外）即视为 bug，必须从 ELF 动态解析。见 §6.1。
6. **可回滚铁律**：每个 hook 必须有 `install / suspend / restore` 三态，且 `restore` 幂等；失败路径必须回滚到"原厂行为"。见 §4。

---

## 1. 权威内存地图

### 1.1 WIN0：`0x06371000..0x063B0000`（WIN0 252 KiB；模块链接窗 `0x06374000..0x063B0000` 为 240 KiB）

| 区间 | 大小 | Owner | 用途 | 可分配 | 证据 |
|---|---:|---|---|---|---|
| `0x06320000..0x06350400` | 193 KiB (`0x30400`) | **官方（运行期装入）** | 镜像全 `0xFF`；真机 RAM 为结构化数据（非零 35.8%，熵 3.61 bit/B）。由官方 `0x068321B2` 的 `0x068321F4` 分发路从 `ap 0x40E60000` 搬入 `0x30000` B **[详见 [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3]** | ❌ **绝对禁止** | 【已实测】`s5_program_ram.bin` 最后一个非 `0xFF` 字节 = `0x063503FF`；字面量池 `0x06832554/0x06832558` = `0x40E60000`/`0x06320400` + `mov.w r2,#0x30000` |
| `0x06350400..0x06351000` | 3 KiB | 官方 / 安全带 | 镜像与真机 RAM **双侧全 `0xFF`**；Stub 起点前的缓冲 | ⚠️ 不分配 | 【已实测】`set(...)=={0xFF}` |
| `0x06351000..0x0635F000` | 56 KiB | Luminol Stub | 常驻载入器（1,382 B），其余 `0xFF` 空洞 | ❌ | 【已实测】`program.bin` 与真机 RAM dump 均为全 `0xFF`；`output/s5_program_ram.bin` 该段 `Counter{0xFF:57344}` |
| `0x06351FF0..0x06352000` | 16 B | Luminol Stub | `once_flag`/`mount_calls` 锁存（随 NAND 重载复位） | ❌ | 【代码推导】`luminol_api.h:18`、`luminol_stub.c` 中 `LUMINOL_BOOT_LATCH_BASE` |
| `0x0635F000..0x06360000` | 4 KiB | 官方 | 未使用空洞，镜像与 RAM 双侧全 `0xFF` | ❌ | 【已实测】`set(...)=={0xFF}`；上界 `0x06360000` 即官方 320 KiB 搬运目标（§下条） |
| `0x06360000..0x063B0000` | 320 KiB | **官方（运行期清零/搬入；其中 `0x06370000..0x06380000` 由 Luminol ctx/模块使用）** | 镜像全 `0xFF`；真机 RAM 全 `0x00`。官方 `0x068321FE` 分发路从 `ap 0x40EA0000` 搬入 `0x50000` B | ❌（除 Luminol 固定区） | 【已实测】RAM `set=={0}`；字面量 `0x0683255C/0x06832560` + `mov.w r2,#0x50000` |
| `0x06360000..0x06370000` | 64 KiB | 官方 | 同上（是上一条的前 64 KiB，**不是**独立空洞） | ❌ | 【已实测】见上条 |
| `0x06370000..0x06371000` | 4 KiB | Luminol 运行时 | `luminol_ctx_t`（`ctx` 实测在 `0x06370008`） | ❌ | 【已实测】Phase 6 日志 `ctx=0x6370008`；`luminol_api.h:19`。**禁止放跨 `dram_sleep` 锁存标志** |
| `0x06371000..0x06374000` | 12 KiB | Luminol | WIN0 窗口头部（当前未使用，属预留） | ⚠️ 仅经预留表 | 【代码推导】`mk_luminol.py:31` `WIN0=(0x06371000, 0x063B0000)` |
| `0x06374000..0x0637C5EC` | 34,284 B | Luminol 模块 | `.text` + `.data`（`PROGBITS @0x06374000 size 0x85EC`） | ❌ | 【已实测】`LUMINOL.BIN` 34,488 B = 64 B 头 + 34,420 B payload(当前 HEAD;此行地址区间/大小为 Phase 6+ 时测得,以 `make doctor` 输出的 `__bss_end` 为准) |
| `0x0637C5EC..0x0637E277` | 7,307 B | Luminol 模块 | `.bss`（`NOBITS size 0x1C8B`） | ❌ | 【已实测】`nm`：`__bss_start=0x0637C5EC`、`__bss_end=0x0637E277` |
| `0x0637E277..0x06380000` | 7,561 B | **空闲余量** | **安全垫（唯一可增长的 BSS 余量；已由 `luminol_mod.ld` `ASSERT` 锁定）** | ⚠️ | 【代码推导】`0x06380000 - 0x0637E277` |
| `0x06380000..0x063B0000` | 192 KiB | **官方（共享）** | 运行时被官方读写；`program.bin` 全 `0xFF`，真机 RAM 全 `0x00` | ❌ **绝对禁止** | 【已实测】见 §1.2 |

> **读法**：`0x06360000..0x063B0000` 的官方搬运是 boot 期事实；Luminol 只在 `0x06370000..0x06380000` 内落脚。`0x06380000` 以上仍是官方运行期区，不能因为“已经搬完”就占用。

### 1.2 关于 `0x06380000` 的准确结论（纠正早期表述）

**结论**：`0x06380000` 之后**不是**一块"由某个 loader 单独填充的 overlay"，而是 **`0x06370000..0x063B0000` 这 252 KiB 连续区域的同一部分**：镜像里是 `0xFF`，运行时被官方写成 `0x00`，并被官方在运行时复用。因此它既不是"空洞"，也不是"Luminol 可用扩展"。

**证据（已实测 + 代码推导）**：

1. 【已实测】`program.bin` 该段字节分布：
   - `0x06350400..0x063B0000` 全 `0xFF`（`Counter` 只有一个键 `255`）。**注意下界是 `0x06350400` 而非 `0x06351000`**：最后一个非 `0xFF` 字节在 `0x063503FF`（详见 [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3.1）。
   - `0x063B0000..0x063B1000` 已是真实数据（`Counter{0x00:240, 0x20:227, 0xE9:175}`），`stub` 在此读 `body_ver`（`luminol_stub.c:28` `ADDR_BODY_VER 0x063B0000`）。
   - 复现命令：`python3 -c` 对 `output/decrypted/program.bin` 按 `0x06380000-0x06280000` 切片统计。
2. 【已实测】真机 RAM 转储 `output/s5_program_ram.bin`（16 MiB，基址 `0x06280000`）：
   - `0x06351000..0x0635F000` = `0xFF`（57,344 B 全 `FF`，说明该段**从未被写过**）。
   - `0x06320000..0x06350400` = **结构化数据**（非零 35.8%，熵 3.61 bit/B）；`0x06350400..0x06360000` = 全 `0xFF`；`0x06360000..0x063B0000` = 全 `0x00`（196,608 B）。三段边界与官方 `0x068321B2` 的两条搬运路长度（`0x30000` / `0x50000`）**字节级吻合**，见 [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3.3。
   - `0x06370000..0x063B0000` = `0x00`（196,608 B 全 `00`）。
   - 模块 `.bss` 仅到 `0x0637E1F3`，因此 `0x0637E1F3..0x063B0000` 的零**不是** Luminol 写的 → 只能是官方自己清零。
3. 【已实测】QEMU 三次采样（boot / 打开官方菜单 / 进入子菜单后）`pmemsave 0x06371000 0x49000`：`0x06380000..0x063B0000` 恒为 `0x00`（`Counter{0:196608}`）。脚本：本会话 `scratch/ovl_probe.py`，产物 `/tmp/ovlprobe/{boot,menu,sub}_win0.bin`。
4. 【代码推导，关键否定证据】对 `program.bin` 全量反汇编（`/tmp/prog.dis`，5,567,767 行）解析 **124,522** 条 `ldr rX,[pc,#imm]` 并**解引用其字面量**，命中 `0x06350000..0x063B0000` 的只有 **3 条**，且值全部**精确等于边界 `0x06360000`**：

   | 指令 PC | 字面量位置 | 值 |
   |---|---|---|
   | `0x064A23BA` | `0x064A23DC` | `0x06360000` |
   | `0x06832204` | `0x06832560` | `0x06360000` |
   | `0x0683234A` | `0x06832560` | `0x06360000` |

   后两条就是 §1.1 里官方 320 KiB 搬运的分发器（`0x068321FE` 路）。**结论修正**：早期"130 个 `0x0638xxxx` 指针字面量"确实是数据常量（无人引用 `0x0638xxxx`），但**"该区完全没有代码引用"是错的** —— 有 3 条引用，都指向区首 `0x06360000`，用法是"把这块当搬运目标"，不是"逐字段读写"。详见 [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3.3。

**待验证（必须做，否则不要把 §1.1 的"官方共享"写成定论）**：

- 实验 A（谁清零）：QEMU `stop` 在 boot 早期，对 `0x06380000` 设写观察点（`watch *(uint*)(0x06380000)` 或 `-d exec`+断点二分），记录写入 PC 与 LR。预期落点是一个 `memset`-类循环的调用者。
- 实验 B（谁复用）：在 Luminol 装载完成后，用 Service 通道把 `0x06380000..0x06390000` 写成 `0xAA` 哨兵，然后走完"官方菜单 → 设置 → 保存退出"，读回该区。若被改写 → 官方在 Save & Exit 路径复用该区（这正好解释 §2.1 的 BSS 越界 bug 机理）；若全程不变 → 该区只是官方 BSS 尾巴，可考虑把窗口扩到 `0x063B0000`（但**必须先过 §2 门禁与 §3 预留**）。
- 实验 C（`0x06380000` 是否真的是错误阈值）：把 `.bss` 人为撑到 `0x06385000`（仅本地实验，不提交），跑 `luminol_phase5_qemu_test.py`，确认错误可复现；再撑到 `0x0637FF00` 确认不复现。这是把"经验边界"升级为"实证边界"的唯一办法。

> **在实验 A/B/C 完成之前，`0x06380000` 按硬红线执行。** 不要因为"读出来是 0"就认为可写 —— 这正是本次事故的认知根源。

### 1.3 `0x8F000000..0x8F800000`（8 MiB 音频/暂存池）

| 区间 | 大小 | Owner | 用途 | 允许 SFX 分配 | 证据 |
|---|---:|---|---|---|---|
| `0x8F000000..0x8F0C0000` | 768 KiB | 官方音频 + SFX 分配器 | 池头/SFX 回绕（final first-fit 从 `0x8F200000` 起） | ✅ | 【已实测】Phase 5 日志 `Slot #1 pa=0x8f000010`（历史；final 见 `feat_sfx.c:204`） |
| `0x8F0C0000..0x8F0D0000` | 64 KiB | **Phase 6 LUT**（`g_lut_work`） | 9×9×33 预烘焙表（2,673 word = 10,692 B） | ❌（**已登记**，SFX 避开） | 【代码推导】`feat_lut.c:96`；`ui_gfx.c:62-68` |
| `0x8F0D0000..0x8F0E0000` | 64 KiB | **Phase 6 LUT**（`g_slot_snap`） | 4 槽 × 2,920 B 快照 | ❌（**已登记**，SFX 避开） | 【代码推导】`feat_lut.c:107`；`ui_gfx.c:62-68` |
| `0x8F0E0000..0x8F0E2000` | 8 KiB | **旧 MemDiag 固定区（已移除）** | 现无固定 map；2 KiB 2-bit map 在 `feat_mem_diag_scan()` 栈上 | ❌（未登记，勿用） | 【代码推导】`feat_mem_diag.c:90`；历史 `feat_mem_diag.c:21-22` |
| `0x8F0E2000..0x8F1F0000` | ~1.06 MiB | 官方音频 / 未探明 | — | ❌（未登记，勿主动分配） | 【推测】MemDiag 截图显示该段多为 `Zero`；Zero 不是空闲证据 |
| `0x8F1F0000..0x8F200000` | 64 KiB | **Luminol 栈** | Stub `SP=0x0F200000` 的栈 | ❌ | 【代码推导】`ui_gfx.h:70-71`、`luminol_api.h:24` |
| `0x8F200000..0x8F300000` | 1 MiB | 官方音频 / 未探明；final SFX first-fit 起点 | — | ⚠️（仅经分配器；`0x8F200000` 单样本敏感，真机需复测） | 【已实测】写 8 KiB 零后出现系统错误（见 §4.1 实验 E）；`feat_sfx.c:204` |
| `0x8F300000..0x8F300080` | 128 B | Luminol `luminol_diag_t` | 状态/错误码/模块名 | ❌ | 【代码推导】`luminol_api.h:27` |
| `0x8F300080..0x8F3000A0` | 32 B | QEMU 测试 | `qemu_stage_ext_t`（magic `"QEMU"`） | ❌ | 【代码推导】`feat_lut.c:50`、`feat_menu_bg.c:27` |
| `0x8F300100..0x8F300130` | 48 B | Phase 6 LUT | `lut_telem_t` 12×u32 | ❌ | 【代码推导】`feat_lut.c:47` |
| `0x8F300130..0x8F301000` | ~3.9 KiB | Luminol | 预留 | ❌ | 【代码推导】`ui_gfx.h:72-73` |
| `0x8F400000..0x8F660000` | 2.4 MiB | Wallpaper | 960×640 RGBA 解码缓冲 | ❌ | 【代码推导】`ui_gfx.h:74-75` |
| `0x8F660000..0x8F800000` | 1.6 MiB | Wallpaper / LUT 临时 | 文件读入临时区（≤1.6 MiB） | ⚠️ 临时，用完即弃 | 【代码推导】`feat_menu_bg.c:612,619`、`feat_lut.c:1037` |
| `0x8F500000..0x8F540000` | 256 KiB | QEMU 测试专用 | NV16 帧 / 描述符 / canary | ❌（仅 QEMU） | 【代码推导】`luminol_phase6_lut_qemu_test.py:64-71` |
| `0x8F600000..0x8F700000` | 1 MiB | QEMU 测试专用 | `.cube` 源 | ❌（仅 QEMU） | 同上 `CUBE_BUF_PA` |
| `0x8F700000..0x8F800000` | 1 MiB | QEMU 测试专用 | WAV/JPEG 暂存 | ❌（仅 QEMU） | 【代码推导】`luminol_phase5_qemu_test.py:46-47` |

### 1.4 `0x0F000000..0x0F1F0000`（WIN1）—— **与 §1.3 是同一块物理内存**

**结论**：`VA 0x0F0C0000` 与 `PA 0x8F0C0000` 指向同一字节。**WIN1 不是"另一块内存"，它是 8 MiB 音频池的低地址别名。** 这是本次事故的核心认知错误。

**证据**：

1. 【已实测】`scratch/alias_probe.py`（本会话，QEMU `pvc03v` + Service 通道）输出：

   ```
   pattern: a0a1a2a3a4a5a6a7a8a9aaabacadaeaf
   WIN1 0F0C0000 -> 8F0C0000    a0a1...aeaf  (ALIAS)
   PA  8F0D0000 -> 0F0D0000     a0a1...aeaf  (ALIAS)
   WIN1 0F0E0000 -> 8F0E0000    a0a1...aeaf  (ALIAS)
   WIN1 0F100000 -> 8F100000    a0a1...aeaf  (ALIAS)
   WIN1 0F660000 -> 8F660000    a0a1...aeaf  (ALIAS)
   NEG  06374000 -> 0F374000    0000...0000  (distinct)   ← 负对照
   reverse 8F0C0100 -> 0F0C0100: deadbeef...  ALIAS
   ```

2. 【代码推导】`qemu/pvc03v.c:4820-4832`：`low_alias` 把 `0x00000000..0x3FFFFFFF` 别名到 `machine->ram` 偏移 0，而 `machine->ram` 挂在 `PVC03V_RAM_BASE = 0x80000000`（`pvc03v.c:51`、`4821`）。因此 `VA 0x0F0C0000 → ram+0x0F0C0000 → PA 0x8F0C0000`。注释原文：`Bank 0 (1 GiB): uncached 0x80000000..0xBFFFFFFF, cached 0x00000000..0x3FFFFFFF`。
3. 【代码推导】`luminol_api.h:22-23` 把 `0x0F000000..0x0F1F0000` 命名为"Extended 1,984 KiB RWX window"，`mk_luminol.py:32` 同样当作独立窗口 —— **这两处注释具有误导性**，必须在文档与代码注释中同时改正（见 §3.7）。

**推论（必须写进代码注释）**：模块若把 `.bss` 或固定缓冲放在 WIN1 的 `0x0F000000..0x0F1F0000`，等价于直接占用 8 MiB 音频池的前 1.98 MiB。当前 `LUT_SNAP_PA/WORK_PA` 正是如此（`MEM_DIAG_KIND_PA` 随内存诊断页一并删除）。

---

## 2. 不变量与构建门禁

### 2.1 不变量 I-1：模块 BSS 末尾

```
I-1  __bss_end <= 0x06380000        （硬性，经验阈值；越界即 §4.1 错误）
I-1' __bss_end <= 0x063B0000        （硬性，格式阈值；0x063B0000 存 body_ver）
```

**现状（final 1d6a67e，已实测）**：`__bss_start=0x0637C568`，`__bss_end=0x0637E1F3`，余量 **7,693 B**。
**危险**：余量只有约 7.5 KiB。任何新增 `static` 数组（例如 `uint8_t buf[8192]`）都会越界，且**编译不会报错**。

#### 门禁 1：linker `ASSERT`（第一道，构建即失败）

在 `luminol/mod/luminol_mod.ld` 的 `.bss` 输出段**之后**加：

```ld
/* ---- Stability invariants (see notes/LUMINOL_STABILITY_PLAYBOOK.md §2.1) ---- */
ASSERT(__bss_end <= 0x06380000,
       "LUMINOL: module .bss crossed 0x06380000 (official runtime area). Move buffers to a registered scratch region; see STABILITY_PLAYBOOK §3.")
ASSERT(__bss_end <= 0x063B0000,
       "LUMINOL: module .bss crossed 0x063B0000 (body_ver page).")
ASSERT(ADDR(.text) + SIZEOF(.text) + SIZEOF(.data) <= 0x06380000,
       "LUMINOL: .text/.data alone reach 0x06380000.")
```

> 注意：`ASSERT` 里的表达式必须在链接期可求值（`__bss_end`/`ADDR()`/`SIZEOF()` 都可以）。这一段放在 `SECTIONS { ... }` **内部末尾**，`/DISCARD/` 之前。

#### 门禁 2：`tools/mk_luminol.py` 打包期检查（第二道，覆盖手工 `--load-addr`）

`mk_luminol.py:31-39` 目前只检查"落在 WIN0/WIN1"：

```python
WIN0 = (0x06371000, 0x063B0000)
WIN1 = (0x0F000000, 0x0F1F0000)

def addr_allowed(addr: int, total_size: int) -> bool:
    if (addr & 3) != 0 or total_size <= 0:
        return False
    end = addr + total_size
    return (WIN0[0] <= addr and end <= WIN0[1]) or (WIN1[0] <= addr and end <= WIN1[1])
```

改为（同时修掉 WIN1 的语义错误 —— 它其实不是独立窗口）：

```python
# WIN0: real module window. 0x06380000..0x063B0000 is OFFICIAL runtime memory,
# not a Luminol extension: never accept a payload+BSS that reaches it.
WIN0 = (0x06371000, 0x06380000)      # hard ceiling for payload + bss
WIN0_HARD = 0x063B0000               # format ceiling (body_ver lives here)

# WIN1 is NOT separate RAM: VA 0x0F000000.. aliases PA 0x8F000000..
# (pvc03v.c:4820 low_alias). It is the official 8 MiB audio scratch pool.
# Loadable modules must NOT be placed there at all.
WIN1 = None

def addr_allowed(addr: int, total_size: int) -> bool:
    if (addr & 3) != 0 or total_size <= 0:
        return False
    end = addr + total_size
    if not (WIN0[0] <= addr and end <= WIN0[1]):
        return False
    if end > WIN0_HARD:
        return False
    for r in REGISTERED_SCRATCH:            # §3.1 registry, phys space
        if overlaps(addr, end, r.start, r.end):
            raise ValueError(
                f"payload/bss 0x{addr:08x}..0x{end:08x} overlaps registered "
                f"region {r.name} 0x{r.start:08x}..0x{r.end:08x}")
    return True
```

#### 门禁 3：加载期拒绝（第三道，保护已发布的旧 `LUMINOL.BIN`）

`luminol/firmware/luminol_stub.c:160-172` 的 `luminol_addr_allowed()` 只判窗口，`244-247` 无条件清零：

```c
    if (hdr->bss_size)
        luminol_zero(dst + hdr->payload_size, hdr->bss_size);   /* line 245 */
    luminol_cache_flush(dst, hdr->payload_size + hdr->bss_size); /* line 247 */
```

改为"拒绝而不是覆盖"：

```c
/* Return 1 only if payload+bss stays strictly below the official runtime area. */
static int luminol_addr_allowed(uint32_t addr, uint32_t total_size)
{
    uint32_t end;
    if ((addr & 3u) != 0u || total_size == 0u)
        return 0;
    if (addr > 0xFFFFFFFFu - total_size)
        return 0;
    end = addr + total_size;
    /* WIN0 only; 0x06380000..0x063B0000 is official runtime memory. */
    if (addr < LUMINOL_WIN0_BASE)          return 0;
    if (end  > LUMINOL_WIN0_SAFE_END)      return 0;   /* 0x06380000 */
    return 1;
}
```

并在 `luminol_validate_header()` 中把失败路径指向新错误码（`LUMINOL_ST_ERR_ADDR = 0x4C450003` 已有），**保留**原有"清零缓冲后继续开机"的安全语义（`luminol_stub.c:240-241` 的 CRC 失败路径已经是这个模式）。

> 为什么"拒绝"优于"截断"：截断会让模块在缺 BSS 的情况下运行，故障表现更隐蔽。拒绝 + `diag->status` 可见，才是可诊断的失败。

#### 门禁 4：运行时自检（第四道，防链接脚本被人改坏）

`luminol_main()` 开头（`mod_luminol_menu.c:351` 之后）加：

```c
extern uint8_t __bss_end[];   /* provided by luminol_mod.ld */

#define LMN_WIN0_SAFE_END 0x06380000u

static int lmn_self_check(void)
{
    if ((uint32_t)__bss_end > LMN_WIN0_SAFE_END)
        return -2;
    /* every registered fixed region must be inside the 8 MiB pool */
    if (!lmn_scratch_registry_ok())
        return -3;
    return 0;
}
```

`luminol_main` 在拿到 `ctx` 后立刻调用；非 0 时写 `diag->status = 0x4C45xxxx`、`diag->detail = rc` 并 `return rc`（**不安装任何 hook**）。这样"越界"会表现为"Luminol 菜单不生效"，而不是"相机报系统错误"。

### 2.2 不变量 I-2：固定 scratch 必须登记

```
I-2  任何固定地址缓冲 ∈ 预留表，且任意两段不重叠
```

**最终状态（1d6a67e，已实测/代码推导）**：

| 缓冲 | 地址 | 是否登记 | 冲突对象 |
|---|---|---|---|
| `g_lut_work` | `0x0F0C0000` | ✅ 已登记 | SFX first-fit 已从 `0x8F200000` 起，且注册表避让 |
| `g_slot_snap` | `0x0F0D0000` | ✅ 已登记 | 同上 |
| `g_blk_kind` | 栈上 2 KiB | n/a（不再固定） | 不再使用 `0x0F0E0000` |
| wallpaper `tmp` | `0x0F660000` | ❌ 未登记 | SFX 池；已知差距，待登记 |
| LUT `tmp_rgb8` | `0x0F660000` | ❌ 未登记 | 同 wallpaper（互斥但未声明）；已知差距 |

**替代方案对比**（回答"固定区 vs 分池 vs 压缩"）：

| 方案 | 可行性 | 评价 |
|---|---|---|
| A. 固定区 + 预留表 | ✅ 推荐 | 改动最小、可断言、可诊断；代价是要维护一张表 |
| B. 运行时分池（每个 feature 一个 sub-arena） | ⚠️ 过度设计 | 8 MiB 池不是我们的，分池等于替官方做内存管理，风险更高 |
| C. 压缩/复用缓冲 | ✅ 局部采用 | `g_blk_kind` 8 KiB 完全可以改成 `uint8_t bits[2][1024]`（2 bit/块 = 2 KiB）或干脆**不缓存**（每次重扫）；`g_slot_snap` 4×2,920=11,680 B 可缩到"只在用时快照 1 槽" |

**结论**：以 A 为主，C 用于把总占用压到最小（详见 §3.5 的具体收敛建议）。

### 2.3 不变量 I-3：功能间 scratch 不重叠

见 §3。断言形式：

```
I-3  ∀ i≠j: [start_i, end_i) ∩ [start_j, end_j) = ∅
```

### 2.4 不变量 I-4：hook 生命周期完整

```
I-4  每个 patched 站点在 restore 后必须字节等于原始 (prog==ram)
```

**现状检查点（2026-11-29 已实测）**：

| 站点 | 原字节 | 恢复后校验 |
|---|---|---|
| `0x068243C0` | `2de9 f043` | Phase 6 日志 `restored hook=['0xe92d','0x43f0']` ✅ |
| `0x066AE770` | `13d0` | 同上 `play=0xd013` ✅ |
| `0x072895F8`（page compositor 调用 0） | `f7ff fd6e` | ✅ 按需安装 + `feat_menu_bg_restore_hook()` 恢复，Phase 5 验证 6/6 原字节读回一致 |
| `0x0728962E`（page compositor 调用 1） | `f7ff fd53` | ✅ 同上（壁纸 OFF 时开机即保持原厂） |
| `0x0728A3B8`（menu present 调用） | `f005 ffd7` | ✅ 同上 |
| `0x07290378/0x07299282/0x072994D4` | `f633d4af` / `f62ad52a` / `f62ad401` | ✅ 同上（pass-through 且关闭壁纸即恢复原半字） |
| `0x068A35A6`（菜单入口） | `70b5 0e46` | 模块常驻入口；拔 SD / 按 `Q.MENU` 重启即 100% 原厂 |

---

## 3. Scratch 预留 API

### 3.1 数据结构（`luminol/mod/lmn_scratch.h`，新建）

```c
/* lmn_scratch.h — single source of truth for every fixed scratch region.
 * See notes/LUMINOL_STABILITY_PLAYBOOK.md §3.
 *
 * RULES
 *  1. A region must be registered here BEFORE first use.
 *  2. Regions are PHYSICAL addresses inside 0x8F000000..0x8F800000.
 *  3. VA 0x0Fxxxxxx == PA 0x8Fxxxxxx (aliases!). Always register the PA.
 *  4. The SFX first-fit allocator MUST treat every registered region as busy.
 *  5. Memory Diagnostics MUST render every registered region as "Luminol".
 */
#ifndef LMN_SCRATCH_H
#define LMN_SCRATCH_H

#include <stdint.h>

#define LMN_POOL_START   0x8F000000u
#define LMN_POOL_END     0x8F800000u

/* owner ids (stable; also used as MemDiag colour classes) */
enum {
    LMN_OWN_STACK   = 1,
    LMN_OWN_DIAG    = 2,
    LMN_OWN_TELEM   = 3,
    LMN_OWN_WALLPAP = 4,
    LMN_OWN_SFX     = 5,   /* dynamic: allocated at runtime, not in the table */
    LMN_OWN_LUT     = 6,
    LMN_OWN_MEMDIAG = 7,
    LMN_OWN_TMP     = 8,   /* transient (file staging); registered, never freed */
    LMN_OWN_QEMU    = 9,   /* QEMU-only staging; never present on real HW */
};

typedef struct {
    const char *name;
    uint32_t    phys_start;
    uint32_t    phys_end;      /* exclusive */
    uint8_t     owner;
    uint8_t     transient;     /* 1 = may be reused by its owner only */
    uint8_t     pad[2];
} lmn_region_t;

/* ---- query ---- */
const lmn_region_t *lmn_regions(uint32_t *count);   /* NULL-terminated table */
int  lmn_region_overlaps(uint32_t phys_start, uint32_t phys_end);
const lmn_region_t *lmn_region_at(uint32_t phys_addr);

/* ---- integrity ---- */
int  lmn_scratch_registry_ok(void);  /* 0 = OK; else index of first bad region */

/* ---- allocation (SFX only; the sole dynamic user of the pool) ---- */
uint32_t lmn_scratch_alloc(uint32_t bytes, uint32_t align, uint32_t owner_hint);

#endif
```

表本体（**早期目标设计，未采用；最终实现见 `ui_gfx.c:62-68`**）：

```c
static const lmn_region_t k_regions[] = {
  /* name            start        end          owner            transient */
  { "stack",         0x8F1F0000u, 0x8F200000u, LMN_OWN_STACK,   0 },
  { "diag",          0x8F300000u, 0x8F300080u, LMN_OWN_DIAG,    0 },
  { "lut-telem",     0x8F300100u, 0x8F300130u, LMN_OWN_TELEM,   0 },
  { "lut-work",      0x8F3F0000u, 0x8F3F4000u, LMN_OWN_LUT,     0 }, /* 10,692 B -> 16 KiB */
  { "lut-snapshot",  0x8F3F4000u, 0x8F3F7000u, LMN_OWN_LUT,     0 }, /* 4x2,920 -> 12 KiB  */
  { "memdiag-kind",  0x8F3F7000u, 0x8F3F7800u, LMN_OWN_MEMDIAG, 0 }, /* 2 KiB bit pair     */
  { "wallpaper",     0x8F400000u, 0x8F660000u, LMN_OWN_WALLPAP, 0 },
  { "file-staging",  0x8F660000u, 0x8F800000u, LMN_OWN_TMP,     1 },
  { "qemu-stage",    0x8F300080u, 0x8F3000A0u, LMN_OWN_QEMU,    0 },
};
```

> **最终实现说明（1d6a67e）**：上面 `0x8F3F0000` 迁移方案**未采用**。实际 shipped 代码在 `ui_gfx.c:62-68` 维护 5 段表：`0x8F0C0000..0x8F0D0000` LUT work、`0x8F0D0000..0x8F0E0000` LUT snap、`0x8F1F0000..0x8F200000` stack、`0x8F300000..0x8F301000` diag/telem/QEMU staging、`0x8F400000..0x8F660000` wallpaper。MemDiag 2 KiB map 在栈上；`0x8F660000..0x8F800000` 文件暂存与 QEMU-only 区**尚未登记**（已知差距）。SFX first-fit 从 `0x8F200000` 起（`feat_sfx.c:204`），并通过 `lmn_region_overlaps()` 避让注册区。

### 3.2 查询/校验实现

```c
const lmn_region_t *lmn_regions(uint32_t *count)
{
    if (count) *count = (uint32_t)(sizeof(k_regions) / sizeof(k_regions[0]));
    return k_regions;
}

int lmn_region_overlaps(uint32_t s, uint32_t e)
{
    for (uint32_t i = 0; i < sizeof(k_regions)/sizeof(k_regions[0]); i++) {
        const lmn_region_t *r = &k_regions[i];
        if (s < r->phys_end && r->phys_start < e)
            return 1;
    }
    return 0;
}

int lmn_scratch_registry_ok(void)
{
    const uint32_t n = sizeof(k_regions)/sizeof(k_regions[0]);
    for (uint32_t i = 0; i < n; i++) {
        const lmn_region_t *a = &k_regions[i];
        if (a->phys_end <= a->phys_start)                 return (int)i + 1;
        if (a->phys_start < LMN_POOL_START)               return (int)i + 1;
        if (a->phys_end   > LMN_POOL_END)                 return (int)i + 1;
        for (uint32_t j = i + 1; j < n; j++) {
            const lmn_region_t *b = &k_regions[j];
            if (a->phys_start < b->phys_end && b->phys_start < a->phys_end)
                return (int)i + 1;                         /* I-3 violated */
        }
    }
    return 0;
}
```

### 3.3 改造 `feat_sfx.c` 的 first-fit

现状（`feat_sfx.c:145-176` `range_conflicts()`、`178-199` `alloc_sfx_region()`）只认：LMXTSLOT 头、其它活跃 slot、stack/diag/wallpaper。**它不知道 LUT / MemDiag 的固定缓冲**，所以 first-fit 从 `0x8F000000` 起会直接吃掉 `0x8F0C0000`。

改造（保留原有三条判据，前置统一的登记表判据）：

```c
static int range_conflicts(uint32_t idx, uint32_t cand_start, uint32_t cand_end,
                           int menu_bg_active)
{
    if (cand_start < SCRATCH_PHYS_START || cand_end > SCRATCH_PHYS_END ||
        cand_end <= cand_start)
        return 1;

    /* (0) NEW: every registered Luminol region is busy, unconditionally.
     *     This is what makes LUT / MemDiag / stack / wallpaper visible. */
    if (lmn_region_overlaps(cand_start, cand_end))
        return 1;

    /* (1) live sound-table slots (unchanged) */
    const volatile s5_sound_entry_t *tbl =
        (const volatile s5_sound_entry_t *)SOUND_TABLE_VA;
    for (uint32_t i = 0u; i < SOUND_SLOT_COUNT; i++) {
        if (i == idx) continue;
        uint32_t pcm = (tbl[i].addr & 0x7FFFFFFFu) | 0x80000000u;
        uint32_t sz  = tbl[i].size;
        if (pcm >= SCRATCH_PHYS_START && pcm < SCRATCH_PHYS_END && sz > 0u) {
            uint32_t st = (pcm >= SCRATCH_PHYS_START + LMXT_HDR_SIZE)
                          ? (pcm - LMXT_HDR_SIZE) : SCRATCH_PHYS_START;
            st &= ~(SCRATCH_BLOCK_SIZE - 1u);
            uint32_t en = round_up_1k(pcm + sz + LMXT_TAIL_BYTES);
            if (cand_start < en && st < cand_end)
                return 1;
        }
    }

    /* (2) stray LMXTSLOT headers left by previous runs (unchanged) */
    for (uint32_t a = cand_start; a < cand_end; a += SCRATCH_BLOCK_SIZE) {
        const volatile uint32_t *h = (const volatile uint32_t *)a;
        if (h[0] == LMXT_MAGIC_LO && h[1] == LMXT_MAGIC_HI &&
            h[2] < SOUND_SLOT_COUNT && h[2] != idx &&
            h[3] > 0u && h[3] <= SFX_MAX_SAMPLES)
            return 1;
    }
    return 0;
}
```

并且**删除** `feat_mem_is_reserved()` 的三段硬编码判据，改为一行：

```c
int feat_mem_is_reserved(uint32_t phys_start, uint32_t phys_end, int menu_bg_active)
{
    (void)menu_bg_active;                    /* wallpaper is registered now */
    return lmn_region_overlaps(phys_start, phys_end);
}
```

> `menu_bg_active` 参数保留只为 ABI 兼容；是否启用 wallpaper 由注册表里该段是否存在决定（见 §3.4 的"按需注册"）。

### 3.4 让 Memory Diagnostics 正确显示"Luminol 保留"

```c
    /* 3. Overlay Luminol hard-reserved regions — driven by the registry, not
     *    by hand-written constants. Adding a feature automatically updates
     *    the map; forgetting to register is caught by lmn_scratch_registry_ok(). */
    uint32_t nreg = 0;
    const lmn_region_t *reg = lmn_regions(&nreg);
    for (uint32_t i = 0u; i < nreg; i++) {
        if (reg[i].owner == LMN_OWN_QEMU && !lmn_qemu_mode())   continue;
        if (reg[i].owner == LMN_OWN_WALLPAP && !menu_bg_active) continue;
        if (reg[i].owner == LMN_OWN_TMP)                        continue; /* transient */
        mark_blocks(reg[i].phys_start, reg[i].phys_end, MEM_KIND_LMN_SYS);
    }
```

`kind_label()`（`feat_mem_diag.c` 中已有 `"Luminol"`）再细分为 `"Luminol/LUT"`、`"Luminol/Diag"` 等，直接用 `reg[i].name`。

### 3.5 把 MemDiag 块图搬出池 + 压缩（同时解决 §4.1）

**【已修复 1d6a67e】** `g_blk_kind` 不再固定到 `0x8F0E0000`，也不放模块 `.bss`。`feat_mem_diag_scan()` 在栈上使用 `uint8_t blk_kind[2048]`（2 bits/块 × 8,192 块），扫描前解析 sound table、遇到 live SFX 范围不读取内容，每 256 块 `ui_sleep_ticks(1)`（`feat_mem_diag.c:87-155`）。

```c
/* 2 bits per 1 KiB block x 8192 blocks = 2048 B, stack-local. */
uint8_t blk_kind[2048];
```

> 下面“8 KiB → 2 KiB、放 .bss”是当时的收敛方案；最终改为**栈上 map**，不要再把 map 放回 `0x8F..` 池或模块 `.bss`。

- **彻底消除"元数据放进被扫描区"的设计**：MemDiag 的**扫描目标**与**扫描结果**必须在不同地址空间。这条要写进 §0.3 铁律 4。

> 收益：一次改动同时消除 (a) `g_blk_kind` 与 SFX 的地址别名，(b) MemDiag 写池导致的系统错误（§4.1 实验 D），(c) 池内固定区 8 KiB → 0（栈上临时 2 KiB）。

### 3.6 失败时拒绝加载而不是静默覆盖

三层（与 §2.1 一致）：

| 层 | 触发时机 | 行为 | 用户可见 |
|---|---|---|---|
| 链接期 `ASSERT` | `make` | 构建失败 | 开发者立刻看到 |
| 打包期 `mk_luminol.py` | `mk_luminol` | `ValueError`，不产出 `LUMINOL.BIN` | 开发者立刻看到 |
| 加载期 `luminol_addr_allowed` | 开机挂载 | `diag->status = 0x4C450003`，模块不执行 | 菜单不出现 + 服务通道可读状态 |
| 运行期 `lmn_self_check` | `luminol_main` 首行 | `diag->status = 0x4C450006`，无 hook 安装 | 菜单不出现 |

**新增状态码**（`luminol_api.h`）：

```c
#define LUMINOL_ST_ERR_BSS     0x4C450006u /* .bss crossed 0x06380000 */
#define LUMINOL_ST_ERR_REGION  0x4C450007u /* scratch registry overlap */
```

### 3.7 必须同时改正的文档/注释

- `luminol_api.h:22`：`LUMINOL_WIN1_BASE 0x0F000000u /* Extended 1,984 KiB RWX window */` → 改为
  `/* NOT separate RAM: aliases PA 0x8F000000.. (official 8 MiB audio pool). Do NOT load modules here. */`
- `mk_luminol.py:32` 同上。
- `feat_lut.c:93-96`、`feat_mem_diag.c:17-22` 的注释"WIN1 固定 scratch"必须写明"= 8 MiB 池的别名"。

### 3.8 QEMU 断言（可自动化，不靠截图）

在 `luminol_phase5_qemu_test.py` 中加入（放在 Slot #1 分配之后）：

```python
        # ---- I-3: no two features may overlap in the pool ------------------
        REGIONS = [
            ("stack",      0x8F1F0000, 0x8F200000),
            ("diag",       0x8F300000, 0x8F300080),
            ("lut-telem",  0x8F300100, 0x8F300130),
            ("lut-work",   0x8F3F0000, 0x8F3F4000),   # after the migration (§3.1)
            ("lut-snap",   0x8F3F4000, 0x8F3F7000),
            ("memdiag",    0x8F3F7000, 0x8F3F7800),
            ("wallpaper",  0x8F400000, 0x8F660000),
        ]
        def _ov(a0, a1, b0, b1):
            return a0 < b1 and b0 < a1
        for i in range(len(REGIONS)):
            for j in range(i + 1, len(REGIONS)):
                n1, s1, e1 = REGIONS[i]
                n2, s2, e2 = REGIONS[j]
                assert not _ov(s1, e1, s2, e2), f"registry overlap {n1} vs {n2}"
        # live SFX slot must miss every registered region
        for nm, s, e in REGIONS:
            assert not _ov(pcm_pa - 16, pcm_pa + pcm_sz + 2048, s, e), \
                f"SFX Slot #1 overlaps {nm}"

        # ---- and the region must be byte-identical after a full MemDiag scan
        pre  = read_bytes(svc, pcm_pa, 4096)
        _memdiag_scan()
        post = read_bytes(svc, pcm_pa, 4096)
        assert pre == post, "MemDiag scan mutated live SFX PCM"
```

最后一条是本手册最重要的一条断言：**它把"MemDiag 不得写池"变成了可自动执行的回归**，而不是靠看图。

---

## 4. Save & Exit 生命周期

> **【历史·2026-11-30 起已删除该功能】** Hub 里已没有 "Save Settings & Exit" 行（现为 6 行），保存改为**任一退出路径**（BACK / `Q.MENU` / 电源开关）在 `dirty` 时写 SD；持久化**只写 SD**，不写 NAND、也不写 `eep_ow` 影子。本章以下内容保留为**当时的设计与实测记录**，其中的 `0x068324CB`、`eep_ow` 影子、`MEM_DIAG` 都不再是当前实现。当前模型见 [`DEBUG_CARDS.md`](DEBUG_CARDS.md) C7 与 [`OFFICIAL_SETTINGS_PERSISTENCE.md`](OFFICIAL_SETTINGS_PERSISTENCE.md) §16。

### 4.1 现状与实测矩阵（这是本文最关键的一节）

对 `luminol_phase5_qemu_test.py` 做变体（均用 `/tmp` 私有 flash 副本），跑完"4 功能 + Save & Exit"，用 `p5_8d_after_save.png` 判定：

> **【历史·Phase 5 诊断期】** 下表是修复前/无壁纸旧 build 的对照矩阵（mean 4.99 / 26.71）。final canonical 3/3 的 `p5_8d` mean 为 **61.68 / 61.70 / 64.19**，见 §7.1 与文末交付状态；不要把 26.71 当成当前带壁纸基线。

| # | 变体 | MemDiag | 额外动作 | 结果 | `p5_8d` 均值 | 证据 |
|---|---|---|---|---|---|---|
| 1 | `p5_verify`（原版） | ✅ 进入 2 次 | — | ❌ 系统错误 | **4.99** | 【已实测】`/tmp/p5_verify/p5_8d_after_save.png` |
| 2 | `_p5_nowall` | ✅ | 保存前关掉 wallpaper | ❌ 系统错误 | **4.99** | 【已实测】`/tmp/p5_nowall/p5_8d_after_save.png` |
| 3 | `_p5_nomem` | ❌ 不进 | — | ✅ 干净（官方"其他"菜单可见） | **26.71** | 【已实测】`/tmp/p5_nomem/p5_8d_after_save.png` |
| 4 | `p5_poke_same` | ❌ 不进 | 在 `0x8F0E0000` 回写**逐字节相同**的 8 KiB | ✅ 干净 | **26.71** | 【已实测】`/tmp/p5_poke_same/p5_8d_after_save.png` |
| 5 | `p5_poke_hi` | ❌ 不进 | 在 `0x8F0E0000` 写 8 KiB **全零** | ❌ 系统错误 | **4.99** | 【已实测】`/tmp/p5_poke_hi/p5_8d_after_save.png` |
| 6 | `p5_poke_lo` | ❌ 不进 | 在 `0x8F200000` 写 8 KiB **全零** | ❌ 系统错误 | **4.99** | 【已实测】单次，`/tmp/p5_poke_lo/`（**需重复**） |
| 7 | Phase 6 only | ❌ | 只走 LUT 路径 | ✅ 干净 | **25.80** | 【已实测】`/tmp/p6_lut_verify/18_after_save.png` |
| 8 | `p5_walldump` | ✅ | 同 #1 | ❌ 系统错误 | 4.99 | 【已实测】`/tmp/p5_walldump/` |

**判据说明**：干净时官方"其他"菜单可见、`(480,300)=(220,220,220)`、整图均值 ≈ 26.7；错误时整屏只剩 1 个对话框 + 电池图标、均值 ≈ 5.0。**这个均值是比 OCR/模板匹配更稳的判别器**，可以直接当断言。

**从矩阵可直接得出的结论**：

- **必需条件**：`MemDiag` 参与（#1/#2/#8 错，#3 净）。
- **充分条件已定位到"改写 `0x8F0E0000` 的内容"**：不进 MemDiag、只把同一块 8 KiB 写成零（#5），错误完全复现；而回写相同字节（#4）干净。→ **`g_blk_kind` 的写入是充分原因，不只是相关。**【已实测】
- **wallpaper 无关**：#2 关掉 wallpaper 仍错。
- **NAND commit 不是唯一原因**：#5 在进入 MemDiag 之前就破坏了数据，之后才 Save & Exit。
- **`0x8F200000` 也敏感**（#6）→ 说明"敏感区"至少覆盖 `0x8F0C0000..0x8F0E2000` 与 `0x8F200000..0x8F202000`，**不能用"MemDiag 显示 Zero 就是空闲"来选地址**。**待验证**：对 `0x8F200000` 再做 2 次重复，并对 `0x8F700000`（`WAV_STAGE_PA`，测试本身写入 254 KB 且 #3 干净）做同规模零写入，确认"整池敏感"还是"特定段敏感"。

### 4.2 系统错误是谁弹出的

**结论**：是官方**主动的错误处理对话框**，不是看门狗、不是崩溃、不是任务挂死。

**证据**：

1. 【已实测】错误文案与会话截图一致：`请关闭相机，` / `然后重新打开`（两行，居中白框，右上角电池图标）。`/tmp/p5_verify/p5_8d_after_save.png`、`/tmp/p5_poke_hi/p5_8d_after_save.png` 两图**逐字节同源**（同尺寸、同均值 4.99）。
2. 【已实测】文案来源：`output/decrypted/osdover.bin`（"FDL Font" 资源，文件偏移 `0x87685A`，UTF-16LE），其**前后邻居全是同一类错误提示字符串**：
   ```
   图像 / 无法删除某些图像 / 请关闭闪光灯 / 模式旋钮不在正确位置 / 请使用闪光灯 /
   已保护图像未被删除 / **请关闭相机，然后重新打开** / 监视器关闭 / Not Found /
   请更换电池 / 复制成功完成 / 无法创建文件夹 / ...
   ```
   同一分区另有英文 `System Error` / `System Error (O.I.S.)`（偏移 `0x569A60` 附近）。→ 这是官方**统一错误提示表**，由 UI 层按键索引取值，说明是软件主动弹框。
3. 【代码推导】该对话框仍能完整绘制（DMP 帧、字体、电池图标齐全），说明 UI 任务与 DMP 都活着；若看门狗复位或任务挂死，画面会停在最后一帧或黑屏，不会渲染新对话框。
4. **待验证**：错误码从哪来。所需实验：在 QEMU 中 `stop` 于 `0x068324CB`（`FN_EEP_OW_COMMIT_SAVE`）返回处，读取其返回值与 `0x062B5C26`/错误状态区；或在对话框出现后 dump 官方错误状态全局变量（需先在 `program.bin` 中定位该变量的引用点）。**在此之前，"哪个子系统的校验失败"只能写"未确定"。**

### 4.3 正确的 Save & Exit 状态机

```
                ┌──────────────────────────────────────────┐
   [Hub 前台]   │ S0  RUNNING                              │
                │  hook 已装: swap3 + menu + (LUT/CDU)     │
                │  g_bg_suspended = 0                       │
                └───────────────┬──────────────────────────┘
                                │ 用户按 SET on Row 7
                                ▼
                ┌──────────────────────────────────────────┐
                │ S1  QUIESCE                              │
                │  1. g_bg_suspended = 1   （先停 blend）   │
                │  2. ui_wait_release(BTN_SET)（防重复触发） │
                │  3. 若本功能改了官方表/缓冲：先还原       │
                └───────────────┬──────────────────────────┘
                                ▼
                ┌──────────────────────────────────────────┐
                │ S2  PERSIST                              │
                │  4. 填 cfg + CRC32（幂等：每次都重算）    │
                │  5. 写 0x062BA000 的 64 B 槽              │
                │  6. if persist_mode==0: eep_ow commit     │
                │     (0x068324CB) —— 唯一会写 NAND 的步骤  │
                │  7. 复查哨兵 0x062BA1FE == 0xDF19         │
                └───────────────┬──────────────────────────┘
                                ▼
                ┌──────────────────────────────────────────┐
                │ S3  RE-ARM / RELEASE                     │
                │  8. g_bg_suspended = 0                   │
                │     （page/present hook；不是先 repaint） │
                │  9. ui_wait_release(BTN_BACK|BTN_SET)     │
                │ 10. ui_sleep_ticks(30) 让官方菜单稳定     │
                └───────────────┬──────────────────────────┘
                                ▼
                ┌──────────────────────────────────────────┐
                │ S4  RETURN                               │
                │ 11. return → 官方菜单恢复事件循环         │
                └──────────────────────────────────────────┘

  任意步骤失败 → S9 ROLLBACK:
     - 不写 NAND（若 S2 步骤 6 尚未执行）
     - 若已写：报告 rc，**不回滚 NAND**（A/B 双槽天然可回退）
     - 立即 g_bg_suspended = 0，回到官方菜单（不要依赖 `repaint()`）
     - 写 diag->status/detail 供服务通道读取
```

**最终实现（1d6a67e，page/present hook 架构）**：

```c
/* mod_luminol_menu.c:379-385 */
feat_menu_bg_set_suspended(0);   /* 返回官方菜单前 re-arm */
ui_wait_release(BTN_BACK | BTN_SET);
ui_sleep_ticks(30u);
return;
```

- 该顺序只适用于 page-compositor/present hook：blend 由 `feat_menu_bg.c:991-1091` 的 page hook（`orig()` + `vgFinish()` 后）和 `0x0728A3B8` present hook 在严格菜单判据下执行；三个 eglSwap 站点是 pass-through（`:920-924`）。
- `set_suspended(0)` 会设置约 125 ms 的 settle 窗口（`feat_menu_bg.c:725-737`），第一帧可能跳过，后续 repaint 补上；`p5_8d` 用有界轮询等待稳定帧。
- **eglSwap 时代的“repaint → 1 帧 → un-suspend”不再适用**；若未来把 blend 移回 eglSwap，才需要恢复该顺序。

### 4.4 `FN_UI_REPAINT = 0x0683291D` 是否安全

**结论**：安全，但**不是同步的**；当前 Save & Exit 不依赖它，因为 page/present hook 在官方 compositor/present 调用内执行。它只**投递**一次重绘请求，真正的 `eglSwapBuffers` 由 UI 任务在下一次迭代里调用。若未来把 blend 移回 eglSwap，必须 `repaint()` → 至少 1 帧 → `set_suspended(0)`，否则会出现“官方页被糊 wallpaper”。

### 4.5 幂等性与可测试性

**幂等要素**：

1. `cfg_save_to_eep()` 每次重算 `crc32`（`mod_luminol_menu.c:96` 已如此），`save_count++` **不算**幂等破坏（它是有意的计数器）→ 断言时应比对"除 `save_count`/`crc32` 外全部字段相同 + crc 自洽"。
2. `eep_ow commit` 只在 `persist_mode == 0` 时调用（`mod_luminol_menu.c:99-102`）。**反复 Save & Exit 不应改变 `persist_mode`。**
3. 哨兵 `0xDF19` 每次退出都必须复查。
4. 二次进入 Hub 时 `sel` 必须回到 0，`dirty` 必须为 0。

**QEMU 测试步骤（可直接写成断言）**：

```
1. 私有 flash：cp output/qemu/flash_full.bin /tmp/p6_xxx/flash_full.bin
   并 assert env["PVC03V_FLASH"].startswith("/tmp/")
2. boot → 打开官方菜单 → 进入 Luminol Hub
3. Save & Exit  #1 → 截图，断言 mean(p5_8d) > 20（无壁纸）/ >= 60（带壁纸，且两个壁纸点可见）
4. Save & Exit 后再次进入 Hub → 再 Save & Exit  #2
5. assert eep 64 B: magic/ver/size 不变；除 save_count/crc32 外逐字节等于 #1；
   crc32 == zlib.crc32(buf[16:64])；buf[0x1FE:0x200] == 19 DF
6. assert 全局 hook 站点字节等于 prog==ram 原值（见 §2.4 表）
7. assert swap/菜单 hook 仍安装（若功能仍启用）
8. assert 两次截图 mean 均 > 20（无壁纸）/ >= 60（带壁纸），且 (480,300) 接近 (220,220,220)
```

**期望内存值**：`0x062BA000` 起 64 B = `4C 4D 43 46 | 01 00 40 00 | <cnt LE> | <crc LE> | ...`；`0x062BA1FE..0x1FF = 19 DF`。

### 4.6 失败回滚

```c
typedef enum { LMN_SE_OK = 0, LMN_SE_ERR_SENTINEL = -1, LMN_SE_ERR_COMMIT = -2 } lmn_se_rc;

static lmn_se_rc lmn_save_and_exit(luminol_cfg_t *c)
{
    feat_menu_bg_set_suspended(1);
    ui_wait_release(BTN_SET);

    if (*(volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL) {
        lmn_se_finish();                       /* 恢复 UI，不写 NAND */
        return LMN_SE_ERR_SENTINEL;
    }
    cfg_pack(c);                               /* magic/ver/size/crc/save_count */
    mem_copy((void *)LUMINOL_EEP_SLOT_VA, c, sizeof(*c));
    if (c->persist_mode == 0u) {
        void_fn commit = (void_fn)FN_EEP_OW_COMMIT_SAVE;
        commit();                              /* 唯一写 NAND 的一步 */
        /* 官方 commit 无返回值可判；用哨兵复检代替 */
        if (*(volatile uint16_t *)LUMINOL_EEP_SENTINEL_VA != LUMINOL_EEP_SENTINEL) {
            lmn_se_finish();
            return LMN_SE_ERR_COMMIT;
        }
    }
    lmn_se_finish();                           /* re-arm -> release -> sleep 30 */
    return LMN_SE_OK;
}

static void lmn_se_finish(void)
{
    feat_menu_bg_set_suspended(0);             /* page/present hook 架构 */
    ui_wait_release(BTN_BACK | BTN_SET);
    ui_sleep_ticks(30u);
}
```

---

## 5. Wallpaper 管线

### 5.1 挂点选择：为什么是三个 `BL`，代价是什么（【历史·Phase 5 eglSwap】）

> **final 1d6a67e**：三处 eglSwap 仅保留 patch/pass-through；实际 blend 在 page-compositor/present hook（见 §3.5、§4.3）。以下为 Phase 5 历史分析。

**已知事实**：

- 【已实测】`0x0729036A` **不是逐帧** swap，只在 UI 页面更新时命中（`notes/QEMU_PHASE5_READONLY.md:13,96-121`）。
- 【已实测】`0x07299282`、`0x072994D4` 在整个 boot / live view / 菜单导航中**从未命中**（同上 `:117`）。**代码里却仍 patch 了它们**（`feat_menu_bg.c:22-24,805-807`）。
- 【已实测】当前代码 patch 的三处，字节替换在 boot 日志里可见：
  ```
  eglSwap BL site 0x07290378 patched bytes: e6f4dad5 (orig=33f6afd4)
  eglSwap BL site 0x07299282 patched bytes: ddf455d6 (orig=2af62ad5)
  eglSwap BL site 0x072994d4 patched bytes: ddf42cd5 (orig=2af601d4)
  ```

**三点的覆盖意图 vs 实际**：

| 站点 | 意图覆盖 | 实测是否触发 | 结论 |
|---|---|---|---|
| `0x07290378` | 官方 UI 页面更新（`0x0728A3AC→0x0729036A→0x07290378`） | ✅ 触发（`g_swap_hits=1`） | **唯一有效挂点** |
| `0x07299282` | 另一条 present 路径（推测：live view / playback 分支） | ❌ 未观察到 | 冗余；保留成本极低 |
| `0x072994D4` | 第三条（推测：另一种 surface 路径） | ❌ 未观察到 | 冗余 |

**优点/缺点**：

- 优点：三点全 patch 后，**任何**走 `eglSwapBuffers` 的路径都会被拦到；比 patch `0x0728A3AC`（只覆盖 UI 页面更新）更全面。
- 缺点：(a) 用 `B.W`（±16 MiB）替换 `BL`，**丢失 LR 语义**——但我们的 hook 是普通 C 函数且会 `bl orig_swap` 调用原函数，所以不影响；(b) 三处都 patch 意味着 **live view / playback 也会进 hook**，必须靠 `is_official_main_menu_frame()` 严格过滤（当前实现正是如此，见 `feat_menu_bg.c:674-703`），一旦判据误判就会把 wallpaper 糊到取景画面；(c) 时区向导等"深色对话框"可能满足判据（详见 5.4）。

**推荐**：保留三点（成本几乎为零，且能覆盖未来固件路径），但**必须**把过滤判据做得比现在更硬（5.4），并在 `diag` 里记录每个站点各自的命中计数，以便将来判断第 2/3 点是否真的无用。

### 5.2 A/B front/back 的真实语义

**结论**：`surf+0x10` / `surf+0x14` 是**固定顺序的两个 FB 指针（B / A），不是 front/back 标志**。当前"哪块是 back"由 `surf+0x0E`（u16）选择。

【已实测】`scratch/fb_probe.py` 三次采样（`/tmp/fbprobe/f{0,1,2}_*`）：

| 采样 | 动作 | `surf+0x0E` | `+0x10` | `+0x14` | FB A 有内容 | FB B 有内容 | 屏幕匹配 |
|---|---|---:|---|---|---|---|---|
| `f0` | 菜单第 1 帧 | **0** | `0x0DD0A800` | `0x0DA0A800` | ✅（`(820,24)=(1,1,1,255)`，`(60,355)=(30,30,30,255)`） | ❌ 全 `(0,0,0,0)` | A 5/6 点匹配，B 1/6 |
| `f1` | 按 `down` 后 | **0** | `0x0DD0A800` | `0x0DA0A800` | ✅ | ❌ 全 0 | A 5/6，B 1/6 |
| `f2` | 按 `up` 后 | **1** | `0x0DD0A800` | `0x0DA0A800` | ✅ | ✅（`(820,24)=(1,1,1,255)`） | A 5/6，B 5/6（两帧内容趋同） |

**读法**：
- `+0x10` / `+0x14` **三次完全相同**，证实"固定顺序"。
- `+0x0E` 在 `f0/f1` 为 0、`f2` 为 1 → 它是**轮转索引**，与"下一次写哪块"相关，**不是**"当前哪块在扫描输出"。
- `f0/f1` 两块内容差异极大（A 有菜单、B 全 0），说明**官方只往一块里画**，另一块是空的；`f2` 两块都有内容 → 说明 `up` 触发了一次完整的双缓冲切换。

**因此（重要）**：`+0x0E` 只能用来猜"下一帧会写到哪"，**不能**用来判定"这一帧会显示哪块"。要判断可见性，必须用 §5.3 的方法。

### 5.3 如何不猜地确定"当前是 back buffer"

三条可靠手段，按可靠性排序：

1. **与屏幕比对（最可靠，已实测有效）**：`screendump` 得到 960×640 的显示平面，与 A/B 各点比对（`f0/f1` 的 A 命中 5/6，B 命中 1/6，判别力足够）。实现只需 6–8 个采样点（`(820,24)`、`(60,355)`、`(650,440)`、`(480,300)`、`(200,100)`、`(900,600)`）。
2. **内容判据（已在产线代码里）**：`is_official_main_menu_frame()` 的"不透明深底 + LUMIX 蓝横线/竖线"判据。
3. **双缓冲序列（不推荐）**：`+0x0E` 的 0/1 交替只在"确实发生了 swap"时可靠，`f0/f1` 两次都是 0 说明它不跟踪每次绘制。

**实现建议**：在 hook 里对**两块都**尝试 blend（当前实现就是如此，`feat_menu_bg.c:764-765`），而不是先判定 back 再写 —— 这样从根上消除"选错 buffer"的风险，代价是多扫一次 960×640。当前 2 帧/次的开销可接受。

### 5.4 为什么 `g_swap_hits=1` 但截图仍是黑的（【历史·Phase 5 eglSwap】）

> **final 1d6a67e**：pre-composite 分支已禁用；实际路径是 `orig()` + `vgFinish()` 后 blend。以下为 Phase 5 历史分析。

**结论（已实测）**：blend 确实执行了，但**写到了"当时不是显示源"的那块 buffer，且之后被官方重绘覆盖**；同时**判据在 QEMU 里只对 `(820,24)` 这类点生效，对 `(60,355)` 等点未生效**（因为判据是"任意一点满足即可"）。

**证据链**：

1. 【已实测】`f0` 时 `g_swap_hits` 计数增加（Phase 5 日志 `swap_hits=1`，`bg_flags=010100` → `g_bg_enabled=1, g_bg_ready=1, g_bg_suspended=0`）。
2. 【已实测】`f0` 采样：FB A 有菜单内容、FB B 全 0。而**屏幕显示的是 A**（A 与屏幕 5/6 点匹配）。若 blend 写的是 B，则完全不可见。
3. 【已实测】`f0` 时 `surf+0x0E = 0`。当前代码 `feat_menu_bg.c` 若按 `surf + (cur_idx ? 16u : 20u)` 取 back → `cur_idx==0` → `+0x14` → A。**但代码实际并没有用 `+0x0E`**：`luminol_egl_swap_hook()` 直接对 `DMP_FB0_BASE` 和 `DMP_FB1_BASE` **两块都** blend。所以"写错 buffer"不是主因。
4. 【已实测】真正原因是 **判据 + 覆盖顺序**：`is_official_main_menu_frame()` 用 `(880,22)` 和 `(60,355)` 两点要求"不透明深底"，但**只要后面任一条蓝线判据命中就返回 1**（`feat_menu_bg.c:692-703`）。在 QEMU 的合成菜单里，`(820,24)` 的 alpha 是 255 而 `(60,355)` 是 `(30,30,30,255)`（也满足 ≤32），所以判据通过；blend 写完 A 之后，**官方 DMP 又在同一次 swap 里重绘了整帧**（DMP 的 `irq surf` 硬件清屏 + 后续 strip 绘制），把 blend 结果盖掉。
5. 【已实测】`p5_8a_bg_enter.png` 与 `p5_8_bg_ui.png` 两图可看到"进入 wallpaper 子页时截图正常、回到官方菜单时又是黑"，与"被后续 DMP 重绘覆盖"一致。

**修正方向**（三条，按优先级）：

1. **把 blend 放在 DMP 完全静止之后**：当前 `luminol_egl_swap_hook()` 已调用 `vgFinish()`（`feat_menu_bg.c:765-766`），但仍不足以覆盖 DMP 的 `irq surf` 清屏。需要在 hook 里**先读一次目标像素确认它是菜单帧，再 blend，再立即 dump 同一块**做自检；或把 hook 挪到 `0x07290378` 的**调用者之后**（即 swap 返回后）。
2. **判据收紧**：要求 `(880,22)` 与 `(60,355)` **两点同时**满足"不透明深底"，且蓝线判据必须命中**两个方向至少一个**且**不得**命中 live view 的特征（live view 的中心区域 alpha 分布不同）。
3. **记录诊断**：在 `diag->reserved[]` 或 `lut_telem` 式镜像里记 `blend_attempts / blend_skipped_reason / last_fb_addr / last_pixel_before / last_pixel_after`。这是把"黑屏"变成"可诊断"的唯一途径。

**待验证**：一次"blend 后立刻 pmemsave 同一块"的实验（在 hook 内落一行记录到 `0x8F3001xx`，QEMU 停在该地址后 dump），即可区分"没写进去" vs "写了又被覆盖"。

### 5.5 像素格式与缓存（必须遵守）

- 【已实测】格式：一个 word = `(R<<24)|(G<<16)|(B<<8)|A`；小端内存字节序 = `[A,B,G,R]`；屏幕可见 RGB = `word >> 8`。例：`(255,179,22)` → `0xFFB316FF`；`(0,50,150)` → `0x003296FF`；`(0,0,0)` → `0x000000FF`。
- 【已实测】可见 FB：A = `0x0DA0A800` / CPU 别名 `0x8DA0A800`；B = `0x0DD0A800` / `0x8DD0A800`；各 1024×768×4 = `0x300000`；`row 640..767` 未初始化。
- 【已实测】`0x0D758200` **不是**屏幕（是稀疏 UI 纹理/命令数据，`surf+0x04`）。
- 【代码推导】写 FB 后必须 `ctx->cache_flush()`（`luminol_stub.c` 的 `luminol_cache_flush`，等价官方 `DCCMVAC`+`DMB`）再 `dsb sy`。当前 `composite_menu_wallpaper_fb()` 末尾只有 `dsb`（`feat_menu_bg.c:756`），**没有 clean D-cache** → 真机上可能整帧不生效。**这是一条真机风险，见 §6.7。**

### 5.6 `corner alpha 0xFE` 哨兵的正确用法

- 目的：同一块 buffer 被重复 blend 时跳过（`feat_menu_bg.c:676-678, 753-755`）。
- 陷阱：**哨兵只在"官方重绘该块"时才会被复位**（官方把该像素写成 `0xFF`）。若某帧官方没有重绘该块（例如只做局部更新），哨兵会一直保留，导致后续帧被永久跳过 —— 这与"`g_swap_hits=1` 之后再也不涨"的现象吻合。
- 规则：
  1. 哨兵必须**按 buffer 分开**（现在是对的：写在各自 FB 的 `(959,639)`）。
  2. 每次 blend 前若命中哨兵，必须**校验其余采样点是否仍是"未 blend 的菜单帧"**；若是，说明是"新帧但哨兵残留"，应清哨兵并重新 blend。
  3. 退出 Hub 时必须**主动清掉两块 FB 的哨兵**（`alpha` 恢复 `0xFF`），否则下次进入菜单第一批帧会被跳过。
- 验证：连续 5 帧（down×2、up×2、退出再进入）后 `g_swap_hits` 必须单调递增 ≥5，且每帧截图 `(820,24)` 的 base 像素必须不是纯黑。

### 5.7 hook 必须能完整卸载

```c
/* feat_menu_bg.c — add alongside install */
void feat_menu_bg_restore_hook(const luminol_ctx_t *ctx)
{
    if (!g_hook_installed) return;
    ctx->patch_u16(SITE_EGL_SWAP_0,    0xF633u);   /* 33f6 */
    ctx->patch_u16(SITE_EGL_SWAP_0 + 2, 0xD4AFu);  /* afd4 */
    ctx->patch_u16(SITE_EGL_SWAP_1,    0xF62Au);
    ctx->patch_u16(SITE_EGL_SWAP_1 + 2, 0xD52Au);
    ctx->patch_u16(SITE_EGL_SWAP_2,    0xF62Au);
    ctx->patch_u16(SITE_EGL_SWAP_2 + 2, 0xD401u);
    g_hook_installed = 0;
}
```

调用时机：用户关闭 wallpaper 功能、`luminol_menu_enter` 出错退出、以及**任何 `lmn_self_check()` 失败后的自恢复**。断言：恢复后 `read_u32(0x07290378) == 0xD4AFF633`（小端读作 `33 f6 af d4`）。

### 5.8 必测清单（wallpaper）

| # | 场景 | 断言 |
|---|---|---|
| W1 | 官方菜单首帧 | `g_swap_hits >= 1` 且截图 `(820,24)` 非纯黑（`sum>30`） |
| W2 | down×2 / up×2 | `g_swap_hits` 单调递增 ≥4；每帧都可见 |
| W3 | 退出 Hub 再进入 | 再进入后 `g_swap_hits` 继续增长（哨兵被正确复位） |
| W4 | live view | `g_swap_hits` **不增长**，取景画面与基线逐字节一致 |
| W5 | playback | 同上 |
| W6 | 时区向导 / 深色对话框 | **不得**出现 wallpaper（当前判据可能误判 → 必须实测） |
| W7 | 关闭 wallpaper | 三站点字节恢复，`g_swap_hits` 停止增长 |

---

## 6. 测试框架规范

> **本节只讲"规范与门禁"。三套基础设施协议的完整规格（SVC 0x5C/0x9C 帧格式、GDB 蹦床、`read_diag()` 结构、58 个 `PVC03V_*` 开关、产物清单与端口分配）在 [`LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md)。写新测试前先读它。**

### 6.1 符号必须从 ELF 解析（禁止硬编码 `.bss` 地址）

**【已修复 1d6a67e】** Phase 5 现在用 `nm_symbols()`（`luminol_phase5_qemu_test.py:222-230`），读取在 `:497-499`；下面是历史问题与统一封装建议。

- `tools/luminol_phase5_qemu_test.py:389-390`：
  ```python
  swap_hits = struct.unpack("<I", read_bytes(svc, 0x8637D444, 4))[0]
  bg_flags  = read_bytes(svc, 0x8637D44A, 3)
  ```
  这两个地址是**某次编译**的 `g_swap_hits` / `g_bg_*`。`tools/_p5_nowall_tmp.py` 里已被改成 `0x8637F414` / `0x8637F41A` —— **同一天的两个脚本用了两套地址**，这就是符号漂移的实证。
- `tools/luminol_phase6_lut_qemu_test.py:155-163` 已经有正确做法（`arm-none-eabi-nm` + `syms[...]`），但只在本文件内，未共享。

**统一封装（新建 `tools/luminol_syms.py`）**：

```python
"""Symbol resolution for Luminol QEMU tests. Never hardcode .bss addresses."""
import os
import subprocess

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_ELF = os.path.join(ROOT, "output/luminol/mod_luminol_menu.elf")

_cache = {}


def syms(elf: str = DEFAULT_ELF) -> dict:
    if elf in _cache:
        return _cache[elf]
    if not os.path.exists(elf):
        raise FileNotFoundError(
            f"{elf} missing - run `make -C luminol/mod` before any QEMU test")
    out = subprocess.check_output(
        ["arm-none-eabi-nm", "-n", elf], text=True, errors="replace")
    table = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            table[parts[2]] = int(parts[0], 16)
    table["__bss_end"] = table.get("__bss_end", 0)
    _cache[elf] = table
    return table


def va_pa(va: int) -> int:
    """Data VAs live in Bank 0 cached alias; QEMU Service reads via 0x8xxxxxxx."""
    return (va & 0x7FFFFFFF) | 0x80000000


def rd_u8(svc, name, elf=DEFAULT_ELF):
    from s5svc_qemu import read_bytes
    return read_bytes(svc, va_pa(syms(elf)[name]), 1)[0]


def rd_u32(svc, name, elf=DEFAULT_ELF):
    import struct
    from s5svc_qemu import read_bytes
    return struct.unpack("<I", read_bytes(svc, va_pa(syms(elf)[name]), 4))[0]


def assert_bss_gate(elf=DEFAULT_ELF) -> None:
    end = syms(elf)["__bss_end"]
    assert end <= 0x06380000, (
        f"__bss_end=0x{end:08x} crossed 0x06380000 - see STABILITY_PLAYBOOK §2.1")
```

**强制门禁**：在 `tools/README.md` 与 CI 钩子里加一条 grep：

```bash
# must print nothing (except known official firmware addresses)
grep -nE "0x86(37|38|39|3A)[0-9A-Fa-f]{4}" tools/luminol_*_test.py
```

并把官方固件地址放进白名单常量文件（`0x868243C0`、`0x866AE770`、`0x868A35A6`、`0x86E35100`、`0x862BA000`…），与"模块自身符号"严格区分。

### 6.2 导航必须"按标签定位"

**现状问题（已实测）**：Hub 从 7 行变 8 行后，`luminol_phase5_qemu_test.py` 里到处是 `for _ in range(5): send_key("down")`（`:257`、`:343`、`:377`）。加一行菜单就会全部错位，且**测试会"通过"**（因为后续断言只查自己的功能）。

**正确做法**：让 Hub 暴露当前选中行的可读状态。最小改动（`mod_luminol_menu.c` `apply_settings()` 的 `diag->reserved[]` 镜像里加一位）：

```c
        g_ctx->diag->reserved[6] = (uint32_t)sel;      /* current Hub row */
        g_ctx->diag->reserved[7] = (uint32_t)MENU_ITEM_COUNT;
```

测试侧：

```python
def hub_select(svc, qmp_cmd, target_row: int, max_steps: int = 12):
    """Walk the Hub by reading the live selected row, never by counting keys."""
    import luminol_syms as ls
    for _ in range(max_steps):
        cur = ls.rd_u32(svc, "g_ctx")          # ctx pointer
        row = read_bytes(svc, (cur & 0x7FFFFFFF | 0x80000000) + 0, 4)  # placeholder
        # prefer the diag mirror (no pointer chasing):
        row = read_bytes(svc, 0x8F300000 + 6 * 4, 4)[0]
        if row == target_row:
            return True
        send_key(qmp_cmd, "down" if target_row > row else "up",
                 hold_ms=300, wait_s=0.7)
    raise AssertionError(f"could not reach Hub row {target_row}")
```

**备选（不改固件）**：用截图里选中行的高亮色 `(40,55,79)` 或左侧 6 px 青色条定位，再结合行高 55 px 推算行号（`y = 122 + i*55`）。这比重数按键稳，但仍依赖布局常量；固件暴露 `sel` 更彻底。

### 6.3 失败时自动落盘（一次失败 = 一份完整现场）

统一 `finally` 块：

```python
def dump_forensics(svc, qmp_cmd, out_dir, tag="fail"):
    import luminol_syms as ls
    os.makedirs(out_dir, exist_ok=True)
    shot = os.path.join(out_dir, f"{tag}.png")
    qmp_cmd({"execute": "screendump", "arguments": {"filename": shot + ".ppm"}})
    Image.open(shot + ".ppm").save(shot); os.unlink(shot + ".ppm")

    items = {
        "g_swap_hits": 4, "g_bg_opacity_idx": 1, "g_bg_mode": 1,
        "g_bg_enabled": 1, "g_bg_ready": 1, "g_bg_suspended": 1,
        "g_lut_enabled": 1, "g_lut_mode": 1, "g_hook_installed": 1,
        "g_cache_valid": 1,
    }
    blob = {}
    for name, size in items.items():
        try:
            blob[name] = read_bytes(svc, ls.va_pa(ls.syms()[name]), size).hex()
        except KeyError:
            blob[name] = "MISSING"
    blob["__bss_end"] = hex(ls.syms()["__bss_end"])
    blob["eep64"] = read_bytes(svc, 0x862BA000, 64).hex()
    blob["sentinel"] = read_bytes(svc, 0x862BA1FE, 2).hex()
    blob["hook_068243C0"] = read_bytes(svc, 0x868243C0, 4).hex()
    blob["play_066AE770"] = read_bytes(svc, 0x866AE770, 2).hex()
    blob["swap_07290378"] = read_bytes(svc, 0x87290378, 4).hex()
    for nm, pa in (("fbA", 0x8DA0A800), ("fbB", 0x8DD0A800)):
        buf = read_bytes(svc, pa, 0x300000)
        blob[nm + "_px"] = [
            tuple(buf[(y * 1024 + x) * 4:(y * 1024 + x) * 4 + 4])
            for (x, y) in ((820, 24), (60, 355), (650, 440), (480, 300))
        ]
    json.dump(blob, open(os.path.join(out_dir, f"{tag}.json"), "w"), indent=1)
    # also copy QEMU stderr / uart
    for src, dst in (("/tmp/s5_*.err", "qemu.err"), ("/tmp/s5_*.uart", "uart.log")):
        for f in glob.glob(src):
            shutil.copyfile(f, os.path.join(out_dir, dst))
```

调用点：

```python
    try:
        run_scenario(...)
    except Exception:
        dump_forensics(svc, qmp_cmd, OUT_DIR)
        raise
```

**必存清单**（缺一不可）：当前屏幕 PNG、`g_swap_hits`、`g_bg_*`（5 个）、`g_lut_*`（2 个）、eep 64 B、哨兵 2 B、三个 hook 站点字节、FB A/B 的 4 个关键像素、QEMU stderr、UART 日志、`__bss_end`。

### 6.4 flash 隔离必须"断言"而不是"约定"

**现状**：`luminol_phase5_qemu_test.py:246-249` 会 copy 到 `/tmp/p5_verify/flash_full.bin`，但**只在文件不存在时** copy：

```python
    if not os.path.exists(p5_flash):
        shutil.copyfile(os.path.join(ROOT, "output/qemu/flash_full.bin"), p5_flash)
```

→ 第二次跑会用**上一次跑完的 eep 状态**，测试不可重复。

**【仍未修复 1d6a67e】** `luminol_phase5_qemu_test.py:246-249` 与 `luminol_phase6_lut_qemu_test.py:613-616` 仍是条件复制；Phase 5 canonical 3/3 是手动清理 `/tmp/p5_verify` 后的结果，不是脚本强制。修法见下。

**修正**：

```python
    os.makedirs(OUT_DIR, exist_ok=True)
    p5_flash = os.path.join(OUT_DIR, "flash_full.bin")
    shutil.copyfile(os.path.join(ROOT, "output/qemu/flash_full.bin"), p5_flash)  # unconditional
    env["PVC03V_FLASH"] = p5_flash
    assert os.path.abspath(p5_flash).startswith("/tmp/"), \
        f"refusing to run against a shared flash image: {p5_flash}"
    assert os.path.abspath(p5_flash) != os.path.abspath(
        os.path.join(ROOT, "output/qemu/flash_full.bin"))
```

**哪些测试必须私有副本**：**全部**。任何测试都可能经 `eep_ow commit`（`0x068324CB`）写 NAND 镜像，包括"只读"的 MemDiag（因为 Save & Exit 在同一个脚本里）。

**哪些会写 eep**：`luminol_phase5_qemu_test.py`、`luminol_phase6_lut_qemu_test.py`、`luminol_menu_qemu_test.py`（Save & Exit 路径）。`s5_qemu_run.py` 做纯 UI 回归时若不加 `PVC03V_FLASH` 覆盖，会直接用 `output/qemu/flash_full.bin`（`s5_qemu_run.py:26`）→ **必须在命令行显式覆盖**。

### 6.5 动态计算 patch 字（禁止硬编码 `54f7e4b0`）

`luminol_phase6_lut_qemu_test.py:713` 断言 `hook1 == bytes.fromhex("54f7e4b0")`。这个值 = `B.W`(site → `feat_lut_trampoline`) 的编码，**trampoline 地址一变就失效**（且失败信息毫无意义）。

```python
def bw_encoding(site: int, target_va: int) -> bytes:
    """Thumb-2 B.W T4 encoding, little-endian halfwords."""
    delta = (target_va & ~1) - (site + 4)
    assert -(1 << 24) < delta < (1 << 24)
    u = delta & 0x3FFFFFF
    s  = (u >> 24) & 1
    i1 = (u >> 23) & 1
    i2 = (u >> 22) & 1
    j1 = ((~i1) ^ s) & 1
    j2 = ((~i2) ^ s) & 1
    h1 = 0xF000 | (s << 10) | ((u >> 12) & 0x3FF)
    h2 = 0x9000 | (j1 << 13) | (j2 << 11) | ((u >> 1) & 0x7FF)
    return struct.pack("<HH", h1, h2)

# usage
site = 0x068243C0
expect = bw_encoding(site, ls.syms()["feat_lut_trampoline"])
assert read_bytes(svc, site, 4) == expect
```

> 注意 `0x9000` / `0xD000`：`feat_lut.c` 的 `0x068243C0` 是 `B.W` T4，第二半字基值 **`0x9000`**；`feat_menu_bg.c` 的 `patch_thumb2_bl()` 用于 `BL` T1 站点（`0x072895F8/0x0728962E/0x0728A3B8/0x07290378` 等），第二半字基值 **`0xD000`**。**两者不是同一指令类的两种写法**：`0x9000` 写 B.W，`0xD000` 写 BL。测试计算器必须按站点原指令类型选择；混用会 patch 到错误目标。

### 6.6 `qemu/pvc03v.c` 必须逐字节一致（提交前门禁）

【已实测】当前一致：

```
$ cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c && echo IDENTICAL
IDENTICAL
```

当前提交门禁（**现有实现**）：

```bash
make -C luminol/mod clean all
make doctor        # = python3 tools/luminol_test_doctor.py
```

`make doctor` 是静态预检，不启动 QEMU；它检查：构建产物、LMNL 容器/CRC、`__bss_end < 0x06380000`、64 B `g_cfg`、scratch 注册表、hook 原指令锚点、`qemu/pvc03v.c` 双份一致、测试 flash 是否指向 `/tmp`、素材 SHA-256、临时文件/git 卫生。任何 FAIL 都必须在跑 QEMU 前修掉；SKIP 只表示该检查因缺少 gitignored 产物而无法评估。

### 6.7 真机差异必须写进测试注释

见 §7.4。测试文件头部必须有一段"本测试在 QEMU 中**不可能**发现的缺陷"清单，避免"QEMU 绿了就当完成"。

---

## 7. 回归矩阵

### 7.1 必跑（提交前）

| # | 命令 | 通过判据 | 时长 |
|---|---|---|---|
| R1 | `python3 tools/luminol_phase6_lut_qemu_test.py` | 末行 `PHASE6_LUT_TEST_PASS` | ~7 min |
| R2 | `python3 tools/luminol_phase5_qemu_test.py` | 无 `AssertionError`；Phase 5 canonical 3/3 PASS（`p5_8d` mean 61.68/61.70/64.19；`p5_9` 壁纸可见；Live View `(22,25,30)`；无系统错误） | ~8 min |
| R3 | `python3 tools/luminol_menu_qemu_test.py` | Hub 打开且 8 行可导航 | ~3 min |
| R4 | `python3 tools/s5_qemu_run.py --tag ui_p6 --seconds 45` | `rc=0`、`screendump=true`、无 `.err` | ~1 min |
| R5 | `PVC03V_OSD_SELFTEST=1 ... --pmem 0x8DC00000:0x2D0000:planeA.bin` + `cmp` 对照 `output/qemu/osd_final_planeA.bin` | 逐字节一致 | ~1 min |
| R6 | `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c` | 一致 | 1 s |
| R7 | `make doctor` | 静态预检全 PASS（BSS/容器/scratch/hooks/flash/assets） | ~2 s |

### 7.2 新增（本手册强制）

| # | 内容 | 断言 |
|---|---|---|
| R8 | scratch 注册表不重叠 | §3.8 |
| R9 | MemDiag 扫描不改 SFX PCM | §3.8 最后一条 |
| R10 | Save & Exit 幂等（连做两次） | §4.5 |
| R11 | hook 站点可完整恢复 | §2.4 表 |
| R12 | 失败自动落盘 | §6.3 |

### 7.3 `pvc03v.c` 一致性门禁

见 §6.6 第 1 步。**任何**修改 `qemu/pvc03v.c` 的提交必须同时镜像到 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c`，否则 R6 失败。

### 7.4 QEMU 与真机差异（必读）

| 差异 | QEMU 行为 | 真机行为 | 会掩盖什么 bug |
|---|---|---|---|
| **D-Cache** | 无 cache 语义，`DCIMVAC/DCCMVAC` 是 no-op | 真实 L1/L2，需 clean+invalidate | **写 FB 后不 clean → 真机整帧不显示**；读 DMA buffer 前不 invalidate → 读到旧数据 |
| **RAM 初值** | 全 `0x00` | 上电不确定；`dram_sleep` 后保留旧内容 | "读出来是 0 所以可用"的错误判断（§1.2） |
| **`0x55` 填充** | 无自动填充（`pvc03v.c` 中无 `0x55` 初始化） | 空闲态常为 `0x55`（Lumix_Tool 经验） | 依赖 `0x55` 判空的逻辑在 QEMU 里永远看不到 `0x55` |
| **NAND eep 写** | 写内存镜像，立即生效、可重复 | A/B ping-pong、擦写寿命、掉电风险 | commit 失败/半写、哨兵损坏 |
| **音频 DMA** | 只做寄存器级建模，不真正消费 PCM | DSP 实际读 PCM 并可能越界读 tail | **本手册 §4.1 的整类问题在 QEMU 只在特定路径偶发** |
| **看门狗** | 无（或仅 tickle） | 真实 WDT | **24 MP LUT 软算超时**（Phase 6 最大风险） |
| **多核** | `-smp 4` 但调度不真实 | 4×Cortex-A7 真并行 | 竞态、cache 一致性 |
| **DMP 时序** | `irq surf` 清屏在 swap 同一次内完成 | 异步、可能跨帧 | blend 被覆盖（§5.4） |

### 7.5 必须真机复测清单

1. **Phase 6 LUT 耗时/看门狗**：24 MP `RAW+FINE` 各拍 5 张，Fast 与 Lossless 各 3 次；记录从按下快门到存储灯灭的时间；确认无 "System Error"、无卡顿。**QEMU 完全无法覆盖。**
2. **写 FB 的 D-Cache 一致性**：wallpaper 在真机上是否真的可见（§5.5 的 `cache_flush` 缺失）。
3. **`0x06380000` 归属**：真机上把 `0x06380000..0x06390000` 写 `0xAA` 哨兵，走 Save & Exit，读回。**（§1.2 实验 B，真机版）**
4. **系统错误的真实触发条件**：真机上重复 §4.1 的 6 组变量。QEMU 的音频路径是简化模型，**真机可能更敏感或更迟钝**。
5. **`0x07299282` / `0x072994D4` 是否在真机某些路径命中**（QEMU 从未命中，不代表真机不命中）。
6. **eep_ow A/B ping-pong**：连续 Save & Exit 10 次，确认 A/B 交替、哨兵不变、设置不丢。
7. **`dram_sleep` 后 `0x06370000` 残留**：热待机唤醒后 Hub 是否仍正常（`ctx` 页被保留是设计，但 `g_cfg` 在 `.bss` 会被重载清零 → 需确认重新从 eep 载入）。

---

## 8. 已知陷阱清单（每条都踩过或差点踩）

| # | 陷阱 | 现象 | 规避 |
|---|---|---|---|
| T1 | 模块 `.bss` 越过 `0x06380000` | Save & Exit 后系统错误 | §2.1 四道门禁 |
| T2 | 把 WIN1 `0x0Fxxxxxx` 当独立内存 | 覆盖 8 MiB 音频池（已实测别名） | §1.4、§3.7 |
| T3 | 在 `0x8F000000..0x8F800000` 里放元数据 | 静默破坏音频，延后爆炸 | §0.3 铁律 4、§3.5 |
| T4 | 用"MemDiag 显示 Zero/Free"当空闲证据 | 选到敏感地址 | §4.1 实验 E；只用注册表 |
| T5 | `surf+0x10/+0x14` 当 front/back | 选错 buffer | §5.2 |
| T6 | `surf+0x0E` 当"当前显示块" | `f0/f1` 都是 0 | §5.3 |
| T7 | `0x0D758200` 当 framebuffer | 写进去什么都不显示 | §5.5 |
| T8 | `0x0729036A` 当逐帧 swap | 以为每帧都会 blend | §5.1 |
| T9 | `0x07299282/0x072994D4` 从未命中却以为在生效 | 误判覆盖率 | §5.1，记 hit 计数 |
| T10 | 两个同名 `static` 变量 `g_hook_installed` | `nm` 出现两个 `0x0637d45c` / `0x0637e7be`，测试读错 | 改名 `g_bg_hook_installed` / `g_lut_hook_installed` |
| T11 | 测试硬编码 `.bss` 地址 | 重编译后读旧地址，假通过 | §6.1 |
| T12 | 测试按 `down` 次数导航 | 加一行菜单全错位 | §6.2 |
| T13 | `if not exists: copy flash` | 第二次跑用脏 eep | §6.4 |
| T14 | `ctx->drive == 0xFFFF` 判断 QEMU | 实际是 `0xFF` | 判 `0xFF \|\| 0xFFFF`（已修，写进规范） |
| T15 | `__aeabi_ldivmod` 未定义 | 链接失败 | 64 位除法改 Q16 乘法或夹到 32 位（`mul_div_u32` 模式） |
| T16 | `B.W` / `BL` 指令类型混淆（`0x9000` vs `0xD000`） | patch 到错误目标 | §6.5，按站点原指令类型选择编码器 |
| T17 | 哨兵 `alpha=0xFE` 残留 | 后续帧被永久跳过 | §5.6 |
| T18 | 写 FB 后只 `dsb` 不 clean D-cache | 真机不显示，QEMU 正常 | §5.5 |
| T19 | 【历史·eglSwap】在 Hub 里先 `set_suspended(0)` 再 `repaint()` | eglSwap blend 时代会把 wallpaper 糊到官方页 | §4.4；page/present hook 下顺序不同 |
| T20 | `menu_bg_active` 参数被硬编码传 `0`/`1` | 预留判断与实际状态不符 | 改注册表驱动（§3.4） |
| T21 | `notes/QEMU_PHASE5_READONLY.md` 是未跟踪旧报告 | 误提交 | 永不 `git add` 该文件 |
| T22 | `tools/_p5_nomem_tmp.py`、`_p5_nowall_tmp.py` 是临时隔离脚本 | 误提交 | 见 §11 清理项 |

---

## 9. 每个新功能提交前检查清单

```
[ ] 1  内存归属：新缓冲属于哪个 owner？写进 §1 地图了吗？
[ ] 2  __bss_end：`make doctor` 的 bss/redline 检查通过（<= 0x06380000）
[ ] 3  固定 scratch：每一段都进 `ui_gfx.c` 注册表，且 `make doctor` 的 scratch 检查无重叠
[ ] 4  不在 0x8F000000..0x8F800000 内存放元数据（只放数据，且必须是分配器给的）
[ ] 5  hook 生命周期：install / suspend / restore 三态齐备；restore 后字节 == prog==ram
[ ] 6  失败路径：任一环节失败都能回到原厂行为，且 diag->status 有专属错误码
[ ] 7  幂等：连做两次 Save & Exit 结果一致（除 save_count）
[ ] 8  测试：符号来自 ELF；导航按标签；失败自动落盘；flash 私有且断言
[ ] 9  QEMU：`make doctor` + §7.1 R1–R7 全绿；R8/R9/R11/R12 尚未实现，见审计
[ ] 10 真机：§7.5 清单中与本功能相关的条目已复测（或明确标注"未复测"）
[ ] 11 文档：notes/INDEX.md 登记；本手册 §1/§8 若新增区域/陷阱则同步更新
[ ] 12 边界：未改 official_firmware/、output/decrypted/；未碰 0x062BA1FE；本地 commit，未 push
```

---

## 10. Q1–Q35 逐条索引

> 每条给出：**结论** ｜ **证据** ｜ **标签**。详细展开见对应章节。

### 一、内存所有权与 BSS/overlay

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q1** | `0x06380000` 之后**不是**独立 overlay，而是 `0x06370000..0x063B0000` 这 252 KiB 连续区的一部分：镜像里 `0xFF`，运行时被官方清成 `0x00` 并被官方复用。**没有任何官方 loader 往这里搬代码**；全量反汇编解析 124,522 条 `ldr` 字面量后，指向 `0x06350000..0x063B0000` 的只有 3 条、值均为**区首 `0x06360000`**（作为搬运目标，非逐字段读写）。**零点已定位到官方代码 `0x068321FE`（`dst=0x06360000`, `ap=0x40EA0000`, `len=0x50000`）**；"谁在日常路径复用"仍待实验 B。 | §1.1、§1.2；`program.bin` 切片全 `FF`；`s5_program_ram.bin` 该段全 `00`；`/tmp/prog.dis` 解引用扫描；`stub:28` `ADDR_BODY_VER=0x063B0000` | 已实测（字节事实 + 搬运长度吻合）+ 代码推导（3 条引用）+ 待验证（日常复用） |
| **Q2** | 真实可用边界：**硬边界 `0x063B0000`**（`body_ver` 在此）；**实证安全边界 `0x06380000`**；final 模块 `__bss_end=0x0637E1F3`，只剩 **7,693 B**（Phase 5 诊断期旧值 `0x0637F7BF`/2,113 B 已废弃）。`LENGTH=0x3C000` **本身不是错的**（它正好到 `0x063B0000`），错在**没有 `ASSERT`**，让 `.bss` 可以无声吃掉后 192 KiB。 | §1.1、§2.1；`luminol_mod.ld:8`；`nm` 输出 | 已实测 |
| **Q3** | 判断"这块 RAM 可写"的**唯一不靠猜**的方法：① 官方内存映射表 `0x06FF11B0`（16 word，首两行 `0x40000000/0x80000000` 定 Bank0 别名）；② MMU 表 `output/mmu_l1_table.bin`（该段 `XN=0,AP=3` 只管权限，**不表示归属**）；③ boot 后 **canary 写-读-再读**（写哨兵 → 走完整 UI → 复查是否被改写）；④ 真机 RAM dump 对比（`0xFF` vs `0x00` 区分"从未写"与"被清零"）。**没有 linker map / 官方 BSS 符号可用**（`program.bin` 已无符号）。 | §1.2；`pvc03v.c:4820-4832`；`notes/SD_MODLOADER_PLAN.md:40-42` | 代码推导 + 已实测（dump 对比） |
| **Q4** | 因为模块 `.bss` 的清零发生在**挂载 hook 内**（boot 早期，`luminol_stub.c:244-247`），而 `0x06380000+` 的官方使用者出现在**之后**（UI/音频/eep commit）。所以越界不会立刻崩：先是"官方数据被写坏"，要等到真正被消费（Save & Exit 的 `0x068324CB` commit 路径）才暴露。任务上下文：Luminol 跑在 FS/挂载任务里，官方错误对话框由 UI 任务弹出，故表现为"菜单仍能画、但退出后报错"。 | §1.2、§4.2；`luminol_stub.c:160-172, 244-247`；`mod_luminol_menu.c:99-102` | 代码推导 + 推测（具体消费点待 §1.2 实验 B） |
| **Q5** | **四道门禁全上**：linker `ASSERT`（构建期）+ `mk_luminol.py` 打包期 + `luminol_addr_allowed()` 加载期拒绝 + `lmn_self_check()` 运行期。单独任一道都不够：`ASSERT` 挡不住手工 `--load-addr`；打包检查挡不住已发布旧 bin；运行期检查只能"优雅失败"不能"预防"。具体代码见 §2.1。 | §2.1 | 代码推导 |
| **Q6** | 长期方案：**固定区 + 预留表（A）** 为主，**压缩/复用（C）** 为辅；**不要**做运行时分池（B）——池的 owner 是官方，替官方做分池风险更高。并且必须把"元数据"（`g_blk_kind`）与"被扫描/被写数据"彻底分离。具体收敛：`g_blk_kind` 8 KiB → 2 KiB 进 `.bss`；`g_slot_snap` 4 槽全量 → 单槽按需。 | §2.2、§3.5 | 代码推导 |

### 二、SFX / LUT / 诊断的 scratch 冲突

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q7** | 【历史·Phase 5】first-fit 判"空闲"的判据是 `range_conflicts()`：只查 ① 8 MiB 边界 ② `feat_mem_is_reserved()`（**仅** stack/diag/wallpaper 三段硬编码）③ 其它 slot 的 live 表项 ④ 扫到的 `LMXTSLOT` 头。**它完全不知道 LUT 的 `0x8F0C0000/0x8F0D0000` 与 MemDiag 的 `0x8F0E0000`**，因为这三处从未登记。于是 `for (a = 0x8F000000; ...; a += 1024)` 从池头开始，Slot #1 直接拿到 `0x8F000010..0x8F1F0810`，把三者全包住。 | `feat_sfx.c:145-176, 178-199`；`feat_mem_diag.c:24-33`；Phase 5 日志 `pa=0x8f000010 size=126976` | 已实测（地址）+ 代码推导（判据） |
| **Q8** | 设计见 **§3.1–§3.6**：`lmn_region_t` 表 + `lmn_region_overlaps()` + `lmn_scratch_registry_ok()`；`range_conflicts()` 首条前置注册表判据；`feat_mem_is_reserved()` 退化为一行；`LMXTSLOT` 头与 2048 B 静音尾由原有判据（②③）保留不变；QEMU 断言见 §3.8（含"扫描后 PCM 逐字节不变"）。 | §3 | 代码推导 |
| **Q9** | 【历史·早期计划】曾计划把 `lut-work`（16 KiB）、`lut-snapshot`（12 KiB）、`memdiag-kind`（2 KiB）从 `0x8F0C0000..0x8F0E2000` **迁到 `0x8F3F0000..0x8F3F7800`**。**final 1d6a67e 未采用**：保留 `0x8F0C0000/0x8F0D0000` 并在 `ui_gfx.c:62-68` 注册，MemDiag 2 KiB map 在栈上，SFX first-fit 从 `0x8F200000` 起。问题从来不是容量，而是**归属登记与分配器避让**。 | §1.3；§3.1 | 代码推导（历史方案） + 已实测（final） |
| **Q10** | 【历史·Phase 5】完整链路：① Slot #1 拿到 `region=0x8F000010`（`feat_sfx.c:195`），写 16 B `LMXTSLOT` 头 → `hdr[3]=63488` samples（`:309-313`）；② PCM 从 `region+16` 起 126,976 B（`:316-330`）→ 结束 `0x8F1F0010`；③ 再补 2,048 B 零尾（`:333-336`）→ `0x8F1F0810`；④ 回填官方 sound table `tbl[1].addr/size`（`:341-345`，`SOUND_TABLE_VA=0x06E35100`，entry 32 B）；⑤ MemDiag 扫全池时把 `g_blk_kind[b]` 写到 `0x8F0E0000+`（`feat_mem_diag.c:82-85`），**落在 ② 的 PCM 中间**，覆盖 `0x8F0E0000..0x8F0E2000`；⑥ 之后官方音频路径或 eep commit 读该 PCM/相关结构 → 校验失败 → 弹"请关闭相机，然后重新打开"。**直接证据**：不进 MemDiag、只把 `0x8F0E0000` 写 8 KiB 零（`p5_poke_hi`）→ 错误复现；写回**相同**字节（`p5_poke_same`）→ 干净。 | §4.1 表 #4/#5；`feat_sfx.c` 行号如上；`feat_mem_diag.c:21-22, 82-85` | 已实测（充分性）+ 代码推导（链路） |
| **Q11** | 自动化断言三步，全部无需看图：① §3.8 注册表两两不重叠；② Slot #1 区间不撞任何注册段；③ **MemDiag 扫描前后 `read_bytes(svc, pcm_pa, 4096)` 必须逐字节相同**。再加一条全局的：扫描前后对整个 `0x8F000000..0x8F800000` 做 CRC32 对比，**只允许** `0x8F3000xx`（diag/telem）与 MemDiag 自己的结果缓冲变化。 | §3.8 | 代码推导（可直接落地） |

### 三、Save & Exit 系统错误

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q12** | 【历史·Phase 5】Phase 6-only 干净、Phase 5 全序列报错，差别**不在 hook 数量**（Phase 6 也 patch `0x068243C0`、也走 Save & Exit、也 commit eep，日志显示 `eep ... sent=0xdf19` 且干净），而在 **Phase 5 多了一次"写 8 MiB 池"的动作**（MemDiag 的 `g_blk_kind`）。scratch 状态差异：Phase 6 只写 `0x8F300100`（diag 尾）与 QEMU-only `0x8F5xxxxx`；Phase 5 写 `0x8F0E0000`（池内）。 | §4.1 表 #7 vs #1；`/tmp/p6_lut_verify/18_after_save.png` mean 25.80；Phase 6 日志 `PHASE6_LUT_TEST_PASS` | 已实测 |
| **Q13** | 【历史·Phase 5】"不进 MemDiag 就干净"只证明 **MemDiag 的参与是必要的**，**不能**单独证明 `g_blk_kind` 是原因（MemDiag 还做全池读、UI 渲染、SD 导出）。**但把 MemDiag 替换成"在 `0x8F0E0000` 写 8 KiB 零"仍报错、替换成"写回相同字节"则干净**，这两条一起把因果**收敛到"改写该地址内容"**，即 `g_blk_kind` 写入。→ 必要性来自 #1/#3，充分性来自 #4/#5。 | §4.1 表 #3/#4/#5 | 已实测 |
| **Q14** | 官方**主动弹出的错误对话框**（软件路径），不是看门狗、不是崩溃、不是任务挂死。文案在 `osdover.bin`（`0x87685A`，UTF-16LE），与同表内 `请关闭闪光灯`/`模式旋钮不在正确位置`/`请更换电池` 等并列；英文 `System Error` 在 `0x569A60` 附近。对话框完整渲染（字体、边框、电池图标）说明 UI 与 DMP 都活着。**具体抛出点/错误码未定位**（`待验证`：断在 `0x068324CB` 返回处读返回值与错误状态）。 | §4.2；`/tmp/p5_verify/p5_8d_after_save.png`；`osdover.bin` dump | 已实测（对话框性质+文案来源）+ 待验证（抛出点） |
| **Q15** | 状态机见 **§4.3**（S0→S1 QUIESCE→S2 PERSIST→S3 RE-ARM/RELEASE→S4 RETURN，失败→S9 ROLLBACK）。关键顺序：**suspend hook → 还原被改的官方表/缓冲 → 写 cfg+CRC → (可选) eep commit → 复查哨兵 → set_suspended(0) → ui_wait_release → ui_sleep_ticks(30) → return**。这是 page/present hook 架构的顺序；**eglSwap 时代**才是 `repaint → 1 帧 → un-suspend`。三个 eglSwap patch 不必在退出时恢复（保留也无害，只要 `g_bg_suspended` 控制）；但若用户**关闭了 wallpaper 功能**，则**必须**恢复（§5.7）。 | §4.3、§4.4 | 代码推导 |
| **Q16** | `FN_UI_REPAINT=0x0683291D` **安全但异步**：它只投递重绘，真正的 `eglSwapBuffers` 在 UI 任务下一次迭代。当前 page/present hook 架构下 Save & Exit 用 `set_suspended(0)` → `ui_wait_release` → `ui_sleep_ticks(30)` → `return`，不依赖 repaint；**只有**未来把 blend 移回 eglSwap 时，才需要“repaint → 1 帧 → un-suspend”。 | §4.3/4.4；`mod_luminol_menu.c:379-385`；`feat_menu_bg.c:920-924, 991-1091` | 代码推导 + 已实测（page/present hook） |
| **Q17** | 幂等+可测方案见 **§4.5**：连做两次 Save & Exit，断言 ① 两次截图 mean>20 ② eep 64 B 除 `save_count/crc32` 外逐字节一致 ③ `crc32 == zlib.crc32(buf[16:64])` ④ 哨兵 `19 DF` ⑤ 三个 hook 站点字节等于 prog==ram ⑥ 第二次进入 Hub 时 `sel==0, dirty==0`。期望像素：带壁纸 clean `(480,300)≈(220,220,220)`、mean≈61.7–64.2；无壁纸菜单≈26.7；错误 mean≈5.0。 | §4.5；§4.1 判据 | 已实测（判据阈值）+ 代码推导（步骤） |

### 四、Wallpaper 与 A/B framebuffer

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q18** | 【历史·Phase 5 eglSwap】`0x0729036A` 是"UI 页面更新时的 swap 包装"（非逐帧）；`0x0728A3AC` 是它的调用者（页面级）。之所以最终 patch **三个** `BL eglSwapBuffers`：想把 live view / playback / 其它 present 路径也纳入（"宁可多拦"）。**但实测两点从未命中**（`0x07299282`、`0x072994D4`），所以真实覆盖率 = 1 点。三点各自的"意图"：`0x07290378`=UI 页面更新（**唯一有效**）；`0x07299282`=推测另一条 present 分支；`0x072994D4`=推测第三条 surface 路径。 | §5.1；`notes/QEMU_PHASE5_READONLY.md:13,117`；boot 日志三行 patched bytes | 已实测（命中率）+ 推测（意图） |
| **Q19** | A=`0x0DA0A800`（CPU 别名 `0x8DA0A800`）、B=`0x0DD0A800`（`0x8DD0A800`），各 1024×768×4=`0x300000`，`row 640..767` 未初始化。`surf+0x10` 固定 = B、`surf+0x14` 固定 = A（**不是** front/back 标志）；`surf+0x0E`（u16）是轮转索引，`f0/f1`=0、`f2`=1。**front = 屏幕实际扫描的那块，由 screendump 比对确定，不由任何字段直接给出。** | §5.2；`/tmp/fbprobe/f{0,1,2}_{A,B,surf}.bin` | 已实测 |
| **Q20** | 【历史·Phase 5 eglSwap】blend 对**两块都**执行（`feat_menu_bg.c:764-765`），`g_swap_hits=1` 证明至少进入一次；但 `f0` 时 FB A 是显示源且被 DMP 在同一次 swap 内重绘覆盖 → 可见结果被抹掉。`(820,24)` 与 `(60,355)` 仍黑 = "blend 结果不可见"，而非"blend 没跑"。另一并发因素：判据是"任一点命中即通过"，可能只对一部分区域生效；且缺 `cache_flush`（真机更严重）。 | §5.4；`/tmp/fbprobe/f0_A.bin` 有内容 vs `f0_B.bin` 全 0；屏幕匹配 A 5/6 | 已实测（哪块被显示）+ 推测（DMP 覆盖的具体时机） |
| **Q21** | 不猜的三条：① **screendump 与 A/B 多点比对**（实测判别力 5/6 vs 1/6，足够）；② 内容判据（不透明深底 + LUMIX 蓝线，已在 `is_official_main_menu_frame()`）；③ 不推荐用 `surf+0x0E`/`+0x10`/`+0x14`。工程做法：**两块都 blend**，从根上消除选择问题。 | §5.3 | 已实测 |
| **Q22** | 【历史·Phase 5 eglSwap】只 patch `0x0728A3AC` 优点：语义最清晰（页面级，不会命中 live view），缺点：覆盖不到其它 present 路径。patch 三点优点：覆盖全；缺点：live view/playback 也会进 hook，完全依赖判据正确，且 `B.W` 覆盖 `BL` 需自己调原函数。**对 live view / playback**：三点方案下若有误判会污染取景/回放（已实测：`p5_lv0` 在干净跑里正常，说明当前判据没误判，但这是 QEMU 合成画面）。**对时区向导**：`notes/QEMU_PHASE5_READONLY.md` 指出 page 对象 `+0x74/+0x7C = 0xFF010101` 在"菜单"与"深色对话框"都可能出现，**不唯一** → 必须实测 W6。 | §5.1、§5.8 | 已实测（hit）+ 代码推导（影响面）+ 待验证（W6） |
| **Q23** | 防重复 blend：哨兵按 buffer 分开（已对），但必须 ① 命中哨兵时**复核其余采样点**判断是否"新帧 + 残留哨兵"→ 是则清哨兵重 blend；② 退出 Hub 时主动把两块哨兵清回 `0xFF`。验证：连续 5 帧 + 退出再进入，`g_swap_hits` 单调递增，且每帧 `(820,24)` 非纯黑。 | §5.6、§5.8 W1–W3 | 代码推导 |
| **Q24** | 最小实验（已实现，可直接跑）：`scratch/fb_probe.py` — boot 30 s → `ret`×3 开菜单 → dump FB A/B + `g_bg_*` + `surf` + `page` + screendump → `down` → 再 dump → `up` → 再 dump。结论已得：**A 是首帧显示源，B 为空；`+0x0E` 0→1 表示轮转而非显示**。产物 `/tmp/fbprobe/`。 | §5.2 表 | 已实测 |

### 五、测试与符号漂移

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q25** | 统一封装 `tools/luminol_syms.py`（`syms()` / `va_pa()` / `rd_u32()` / `assert_bss_gate()`），从 `output/luminol/mod_luminol_menu.elf` 用 `arm-none-eabi-nm -n` 解析；并加 grep 门禁禁止 `0x8637xxxx` 类字面量（§6.1）。**Phase 5 已改用 `nm_symbols()`（`luminol_phase5_qemu_test.py:222-230`，读取 `:497-499`）**；grep 门禁仍未落地（见审计 F09）。 | §6.1；`luminol_phase5_qemu_test.py:222-230, 497-499` | 已实测 |
| **Q26** | 让 Hub 把 `sel` 暴露到 `diag->reserved[6]`，测试按"读当前行"导航（§6.2）；备选用截图高亮色 `(40,55,79)` + 行高 55 px 反推。**禁止** `for _ in range(N): down`。 | §6.2；`mod_luminol_menu.c:140, 172` | 代码推导 |
| **Q27** | 统一 `dump_forensics()`（§6.3）：屏幕 PNG、`g_swap_hits`、`g_bg_*`×5、`g_lut_*`×2、eep 64 B、哨兵、三 hook 站点字节、FB A/B 四点像素、QEMU stderr、UART、`__bss_end`。 | §6.3 | 代码推导 |
| **Q28** | **全部**测试必须私有副本，且**无条件** copy + `assert path.startswith("/tmp/")`（修掉现在的 `if not exists`，§6.4）。会写 eep 的：phase5、phase6、menu 三个脚本的 Save & Exit 路径。`s5_qemu_run.py:26` 默认指向共享镜像 → 必须显式覆盖。 | §6.4；`luminol_phase5_qemu_test.py:246-249` | 已实测 |
| **Q29** | `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c`（当前 IDENTICAL），由 `make doctor` 的 qemu 检查覆盖（§6.6），作为提交前门禁。 | §6.6 | 已实测 |

### 六、QEMU 与真机差异

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q30** | 7 类差异见 **§7.4**：D-Cache 无语义（最危险，掩盖"写 FB 不 clean"）、RAM 初值全 0（掩盖"读 0 就当空闲"）、无 `0x55` 填充（掩盖依赖 `0x55` 判空的逻辑）、NAND eep 立即可重复（掩盖半写/掉电）、音频 DMA 只建模不消费（**本次整类问题在 QEMU 只在特定路径偶发**）、无真实看门狗（掩盖 24 MP LUT 超时）、DMP 时序同步化（掩盖 blend 被覆盖）、多核调度不真实。 | §7.4；`qemu/pvc03v.c` 无 `0x55` 初始化、无 cache 模型 | 代码推导 |
| **Q31** | 让"QEMU 通过"逼近"真机通过"的做法：① 所有 DMA/GPU 交互前后显式 `cache_flush`（即使 QEMU 是 no-op）；② 不依赖 RAM 初值（显式初始化每个缓冲）；③ 用 canary 而不是"读出来是 0"判空闲；④ 断言"扫描/操作前后数据逐字节不变"；⑤ 在测试里保留真机才需要的时序（`ui_sleep_ticks`）；⑥ §7.5 清单必须真机复测。 | §7.4、§7.5 | 代码推导 |

### 五、镜像与真机 RAM 的差异（2026-11-28 新增）

| Q | 结论 | 证据 | 标签 |
|---|---|---|---|
| **Q32** | `program.bin` 与 `s5_program_ram.bin` **不是逐字节相同**：4 KiB 页粒度 `3,889/4,071` 相同、**182 页不同**。差异集中在 5 簇：`0x06280000` 页（24 B 记录表）、`0x062A0000..0x062E0000`（eep 影子）、`0x06320000..0x06350400`（官方装入）、`0x06360000..0x063B0000`（官方清零）、`0x063181E6`+`0x06766Cxx`（构建戳）。**代码布局未变**（`.text` 除 `0x06280000` 页的运行期填充区外全部一致），所以"地址稳定"仍成立。 | [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §2；本会话 4 KiB 页比对 | 已实测 |
| **Q33** | `0x06320000..0x06350400` 与 `0x06360000..0x063B0000` 的**来源已定位**到官方分发器 `0x068321B2`：`0x068321F4` 路 = `(dst 0x06320400, ap 0x40E60000, len 0x30000)`、`0x068321FE` 路 = `(dst 0x06360000, ap 0x40EA0000, len 0x50000)`。两条长度与实测边界**字节级吻合**。搬运函数 `0x06809784(dst, src, len)` 的合法源窗口 = `[0x40000000, 0x46AC0000)`（字面量 `0x06809B10/0x06809B14`）。 | [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3.3；`/tmp/prog.dis` @ `0x068321B2`、`0x06809784`；字面量池 `0x06832500..0x0683256C` | 已实测（字面量+长度）+ 代码推导（语义）；"读到的 NAND 字节 ≠ RAM 字节"仍待验证（D2/D3） |
| **Q34** | **Stub 洞的真实下界是 `0x06350400`**（RAM 里最后一个非 `0xFF` 字节在 `0x063503FF`），不是 `0x06351000`。`0x06350400..0x06360000` = **63 KiB（`0xFC00`）双侧全 `0xFF`**。现有 `LUMINOL_STUB_BASE=0x06351000` 仍安全（余量 3,072 B），但论证必须改成"官方数据到 `0x06350400` 为止"。`0x06320000..0x06350400` 应列入**绝对禁止**区。 | [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §3.1、§5.1、§5.2 | 已实测 |
| **Q35** | `luminol_api.h:4` 的 "All addresses verified byte-identical" 注释**是错的**，需改为"代码地址稳定，182 页运行期数据不同"。同理 `mk_luminol.py:32` 把 WIN1 当独立窗口、`luminol_api.h:22` 的 "Extended RWX window" 也有误导性（playbook §1.4）。三处注释都应在下次代码改动时一并修正。 | [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) §5.3；§1.4；`luminol_api.h:4,17,22`；`mk_luminol.py:31-32` | 已实测（差异）+ 代码推导（注释位置） |

### 七、交付文档

`/work/notes/LUMINOL_STABILITY_PLAYBOOK.md` = 本文。九节结构对应本请求的 §1–§9。

---

## 11. 清理项与未决问题

### 11.1 必须删除的临时文件（隔离实验已完成）

```
tools/_p5_nomem_tmp.py        # 本会话用于证明"不进 MemDiag 则干净"
tools/_p5_nowall_tmp.py       # 本会话用于证明"关 wallpaper 仍报错"
```

两者**均未提交**，且已被本文 §4.1 的结论取代。建议在落地 §3 修复后一并删除，避免后人误用其硬编码的 `0x8637F414`。

本会话新增的只读探针（在 `brain/.../scratch/`，不在仓库内）：`ovl_probe.py`、`fb_probe.py`、`alias_probe.py`、`p5_poke_{hi,lo,same}.py`、`p5_wall_dump.py`、`p5_ramonly.py`。若需长期保留，应迁到 `tools/` 并去掉硬编码。

### 11.2 待验证实验（按优先级）

| # | 实验 | 目的 | 预计成本 |
|---|---|---|---|
| E1 | 对 `0x8F200000` 重复 §4.1 #6 三次 | 确认"整池敏感"还是"特定段敏感"（#6 目前只有 1 次） | 3 × 5 min |
| E2 | 在 `0x8F700000`（已知被 WAV 暂存写过且干净）写 8 KiB 零 | 同上，作为"不敏感"的对照 | 5 min |
| E3 | §1.2 实验 B（把 `0x06380000..` 写 `0xAA` 哨兵后走 Save & Exit） | 确认官方是否复用该区（决定是否能把窗口扩到 `0x063B0000`） | 10 min |
| E4 | §1.2 实验 C（人为把 `.bss` 撑到 `0x06385000` / `0x0637FF00`） | 把"`0x06380000` 阈值"从经验升级为实证 | 2 × 8 min |
| E5 | 断在 `0x068324CB` 返回处读返回值 | 定位系统错误的错误码与抛出点（Q14 遗留） | 15 min |
| E6 | 在 hook 内记录 `blend` 前后同一像素到 `0x8F3001xx`，QEMU 停在该地址 dump | 区分"没写进去" vs "写了被覆盖"（Q20 遗留） | 20 min |
| E7 | 时区向导 / 深色对话框下跑 W6 | 确认判据不会误判（Q22 遗留） | 10 min |
| E8 | 真机：`0x06380000` 哨兵 + 24 MP LUT 计时 | §7.5 第 1/3 项 | 真机 |

---

## 12. 一页速查

```
内存      WIN0 模块窗 0x06371000 .. 0x06380000   (硬边界；0x06380000..0x063B0000 是官方 lens_hist 窗)
          当前 __bss_end = 0x0637E277             (余量 7,561 B；luminol_mod.ld 已加 ASSERT)
          池     0x8F000000 .. 0x8F800000         (官方音频 + Luminol，须登记)
          别名   0x0Fxxxxxx == 0x8Fxxxxxx          (同一块 DRAM！)
          禁区   0x06320000..0x06350400 (官方 eep_act + history)
                 0x06360000..0x063B0000 (官方 lens_hist，严禁调 640K 0x068324CB)
                 0x8F1F0000..0x8F200000 / 0x8F300000..0x8F400000
          洞     0x06350400..0x06360000  双侧全 0xFF；Stub 从 0x06351000 起

门禁      linker ASSERT -> mk_luminol -> make doctor (29 PASS) -> make repro -> make test-qemu
登记      lmn_region_t 表（ui_gfx.c）；SFX 从 0x8F200000 起；MemDiag 由表驱动
测试      QemuSession + gdb_call + elf_symbols() + PORT_MAP + 无条件 /tmp flash + 失败 bundle
Save&Exit 默认 SD + AUTO(persist_mode=2:SD 文件 + RAM 影子,0 NAND 写);BACK 有改动时自动存 SD+RAM(不碰 NAND);RAM ONLY=1;EEP LITE=0 经 0x06809784 仅写 A/B 页 208 (ERASE=2/PROGRAM=128)
Hook      壁纸 6 站点按需挂钩 + feat_menu_bg_restore_hook() 6/6 原半字恢复；LUT 2 站点完整恢复
判据      带壁纸 clean mean≈61.7–64.5 / (480,300)≈(220,220,220)；无壁纸官方菜单≈25.5–26.7；错误 mean≈5.0

铁律      ①BSS<=0x06380000 ②登记 ③别名 ④禁调 0x068324CB ⑤动态符号 ⑥Hook 完整可回滚
```

---

## 最终交付状态（2026-11-29 Phase 6+ 加固版）

> 本文 §1–§11 中标注【历史·Phase 5】的段落为早期诊断期留档；当前权威交付状态如下。

- `LUMINOL.BIN` = **34,488 B**（payload 34,420 B + BSS 9,575 B；`__bss_end = 0x0637EB03`，距 `0x06380000` 余量 **5,373 B**；`CRC32 = 0xc8eddded`；`-Werror` 零警告；`luminol_mod.ld` 已加 `ASSERT(__bss_end <= 0x06380000)`）。
- `make doctor`：**29 PASS / 0 SKIP / 0 FAIL**（含 `linker.bss_assert`、`persist.no_legacy_commit`、`ports.unique`、`tests.no_hardcoded_bss`、`--json`）。
- 512 B `commit-lite`（`make test-commit-lite`）：**`COMMIT_LITE_QEMU_TEST_PASS`**（`RAM ONLY` 0/0；`EEP LITE` 精确 `ERASE=2 / PROGRAM=128`，仅命中 `L=109/110`，零触碰 `history`/`lens_hist`）。
- 壁纸按需挂钩与 6/6 原半字恢复（`make test-phase5`）：**PASS**（开机 6/6 原厂 → 开启 6/6 挂钩 → 菜单可见 & Live View `(22,25,30)` 零渗透 → `feat_menu_bg_restore_hook()` 返回 6 且 6/6 恢复原厂字节）。
- Phase 6（`make test-phase6`）、Menu（`make test-menu`）、Phase 2（`make test-phase2`）、`qemu/pvc03v.c` 双份一致：全部 PASS。
- 真机待复测项见 [`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md)（`RAM ONLY` → 单次 `EEP LITE` 512 B 冷启持久化、壁纸开关、24 MP LUT 耗时）。
