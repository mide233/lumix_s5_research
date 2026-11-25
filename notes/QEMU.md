# QEMU `pvc03v` 机器模型 —— 官方固件模拟运行

> 目标：为 Panasonic LUMIX DC-S5（SoC `panasonic,pvc03v`，4×Cortex-A7）
> 建立可重复的 QEMU 机器，运行官方 `program.bin`，作为后续自定义固件
> 测试平台。
>
> 当前状态（2026-11-25）：官方 `program.bin` 已能完成初始化并进入
> RTOS 空闲循环（CPU0/1/2 在 `0x063BE8AA` 的 WFI 循环），私有 UART
> 输出 69 字节；启动链使用少量 bring-up 补丁（见 §4），完整
> loader1→loader2→loader3 无补丁链尚未打通。

---

## 1. 机器模型

源码：`qemu/pvc03v.c`（QEMU 8.2.2，`hw/arm/pvc03v.c`）。

### 1.1 内存与外设地址

| 区域 | 地址 | 说明 |
|---|---|---|
| DDR | `0x80000000`，512 MiB | 主 RAM；`program.bin` 物理加载于 `0x86280000` |
| 低地址 DDR 别名 | `0x00000000`，256 MiB | `machine->ram` 的 alias；固件页表把 VA `0x06280000` 恒等映射到 PA `0x06280000`，靠该别名落到 DDR `0x86280000` |
| 低 RAM | `0x00000000`，1 MiB | 覆盖别名；loader3 低拷贝、异常向量、延时表 |
| SRAM | `0x70000000`，256 KiB | 邮箱 `0x70029CE0`、trampoline `0x70029D00`、启动同步槽 |
| GIC-400 | dist `0x70001000`（0x19000）；CPU IF `0x70002000 + i*0x8000` | `num-irq=544`，GICv2，无安全扩展 |
| NAND 控制器 | `0x70021000`，0x1000 | 寄存器 stub：命令自清零、ready、R/B、capability |
| 系统控制窗 | `0x7C000000`，2 MiB | RAM stub（`0x7C160148` GO 门、`0x7C148000` 握手、异常报告） |
| 外设窗 | `0x7F000000`，2 MiB | RAM stub，后加设备优先 |
| SP804 ×13 | `0x7F020000 + i*0x1000` | 双定时器；仅第 0 个的 IRQ 连到 GIC 24 |
| 自由运行计数器 | `0x7F02F000` | 1 MHz，`qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)/1000` |
| 固件私有 UART ×7 | `0x7F040000 + i*0x1000` | 状态 `+0xC`、数据 `+0x8`、控制 `+0x4` |
| PL011 ×5 | `0x7F050000 + i*0x1000` | IRQ 53/54/262/263/264，115200 |
| GPIO / I2C | `0x7F039000` / `0x7F038000` | unimp |

### 1.2 CPU

- 4× `cortex-a7`，按 `-smp` 动态 realize；GIC/IRQ/GTIMER 连线同步。
- 当前运行使用 `-smp 3`；第 4 核等待 `0x80128000` 邮箱（真实 loader2 填充），
  暂不启动。
- reset 时对每核设置 `CPACR=0x00F00000`、`FPEXC.EN=1`，否则 program 的
  VFP `vpush` 会触发 undefined。
- loader3 直接启动时，reset 预置：
  - 低 RAM `0x6FF8/0x6FFC = 0x7F02EFFC`（延时表指向自由运行计数器）；
  - SRAM `0x70029CF0 = 0x08080808`；
  - SRAM `0x70029CE0 = 0xFFFFFFFF`、`0x70029CE4/E8/EC = 0x00000330`；
  - 低 RAM `0x97F8 + i*4 = 0x7F040000 + i*0x1000`（7 通道 UART 表）。

### 1.3 关键设备行为

**固件私有 UART**（`0x7F040000`）

- loader3 的 `0x80005524` 是**全双工**函数：先发 N 字节，再收 N 字节。
- 状态 `+0xC`：bit0/1 = TX ready，bit2 = RX 有数据，bit3 = 0（不能置位，
  否则 TX 循环卡住）。因此返回 `0x0003 | (rx_fifo_nonempty ? 0x4 : 0)`。
- 写 `+0x8`：字节输出到 `serial_hd(0)`，并向该通道 RX FIFO 压入 **0x00**
  （ACK）。读 `+0x8` 弹出 FIFO。
- 早期实验用“回显 TX 字节”，导致固件把命令回显当非法响应，反复重试，
  UART 涨到 1530 B 且卡在 `0x384`；改成零 ACK 后初始化完成、进入 idle。

**SP804**

- 固件把 `0x7F020020`（timer1）等计数器当自由运行时间基准，只写
  `Control=0x20`（IE），不置 `ENABLE`。
- 标准 SP804 此时停止计数；`hw/timer/arm_timer.c` 打了补丁：`TimerValue`
  在 `!(control & TIMER_CTRL_ENABLE)` 时返回
  `0xFFFFFFFF - qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)/1000`（递减），
  使 `0x6745B5E` 的超时循环能结束。
- 该补丁是 bring-up 辅助，真实硬件可能是“计数器常跑、control 只管中断”
  的定制实现。

**NAND**

- 目前只实现寄存器语义：`+0x04` 写后读回 0、`+0x06=1`、`+0x22=5`、
  `+0x40/0x42=0`、`+0x6C=1`；数据口默认 `0xFF`。
- 足以让 program 的 NAND 轮询通过；尚未实现页数据/ECC/命令序列。

---

## 2. 启动链与镜像

官方固件布局（NAND 2048 B 数据页）：

| 页 | 内容 | 加载地址 |
|---|---|---|
| 0..7 | loader1 ×4 副本 | `0x0` |
| 8..10 | loader2 头 6 KiB | `0x70028000` |
| 11..26 | loader2 本体 | `0x7B100000` |
| 27..46 | image3 | 低 RAM / 引导窗 |
| 256.. | program.bin | `0x86280000`（链接 `0x06280000`） |

当前 QEMU 运行**跳过 loader1/loader2**，直接：

1. `loader3_bringup.bin` 加载到 `0x80000000`，4 核 PC=`0x80000000`；
2. loader3 reset 后 `ldr pc,=0x330`，因此把 `0x330..0x1000` 与
   `0x2084..0x216F` 两段拷贝到低 RAM；
3. loader3 core0-2 走 `0x3B8 → 0x2160 → 0x2084 → ldr pc=0x06280004`；
4. `program_bringup2.bin` 加载到 `0x86280000`，经低地址别名执行。

### 2.1 为什么需要低地址别名

loader3 建的页表把 VA `0..0x10000000` 恒等映射到 PA（descriptor
`0x15C06`），因此 program 的链接地址 `0x06280000` 会访问 PA
`0x06280000`。QEMU 在 `0x0` 放了 256 MiB 的 `machine->ram` alias，
所以 PA `0x06280000` 实际落到 DDR `0x86280000`；`0x08ABxxxx` 同理落到
`0x88ABxxxx`。

### 2.2 低 RAM 预置

直接启 loader3 缺少 loader1/2 填充的表：

- `0x6FF8/0x6FFC`：延时引擎指针表，指向 `0x7F02EFFC`（tick-4），使
  `[ptr+4]` 命中自由运行计数器；
- `0x97F8`：7 通道 UART 基址表；
- `0x70029CE0..EC`：从核入口槽（`0xFFFFFFFF` / `0x330`），避免从核在
  core0 发布前读到 `-1` 进入 WFI。

---

## 3. 当前运行结果

```sh
./qemu/mk_shims.py
./qemu/run.sh /tmp/s5.uart
```

- UART 输出 69 字节（全部是 3 字节命令 `04 xx yy`）：
  ```
  04 68 00 04 4c 40 04 5a ff 04 66 00 04 4a 20 04 58 ff
  04 39 ff 04 38 00 04 41 ff 04 1b ff 04 89 ff 04 21 ff
  04 21 ff 04 20 00 04 41 ff 04 35 ff 04 1b ff 04 1a 00
  04 25 ff 04 27 ff 04 29 ff 04 2b ff 04 1b ff
  ```
- CPU0/1/2 最终停在 `0x063BE8AA` 的 RTOS 空闲循环：
  `bl 0x63C7D76; bl 0x658BA98; dsb; wfi; ...`
- 30 秒长跑 UART 不再增长，三核保持 idle；无异常上报。

这说明 program 已完成基础初始化、创建了 RTOS 任务并进入调度器空闲；
没有传感器/PMIC/显示/USB 模型时，没有更多可执行任务。

---

## 4. Bring-up 补丁（`qemu/mk_shims.py`）

| 镜像 | 文件偏移 | 原始 | 改为 | 原因 |
|---|---|---|---|---|
| loader3 | `0x2D4` | `wfi` | `nop` | 从核在 core0 发布入口槽前到达 WFI，QEMU 不会自动唤醒 |
| loader3 | `0x5DC8` | NAND probe | `movs r0,#0; bx lr` | NAND 仍是寄存器 stub |
| program | `0x1CFABA` | `blx r6` | `nop` | 目标是 loader2 发布的邮箱槽 `0x70029CE0`，当前为 `-1` |
| program | `0x1CFC22` | `blx r6` | `nop` | 同一回调的第二条路径 |
| program | `0x130136` | `cmp r1,#0; bne` | `nop; nop` | 3 核屏障等待 CPU1/2 清槽；本 shim 启动顺序下它们已过该点 |

所有补丁只改运行时镜像的副本，`output/decrypted/` 下的官方二进制不变。

---

## 5. 调试方法

### QMP（推荐；HMP monitor 断开连接会带走 QEMU）

```sh
qemu-system-arm ... -qmp unix:/tmp/qmp.sock,server,nowait -monitor none
```

用 Python 连 `unix:/tmp/qmp.sock`，先 `qmp_capabilities`，再
`human-monitor-command` 执行 `info registers` / `xp`。**保持连接打开**，
查询完再 `quit`；不要在 QEMU 仍运行时直接关 socket。

### gdb

```sh
qemu-system-arm ... -S -gdb tcp::1234
gdb-multiarch -ex 'target remote :1234'
```

### GIC 跟踪

```sh
qemu-system-arm ... -trace enable=gic_*,file=/tmp/gic.log
```

已观察到的固件 GIC 行为：只写 `GICD_ITARGETSR`（全部 0）和
`GICD_SGIR`（SGI 0/15 广播），没有写 `GICD_ISENABLER`；因此当前没有
SPI 中断源，idle 核不会被定时器唤醒。

---

## 6. 已知边界与下一步

### 已解决

- 4×Cortex-A7 + GICv2 + 大 RAM + 低地址别名；
- loader3 直接启动、低拷贝、MMU/页表、FPU；
- program 启动屏障、3 核同步、VFP、NAND 轮询、SP804 时间基准；
- 固件私有 UART 全双工语义（零 ACK 使初始化完成）；
- 官方 program 进入 RTOS idle。

### 待做（按价值排序）

1. **完整 NAND 模型 + loader1→loader2→loader3 全链**：消除 5 个补丁，
   让 loader2 自己填低 RAM/邮箱，是最接近真机的路线。
2. **CPU3/core3**：查清 `0x80128000` 邮箱的真实内容（image3 入口？），
   让第 4 核参与，消除 ABORT。
3. **中断/tick**：若固件后续需要定时器中断，补齐 SP804→GIC 的 IRQ 映射
   和 ISENABLER 行为；目前固件未使能 SPI。
4. **SDHCI/SD 卡**：为侧载/自定义固件测试提供块设备。
5. **传感器/PMIC/显示/USB**：让固件走出 idle，进入 UI/服务模式。
6. 清理 bring-up 补丁，形成“官方镜像零修改”验收。

---

## 7. 相关文件

| 路径 | 内容 |
|---|---|
| `qemu/pvc03v.c` | 机器模型源码 |
| `qemu/patches/` | QEMU 注册与 SP804 补丁 |
| `qemu/build_qemu.sh` | 构建脚本 |
| `qemu/mk_shims.py` | 生成 bring-up 镜像 |
| `qemu/run.sh` | 启动脚本 |
| `qemu/README.md` | 快速上手 |
| `output/qemu/` | 生成的 shim 镜像（gitignore） |
| `tools_re/qemu-8.2.2/` | QEMU 源码（gitignore） |
| `tools_re/qemu-build/` | QEMU 构建目录（gitignore） |
