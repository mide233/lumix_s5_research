# EXP-04B：SDHI MMIO 探针与 QEMU media-event 实验

> 日期：2026-11-29
> 基线：`f592edc` + 本地未提交改动（任务要求不 commit）
> 约束：只读 `official_firmware/`、`output/decrypted/`；未改仓库 `qemu/pvc03v.c`；QEMU 使用 `/tmp` 私有 flash；实验 QEMU 在 `/tmp/exp04_qemu`。
> 证据标签：【已实测】= 本次 QEMU/GDB/字节级观测；【代码推导】= Capstone/字面量/表推导；【推测】= 有间接证据但未闭环。

---

## 0. 结论先行

| 编号 | 结论 | 证据等级 |
|---|---|---|
| C1 | **E1 为负结果**：从 reset 到 `0x067B0064` 错误分发被执行，`0x08AB0EB4+1` 从未被 CPU 写入；事件对象 16 字节全 0，`r2=0x201`，`LR=0x067AFEAB`。 | 【已实测】 |
| C2 | SDHI 控制器基址不是单一 `0x7C304000`：DTB 有 3 个 `panasonic,sdhci` 节点 `0x7C300000/0x7C302000/0x7C304000`（各 `0x2000`，IRQ 55/56、57/58、59/60）；RTOS SD 驱动的单元表 `0x06A17F14` 只引用前两个。 | 【已实测】DTB 字节；【代码推导】表 |
| C3 | 在 `0x067AFEA6`（500 次等待后调用 `0x657A476` 之前）把 `0x08AB0EB5` 置 1，`0x657A476` 返回 1，固件走正常 cleanup 分支；无“请关闭相机”对话框，UI 进入正常“请设置时区”界面。 | 【已实测】 |
| C4 | **纯 SDHI 状态桩不足以解释/修复该超时（强怀疑，未直接证伪）**：失败路径上没有观察到任何 `0x7C300000`/`0x7C302000` MMIO 访问；`+1` 是 media/IPC 事件对象字段，不是 SDHI 寄存器位。事件生产者更可能是未建模的 media DSP / Core-3 Linux，而不是 RTOS 侧 SDHI 寄存器。 | 【代码推导】+【已实测】负结果；结论为【推测】 |
| C5 | 私有 QEMU `PVC03V_MEDIA_EVT_STUB=1` 用 media-event 注入（等待循环 PC 范围内 + 15 s 后周期兜底）可以在 stock `program.bin` 上消除 `0x067B0064` 对话框，UI 进入正常首次开机界面；`+1=1`、`+9=1`（事件已被 `0x657A476` 消费）。 | 【已实测】 |
| C6 | Luminol 现有 guard 仍建议保留为 QEMU fallback；只有在 QEMU media-event stub 成为默认并通过回归后，才考虑把 guard 降级/移除。真机 `drive=0/1` 绝不能走 QEMU 分支。 | 【建议】 |

---

## 1. E1：`0x08AB0EB5` 写观察点

### 1.1 环境与命令

- QEMU：仓库 `tools_re/qemu-build/qemu-system-arm`（未修改）。
- flash：`/tmp/exp04/flash_full.bin`（从 `output/qemu/flash_full.bin` 复制，只读使用）。
- program：stock `output/decrypted/program.bin`，加载到 `0x86280000`，**没有 Luminol guard**。
- 环境：与 `tools/s5_qemu_run.py` 的 `BASE_ENV` 相同（`PVC03V_SKIP_MEDIA_INIT=1`、`PVC03V_SKIP_RES_SVC=1` 等）。
- GDB：
  - `watch *(unsigned char *)0x08AB0EB5`
  - `watch *(unsigned char *)0x88AB0EB5`（高别名，防止代码走 `0x8xxxxxxx` 形式）
  - `break *0x067B0064`（错误分发入口）
  - 从 reset 开始 `continue`；若 watchpoint 先命中则记录写入者；若错误分发先命中则说明整个 boot+timeout 窗口内没有写入。

### 1.2 结果

GDB 日志（`/tmp/exp04/e1b.gdb.log`）：

```text
Thread 1 hit Breakpoint 3, 0x067b0064 in ?? ()
STOPPED pc=0x67b0064
r0             0x0
r1             0x0
r2             0x201
r3             0x10
r4             0x8ab0ed4
r5             0x1f6
r6             0x1
r7             0x1f4
lr             0x67afeab
sp             0x9be2cd8
#0  0x067b0064
#1  0x067afeaa
0x8ab0eb4: 00 00 00 00 00 00 00 00
0x8ab0ebc: 00 00 00 00 00 00 00 00
```

- `r5=0x1F6`（502）说明 500 次循环已经走完；`r7=0x1F4`（500）；`LR=0x067AFEAB` 正是 `bl 0x657A476` 的下一条指令。
- `+1` 和整个 16 字节事件对象均为 0。
- `info breakpoints` 显示两个 hw watchpoint 均未命中（只有 breakpoint 3 命中 1 次）。
- 同一 stock 配置下另一次纯 QEMU 运行在约 4 分钟时截图到“请关闭相机，然后重新打开”对话框（`/tmp/exp04/e1_screen.png`），证明错误路径确实被触发。

### 1.3 结论

【已实测】在 QEMU 现有模型中，`0x08AB0EB4+1` 在 boot 到 media timeout 的整个窗口内没有 CPU 写入者。该负结果排除了“RTOS 侧某个中断/驱动在 QEMU 里写 pending”的假设，也说明继续在 `program.bin` 内找 `strb [base,#1]` 不会解决 QEMU 的问题。

> 备注：GDB watchpoint 只覆盖 CPU 写；如果 `+1` 由 DMA、另一核、media DSP 或未建模设备写入，QEMU 不会触发该 watchpoint。这与“事件生产者不在 RTOS CPU 侧”的判断一致。

#### 1.3.1 正控制：watchpoint 机制本身有效

为排除“QEMU/GDB watchpoint 根本没工作”的假阴性，另跑一次：

- 同一个 `0x08AB0EB5` 写观察点；
- 加 `watch *(unsigned int *)(0x08AB0EB4+0x2C)` 作为正控制（该字段是回调指针，boot 期间必被写）。

结果（`/tmp/exp04/wp_control.log`）：

```text
Thread 1 hit Hardware watchpoint 2: *(unsigned int *)(0x08AB0EB4+0x2C)
Old value = 0
New value = 108756175  (0x067B7CCF)
0x0657a7b0 in ?? ()
STOPPED pc=0x657a7b0
r1 = 0x8AB0EB4
```

- 正控制命中 `0x0657A7B0`（`0x657A78E` 函数内 `str r0,[r1,#0x2C]`），证明 watchpoint 插桩和命中路径有效。
- 同一次运行中 `0x08AB0EB5` 仍未命中。
- 结论强化：E1 的负结果是真实的“没有 CPU 写 +1”，不是 GDB 没插上 watchpoint。

---

## 2. E2：SDHI/SDIO MMIO 表

### 2.1 DTB 证据（字节级，只读）

`output/decrypted/dtb.bin` 中有 3 个 `panasonic,sdhci` 节点：

| DTB 节点 | reg | DTB IRQ cells（GIC SPI，+32 = INTID） | max-frequency | status | 证据 |
|---|---|---:|---:|---|---|
| `sdio@7c300000` | `0x7C300000` + `0x2000` | 55 / 56（INTID 87/88） | 49.5 MHz (`0x2F34F60`) | disabled | 【已实测】`dtc -I dtb -O dts` |
| `sdio@7c302000` | `0x7C302000` + `0x2000` | 57 / 58（INTID 89/90） | 49.5 MHz | disabled | 【已实测】 |
| `sdio@7c304000` | `0x7C304000` + `0x2000` | 59 / 60（INTID 91/92） | 49.5 MHz | **okay** | 【已实测】 |

这说明 `0x7C304000` 不是“错的候选”，而是 Linux DTB 中唯一 enabled 的 SDHCI 实例；但 RTOS `program.bin` 的 SD 驱动表并不使用它（见 2.2）。两者可能是不同 OS/核使用的不同实例，或 DTB 只描述 Linux 侧。

### 2.2 RTOS SD 驱动的单元表

`program.bin` 中 `0x06A17F14`：

```text
06A17F14: 0x7C300000
06A17F18: 0x7C302000
06A17F1C: "Sddr_UHS2GetGenericCapabilities ..." 等日志/表数据
```

- 引用者：`0x063C2B7C`、`0x064A00A4`、`0x064A9398` 等字面量池/表项；实际代码通过 `0x06A17F14` 取 `unit-1` 下标，得到 `0x7C300000` 或 `0x7C302000`。
- 代码证据：
  - `0x064A9C00`：`base = table[unit-1]`，读 `[base+0x70]`。
  - `0x064A9C18`：读 `[base+0x30]`。
  - `0x064A9C86`：读 `[base+0x78]`。
  - `0x064A9C9E`：读 `[base+0x20]`。
  - `0x064A9CB4`：写 `[base+0x78/+0x7C]`。
  - `0x064A9DB8`：读 `[base+0xC0]`。
  - `0x064A9E3E`：写 `[base+0xC0]`（`card_info+0x34C==1` 时改写 `[base+0x540]`）。
  - `0x064A8F8C`：读/写 `[base+0x90/+0x94]` bit8（unit busy）。
- 该驱动文件重建见 `src/storage/sdd.c` 与 `src/storage/README.md`；本次用反汇编复核了其中关键表/常量。

### 2.3 地址 → 宽度 → 可能寄存器

> 宽度来自实际指令（`ldr`/`str`=32-bit，`ldrd`/`strd`=2×32-bit，`ldrh`/`strh` 另行标注）。未直接观测到的项标“未执行”。

| 地址 | 宽度 | 可能寄存器/用途 | 证据等级 |
|---|---|---|---|
| `0x7C300000` / `0x7C302000` | 窗口 `0x2000` | RTOS SDHI unit 0/1 基址 | A【代码推导】表 `0x06A17F14` + `0x064A9Cxx` |
| `0x7C304000` | 窗口 `0x2000` | DTB 中 enabled 的 `panasonic,sdhci` 实例 | A【已实测】DTB |
| `+0x20/+0x24` | 64-bit（`ldrd`） | 状态/控制；`+0x20` bit8 被 `ubfx #8,#1` 读取 | A【代码推导】`0x064AA0A8`、`0x064A9C9E` |
| `+0x30` | 32-bit | 状态/ID；`+0x30+8*i` 表被逐项读取 | A【代码推导】`0x064A9C18`、`0x064A9E00` |
| `+0x70/+0x74` | 64-bit（`strd`/`ldrd`） | mask/set 或控制对；bit3 被读取 | A【代码推导】`0x064A9CCE`、`0x064A9D84` |
| `+0x78/+0x7C` | 64-bit（`ldrd`/`strd`） | 控制/掩码对；bit7 被读取；写 `0xFFFF7F80/0xFFFFFFFF` | A【代码推导】`0x064A9CB4`、`0x064A9C86` |
| `+0x80/+0x84` | 64-bit（`ldrd`/`strd`） | 中断/事件使能低半部；OR `0x18`、`0x31D`、`0x1`、`0x4` | A【代码推导】`0x064A9E92`、`0x064A9F3E`、`0x064AA020` |
| `+0x88/+0x8C` | 64-bit（`ldrd`/`strd`） | 中断/事件使能高半部；OR `0x837F`、`0x48` | A【代码推导】`0x064A9E92`、`0x064A9FEC` |
| `+0x90/+0x94` | 64-bit（`ldrd`/`strd`） | unit busy/状态；bit8 置/清 | A【代码推导】`0x064A8F8C` |
| `+0xC0` | 32-bit | 命令/数据窗口（读/写） | A【代码推导】`0x064A9DB8`、`0x064A9E3E` |
| `+0x3F0/+0x3F4` | 64-bit（`ldrd`/`strd`） | 复位/控制对；OR `0x3` | A【代码推导】`0x064A9E92`、`0x064A9F82` |
| `+0x540` | 32-bit | `card_info+0x34C==1` 时的替代窗口 | A【代码推导】`0x064A9E3E` |
| `0x7C300800` / `0x7C302800` | 未直接观测 | 每 unit 的 DMA 基址（日志表 `Sddr_StartDma`） | B【代码推导】表 `0x06A180CC` |
| `0x7C30AB00` / `0x7C30AB20` | 未直接观测 | DMA info/mask（同上日志表） | B【代码推导】 |
| `0x7C30AB04` / `0x7C30AB08` | 32-bit | SDHI 全局配置；`ensure_open` 写 `0x00130F00` | A【代码推导】`0x063CA33A`–`0x063CA34A` |
| `0x7C30AB84` | 32-bit | 全局配置；写 `0x0380081E` | A【代码推导】`0x063CA344`–`0x063CA34A` |
| `0x7C30A000 +0x220/+0x224/+0x260/+0x280/+0x284` | 32-bit | 4 通道 PHY/公共块；`0x065B8608` 起按通道写 | B【代码推导】`0x065B8608`–`0x065B868A` |
| `0x7C30A600/+0x608/+0x60C/+0x610` | 未直接观测 | PHY 保存/恢复表项 | C【代码推导】字面量池 `0x064A9D50`–`0x064A9D64` |
| `0x7C30AB80/+0xAB94/+0xABAC` | 未直接观测 | PHY/全局保存表项 | C【代码推导】同上 |
| `0x7F08001C` | 32-bit | 中断控制器使能；写 `0x10000000` 开、`0x10000001` 关 | A【代码推导】`0x063CA398`、`0x063CA3DE` |

### 2.4 静态搜索的负结果

- `program.bin` 中没有 `0x7C304000` 字面量；`0x7C304000` 只在 DTB 中出现（以及旧笔记的假设）。
- 没有标准 SDHCI 的 `+0x24/+0x28/+0x2C` 连续访问模式；该控制器是 Panasonic 私有 SDHI，不是 QEMU `TYPE_SYSBUS_SDHCI`。
- `0x08AB0EB4` 只有 3 个字面量池引用（`0x0657A7DC/0x0657AC2C/0x0657AD64`），对应函数只清 `+1`，没有置位者。
- `0x067AFE58` 不是通过直接 `bl` 调用的；`0x0657A7E0` 处有 `0x067AFE59` 函数指针，说明它是 media 事件对象/回调表注册的 handler，而不是普通调用链函数。
- 补跑 `PVC03V_SKIP_MEDIA_INIT=0`（即不跳过两个 media-init 调用）54 s：UI 已到“请设置时区”，`0x7C300000..0x7C304000` 和 `0x7C30A000..0x7C30B000` 仍然全 0（只有 `0x7C30A618=0xF`、`0x7C30AC94=0x11000`）。说明这两个被跳过的调用不是 SDHI 初始化，至少在该时间窗前 SDHI 未被访问。【已实测】

---

## 3. E3：私有 QEMU media-event stub

### 3.1 先做 GDB 等价实验（不重建 QEMU）

目的：先确认“只要在检查点提供 pending=1，就足以跳过 0x201 错误”，再决定是否值得建 QEMU 模型。

- 运行 stock `program.bin`（无 Luminol guard）。
- GDB：`break *0x067AFEA6`（500 次循环结束、`bl 0x657A476` 之前）。
- 命中后执行 `set *(unsigned char *)0x08AB0EB5 = 1`，删除断点，继续。
- 结果：
  - 断点在约 2:29 wall time 命中；`LR=0x663A337`。
  - 置位后事件对象开头为 `00 01 00 00 ...`。
  - 约 35 s 后截图：**没有**“请关闭相机”对话框，显示正常首次开机“请设置时区”界面（`/tmp/exp04/e3_inject.png`）。
- 结论【已实测】：在该检查点，`0x657A476` 的返回值足以改变分叉；在正确时点提供事件即可走 `0x067B0044` cleanup，且 UI 继续正常运行。

### 3.2 私有 QEMU 补丁

位置：`/tmp/exp04_qemu/qemu-8.2.2/hw/arm/pvc03v.c`（仓库 `qemu/pvc03v.c` 未改）。

新增内容：

1. `PVC03VState` 增加 `QEMUTimer *media_evt_timer;`。
2. 新增 `pvc03v_media_evt_stub()`：
   - 每 5 ms 检查 4 个 vCPU 的 `regs[15]`；
   - 若 PC 落在 `0x067AFE9E..0x067AFEB1`（500 次等待循环体），向 `0x08AB0EB5` 写 1；
   - 虚拟时间超过 15 s 后，即使 PC 采样没命中，也每 5 ms 无条件写 1（兜底）；
   - 重新 arm 自己。
3. `pvc03v_init()` 中仅当 `PVC03V_MEDIA_EVT_STUB=1` 时创建该 timer（默认关闭）。

核心代码（私有副本，非仓库）：

```c
static void pvc03v_media_evt_stub(void *opaque)
{
    PVC03VState *s = opaque;
    uint8_t one = 1;
    bool in_wait = false;
    int i;

    for (i = 0; i < PVC03V_NUM_CPUS; i++) {
        uint32_t pc = s->cpus[i].env.regs[15];
        if (pc >= 0x067AFE9E && pc < 0x067AFEB2) {
            in_wait = true;
            break;
        }
    }
    if (in_wait || qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) > 15000) {
        address_space_write(&address_space_memory, 0x08AB0EB5,
                            MEMTXATTRS_UNSPECIFIED, &one, 1);
    }
    timer_mod(s->media_evt_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 5);
}
```

```c
/* pvc03v_init()，默认关闭 */
if (getenv("PVC03V_MEDIA_EVT_STUB") != NULL &&
    strcmp(getenv("PVC03V_MEDIA_EVT_STUB"), "0") != 0) {
    s->media_evt_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                      pvc03v_media_evt_stub, s);
    timer_mod(s->media_evt_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1000);
}
```

设计说明：这不是 SDHI 寄存器模型，而是“缺失的 media/IPC 事件源”的替身；它只验证“提供事件能否替代 guard”，不声称已经理解真实生产者。PC 采样在 `-smp 4` TCG 下会漏掉很短的循环体，所以最终版本加了 15 s 周期兜底；`+9=1` 证明 `0x657A476` 确实消费了该事件，而不是被别处清掉。

构建：

```sh
mkdir -p /tmp/exp04_qemu/build
cd /tmp/exp04_qemu/build
../qemu-8.2.2/configure --target-list=arm-softmmu \
  --disable-werror --disable-docs --disable-gtk --disable-sdl \
  --enable-vnc --disable-opengl --disable-spice \
  --disable-guest-agent --disable-tools --disable-tcg-interpreter
ninja qemu-system-arm
```

### 3.3 私有 QEMU 运行结果

命令（stock program，私有 flash，私有 QEMU）：

```sh
env PVC03V_BOOT=loader1 \
    PVC03V_FLASH=/tmp/exp04/flash_full.bin \
    PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 \
    PVC03V_SKIP_RES_SVC=1 PVC03V_SKIP_PARK=1 \
    PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
    PVC03V_MEDIA_EVT_STUB=1 \
    /tmp/exp04_qemu/build/qemu-system-arm -M pvc03v -smp 4 \
    -kernel output/decrypted/loader1.bin \
    -device loader,file=output/decrypted/program.bin,addr=0x86280000 \
    -display none -serial file:/tmp/exp04/e3q.uart -monitor none \
    -qmp unix:/tmp/exp04/e3q.qmp,server,nowait
```

运行记录（按时间顺序）：

| 运行 | stub 行为 | 结果 | 证据 |
|---|---|---|---|
| E3-Q1 | 仅 PC 范围 `0x067AFE9E..0x067AFEB1`，5 ms 采样 | **失败**：仍弹“请关闭相机”对话框；事件对象全 0 | `/tmp/exp04/e3q.png`、`/tmp/exp04/e3q_evt.bin` |
| E3-Q2 | PC 范围 + 60 s 后每 5 ms 无条件写（带周期日志） | **成功**：正常“请设置时区”界面；`+1=1`、`+9=1` | `/tmp/exp04/e3q3.png`、`/tmp/exp04/e3q3_evt.bin` |
| E3-Q3 | PC 范围 + **15 s** 后每 5 ms 无条件写 | **成功**：正常“请设置时区”界面；`+1=1`、`+9=1` | `/tmp/exp04/e3q4.png`、`/tmp/exp04/e3q4_evt.bin` |
| E3-C1 | `PVC03V_MEDIA_EVT_STUB=0`（同一私有二进制） | **失败（对照）**：2:38 时仍弹“请关闭相机”对话框；事件对象全 0 | `/tmp/exp04/e3ctl.png`、`/tmp/exp04/e3ctl_evt.bin` |

关键观察：

- E3-Q1 的失败说明 5 ms PC 采样不可靠：日志显示采样到的 PC 多数在 `0x063BE8AA`/`0x067092D8` 等 idle 路径，从未落在很短的等待循环体上。
- E3-Q2/Q3 的 `+9=1` 证明事件不是“写了但没被读”：`0x657A476` 走了 `[+1]!=0 -> [+9]=1; [+1]=0; return 1` 的正常消费路径。
- 15 s 兜底比 60 s 更稳：不同主机负载下 500 次循环的起止时间会漂移，兜底越早越不容易晚于实际检查点；15 s 版本在本次所有成功跑中都保持了事件可见。
- 这不是“SDHI 状态桩”：它没有读 `0x7C300000/0x7C302000/0x7C304000` 的任何寄存器，只是补上了 media 事件对象的 pending 字节。
- 同一私有二进制、仅把 `PVC03V_MEDIA_EVT_STUB` 置 0 的对照跑（E3-C1）仍然弹错误对话框，证明差异来自 stub，而不是私有 QEMU 的其它改动。

### 3.4 纯 SDHI 桩为什么没有继续做

- QEMU 当前把 `0x7C000000..0x7C400000` 整体作为 sysctl RAM（`qemu/pvc03v.c` 的 `PVC03V_SYSCTL_BASE/SIZE`）；SDHI 地址落在其中，所以无模型时读写只是 RAM。要建模必须在 `0x7C300000/0x7C302000/0x7C304000` 覆盖子区域，而不是只加一个独立设备。
- E1 负结果 + SDHI 访问 dump：失败 boot 中 `0x7C300000..0x7C304000` 全为 0；补跑 `SKIP_MEDIA_INIT=0` 54 s 也全 0。至少在该窗口内，RTOS 侧 SDHI 驱动没有在失败路径上被调用。
- `+1` 是 media 事件对象的 pending 字节，不是 SDHI 的任何一个已定位寄存器位；即使把 `0x7C304000` 的 PRESENT_STATE 伪造成“卡已插入”，也需要 Core-3 Linux/media 栈真正运行并把事件写到 `0x08AB0EB5`，否则 `0x657A476` 仍然返回 0。【推测】
- 因此本次把“SDHCI 状态桩”降级为“media-event stub”；这是 E1/E2 证据指向的结论：**缺的是媒体事件生产者，不是 SDHI 寄存器读值**。

---

## 4. Luminol guard 能否移除？

现状（`luminol/mod/mod_luminol_menu.c`，`qemu_media_timeout_workaround()`）：

```c
if (ctx->drive == 0xFF && *(volatile uint32_t *)0x8F300080u == 0x554D4551u) {
    if (*(volatile uint16_t *)0x067B0064u == 0x6821u &&
        *(volatile uint16_t *)(0x067B0064u + 2u) == 0x2008u) {
        ctx->patch_u16(0x067B0064u, 0xF7FFu);
        ctx->patch_u16(0x067B0064u + 2u, 0xBFEEu); /* b 0x067B0044 */
    }
}
```

建议：

1. **短期**：保留现有双门控 guard。它只在 QEMU（`drive==0xFF` + staging magic）生效，真机 `drive=0/1` 不受影响；在没有默认 media-event stub 的 QEMU 构建里，它仍是唯一已知可靠的规避。
2. **中期**：把 `PVC03V_MEDIA_EVT_STUB=1` 作为 QEMU 测试的默认/推荐开关，并在 CI 中加一条“stock program + stub 不弹 0x067B0064”的回归；确认后再考虑让 Luminol 在 QEMU 下不再打 `0x067B0064` 补丁。
3. **不要**把 `0x067B0064` 的重定向做成无条件/仅 drive 判断；真机上这会掩盖真实 media 错误。真机路径必须保持原厂错误分发。
4. 如果未来 QEMU 真正建模了 Core-3 Linux + SDHI（`0x7C304000`）并能自然产生 `0x08AB0EB5`，可以把 guard 降级为“仅旧 QEMU/无 Linux 模型时的兼容开关”。

---

## 5. 对真机的风险

- 本实验没有改真机镜像，也没有改仓库 QEMU；私有 QEMU 的 event stub 只在 `PVC03V_MEDIA_EVT_STUB=1` 时启用。
- SDHI 寄存器表是**部分**的：`+0x80/+0x88/+0x3F0` 等 64-bit 对的语义仍是“中断/控制”候选，不能据此在真机上写寄存器。
- `0x7C30AB08=0x00130F00`、`0x7C30AB84=0x0380081E` 是官方 `ensure_open` 实际写入值【代码推导】，但未在真机上逐寄存器验证；不要把它们当作可安全重放的初始化序列。
- 真机 `0x067B0064` 是真实 media 错误出口；任何屏蔽都可能延迟真实故障上报。

---

## 6. 仍未知 / 下一步

| 编号 | 未知 | 建议实验 | 判据 |
|---|---|---|---|
| U1 | `0x08AB0EB5` 的真实写入者 | 在真机或完整 Core-3/media DSP 模型中，对 `0x08AB0EB5` 设写观察点；同时抓 IPC/中断 | 命中 PC/LR + 调用链能追到 media 事件 post |
| U2 | `0x7C300000/0x7C302000` 是否在非 skip-media boot 中被访问 | 已做 54 s 短跑：窗口全 0；需更长跑 + MMIO trace 确认后续 media 操作是否访问 | 出现 `+0x20/+0x30/+0xC0` 访问序列 |
| U3 | `0x7C304000`（DTB enabled）由谁使用 | 检查 Core-3 Linux 启动/驱动；或在 DTB 中禁用后对比 | Linux 侧 SD 驱动是否绑定；RTOS 事件是否变化 |
| U4 | 纯 SDHI 状态桩能否让 `0x67B770A` 返回 1 | 在私有 QEMU 给 `0x7C300000` 加可切换 status，跑 stock program | 若仍无 `+1` 写入，则确认需要 media IPC 模型 |
| U5 | media-event stub 的长期副作用 | 用 stub 跑完整 UI/菜单/回放回归 | 无崩溃、无假事件、截图/日志与基线一致 |

---

## 7. 运行记录与产物

| 产物 | 路径 | 说明 |
|---|---|---|
| E1 GDB 日志 | `/tmp/exp04/e1b.gdb.log` | watchpoint + 0x067B0064 断点；负结果 |
| E1 正控制日志 | `/tmp/exp04/wp_control.log` | `+0x2C` 回调指针 watchpoint 命中；证明机制有效 |
| E1 错误截图 | `/tmp/exp04/e1_screen.png` | stock program，无 stub，错误对话框 |
| E3 GDB 注入截图 | `/tmp/exp04/e3_inject.png` | 在 0x067AFEA6 置 pending 后的正常 UI |
| E1/E3 QEMU 日志 | `/tmp/exp04/e1.qemu.log`、`/tmp/exp04/e3_inject.qemu.log` | stderr |
| 私有 QEMU 源码 | `/tmp/exp04_qemu/qemu-8.2.2/` | 仅私有副本；仓库 `qemu/pvc03v.c` 未改 |
| 私有 QEMU 构建日志 | `/tmp/exp04_qemu/build.log`、`configure.log` | 构建记录 |
| 私有补丁 | `/tmp/exp04_qemu/EXP04B_media_evt_stub.patch` | 对 `qemu/pvc03v.c` 的 diff（仅用于复现实验） |
| 私有 QEMU 二进制 | `/tmp/exp04_qemu/build/qemu-system-arm` | 若构建成功 |
| SDHI dump | `/tmp/exp04/sdhi_units.bin`、`/tmp/exp04/sdhi_glob.bin` | 失败 boot 中 SDHI 窗口全 0 |

---

## 8. 附：本次新增/修改的文件

- 新增：`notes/EXP04B_SDHCI_PROBE.md`（本文件）。
- 未修改：`qemu/pvc03v.c`、`official_firmware/`、`output/decrypted/`、`tools/` 基础设施。
- 私有实验：`/tmp/exp04_qemu/`、`/tmp/exp04/`。
