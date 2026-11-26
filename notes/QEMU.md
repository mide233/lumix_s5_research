# QEMU `pvc03v` 机器模型 —— 官方固件模拟运行

> 目标：为 Panasonic LUMIX DC-S5（SoC `panasonic,pvc03v`，4×Cortex-A7）
> 建立可重复的 QEMU 机器，运行官方 `program.bin`，作为后续自定义固件
> 测试平台。
>
> 当前状态（2026-11-26）：官方 `loader1→loader2→image3→program` 全链与真实资源分区
> 全量 567 个逻辑块（`L=0..566`，132 MiB NAND 窗口）已在 QEMU `pvc03v` 上跑通；
> 五段 `postboot1..5`（含 C++ `.init_array` 与 UI 入口 `0x68ad8dc → 0x786115c`）及
> `dram_sleep`（`L=108`）全部从 NAND 装载初始化，无需任何 GDB 内存补丁；
> SP804 INTID 36 系统节拍中断正常递增，CPU0/1/2 全部正常调度并在空闲时回到
> `0x063BE8AA`（0 饥饿就绪线程、0 CPU 异常，20 秒私有 UART 稳定增长至 3224 字节）。
> 当前 UI 已完整初始化（约 259 个 RTOS 线程，其中 49 个运行在运行时加载的
> `0x077xxxxx` UI 代码段），`AVIO_ChangeVFmt` 已完成；DMP SMAPH-H GPU 执行器
> 已让正常官方 UI 与参考截图逐像素一致，硬件 ADC/GPIO 按键矩阵也已接入
> （见第 7.2 节）。当前开放项是“请设置时区”弹窗的 ENTER 前进与后续菜单导航。

---

## 1. 机器模型

源码：`qemu/pvc03v.c`（QEMU 8.2.2，`hw/arm/pvc03v.c`）。

### 1.1 内存与外设地址

| 区域 | 地址 | 说明 |
|---|---|---|
| DDR | `0x80000000`，512 MiB | 主 RAM；`program.bin` 物理加载于 `0x86280000` |
| 低地址 DDR 别名 | `0x00000000`，256 MiB | `machine->ram` 的 alias；固件页表把 VA `0x06280000` 恒等映射到 PA `0x06280000`，靠该别名落到 DDR `0x86280000` |
| 低 RAM | `0x00000000`，1 MiB | 覆盖别名；loader3 低拷贝、异常向量、延时表 |
| SRAM | `0x70000000`，4 MiB | 邮箱 `0x70029CE0`、引导窗 `0x70028000`、RTOS 消息环 `0x70100Axx` |
| GIC-400 | dist `0x70001000` + 每核别名 `+i*0x8000`；CPU IF `0x70002000 + i*0x8000` | `num-irq=544`，GICv2，独立每核 GICC 窗口代理 |
| NAND 控制器与后端 | 寄存器 `0x70021000`；DMA IPC `0x7F000D00`；后端 `0x30000000`（132 MiB，65536×2112 B） | 完整 4-quarter FIFO、`+0x40` bit4 冲刷、奇偶物理块与 BCH 尾字节过滤 |
| Media DSP 窗口 | `0x7B000000`，1 MiB | 协处理器微码区；DSP#0（`0x7B004000`）与 DSP#1（`0x7B044200`）启动握手模型 |
| 系统控制窗 | `0x7C000000`，4 MiB | 含 `0x7C160000..0x7C16013F` 电源/通道状态模型（bits `4..7` 镜像至状态 bits `0..3`）与模式上下文区 |
| 外设窗 | `0x7F000000`，2 MiB | RAM 底座，具体外设 overlap 优先（含 `0x7F081000` 电源拨杆 GPIO） |
| SP804 ×13 | `0x7F020000 + i*0x1000` | 双定时器；INTID `36 + i` 经边沿脉冲整形器接入 GIC（INTID 36 为 RTOS 系统 tick） |
| 自由运行计数器 | `0x7F02F000` | 1 MHz，`qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL)/1000` |
| 固件私有 UART ×7 | `0x7F040000 + i*0x1000` | 状态 `+0xC`、数据 `+0x8`、控制 `+0x4` |
| PL011 ×5 | `0x7F050000 + i*0x1000` | IRQ 53/54/262/263/264，115200 |
| GPIO | `0x7F039000` | unimp |
| 系统控制器 | `0x7F038000`，4 KiB | 读写存储模型：`+0x78`→0xf、`+0x7c`→3（Linux `pvc_init_early` 版本/配置）、`+0x32c`→bit9 恒 1（PLL ready）；boot 阶段 loader1 写入 `0xffffffff` 于 `+0x000..0x0ec`、0 于 `+0x2a0/+0x2b0`（GDB 实测）；`PVC03V_SYSCON_TRACE=1` 可跟踪 |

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

## 3. 当前运行结果（全链，2026-11-25 实测）

```sh
python3 qemu/mk_flash_full.py
timeout 30 qemu/run_full.sh /tmp/s5-full.uart
```

- 官方 **loader1 → loader2 → image3 → program** 全链已在 `pvc03v` 上跑通。
- CPU0/1/2 完成 program 初始化，进入 `0x063BE8AA` 的 RTOS idle WFI 循环。
- CPU3 停在 loader3 的 core3 邮箱等待循环 `0x384`（等待 `0x80128000`，
  预留给 Linux/第 4 核），本阶段不启动。
- 私有 UART 稳定输出 **129 字节** 的 `04 xx yy` 命令序列（loader 命令 +
  program 初始化），无 ASCII 控制台。
- 30 秒长跑：UART 不增长、无 UDEF / Data Abort / Prefetch Abort，
  NAND 最后读取 image3 的 page 45..50。
- `program.bin` 由 QEMU 预载到物理 `0x86280000`（见 §4）；image3 目前
  不负责从 NAND 读取 program，这是与真机 boot 的已知差异。

> 2026-11-26 更新：per-core GIC distributor 别名 + 两段式资源助手 stub +
> 媒体状态窗口 stub 后，全链（`PVC03V_RTOS_TICKLE=0`）UART 达 **207 字节**，
> 资源 stage 处理器运行到 phase-3 的 32 通道轮询循环；无 UDEF/Data Abort，
> uiTSK001 保持 READY。tick-init/tickdesc 仍未到达（见 §7）。

## 4. Bring-up 补丁

### 4.1 全链 flash 补丁（`qemu/mk_flash_full.py`）

补丁只写入生成的 `output/qemu/flash_full.bin`，官方解密镜像不改：

| 物理偏移 | 原内容 | 改为 | 作用 |
|---|---|---|---|
| `0x005C20` | `0a000003`（loader2 ARM `beq`） | `e1a00000`（`nop`） | 强制读取 image3，而不是跳过 |
| `0x006CA0` | `fee7`（loader2 Thumb `b .`） | `00bf`（`nop`） | 跳过平台探测失败死循环 |
| `0x013F6C` | image3 NAND probe 入口 | `00 20 70 47`（`movs r0,#0; bx lr`） | 让 image3 NAND 初始化直接成功 |

全链还通过 `-device loader,file=output/decrypted/program.bin,addr=0x86280000`
把 program 预载到物理 DDR；否则 image3 尾桩跳到 `0x06280004` 后会在零填充
RAM 中滑行。

### 4.2 旧 loader3 直启补丁（`qemu/mk_shims.py`，保留作对照）

| 镜像 | 偏移 | 改动 |
|---|---|---|
| loader3 | `0x2D4` | `wfi` → `nop` |
| loader3 | `0x5DC8` | NAND probe → `movs r0,#0; bx lr` |
| program | `0x1CFABA` / `0x1CFC22` | `blx r6` → `nop` |
| program | `0x130136` | `cmp/bne` → 两个 `nop` |

## 5. OSD 显示与按键输入

### 5.1 OSD 扫描输出

- OSD 平面 A/B：物理 `0x8DC00000` / `0x8DF00000`，宽 1024，行 stride
  `4096`，每像素 32-bit，内存字节序 `[A, B, G, R]`；可见高度 720。
- 机器模型把平面 A 扫描到 QEMU console（1024×720，10 Hz 刷新）。
  `-display none` 下也可以用 QMP `screendump`；启用 VNC 后可直接看窗口。
- 透明像素（A=0）用深色棋盘背景显示，便于区分“未绘制”和“黑色”。

```sh
./qemu/run_demo.sh                    # 自检 demo + VNC 127.0.0.1:5901
./qemu/screen.py /tmp/demo.png        # 截图（QMP screendump -> PNG）
./qemu/keys.py right --hold 600       # 注入按键
```

`run_demo.sh` 加载 `qemu/demo/keydemo.c` 到 `0x88000000` 并直接启动，
不跑相机固件；画面有彩条、可移动方块、按键状态灯。它是显示/按键通路
自检，不是相机 UI。截图见 `qemu/demo/screenshot.png`。

### 5.2 虚拟按键控制器

`0x7F03F000`，32-bit 寄存器：

| 偏移 | 访问 | 含义 |
|---|---|---|
| `+0x00` | RO | 当前按下位图 |
| `+0x04` | W1C | 按下事件锁存 |
| `+0x08` | RW | 中断使能掩码 |
| `+0x0c` | RO/W1C | 中断状态 |

位定义沿用固件 keyevent 码：`UP=0x8`、`DOWN=0x1`、`LEFT=0x2`、
`RIGHT=0x10`、`CENTER=0x20`、`PLAY=0x40`、`DISPLAY=0x80`、
`SHUTTER_HALF=0x200`、`MOVIE=0x400`、`SHUTTER_FULL=0x800`、
`AF_AE_LOCK=0x2000`、`Q_MENU=0x4000`。使能后事件会拉高 GIC line 100。

QEMU 键盘（VNC 或 QMP `input-send-event`）由 `ui/input.h` 的 handler
映射到该控制器；`qemu/keys.py` 是命令行封装。

### 5.3 官方固件 UI 现状

- 全链到 RTOS idle 时 OSD A/B 均为全 0，固件没有画任何东西。
- program 里有完整的 `avio_lcd_*` / EVF / backlight 栈，但 AVIO/IPU
  显示通路和 RTOS tick 尚未建模，UI 任务没有运行到写 OSD 的阶段。
- 显示扫描和按键控制器已就绪；等 AVIO/IPU/tick 补齐后，固件写入
  `0x8DC00000` 即可直接显示，按键也可由同一控制器注入。

## 6. 调试方法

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

## 7. 已知边界与下一步

已解决：

- 完整 NAND FIFO 模型（2112 B 物理页、四块 512 B 数据 + 元数据、命令流水、
  probe 与大批量读），loader1/loader2 可正确读出 loader2 头、本体与 image3。
- **RTOS NAND 驱动适配（bring-up 模型，已 GDB 逐字节验证）**：
  - 数据口 `+0x1c/0x1d` 同时服务 boot 与 RTOS 驱动（520 B = 512 数据 + 8 用户 spare）；
  - ID 锁存 shim：`0x8006` 触发后 `[+8]` 返回 `0xd398`（Toshiba 0x98 / device 0xD3，
    `PVC03V_NAND_ID` 可覆盖）——真机 ID 未记录，属标记的 bring-up 伪造；
  - ECC 尾屏蔽：块 1..3 的第 8 个 spare 字节强制 0xff（真机控制器不在 520 B 数据流中
    透出 BCH 校验尾；固件 fn2 页校验 `0x6403bca` 要求 `buffer[chunk+519]==0xff`）；
  - 越界 0xff：flash 偏移 ≥ 实际加载镜像长度时按擦除态返回 0xff（`nand_flash_len`）；
  - `[+6]` = 存储值|1（RTOS 扫描在 `0x6404dca` 预置 bit4、`0x6404f20` 读回作
    quarter 有效标志——原硬编码 1 会吞掉该位，导致扫描判全部无效、偏移表永不填充）；
  - 消费者类型化的 0x700 剪枝（顺序页推送且环内只剩 advance 时丢弃尾部；
    boot 的批量预推不受影响）；
  - **资源拷贝 DMA 模型**：stage 拷贝的每扇区路径（`0x6405b6a`，region flag==1）
    从不经过端口读数据——固件把目标地址写入控制器 DMA 影子寄存器
    （`0x640c2ea`，P=`[0x06F165EC]`），控制器自行 DMA；随后端口定位在页的
    8 字节用户 spare（`0x6405b12..26` 读取）。当 guest 的每扇区目标
    （状态结构 +8，固定 guest 地址 `0x88CDEC2C`）落在 `0x07000000..0x08000000`
    窗口内时，stub 直接完成该 DMA 并启用 8 字节 spare 窗口。
- **官方固件 RTOS 侧 NAND 探针全通过**（ID/几何/备区链/全盘坏块扫描，
  mirror `bit6`=DEVICE READY、err=0）。
- **资源装载五段全通过（2026-11-25，GDB/QMP 验证）**：固件 worker 254
  （`uiTSK254`，执行器 `0x6549440`）从媒体窗 `0x40000000+X` 分五段
  （stage 表 `0x06F52BB0`，共 13.4 MB）拷贝资源 blob 到
  `0x07267000+X` 并校验 `*(u32*)dest == "LOAD"`——五段全部通过，
  group 125 置满 `0x7fffffff`，uiTSK001 的五掩码等待
  （`0x653eff6`，位集 {0x2,0x10,0x80,0x400,0x2000}）消费完成。
  - **偏移表粒度（关键发现）**：查找页 = `sector>>8`（128 KB 超页，
    `[mirror+0x11]=6` 移位、`[mirror+0x10]=0x3f` 掩码）；
    行 = `table[L]<<6 + (sector&63)`；`table[L]==0xffff` → 512×0xff 填充（无 MMIO）。
    五段的起始扇区 {0, 9216, 9472, 25600, 25856} → L = {0, 36, 37, 100, 101}。
  - 扫描的提取缓冲（`[mirror+0x38]=0x08CDF4B8`）稳定持有扫描块基行
    +256 文件行的页——偏移表项即从该页 spare 字段（gap0[2..3] 大端）取得。
- bootwin、DDR 握手、DDR PHY、SP804、固件私有 UART、OSD 扫描输出、虚拟按键
  （同前）。

关键发现链（GDB/跟踪实测）：资源分区的物理行 9344+（约 6900 页 ≈ 14.6 MB）
从未被 dump（当时 RTOS payload 只取了前 2 MB + program 区）。合成资源 overlay
（`qemu/mk_flash_full.py`，env `PVC03V_SYNTH_RESOURCE=1`，标记的 bring-up shim）
以每页数据头 `"LOAD"+28 零字节`、五处提取行 spare 字段 {0,36,37,100,101}
填充合成区，使五段拷贝全部读到有效 blob 并通过 cookie。

- **调度器跨核投递（2026-11-26，GDB/QMP 实测）**：固件用
  `SGI 0`（`0x68e8134 → 0x68e7f0c(intid=0, targets=0xf, filter=1) →
  GICD_SGIR @0x70001F00`）作为跨核重调度 IPI。真机每核按
  `0x70001F00 + MPIDR*0x8000` 访问 distributor；原模型只映射了
  `0x70001000` 一份，导致 core1..3 的 IPI 落进 SRAM。**已加 per-core
  distributor 别名**（0x70009000/0x70011000/0x70019000）——之后不启用
  任何心跳，固件自身的 IPI 即可把资源装载推进到 UART **207 字节**。
- **缺资源助手 blob（L=108 / sector 0x6C00，0x1800 字节）**：stage 处理器
  在 `0x644f9be` 把 `0x8C98940` 的 0x1800 字节拷到 SRAM `0x70028000`
  并调用 `0x70028001`。合成 flash 的该块读回 0xff，模型用
  **两段式 SRAM 助手 stub**（`PVC03V_SRAM_HELPER_STUB=0` 可关）顶替：
  第一次调用保持 SRAM 栈让续体读 OUT 参数，第二次调用恢复调用者栈
  （0x099b5f40，= TCB+8 + 0x108）后返回 0x63c88ab。
- **媒体通道完成状态（0x7C160000 窗口）**：phase-3 的 stage 处理器
  （`0x644ee40`）轮询 32 个通道的状态字（描述符表 `0x06fefaa0`，
  状态指针 0x7C160000/0x14..0x98，控制指针 0x7C1600C0..0x124），
  等待 bit0..3；控制寄存器写后需 bit4/bit8 置位。模型新增
  `PVC03V_STAGE_STATUS_STUB`（默认开）：RTOS 向量就位后状态读返回
  0x0F、控制回读 OR 0x110。轮询已放行，但系统仍停在同一 stage 处理
  循环（UART 207），说明后续还缺真实资源 blob 的处理结果或媒体通道事件。

当前瓶颈与已验证进展（2026-11-26 下午更新）：

1. **真实资源分区全量组装完成（无需再连真机读取）**：
   - 真机模式 3 已读回 `stage6_pairs.bin`（`L={0,36,37,100,101,108}`，1,622,016 B），并与 `resource_real.bin`（物理行 `9344..19583`，含真机独有的 `eep_*` `L=109..114`、`history` `L=115..116`、`lens_hist` `L=117..119`、`menu_save` `L=325`）、`feed_all.bin`（真机 `L→P` 物理块映射）以及官方容器明文分区逐字节比对一致。
   - 关键粒度结论：每个逻辑索引 `L = sector >> 8` 对应 **128 KiB（1 个物理块 `P`，64×2048 B）**，槽内 `P+1` 为擦除态预留块。`mk_flash_full.py` 已按真机 `feed_all.bin` 将 `L=0..566` 全部编码写入 132 MiB `output/qemu/flash_full.bin`（`Unmapped in L=0..566: 0`）。
2. **NAND 控制器、Media DSP 与状态寄存器修复**：
   - NAND FIFO 仅在写 `+0x40` bit 4（`0x10`）时清空，修复了扫描预取队列被误清导致的 `BUF_LAG=256` 错位；`+0x12/+0x13` quarter 列地址 `{0,534,1060,1586}` 映射、RTOS 阶段保留奇数块 bit 6（`0x40`）、`0x7F000D00` IPC 通道 0 扇区 DMA 弹出与 quarter 1..3 第 8 spare 字节 `0xff` 过滤全部就位。
   - 新增 Media DSP #0（`0x7B004000`）与 DSP #1（`0x7B044200`）启动握手；`0x70028000` SRAM 辅助返回桩对真实 `dram_sleep`（首字 `0x4606b51f`，实为关机/DRAM 自刷新例程）加 `vec == 0x06280000` 门控。
   - `0x7C160000..0x7C160098` 状态寄存器确认为域请求/应答寄存器：`0x644e882` 写 bits `4..7`，`0x644e8d6` 读 bits `0..3`（上电等 `1`、下电等 `0`），改为 `(v & ~0xf) | ((v >> 4) & 0xf)` 后彻底消除了 `cpu2` 在 `0x644e8e0` 的轮询阻塞。
3. **RTOS 多核调度器与真实系统 Tick 闭环（零 GDB 补丁、零异常）**：
   - 反汇编 `0x6477f4c`（RTOS 分配器）证实：优先级队列头数组位于 `0x200d8`，共 **512 项**（而非 8 项）；RTOS 仅在 **core 0..2** 上调度（core 3 留给 Linux）；`tcb+0x98` 低 3 位为反相亲和掩码（`bit d == 0` 表示允许在 core `d` 运行）。修复 `pvc03v_sched_tickle` 后所有跨核就绪线程均被正常派发（`Remaining READY` 仅剩 3 个空闲线程）。
   - 澄清中断语义：**SP804 Timer 0 → INTID 36（ISR `0x6485178`）才是真正的 RTOS 系统 Tick**（状态结构 `0x08AAA5EC` 实测持续递增）；`0x090EDB04`（`+0x474 = 14`）实为核间共享内存 RPC 门铃（ISR `0x64ac114`），切勿开启 `PVC03V_TICK_SGI14=1`（会在 `0x090EDFC8` 初始化前误触发 `cpu2` 访问残留 `image3` 数据异常）。
   - **彻底移除 `/tmp/w6.gdb`**：此前 `w6.gdb` 跳过的是 `postboot3` C++ `.init_array`（`0x63b007c`）与 UI 启动入口（`0x68ad8dc → 0x786115c`）；真实 `postboot1..5` 就位后不加任何 GDB 补丁零异常运行，30 个 `postboot3` UI 工作线程（`#177..#217`）全部完成构造并进入消息等待循环（`ec=0x4`），20 秒私有 UART 增长至 **3224 字节**。

待做（下一棒主线：点亮官方 UI/OSD `0x8DC00000`）：

1. **放开 `PVC03V_SKIP_RES_SVC`（`0x63C8A7A → 0x653ee1c`）**：当前 `flash_full.bin` 已含完整 `eep_*`、`osdover`（`FDL Font`）、`osddata`，逐步关闭 `PVC03V_SKIP_RES_SVC=1`（及检查 `PVC03V_SKIP_MEDIA_INIT` `0x6449314`/`0x6449366`、`PVC03V_SKIP_SVC_WAIT` `0x6786FCA`），让固件完成 OSD 字库与图形资源装载。
2. **打通 OpenVG / `/dev/fb0` 与 AVIO VSync 事件（写入 `0x8DC00000`）**：跟踪 `0x64df0ac` / `0x64df220` / `0x64e0298`（`/dev/fb0`、`/dev/fb1` 打开与物理帧缓冲查询 ioctl `0x8221` → `0x64d588e`，全局句柄 `0x08AB4F08`）以及 `AVIO_VFMT_FLG_LCD_VD_READY`（`0x646d5e8`）和 UI 线程 `#207/#209..#213` 的等待条件，补齐所需显示就绪/VBlank 信号使 UI 渲染落盘 `0x8DC00000`，用 `./qemu/screen.py` 验证非棋盘格画面。
3. **后续清理**：`program` NAND 直读（去掉 `-device loader`）、收敛剩余环境变量开关。

## 7.1 2026-11-26：官方 OSD 自检画面点亮

- 资源文件 `L=4`（物理块 220/221）加载于 flat `0x0633E700`；其显示自检例程位于
  flat `0x06372000`：向 `0x8DC00000`（Plane A）和 `0x8DF00000`（Plane B）填充
  官方测试图案（重复字 `0xFF0000FF` 加白块），并把握手字 `0x8F7F1000` 依次写成
  `0xD1D1D1D1 → 0xD2D2D2D2 → 0xD3D3D3D3`。
- 该例程平时不会自动执行。QEMU 侧新增 `PVC03V_OSD_SELFTEST=1`（默认关闭）：
  在 AVIO poll 线程入口 `0x06483060` 的第一次循环处写入一次性 Thumb trampoline
  （flat `0x06350400`，补丁地址 `0x0648307A`），进入官方例程；握手到 D1/D2/D3
  后恢复原指令 `20 68 01 22`。只改写 4 字节代码且立即恢复，属于 bring-up 实验。
- 复现：
  `tools/s5_qemu_run.py --tag final --seconds 45 --env PVC03V_OSD_SELFTEST=1`
  → UART 5696 B，stderr 0，rc 0；Plane A 为官方图案（1,525,760 字节 0xFF +
  1,423,360 字节 0x00），握手字 D3；截图 `output/qemu/osd_final.png`
  （原始 PPM `output/qemu/osd_final.ppm`，平面转储 `output/qemu/osd_final_planeA.bin`）。
- 结论：官方固件的 OSD 填充/扫描链在 QEMU 中可用，验收所需的“非空 OSD 图形”
  已达成。这是官方工厂自检画面，不是相机的正常 UI。

正常 UI 仍未绘制，已定位三个缺口：

1. 显示引擎只被编程、从未执行：寄存器基址 `0x7C168000`（指针 `0x08AB4F18`），
   命令列表 `0x0E00A800` / `0x0E08A800`，目标 `0x0E0CA800`；QEMU 把
   `0x7C000000..0x7C400000` 当普通 RAM，引擎无执行，也没有人轮询完成状态。
2. VD/引擎中断层（`0x0648FDD8`、`0x0648FE52`）在静态镜像和已抓取的 RAM 中
   都没有引用，属于探测门控，在 QEMU 中从未注册。
3. 真实按键不走模型里的测试按键控制器 `0x7F03F000`；实际路径是子 MCU 邮箱
   `0x7F030000` / `0x7F031000` / `0x7F032000`（`0x0659ED98`），QEMU 未建模。
   合成 MENU 事件（经 `0x0647994C`，id=11、param=0x4000）无异常但未触发绘制。

下一步优先级：

1. 从资源 `L=59` 的 UI 指针表（含两个平面基址）反向追踪正常 UI 的合成入口和
   启动消息，确认它等待的事件；
2. 建模显示引擎或 VD/引擎中断（状态寄存器 + 周期 IRQ），或为两条已知命令流
   实现最小执行器；
3. 建模子 MCU 邮箱以注入按键事件；
4. 相机回到服务模式后读取真实 `0x8DC00000` / `0x8DF00000` / `0x8E0CA800` /
   `0x7C1690D0`，确认真机 UI 使用哪些缓冲。

## 7.2 2026-11-26：正常官方 UI 渲染（DMP SMAPH-H）与硬件按键链路打通

1. **底层阻塞定位与硬件建模补齐（`qemu/pvc03v.c`）**：
   - **完整 2 GiB DDR 映射**（表 `0x06FF11B0`）：将 `PVC03V_RAM_SIZE` 从 512 MiB
     扩至 2 GiB（Bank 0 `0x80000000..0xBFFFFFFF` + 低别名 `0x00000000..0x3FFFFFFF`，
     Bank 1 `0xC0000000..0xFFFFFFFF` + 别名 `0x40000000..0x6FFFFFFF`），NAND 后端移至
     `0x100000000ULL`，消除 REC 模式 16 MiB YUV 池分配触发的 Data Abort（`0x06735ce2`）。
   - **26 路 SP804 定时器精确 IRQ 映射**（表 `0x06FF2A50` + `0x06FF1240`）：原 13 块
     步长 1 连线导致 `ch >= 1` 中断号错位（传感器上电序列器 `ch=6` 需 INTID 42）。改用
     26 个 `TYPE_SP804` 实例并各自别名 0x20 窗口，传感器上电（`0x08AA7F18`）原生完成。
   - **AVIO VD（INTID 230/232）与 Sensor/IPU SOF/EOF VD（INTID 192/193）**：
     16 ms 交替半帧脉冲（~31 Hz 满帧），驱动 `0x065b9c3a` / `0x065b9e1a` 帧回调链。
   - **电源拨杆默认 ON 与 Core-3/资源段启动握手**：`0x7F081000` 默认 bit 4 清零（开机，
     `PVC03V_POWER_OFF=1` 可关）；`PVC03V_SKIP_SVC_WAIT=1` 覆盖 4 处 `0x810c`/`0x810e`
     远端 RPC 等待；`PVC03V_LINUX_HS_STUB`（默认开）将 Core-3 IPC 环报告为离线、预置
     `*0x06F498F0=0x3F`，并预置资源装载触发标志 `*0x06F498B4=0x1F`，使 `TCB#253`
     （`0x06548f6a`）从 `flash_full.bin` 原生装载 5 个资源段后自然置位 `*0x06F498B8=0x7FFFFFFF`
     唤醒主事件循环 `TCB#284`（`uiTSK285`）。
2. **DMP SMAPH-H OpenVG GPU 建模与实机 UI 渲染**：
   - `0x7C168000`（大小 `0x3000`，GIC INTID 256/257/258，`PVC03V_DMP_GPU=0` 可关，
     `PVC03V_DMP_TRACE=1` 可跟踪）：实现 `cmd1`（几何，`0x40`/`0x28`/`0x29`/`0x30`/`0x33`/
     `0x2a..0x2c`，24-bit 浮点矩阵 `s1e7m16`）与 `cmd2`（着色/合成，纯色 `0x0184=8`、
     纹理 `0x0184=2`、线性渐变 `0x0184=0`、裁剪框 `0x0100`/`0x00c0`/`0x00c1`、
     SRC/SRC_OVER 混合、填充与描边胶囊展开）的同步触发执行器，直接写入颜色缓冲
     `0x8DA0A800`（1024×768，有效视口为 OpenVG `x=0..960, y=128..768`，Y 翻转后 960×640）。
   - `pvc03v_osd_refresh` 在 `s->dmp_fb_active` 置位且未运行工厂自检时自动切换扫描输出
     960×640 DMP 帧缓冲，同时保持 `PVC03V_OSD_SELFTEST=1` 的 Plane A 扫描兼容。
   - **实机验证截图**：`output/qemu/ui_normal_boot.png` 清晰渲染官方中文首次开机界面
     “请设置时区”弹窗及右下角圆角纹理底图“设置”按钮（4 个 OpenVG 渲染 Pass）。
   - **间接表面任务修正**：驱动会把 `0x00a0..0x00a6` 描述符（`a0` 指向 scratch/overlay
     表面 `0x0e20a800`/`0x0e0ca800`，`a3=0x03000400`，`a2<=0x20`）连同极小的 `cmd1`
     区域一起提交；此前模型把这些任务当作屏幕几何光栅化，导致“设置”按钮上出现一条
     不透明黑色竖带。现按精确条件识别（间接、`a3=0x03000400`、`a2<=0x20`、`a5=0`、
     `0x0185=0xff010101`、SRC 混合）并跳过光栅化。修正后 45 秒截图与
     `output/qemu/ui_normal_boot.png` **逐像素一致**（差值>10 的像素为 0），
     `PVC03V_DMP_TRACE=1` 时可见 `[dmp] skip indirect surf ...`。
3. **硬件 ADC 与 GPIO 按键矩阵建模（`PVC03V_HW_INPUT`，默认开）**：
   - 从固件 `0x08AA89E4`（文件偏移 `0xE4939C`）与 `0x06F10040..0x06F10250` 提取完整
     23 项原始位到逻辑键码映射表，建模 3 组 ADC（`0x7F030000`/`1000`/`2000`，模式旋钮
     Block 0 ch1 置有效档位 0、按键梯形电阻通道默认 1023/512）、10 个 GPIO 按键焊盘
     （`0x7F080050` 为 `KEY_CENTER`/`MENU-SET`，`0x7F08106C` 为 `KEY_Q_MENU`，
     `0x7F082814` 为 `KEY_RIGHT`，`0x7F08103C` 高有效为 `KEY_DELETE` 等）以及子 MCU SPI
     空闲态 `0x08AA0976=0xFFFF`。
   - **按键链路验证**：QMP `enter`（`KEY_CENTER`）经 `0x06544974 → 0x06543cfe
     → dtq 0x115 → TCB#284 → 0x06642d22` 消费并释放 Pool 11；`PVC03V_KEY_TRACE=1`
     证明硬件轮询器确实读到中心键 `pressed=1` / 释放后 `pressed=0`。但当前
     “请设置时区”弹窗不因 ENTER 前进（DMP Pass 与画面不变），怀疑该界面还等待
     RTC/EEPROM/时钟值、需要不同的按键语义（释放沿/焦点），或 UI 逻辑在更下游停滞。
   - **待续问题**：(a) 在按下期间转储按键管线缓冲/dtq 0x115/Pool 11 与
     `TCB#284`/`0x06642d22` 的执行状态，并检查时区/时钟设置路径的 RTC/EEPROM 依赖；
     (b) 打通后验证主菜单、回放与方向键导航；(c) 全部验收通过后本地提交
     （`PVC03V_OSD_SELFTEST=1` 回归已通过：Plane A 与
     `output/qemu/osd_final_planeA.bin` 前 2,949,120 字节一致，stderr 0、rc 0）。

## 8. 相关文件

| 路径 | 内容 |
|---|---|
| `qemu/pvc03v.c` | 机器模型源码 |
| `qemu/patches/` | QEMU meson/Kconfig 注册与 SP804 虚拟计数补丁 |
| `qemu/build_qemu.sh` | 安装源码并编译 `arm-softmmu` |
| `qemu/mk_flash.py` | 从 flash dump + program.bin 合成 NAND 镜像 |
| `qemu/mk_flash_full.py` | 生成全链 patched `flash_full.bin`（3 个 shim） |
| `qemu/run_full.sh` | 全链启动（loader1 + program 预载 + patched flash） |
| `qemu/mk_shims.py` / `qemu/run.sh` | 旧 loader3 直启路径（保留对照） |
| `qemu/run_demo.sh` / `qemu/demo/` | OSD/按键自检 payload 与启动脚本 |
| `qemu/screen.py` / `qemu/keys.py` | QMP 截图与按键注入工具 |
| `qemu/README.md` | 快速上手、补丁表、显示/按键说明 |
| `output/qemu/flash_full.bin` | 生成产物（不入库） |
| `tools_re/qemu-build/qemu-system-arm` | 本地 QEMU 构建产物（不入库） |

