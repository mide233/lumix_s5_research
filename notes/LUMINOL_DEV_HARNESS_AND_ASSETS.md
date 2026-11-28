# Luminol 开发/测试基础设施与构建产物手册

> 日期：2026-11-28
> 性质：**知识固化文档**。本文件不含新代码，只把此前仅存在于 `tools/*.py` 源码、agent 临时脚本（`brain/.../scratch/`）、`/tmp` 产物与对话历史中的**实现级关键信息**写成可被第三方复现的规范。
> 读者：接手 Luminol（Phase 7+）或其他 S5 二进制的开发者与 agent。
> 配套：[`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)（内存所有权与失效模式）、[`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md)（镜像 vs 真机 RAM 差异）。
> 标注约定：**【已实测】**= 本仓库内有可复跑的命令/产物；**【代码推导】**= 读源码得出；**【推测】**= 有线索但未验证；**【待验证】**= 明确缺一次实验。

> **本文件的定位**：把"只存在于源码注释、临时脚本、`/tmp` 产物、对话历史"里的实现细节固化成规范。读完 §2（三套协议）就足以从零写一个新测试；读完 §3（产物清单）就不会拿错镜像；读完 §4（58 个开关）就不必再反查 `pvc03v.c`。

---

## 0. 一页速查

| 你需要做的事 | 命令 | 风险 |
|---|---|---|
| 编译模块 `LUMINOL.BIN` | `make -C luminol/mod` | 无 |
| 检查容器头/CRC/加载地址 | `python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN` | 无 |
| 编译 stub + 打包 UPD | `make -C luminol/firmware upd` | 无（只写 `output/luminol/`） |
| 编译 QEMU | `./qemu/build_qemu.sh` | 无 |
| 跑纯 UI 回归 | `./tools/s5_qemu_run.py --tag ui --seconds 45` | **会写 `output/qemu/flash_full.bin`**（见 §6.2） |
| 跑 Phase 2 三关 | `python3 tools/luminol_qemu_test.py` | 只写 `/tmp` |
| 跑 Phase 4 菜单 | `python3 tools/luminol_menu_qemu_test.py` | 只写 `/tmp` |
| 跑 Phase 5 四功能 | `python3 tools/luminol_phase5_qemu_test.py` | 只写 `/tmp`（但复跑不干净，§6.2） |
| 跑 Phase 6 LUT | `python3 tools/luminol_phase6_lut_qemu_test.py` | 只写 `/tmp/p6_lut_verify` |
| 交互看画面 | `PVC03V_VNC=:1 ./qemu/run_full.sh /tmp/s5.uart` | 只读 |

**最容易踩的一条**：所有 Luminol 测试加载的是 `output/luminol/program_v20_luminol.bin`（已打方案 B 补丁），**不是** `output/decrypted/program.bin`。见 §3.2。

---

## 1. 构建链（三条独立产物）

### 1.1 依赖

| 依赖 | 用途 | 缺失症状 |
|---|---|---|
| `arm-none-eabi-gcc/objcopy/readelf/nm/size` | 编译 stub 与模块 | `Makefile:2` 报 command not found |
| `gdb-multiarch` | `gdb_invoke_run_mem()` / `gdb_call()` 蹦床调用 | `RuntimeError: GDB invocation failed` |
| `python3` + `PIL`(Pillow) | 截图比对、PPM→PNG | `s5_qemu_run.py` 里 `screendump_convert` 报错，PNG 不生成 |
| `tools_re/qemu-build/qemu-system-arm` | 唯一被测试引用的 QEMU 二进制 | `s5_qemu_run.py:22` 路径不存在 |
| `playground/focfx.wav` | Phase 5 SFX 测试素材 | `FileNotFoundError: playground/focfx.wav` |
| `playground/Lumix_Tool/luts/*.cube` | Phase 6 LUT 测试素材 | Phase 6 `.cube` 解析用例跳过/失败 |

【代码推导】`luminol/mod/Makefile:2-3`、`tools/luminol_qemu_test.py:239`、`tools/luminol_phase5_qemu_test.py:149`、`tools/s5_qemu_run.py:22`。

### 1.2 模块（`LUMINOL.BIN`）

```sh
make -C luminol/mod                 # 默认 MOD=mod_luminol_menu，产出 LUMINOL.BIN
make -C luminol/mod MOD=mod_hello   # 其它模块
make -C luminol/mod inspect         # 打包后立即 --inspect 自检
```

- 编译选项：`-mcpu=cortex-a7 -mthumb -Os -Wall -Wextra -Werror -ffreestanding -fno-pic -nostdlib -nostartfiles`（`luminol/mod/Makefile:6-8`）。
- 链接脚本 `luminol/mod/luminol_mod.ld`：`ORIGIN = 0x06374000`、`LENGTH = 0x3C000`。**为什么不是 `0x06371000`**：NAND Resource `L=4` 覆盖 `0x0633E700..0x06372xxx`，`0x06371000` 会撞车（本会话早期事故，见 playbook §8）。
- 打包由 `tools/mk_luminol.py` 完成：`--elf` 自动从 ELF 读 `.text` 地址、`e_entry`、`.bss` 大小，因此**不要手写 `--load-addr`**（会绕过 ELF 真相）。
- `mk_luminol.py` 的 `addr_allowed()`（`mk_luminol.py:35-39`）同时接受 `WIN0=(0x06371000,0x063B0000)` 与 `WIN1=(0x0F000000,0x0F1F0000)`。**WIN1 是 8 MiB 音频池的别名，不是独立内存**（playbook §1.4）——该窗口的接受逻辑是历史遗留，落地新模块时不要用 WIN1 放 `.bss`。

**产物**（`output/luminol/`，全部 gitignore）：

| 文件 | 大小（当前） | 角色 |
|---|---|---|
| `mod_luminol_menu.elf` | 47,424 B | 链接产物，测试用它解析符号（§2.4） |
| `mod_luminol_menu.bin` | 34,152 B | 纯 payload（`.text`+`.data`，不含头） |
| `LUMINOL.BIN` | 34,216 B | 64 B `LMNL` 头 + 34,152 B payload，SD 卡上的最终文件（BSS 7,307 B） |
| `mod_hello.bin` | — | Phase 2 Gate C 的"合法模块"样本 |

> `LUMINOL.BIN = 34,216 = 64 + 34,152`；`__bss_end = 0x0637E1F3`（余量 7,693 B）【已实测】`ls -l` / `nm`。

### 1.3 Stub 与 UPD

```sh
make -C luminol/firmware          # luminol_stub.bin + luminol_ram_dryrun.bin
make -C luminol/firmware upd      # + S5___V20_luminol.bin
```

- `luminol_stub.bin` 必须 ≤ 4,096 B，Makefile 内有 `assert`（`luminol/firmware/Makefile:33-38`）；当前 1,382 B。
- `upd` 目标：`--body-ver 0x0200 --pkg-ver 0x0281 --plan-b --luminol <stub> --menu-text "原神，启动!" --save-prog output/luminol/program_v20_luminol.bin -o output/luminol/S5___V20_luminol.bin`（`luminol/firmware/Makefile:47-53`）。
- **`--save-prog` 就是产出 `program_v20_luminol.bin` 的地方**。删掉它测试就没有被测镜像。

### 1.4 QEMU

```sh
./qemu/build_qemu.sh       # 首次：解包 8.2.2、打 patches/、meson 配置、ninja
cp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c
ninja -C tools_re/qemu-build qemu-system-arm
```

`qemu/pvc03v.c` 与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` **必须逐字节相同**（提交门禁，playbook §6.6）。改机器模型时的正确顺序是「改 `qemu/pvc03v.c` → `cp` → `ninja`」，不是反过来。

---

## 2. 测试框架内部协议（三套，全部此前未文档化）

任何一个新测试都只可能用到这三套协议之一。跳过本节 = 无法新增测试。

### 2.1 Service 通道（SVC）：读写 guest 内存

**物理层**：QEMU 启动时 `-chardev socket,id=pvc03v-svc,path=<unix>,server=on,wait=off` + `PVC03V_SVC=1`。真机等价物是 USB `04da:2370`。

**帧格式**（`tools/s5svc_qemu.py:26-69`）：

| 帧类 | 长度 | 字节布局 |
|---|---:|---|
| 块读请求 | **1,030** | `[0]=0x01 [1]=0x00 [2]=0xFF [3]=0x5C`，`[4:8]=addr`(LE u32)，`[8:12]=addr+len`(LE u32)，`[1028]=checksum`，`[1029]=0x00` |
| 块读应答 | 1,030 | `[0]=0x01 [1]=0x00 [2]=0xFF [3]=0x05`，`[4:1028]=1024 B 数据`，`[1028]=checksum`，`[1029]=0x00` |
| 短读请求 | 16 | `[0]=0x08 [1]=0x00 [2]=0xFF [3]=0x9B`，`[4:8]=addr`，`[14]=checksum`，`[15]=0x00` |
| 写请求 | 16 | `[0]=0x08 [1]=0x00 [2]=0xFF [3]=0x9C`，`[4:8]=addr`，`[8]=value&0xFF`，`[9]=value>>8`，`[14]=checksum`，`[15]=0x00` |

- **checksum 定义**：`sum(data[1:-2]) & 0xFF`（`s5svc_qemu.py:30-31`）。注意是**从下标 1 开始、到倒数第 2 字节为止**，字节 0 不参与。
- **读地址必须 1024 对齐**，一次固定 1024 B；`read_bytes()` 会自动向下对齐、切分、再裁掉前置偏移（`s5svc_qemu.py:72-81`）。若要读 2 B，实际是一次 1,030 B 往返。
- **写是一次一个 u16**：`write_bytes()` 按 2 字节切分、每 2 B 一次往返（`s5svc_qemu.py:84-89`）。写 32 KiB 的模块镜像 = **16,384 次往返**，这是 `LUMINOL.BIN` 必须保持 ~33 KiB 的**性能原因**，不只是体积审美。
- 奇数字节写入会被**静默补 `\x00`**（`s5svc_qemu.py:85-86`）——写奇长度数据时长度会变。
- **白名单**：`READ_OPCODES = {0x35, 0x38, 0x5C, 0x75, 0x9B}`；`0x9C` 只有在 `exchange_write()`（即 `allow_write=True`）时放行，否则 `SystemExit("REFUSED: 0x9C is the write opcode")`（`s5svc_qemu.py:27,146-156`）。这是**故意**的安全阀，不要为了图省事改成默认放行。
- **地址高位约定**：测试里常见 `addr | 0x80000000`（如 `0x062BA000 | 0x80000000 = 0x862BA000`）。原因是 SVC 走**物理地址**，而模块/固件代码里写的是 **VA**；Bank 0 的 VA 低半区 `0x0xxxxxxx` 与 PA `0x8xxxxxxx` 是同一块内存。反之 `addr & 0x7FFFFFFF` 把 PA 拉回 VA。两种写法在现有测试里混用（`luminol_phase6_lut_qemu_test.py:694` vs `luminol_phase5_qemu_test.py:207`），**只要落到同一物理字节就是对的**（playbook §1.4）。

**宿主侧包装**（`tools/s5_status.py:19`、`s5_load_program.py:15`、`luminol_dryrun_ctrl.py:27`）：

```sh
S5_SVC_BACKEND=qemu S5_QEMU_SVC=/tmp/pvc03v-svc.sock python3 tools/s5_status.py
```

不设 `S5_SVC_BACKEND=qemu` 时这些脚本会走真机 `pyusb` 路径 —— **在没有相机的机器上会报 USB 未找到，不要误判成 QEMU 坏了**。

**命令行自测**：`python3 tools/s5svc_qemu.py status|selftest|read|read16|write --path <sock>`（`s5svc_qemu.py:171-213`）。

### 2.2 GDB 蹦床：在活着的 guest 上调用任意 Thumb 函数

**为什么需要**：QEMU 里没有"调用函数"的 QMP 命令。测试要验证 `luminol_run_mem_impl()`、`feat_lut_load_sd_to_slot()` 等真实代码路径，只能让 CPU 自己跳过去执行。

**实现**（`tools/luminol_qemu_test.py:185-249`，`tools/luminol_phase6_lut_qemu_test.py:165-215`）：

```text
0x0F180000: 47a0   blx r4        ; 跳到 r4（Thumb 函数，bit0 必须已置 1）
0x0F180002: e7fe   b .           ; 返回后原地死循环，作为"已返回"的落点
```

- 用 `hbreak *0x0F180002`（**硬件断点**）。用普通 `break` 会在 ARM 状态下把 `0xe7fe` 当 ARM 指令取指，触发 guest 的 Prefetch Abort 向量，测试会莫名跑到异常处理里。
- 调用约定：`r0..r3` = 参数（最多 4 个），返回值在 `r0`。`r4` = `func | 1`，`lr = 0x0F180003`（Thumb 返回地址）。
- `sp = 0x0F200000`（Luminol 专用栈顶，位于 8 MiB 池最上方；`luminol_api.h:24`）。
- **必须保存/恢复**：`r0..r12`（Phase 6 版）、`sp`、`lr`、`pc`、`cpsr`。不恢复 `cpsr` 会把 Thumb 位/中断屏蔽位留在被污染状态。
- `set $cpsr = ($cpsr | 0xE0)`：强制 A/I/F 屏蔽位。不加这一步，注入的函数可能被中断打断在 `b .` 之前，`hbreak` 命中时机不可预测。
- `thread 1` + `set scheduler-locking on`（Phase 2 版）：`-smp 4` 下 GDB 默认会在 4 个 vCPU 之间漂移，导致断点命中在错误的核、寄存器上下文对不上。**`scheduler-locking on` 是必需的**，不是优化。
- 用完 `delete breakpoints` 再 `detach`，否则 QEMU 退出前会因残留断点报错。

**调用范例**（照抄即可）：

```python
from luminol_qemu_test import gdb_invoke_run_mem
rc = gdb_invoke_run_mem(12381, 0x0F100000, len(img), 0xFF)   # -> luminol_run_mem_impl(img_va, len, 0xFF)
```

**已知边界**（【已实测】本会话踩过）：
1. `gdb_invoke_run_mem` 内部是 `subprocess.run(..., timeout=20)`。被调函数里有 `dly_tsk()` 忙等或大循环时**会超时**，报 `RuntimeError: GDB invocation failed`，而 guest 实际上还在跑。
2. 一次调用期间 guest 的其它核仍在运行（`scheduler-locking` 只锁"GDB 选中的线程不被切换"）。若被调函数依赖另一核的状态，结果不可复现。
3. **不要在 boot 期间挂着 GDB 设断点**。断点会显著改变启动时序，官方菜单可能打不开。正确做法：`-S` 启动 → QMP `cont` → 导航到位 → QMP `stop` → 再 `target remote`。这套流程的完整实测记录在 `notes/QEMU_PHASE5_READONLY.md` §1（该文件未入库，本文件 §7 已吸收其结论）。

### 2.3 诊断记录 `read_diag()`：96 字节结构

**位置**：`0x8F300000`（Uncached，`luminol_api.h:27`）。**不是** 4 KiB 页的首地址之外还有什么偏移 —— 结构就在页首。

**布局**（`luminol/include/luminol_api.h:67-79`，`tools/luminol_qemu_test.py:167-182`）：

| 偏移 | 字段 | 语义 | 写入者 |
|---:|---|---|---|
| `+0x00` | `status` | `LUMINOL_ST_*`（`LMOK`=0x4C4D4F4B / `LSKP` / `LNOF` / `ERR_*`） | stub 每次 |
| `+0x04` | `detail` | 依 status 变化：坏 magic 时为 `hdr->magic`；版本错时为 `(min<<16)\|max`；地址错时为 `load_addr`；CRC 错时为**计算值**；读短时为 `total_len` / `got` / `off` | stub |
| `+0x08` | `mod_rc` | `luminol_main()` 返回值（菜单模块 = `0x20261127`，hello = `0x20261127`） | stub |
| `+0x0C` | `load_addr` | 实际加载 VA | stub |
| `+0x10` | `payload_size` | 实际 payload 长度 | stub |
| `+0x14` | `drive` | `0`=a:\ ，`1`=b:\ ，`0xFF`=内存直调（**不是 0xFFFF**） | stub |
| `+0x18` | `body_ver` | `*(uint16*)0x063B0000` | stub |
| `+0x1C` | `boot_count` | mount hook 调用次数；`once_flag==0xFFFFFFFF` 时为 `0`，否则 `LATCH->mount_calls`（`luminol_stub.c:195`） | stub |
| `+0x20..0x3F` | `reserved[8]` | **模块私有**（`mod_diag[0..7]`） | 模块 |
| `+0x40..0x5F` | `mod_name[32]` | 从 `hdr->name` 拷贝的 ASCIIZ | stub |

**`reserved[]` 的跨阶段语义表**（这是跨模块的隐性契约，冲突会导致误判）：

| 槽 | `mod_hello`（Phase 2 Gate C） | `mod_luminol_menu`（Phase 4+） |
|---|---|---|
| `reserved[0]` | `0x314F4C48` = `"HLO1"` | `0x554E4D4C` = `"LMNU"`（`mod_luminol_menu.c:124`） |
| `reserved[1]` | `(api_ver<<16) \| body_ver` | `g_cfg.save_count` |
| `reserved[2]` | `(drive<<16) \| bss_ok` | `mute<<0 \| theme<<8 \| badge<<16 \| persist_mode<<24`（`mod_luminol_menu.c:126-129`） |
| `reserved[3]` | `g_bss_canary[0]`（`0xCAFEBABE`） | `menu_bg<<0 \| sfx<<8 \| spec_unlock<<16 \| sfx_count<<24`（`:131-134`） |
| `reserved[4]` | 0 | **双语义**：进入菜单时 `++`（`:252`），加载完成时**被覆盖**为 `cfg_loaded`（`:377`）。所以"看 `reserved[4]` 判断进过几次菜单"只在模块加载**之后**读过 eep 时才成立 |
| `reserved[5]` | 0 | `FN_ONLINE_MANUAL_ENTER` = `0x068A35A6`（`:378`） |
| `reserved[6..7]` | 0 | 未用 |

【代码推导】上表逐行对应源码；【已实测】`reserved[4]` 的双语义来自 `luminol_phase5_qemu_test.py` 的断言与 `mod_luminol_menu.c` 的两处写入。

> **注意 `drive`**：QEMU 内存直调传 `0xFF`，Phase 2 Gate C 用 `0xFF`，`read_diag()` 返回 `255`。早期笔记写 `0xFFFF` 是错的；模块侧 `ui_gfx` 的判断必须同时接受 `0xFF` 与 `0xFFFF` 两种（已按此实现）。

### 2.4 符号必须从 ELF 解析

禁止在测试里硬编码模块 `.bss` 地址（playbook §6.1 有强制门禁）。标准写法（`luminol_phase6_lut_qemu_test.py:149-161`）：

```python
def syms_from_elf(path):
    out = subprocess.check_output(["arm-none-eabi-nm", "-n", path], text=True)
    syms = {}
    for line in out.splitlines():
        parts = line.split()
        if len(parts) >= 3:
            syms[parts[2]] = int(parts[0], 16)
    return syms
```

`feat_lut_trampoline`、`feat_lut_load_sd_to_slot`、`__bss_end` 全部由此取得。

---

## 3. 构建产物清单（`output/`）

### 3.1 目录级所有权

| 路径 | 是否入库 | 谁生成 | 能否删 |
|---|---|---|---|
| `output/decrypted/` | ❌ gitignore | `tools/` 解密脚本，一次性 | **不能**：48 分区明文是唯一副本 |
| `output/luminol/` | ❌ gitignore | `make -C luminol/{mod,firmware}` | 能，可重建 |
| `output/qemu/` | ❌ gitignore | `qemu/mk_flash_full.py` + 回归脚本 | `ui_verified_*.png`/`osd_final*` 是**基准物**，删了 Gate A/B 失效 |
| `output/s5_*_ram.bin`、`s5_flash_*.bin` | ❌ gitignore | 真机 Service USB 只读转储 | **绝对不能**：真机唯一取证 |
| `output/custom_v27/`、`custom_v28/` | ❌ gitignore | `mk_custom_v27.py` / `mk_custom_upd.py` | 能（历史留档） |

【代码推导】`.gitignore:8-9`（`output/`、`official_firmware/` 整目录忽略）。

### 3.2 ⚠️ 两个 `program` 镜像不可互换

| 文件 | 大小 | 内容 | 谁用它 |
|---|---:|---|---|
| `output/decrypted/program.bin` | 16,674,816 B (`0xFE7000`) | **原厂纯净**，覆盖 VA `0x06280000..0x07267000` | `tools/s5_qemu_run.py` 默认（`:98-99`）、`tools/run_gdb.sh`、`notes/QEMU.md` 的基线命令 |
| `output/luminol/program_v20_luminol.bin` | **同尺寸** 16,674,816 B | 原厂 + **方案 B 4 B 补丁** + 1,382 B stub + 版本/挂载点改写 | **所有 Luminol 测试**：`luminol_qemu_test.py:36` 的 `PROG_LUM`，被 phase5/phase6/menu 三个测试 import 后复用 |

两者**字节长度完全相同**，所以"拿错文件"不会报任何错，只会让测试语义悄悄变形。`check_red_zone_untouched()`（`luminol_qemu_test.py:83-97`）之所以能工作，正是因为它在**两个同长文件之间**做区间比对。

**`program_v20_luminol.bin` 相对 `program.bin` 的全部 5 处差异**【已实测，逐字节 diff】：

| 文件偏移 | VA | 原厂 | 补丁 | 作用 |
|---:|---|---|---|---|
| `0x0981E2..0x0981E4` | `0x063181E2` | `90 02 90` | `00 02 00` | 机身版本 `0x0290` → `0x0200` |
| `0x0D1000..0x0D1565` | `0x06351000` | 全 `0xFF` | 1,382 B stub | 驻留载入器 |
| `0x130000..0x130002` | `0x063B0000` | `90 02 90` | `00 02 00` | 版本显示页 `Ver.2.9` → `Ver.2.0` |
| `0x1EF8DC..0x1EF8DE` | `0x0646F8DC` | `64 f1 6d` | `e1 f6 90` | mount hook `bl 0x06351000` |
| `0x1EFE98..0x1EFE9A` | `0x0646FE98` | `64 f1 8f` | `e1 f6 b2` | 第二处 mount hook |
| `0x6470A4..0x6470A7` | `0x068C70A4` | `99 f8 68 00` | `f8 e7 00 bf` | **方案 B**：ECDSA 验签跳过 |

> 复现：`python3 -c` 对两文件做字节 diff 并合并相邻差异（本会话脚本口径：差异间隔 ≤8 B 归为一簇）。

### 3.3 其它关键产物

| 文件 | 大小 | 说明 |
|---|---:|---|
| `output/qemu/flash_full.bin` | **138,412,032 B** (132 MiB) | 2048 B/页逻辑 + 2112 B/页物理（OOB 64 B）；567 个资源块 `L=0..566`；含 3 处 bring-up 补丁（`QEMU.md:57-61`） |
| `output/qemu/resource_real.bin` | 21,626,880 B | 真机资源分区只读转储 |
| `output/qemu/stage6_pairs.bin` | 1,622,016 B | `L→P` 物理块映射 |
| `output/qemu/feed_all.bin` | 3,508 B | 解析后的映射表 |
| `output/qemu/osd_final_planeA.bin` | 2,949,120 B | Gate B 基准（Plane A 前 2.88 MiB） |
| `output/qemu/ui_normal_boot.png` | 9,600×640 画面 | Gate A 基准 |
| `output/s5_program_ram.bin` | 16,777,216 B | 真机 program 段 RAM dump，基址 `0x06280000`，覆盖到 `0x07280000` |
| `output/mmu_l1_table.bin` | 16,384 B | 真机 L1 页表 |
| `output/luminol/S5___V20_luminol.bin` | 27,166,208 B | 真机已验收 UPD（`CRC32=0x3d402b2f`） |

**NAND 几何**：`PVC03V_NAND_PAGE_SIZE = 2112`、`PVC03V_NAND_FLASH_SIZE = 524288 × 2112`（`qemu/pvc03v.c:86,92`）。132 MiB 镜像 = 65,536 个 2112 B 物理页。

### 3.4 eep_ow 的分区内布局（此前只有零散记录）

`output/decrypted/eep_ow_a.bin` 与 `eep_ow_b.bin` **字节完全相同**（同内容异 IV，解密正确性的免费自检，`DECRYPTED_PRODUCTS_ANALYSIS.md:150`）。文件长 131,072 B (`0x20000`)，对应 VA `0x062A0000..0x062C0000`。

> **⚠️ 文件偏移 ≠ `VA - 0x062B0000`。** 正确公式是 **`file_off = VA - 0x062A0000`**。此前把基址记成 `0x062B0000` 导致"哨兵读不到"的假故障（本会话已纠正）。

| 区域 | VA | 文件偏移 | 内容【已实测】 |
|---|---|---|---|
| LUT 槽 0（`Vlog_709` 预设） | `0x062B6000..0x062B6C00` | `0x16000..0x16C00` | 非零 1,837 B，头 4 B = `EF BE 01 00`（**`0x0001BEEF`**） |
| LUT 槽 1..4 | `0x062B6C00 + n*0xC00` | `0x16C00 + n*0xC00` | 全零，仅 `+0xBFE` 处 2 B 哨兵 |
| 每槽哨兵 | `0x062B6000 + n*0xC00 + 0xBFE` | 同名 | u16 LE：`0xDBDB / 0x717F / 0x76FC / 0x484F / 0xD184` |
| Luminol LMCF | `0x062BA000..0x062BA200` | `0x1A000..0x1A200` | 全零（出厂）；`+0x1FE` = `19 DF`（**`0xDF19`**） |
| 其余 | — | — | 全零（`0x062BA200..0x062C0000` 仅 97 B 非零） |

**五个槽哨兵的精确地址**（`luminol_phase6_lut_qemu_test.py:55-58` 用 `SLOT_BASE=0x062B6000`、`SLOT_SIZE=0xC00`、`SLOT_SENTINEL_OFF=0xBFE`）：

| 槽 | VA | 文件偏移 | 原始字节 | u16 LE |
|---:|---:|---:|---|---|
| 0 | `0x062B6BFE` | `0x016BFE` | `db db` | `0xDBDB` |
| 1 | `0x062B77FE` | `0x0177FE` | `7f 71` | `0x717F` |
| 2 | `0x062B83FE` | `0x0183FE` | `fc 76` | `0x76FC` |
| 3 | `0x062B8FFE` | `0x018FFE` | `4f 48` | `0x484F` |
| 4 | `0x062B9BFE` | `0x019BFE` | `84 d1` | `0xD184` |
| LMCF | `0x062BA1FE` | `0x01A1FE` | `19 df` | `0xDF19` |

> **为什么长度是 2,920 B**：`LUT_BEEF_BYTES = 2920`，而槽步长 `0xC00 = 3072`，`+0xBFE = 3070`。2,920 < 3,070，所以 BEEF blob **永远不会**盖到哨兵（`feat_lut.c:44` 注释原文 "strictly < 0xBFE eep_ow sentinel!"）。改 blob 大小时必须重算这条不等式。

> **`eep_adj` / `eep_fix` 不是从 `eep_ow` 派生的**：`eep_adj`(131,072 B) 与 `eep_fix`(131,072 B) 是独立分区，各自的真实内容不同（非零字节 236 / 32,017）。真机 RAM 里 `0x06300000..0x06320000` 与 `eep_fix` **仅差 5 B**（`0x181E6..0x181F3`，即签名开关槽 `0x0631801A` 附近被运行时改写）【已实测】。所以 `eep_fix` 就是 `0x06300000` 的模板。

---

## 4. `PVC03V_*` 环境开关全表（58 个）

此前只有 `notes/QEMU.md:65-84` 的 13 个（`BASE_ENV` 相关）。以下是 `qemu/pvc03v.c` 中 **全部** `getenv("PVC03V_...")` 调用点（行号为该文件）。列 `默认` 指"不设或设 0 时的行为"。

### 4.1 启动链 / 镜像

| 变量 | 默认 | 语义 | 行 |
|---|---|---|---|
| `PVC03V_BOOT` | 关 | `=loader1` 时从 `loader1.bin` 走官方全链；否则直接从 `-kernel` 起 | 4804 |
| `PVC03V_DEMO` | 关 | 独立显示/按键硬件自检 demo 模式 | 4806 |
| `PVC03V_FLASH` | 无 | 132 MiB NAND 镜像路径；`NAND_BOOT` 也读它 | 4739 |
| `PVC03V_NAND_BOOT` | 关 | 从 NAND 解包 program 到 `0x86280000`（取代 `-device loader`） | 4736 |
| `PVC03V_NAND_BOOT_PAGE` | `256` | 起始物理页 | 4737 |
| `PVC03V_NAND_BOOT_SIZE` | `0x00FE7000` | 解包长度，必须是 2048 的倍数 | 4738 |
| `PVC03V_NAND_EXTEND` | 关 | 暴露完整 1 GiB / 8192 块 backing | 4891 |
| `PVC03V_NAND_ID` | 内置 | 覆盖 NAND ID 字节 | 4445 |
| `PVC03V_NAND_BYPASS` | 关 | 跳过 NAND 控制器握手 | 4494 |
| `PVC03V_NAND_TRACE` | 关 | NAND 控制器读写日志 | 2233 |
| `PVC03V_NAND_LOG_PROGRAM` | 关 | 打印每次 page-program | 2129 |
| `PVC03V_NAND_LOG_ERASE` | 关 | 打印每次 block-erase | 2480 |
| `PVC03V_FLASH_ALLOW_WRITE` | **关（只读）** | 允许 page-program / block-erase（保留出厂 `0x00` 坏块标记） | 4896 |
| `PVC03V_FLASH_SAVE` | 无 | 干净退出时把 NAND 落盘到该路径（绝不覆盖输入） | 4898 |

> **`FLASH_ALLOW_WRITE` 默认关**是重要安全设计：不加它，`eep_ow commit`（`0x068324CB`）在 QEMU 里写 NAND 会**静默失败**。Phase 4/5/6 测试都**没有**设它 —— 这意味着那些测试里"eep 持久化通过"验证的是 **RAM 影子**（`0x062BA000`）而不是 NAND 落盘。要在 QEMU 里验证真实 NAND 往返，必须显式 `PVC03V_FLASH_ALLOW_WRITE=1 PVC03V_FLASH_SAVE=/tmp/...`【代码推导】。

### 4.2 bring-up 跳过开关（`BASE_ENV` 的 5 个 + 2 个）

| 变量 | 默认 | 语义 | 行 |
|---|---|---|---|
| `PVC03V_SKIP_MEDIA_INIT` | 关 | 跳过未建模媒体外设同步等待（**RAM-only patch，不改镜像文件**） | 3982 |
| `PVC03V_SKIP_RES_SVC` | 关 | 跳过远端资源服务等待 | 4005 |
| `PVC03V_SKIP_PARK` | 关 | 跳过启动停驻检查（让 CPU0 保持 online） | 4024 |
| `PVC03V_SKIP_CONSOLE` | 关 | 跳过串口控制台阻塞 | 4046 |
| `PVC03V_SKIP_SVC_WAIT` | 关 | 跳过 4 处 `0x810c/0x810e` Core-3 远端 RPC 等待 | 4065 |
| `PVC03V_TICKLE_11C` | 关 | 仅在 worker `0x11c` 发布 `0x090EDB04` 前限制早期调度 tickle | 3739, 5250 |
| `PVC03V_RTOS_TICKLE` | **开** | 四核调度 tickle；`=0` 关 | 5244 |
| `PVC03V_TICK_SGI14` | 关 | 周期性 SGI-14 tick 源 | 5285 |
| `PVC03V_TIMER_PULSE` | **开** | SP804 one-shot 脉冲；`=0` 关 | 5414 |
| `PVC03V_SP804_27MHZ` | 关 | 用原始 27 MHz 定时器输入做 A/B 对照 | 5394 |

### 4.3 bring-up shim（默认开，`=0` 关）

| 变量 | 语义 | 行 |
|---|---|---|
| `PVC03V_CHAN_STUB` | channel abort shim | 4982 |
| `PVC03V_DSP_HS_STUB` | DSP 握手 | 4923 |
| `PVC03V_SRAM_HELPER_STUB` | `0x70028000` SRAM helper | 4852 |
| `PVC03V_STAGE_STATUS_STUB` | stage 完成位 | 4972 |
| `PVC03V_RES_SVC_STUB` | 资源服务完成位 | 5256 |
| `PVC03V_LCD_VD_SHIM` | LCD VD 事件状态 | 5266 |
| `PVC03V_LINUX_HS_STUB` | Core-3 IPC 离线（预置 `*0x06F498F0=0x3F`、`*0x06F498B4=0x1F`）。**切勿**直接预置 `*0x06F498B8` | 4229 |
| `PVC03V_SSP_PL022` | `=1` 用真 PL022；默认走 `SSP_FWUART` | 5078 |
| `PVC03V_SSP_FWUART` | `=1` 回退到 legacy byte-latch UART | 5077 |

### 4.4 外设 / 输入

| 变量 | 默认 | 语义 | 行 |
|---|---|---|---|
| `PVC03V_HW_INPUT` | **开** | `0x7F030000/1000/2000` ADC + 低有效 GPIO 按键；`=0` 关 | 5016 |
| `PVC03V_DRIVE_DIAL` | `0` | 左驱动拨盘 ADC 值 | 5297 |
| `PVC03V_MODE_DIAL` | `0` | 右模式拨盘 ADC 值 | 5299 |
| `PVC03V_BATTERY_ADC` | `0x380` | 主电池 ADC（`<0x255` 触发低电关机） | 5301 |
| `PVC03V_AUX_ADC` | `0x3FF` | 辅助电池/温度 | 5303 |
| `PVC03V_KEY_TRACE` | 关 | QMP 按键 + guest GPIO 读取日志 | 5318 |
| `PVC03V_POWER_OFF` | 关 | 模拟电源拨杆 OFF | 2671 |
| `PVC03V_I2C_TRACE` | 关 | I2C 读写日志 | 2838 |
| `PVC03V_I2C_NO_ERROR` | 关 | 走正常应答而非 generic-controller-error | 2868 |
| `PVC03V_RTC_TRACE` | 关 | SSP3 RTC 三字节帧 | 340, 2000 |
| `PVC03V_SYSCON_TRACE` | 关 | 系统控制器 | 3295 |
| `PVC03V_DMP_GPU` | **开** | DMP SMAPH-H；`=0` 关 | 5328 |
| `PVC03V_DMP_TRACE` | 关 | 渲染作业与扫描条带 | 5330 |
| `PVC03V_DMP_PC_TRACE` | 关 | DMP kick 寄存器写入时打印 guest PC/LR 与 l1/l2 缓冲范围 | 1737 |
| `PVC03V_VD_IRQ` | **开** | AVIO display VD IRQ 230/232 | 5345 |
| `PVC03V_SENSOR_VD_IRQ` | **开** | sensor/IPU VD 192/193 | 5347 |
| `PVC03V_OSD_SELFTEST` | 关 | `L=4` 工厂 OSD 自检图案 | 5276 |
| `PVC03V_OSD_SENTINEL` | 关 | OSD 哨兵模式 | 5220 |
| `PVC03V_LIVEVIEW_TEST_PATTERN` | 关 | 透明 Live View 背景填 SMPTE 彩条 + 灰阶 | 5216 |
| `PVC03V_AUDIO_CAPTURE` | 无 | 覆盖 AVIO DMA ch1（`0x7C140600`），导出 44.1 kHz mono s16le WAV | 4962 |
| `PVC03V_AUDIO_TRACE` | 关 | 音频 DMA 日志 | 4963 |
| `PVC03V_BANK1_LOW_ALIAS` | **关** | `=1` 恢复 `0x40000000..0x7FFFFFFF` → Bank 1 的旧 bring-up 别名。**真机不别名**，仅对照用 | 4834 |

### 4.5 Service 通道

| 变量 | 默认 | 语义 | 行 |
|---|---|---|---|
| `PVC03V_SVC` | 关 | 启用 service 协议桥（需同时给 `-chardev`） | 5322 |
| `PVC03V_SVC_CHARDEV` | `pvc03v-svc` | chardev id | 4696 |
| `PVC03V_SVC_TRACE` | 关 | 打印每帧 opcode/地址 | 4712 |

---

## 5. 测试脚本地图与端口/套接字分配

### 5.1 七套测试

| 脚本 | 覆盖 | guest 启动方式 | GDB | SVC | 端口 | 私有 flash |
|---|---|---|---|---|---|---|
| `luminol_qemu_test.py` | Phase 2 三关：red-zone / 7 例 Cortex-A7 stub 分支 / UI+OSD 回归 | `-device loader` + `PROG_LUM` | **12345** | ✅ `/tmp/s5_lum_c.svc` | 12345 | ❌（不写 eep） |
| `luminol_menu_qemu_test.py` | Phase 4 菜单 + eep_ow LMCF | 同上 | 12369 | ✅ `/tmp/s5_lmn_menu.svc` | 12369 | ✅ `/tmp/p5_menu_verify/flash_full.bin`（条件复制） |
| `luminol_phase5_qemu_test.py` | Phase 5 四功能 + eep + 零壁纸渗透 | 同上 | **12379** | ✅ `/tmp/s5_p5.svc` | 12379 | ✅ `/tmp/p5_verify/flash_full.bin`（条件复制） |
| `luminol_phase6_lut_qemu_test.py` | Phase 6 LUT + 跳过条件 + eep 槽哨兵 | 同上 | **12381** | ✅ `/tmp/p6_lut_verify/svc.sock` | 12381 | ✅ `/tmp/p6_lut_verify/flash_full.bin` |
| `luminol_minimal_repro.py` | 最小复现（P6 hook/bake/restore；P5 Save & Exit 帧） | 同上 | **12397**（P6）/ **12398**（P5） | ✅ `<out>/svc.sock` | 12397/12398 | ✅ 每次无条件 `/tmp` 新副本（readiness 轮询） |
| `s5_qemu_run.py` | 单次定时跑 + 截图 + `--pmem` | 同上（可 `--no-program-loader`） | ❌ | 可选 `--svc` | 无 | ❌ **直接用 `output/qemu/flash_full.bin`** |
| `s5_svc_selftest.py` | `PVC03V_SVC=1` 端到端 + 基线 SHA | 同上 | ❌ | ✅ `/tmp/pvc03v-svc.sock` | 无 | 只读 |
| `run_gdb.sh` | 停在上电处供人工调试 | 同上 | `tcp::1234` | ❌ | **1234** | ❌ |

**端口分配规则（新增测试必须遵守）**：1234=人工调试、12345=Phase 2、12369=Phase 4、12379=Phase 5、12381=Phase 6、12391–12396=临时探针、12397/12398=最小复现（P6/P5）。**不要复用已占端口**：QEMU 不会报"端口被占"，而是后启的那个静默失去 GDB，`gdb_invoke_run_mem` 会连上前一个实例、把调用打到一个**状态完全不对**的 guest 上，症状是随机断言失败【已实测：本会话 scratch 脚本撞 12379 后所有探针结果不可信，改用 12391+ 才恢复】。

QMP 套接字同理：`/tmp/s5_lum_c.qmp`、`/tmp/s5_lmn_menu.qmp`、`/tmp/s5_p5.qmp`、`/tmp/p6_lut_verify/qmp.sock`、`/tmp/s5_<tag>.qmp`。

### 5.3 脚本头部 docstring 有过期内容（不要照抄）

| 脚本 | 行 | 过期内容 | 实际 |
|---|---:|---|---|
| `luminol_qemu_test.py` | 4 | 说加载 `program_v281_luminol.bin` | 实际 `PROG_LUM = output/luminol/program_v20_luminol.bin`（`:36`） |
| `luminol_qemu_test.py` | 5-6 | 说 `body_ver=0x0281` | 实际 `EXPECT_BODY_VER = 0x0200`（`:37`） |
| `luminol_qemu_test.py` | 10 | 说 7 例中有 `mod_rc=0x20261127` 用于 `mod_hello` | 实际 `mod_hello` 也返回 `0x20261127`，但名字断言是 `luminol_hello` |

**判断依据永远是代码里的常量，不是 docstring。** 这三处建议在下次改动时一并修正。

### 5.2 三个测试都依赖的 QEMU 命令模板

```python
cmd = [QEMU, "-M", "pvc03v", "-smp", "4",
       "-kernel", "output/decrypted/loader1.bin",
       "-device", f"loader,file={PROG_LUM},addr=0x86280000",
       "-chardev", f"socket,id=pvc03v-svc,path={svc_sock},server=on,wait=off",
       "-display", "none", "-serial", "file:" + uart, "-monitor", "none",
       "-qmp", f"unix:{qmp_sock},server,nowait",
       "-gdb", f"tcp:127.0.0.1:{gdb_port}"]
```

【代码推导】`luminol_qemu_test.py:265-287`、`luminol_phase5_qemu_test.py:163-177`、`luminol_phase6_lut_qemu_test.py:625-636`。

注意 `-device loader,addr=0x86280000` 用的是**物理**地址（`0x8` 前缀），而测试断言里写的是 VA `0x06280000`。二者指同一块内存。

---

## 6. 已知的框架级缺陷（写新测试时必须绕开）

### 6.1 启动等待靠 `sleep`，不是靠状态

Phase 5：`time.sleep(22.0)`（`luminol_phase5_qemu_test.py:275`）；Phase 2：轮询 `body_ver == 0x0200`（`luminol_qemu_test.py:291-305`）。前者在慢机器上会假失败，后者才是正确做法。

**推荐模板**（Phase 2 式）：

```python
deadline = time.time() + 30.0
while time.time() < deadline:
    if proc.poll() is not None: raise RuntimeError("QEMU exited")
    try:
        with Service(path=svc_sock, connect_timeout=1.0) as svc:
            if struct.unpack("<H", read_bytes(svc, 0x863B0000, 2))[0] == 0x0200: break
    except Exception: pass
    time.sleep(0.4)
else: raise RuntimeError("boot timeout")
time.sleep(3.0)   # 让 RTOS 完成 0x06370000 的早期清零，否则模块加载会被覆写
```

最后那个 `time.sleep(3.0)` 不是偷懒：官方 RTOS 在 boot 完成后仍会清零 `0x06370000..`，模块在这之前加载会被抹掉（`luminol_qemu_test.py:306-307` 注释原文）。

### 6.2 flash 隔离**不是**强制的

| 脚本 | 现状 | 后果 |
|---|---|---|
| `luminol_phase5_qemu_test.py:246-249` | `if not os.path.exists(p5_flash): copyfile(...)` | **第二次跑继承上一次的 eep 状态**，不可复现 |
| `luminol_phase6_lut_qemu_test.py:613-616` | 同上（条件复制） | 同上 |
| `luminol_menu_qemu_test.py:81-86` | 复制到 `/tmp/p5_menu_verify/flash_full.bin`，**同样是条件复制** | 同上 |
| `s5_qemu_run.py:26` | `BASE_ENV["PVC03V_FLASH"] = output/qemu/flash_full.bin` | 任何加 `PVC03V_FLASH_ALLOW_WRITE=1` 的调用都会改基准镜像 |

**正确做法**（playbook §6.4 已给完整代码）：无条件 `copyfile` + 断言路径以 `/tmp/` 开头 + 断言不等于 `output/qemu/flash_full.bin`。

### 6.3 写 8 KiB 就能让相机报系统错误（但没人知道原因）

本会话实测（`scratch/p5_poke_{hi,same,lo}.py`，均在 `/tmp` 私有 flash 上）：

| 操作 | 结果 | 屏幕平均亮度 |
|---|---|---:|
| `0x8F0E0000` 写 8 KiB **零** | **系统错误** | ≈ 5.0 |
| `0x8F0E0000` 写回**相同**内容 | 干净 | ≈ 26.7 |
| `0x8F200000` 写 8 KiB 零（负对照，**仅 1 次**） | **也报错** | ≈ 4.99 |

- 干净 / 出错的**像素判据**：干净 ⇒ 全屏 960×640 平均亮度 ≈ **26.7**、`(480,300)` ≈ `(220,220,220)`（能看到官方菜单）；出错 ⇒ 平均 ≈ **5.0**、只剩对话框 + 电池图标。
- `0x8F0E0000` 是 `feat_mem_diag.c:21` 的 `g_blk_kind`（8,192 个 1 KiB 块的分类图）。写零 = 把"块分类"全改成 `Zero`，MemDiag **不需要被打开**就会坏 → 说明有别的代码在读这块。
- `0x8F200000` 也报错 ⇒ 敏感区比单个 8 KiB 块更宽，或者"写 8 KiB 零"这个动作本身（SVC 16 次往返 × 逐 u16）就会触发。**只有 1 个样本，无法区分这两种解释。**
- 反向证据：`0x8F0C0000`（LUT work）与 `0x8F0D0000`（LUT snap）写满模式后**不报错**（`scratch/alias_probe.py`）。

【待验证】实验 E1：`0x8F200000` 重复 3 次是否稳定报错；实验 E2：改写成**非零**模式（如 `0xA5`）是否仍报错 —— 若"非零也报错"则说明是地址敏感而非内容敏感。

### 6.4 `p5_poke_free.py` 与 `p5_wall_dump.py` 的失败原因（不要重复这两条路）

- `p5_poke_free.py`：用 SVC 把整个 8 MiB 池按 1024 B 扫一遍（**8,192 次往返**）来"找第一个全 `0x55` 的空闲块"。结果 `AssertionError: Official Main Menu did not open` —— 扫描耗时把 boot 时序彻底打乱。**改进方向**：用 QMP `pmemsave` 一次性 dump 8 MiB，再在宿主侧分析（`pmemsave` 是内存直读，不经过 SVC 协议）。
- `p5_wall_dump.py`：在 `assert sum(p_top) > 30 or sum(p_side) > 30`（壁纸可见性断言）处中止。**FB dump 代码写在该断言之后**，所以一张壁纸时刻的 FB 都没抓到。**改进方向**：把 dump 移到断言之前，让失败时也有现场（playbook §6.3 "失败时自动落盘"）。

---

## 7. 从 `notes/QEMU_PHASE5_READONLY.md` 吸收的结论（该文件不入库）

该文件是未跟踪的只读调研记录（**必须保持未提交**）。其中的工程结论已并入 playbook §5，但下列**对象布局表**与**调试流程**此前无处可查，故在此固化。全部为【已实测】，证据为当时 GDB attach + QMP `pmemsave`。

### 7.1 surface object（`r0` @ `0x0729036A`，实测实例 `0x0B352D38`）

| 偏移 | 值 | 语义 |
|---:|---|---|
| `+0x00` | `0x0D755670` | context |
| `+0x04` | `0x0D758200` | **不是画面**：稀疏 UI 纹理/命令数据（§7.4） |
| `+0x08` | `0x03000400` | `768<<16 \| 1024` |
| `+0x0C` | `0x00011000` | 随状态变化，**不是**稳定 front/back 标志 |
| `+0x0E` | u16 | 轮转索引：`f0/f1`=0、`f2`=1 |
| `+0x10` | `0x0DD0A800` | FB **B**（固定） |
| `+0x14` | `0x0DA0A800` | FB **A**（固定） |
| `+0x38` | `0x00000001` | — |
| `+0x3C` | `0x028003C0` | `640<<16 \| 960` |
| `+0x70` | `0x00000001` | — |
| `+0x74` | `0x028003C0` | `640<<16 \| 960` |

`+0x10`/`+0x14` **永不交换**（3 次采样全部固定）。把它们当 front/back 会立刻出错。

### 7.2 page object（`0x0B352DE8`）

| 偏移 | 值 | 语义 |
|---:|---|---|
| `+0x00`,`+0x04` | `1.333333` (float) | — |
| `+0x08`,`+0x0C` | `1.0` | — |
| `+0x18`,`+0x1C` | `960`,`640` | 视口 |
| `+0x20`,`+0x24` | `720`,`480` | — |
| `+0x2C` | `0x0B352D38` | 指回 surface object |
| `+0x30`,`+0x34` | `1024`,`768` | 分配尺寸 |
| `+0x38`,`+0x3C` | `1.333333` | — |
| `+0x58`,`+0x5C` | `960`,`640` | — |
| `+0x70`,`+0x78` | `1` | — |
| `+0x74`,`+0x7C` | `0` 或 `0xFF010101` | **候选**菜单判定：官方菜单 = `0xFF010101`，live view = `0` |

**`0xFF010101` 不唯一**（暗色对话框可能同样成立）→ 只能作为候选 guard，不能作为证明（playbook Q22 / W6）。

### 7.3 `0x0729036A` 的真实调用频率

在已打开的"其他"菜单里按 `down/up/down`：三次按键各命中一次，`lr` 恒为 `0x0728A3BD`（即调用者 `0x0728A3AC` 内的 `+0x11`）。

- **不是逐帧**，是"UI 页面更新时"的 swap 包装。
- 同一轮里 `0x07299282` 与 `0x072994D4`（另外两个 `eglSwapBuffers` 调用点）**从未命中**。
- 【代码推导】`feat_menu_bg.c:22-24` 却对三个点都打了 patch —— 这是**保守覆盖**（成本为零，收益是覆盖其它 present 路径），与"实测只在一点命中"不矛盾。不要因为"另外两点没命中"就删掉它们的 patch。

### 7.4 `0x0D758200` 不是 framebuffer

`surf+0x04` 指向的 3 MiB 区域：大部分为 0，只有稀疏块；按 1024×768 RGBA 解码与截图完全不符。判定为 UI 纹理/命令数据。**壁纸绝对不要写这个地址。**

### 7.5 像素格式（与 `S5_RGBA` 宏一致）

```text
word = (R << 24) | (G << 16) | (B << 8) | A
截图 RGB = (word >> 8) & 0xFFFFFF
小端内存字节序 = A, B, G, R      ← alpha 在最低字节
```

实测锚点：橙色 `(255,179,22)` → `0xFFB316FF`；蓝色 `(0,50,150)` → `0x003296FF`；纯黑 → `0x000000FF`。

> 常见误解："`0xRRGGBBAA` 意味着内存里是 `R,G,B,A`"。**错**。word 是 `0xRRGGBBAA`，但小端存储后内存顺序是 `A,B,G,R`。`ui_gfx.h` 的 `S5_RGBA(r,g,b,a) = (r<<24)|(g<<16)|(b<<8)|a` 是正确的。

### 7.6 "boot 期间不要挂 GDB"的完整配方

```bash
cp output/qemu/flash_full.bin /tmp/p5ro/flash_full.bin          # 私有镜像
env PVC03V_BOOT=loader1 PVC03V_FLASH=/tmp/p5ro/flash_full.bin \
    PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 PVC03V_SKIP_RES_SVC=1 \
    PVC03V_SKIP_PARK=1 PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
    tools_re/qemu-build/qemu-system-arm -M pvc03v -smp 4 \
    -kernel output/decrypted/loader1.bin \
    -device loader,file=output/decrypted/program.bin,addr=0x86280000 \
    -display none -serial file:/tmp/p5ro/serial.log -monitor none \
    -qmp unix:/tmp/p5ro/qmp.sock,server=on,wait=off \
    -S -gdb tcp:127.0.0.1:12375
```

1. QMP `{"execute":"cont"}` 启动（**此时不挂 GDB**）。
2. 用 QMP `input-send-event` 导航到目标界面。
3. QMP `{"execute":"stop"}` 暂停所有 vCPU。
4. 现在才 `target remote 127.0.0.1:12375`，设断点，`continue`。

`-S` + QMP `cont` 的组合让"启动不被断点污染"和"之后仍能设断点"同时成立。

---

## 8. 待验证清单

| 编号 | 问题 | 建议实验 |
|---|---|---|
| H1 | `PVC03V_FLASH_ALLOW_WRITE` 默认关时，`eep_ow commit` 的返回值是什么？ | QEMU 里调 `0x068324CB`，读返回；再开 `ALLOW_WRITE` 对比 |
| H2 | `0x8F200000` 写零报错是否可复现（当前 1 样本） | 重复 3 次；再试写 `0xA5` 模式 |
| H3 | `0x8F0E0000` 报错的真正读者是谁 | 在该区设 GDB 读观察点，走完 boot |
| H4 | Phase 5/6 的条件复制是否已导致过假通过 | 删 `/tmp/p5_verify`、`/tmp/p6_lut_verify` 各重跑一次，对比 |
| H5 | `reserved[4]` 双语义是否曾误导过断言 | grep 全部测试对 `reserved[4]` 的使用 |
| H6 | `-smp 1` 能否让测试更快/更稳 | 用 `-smp 1` 跑 Phase 2 Gate C，看 7 例是否仍全过 |

---

## 9. 相关文件

| 路径 | 内容 |
|---|---|
| [`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md) | 内存所有权、四道门禁、Save & Exit 状态机、陷阱清单 |
| [`PROGRAM_RAM_IMAGE_DELTA.md`](PROGRAM_RAM_IMAGE_DELTA.md) | `program.bin` vs 真机 RAM 的 182 页差异与 stub 洞的边界 |
| [`QEMU.md`](QEMU.md) | 机器模型、DMP GPU、按键矩阵、基线回归 |
| [`LUMINOL_PHASE5_PLAN.md`](LUMINOL_PHASE5_PLAN.md) | Phase 5 实施记录（13/19 锚点、`0x08A6844C`） |
| [`LUMINOL_PHASE6_HANDOFF.md`](LUMINOL_PHASE6_HANDOFF.md) / [`LUMINOL_PHASE6_LUT_PLAN.md`](LUMINOL_PHASE6_LUT_PLAN.md) | Phase 6 交接与计划 |
| `tools/s5svc_qemu.py` | SVC 协议实现（§2.1 的唯一权威源） |
| `tools/luminol_qemu_test.py` | GDB 蹦床（§2.2）、`read_diag()`（§2.3）、`PROG_LUM`（§3.2） |
| `qemu/pvc03v.c` | 58 个 `PVC03V_*` 开关的唯一权威源（§4） |
