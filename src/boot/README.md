# /work/src/boot/ —— S5 boot 链 6 目标重建（P2 产物）

> 一句话职责：把 Panasonic LUMIX DC-S5 从 mask ROM 到 ThreadX 主固件（program.bin）
> 的完整启动链 + 深睡微码 + 充电 MCU 固件，从 Ghidra 伪代码重建为可读注释源码。
> 依据：`/work/output/decompiled/{loader1,loader2,loader3,zboot,dram_sleep,usbcharge}/`、
> 官方 V29 明文 `/work/output/decrypted/*.bin`、装机 NAND dump 交叉验证、
> `notes/RE_BOOTCHAIN.md`（权威，冲突处已在各 .c 文件头声明并给出字节实证）。

---

## 0. boot 链总图（★=本次字节级实证修正后）

```
flash(NAND)（逻辑页 2048B；装机 dump 物理页 2112B=2048+64 元数据，
           首扇区元数据头 c9 ff 92 00 …，页 N ↔ dump 偏移 N*2112）:
  页 0..7    loader1 ×4 冗余副本（4KB/副本；boot ROM 装入 VA0 引导窗执行）
  页 8..10   loader2 头 6KB  ←★修正：即 loader1 装到 0x70028000 的"blob"，
             与官方 loader2.bin[0:0x1800] 逐字节一致（旧称"独立 blob@0x4000"）
  页 11..26  loader2 本体（file 0x1800..0x97FF）← 头部自读自跳到 DRAM 0x7B100000
             （旧称"真loader2@0x5800"= 本体起点；镜像整体 0x4000..0xD7FF）
  页 27..46  image3（40KB；装载级：把 loader3/zboot 等搬入 RAM）
             ←★修正：实测在逻辑 0xD800（旧记 0x15800）
  页 256..   program.bin @逻辑 0x80000（ThreadX 主固件 16MB）

RAM:
  loader3 @0x80000000（48KB，装机==官方 V29）→★修正：由它建 MMU 页表 0x86270000
             （旧归给 image3）并开 MMU，交棒 program：
             core0/1/2 → ldr pc=0x06280004（program VA 基 0x06280000 的 reset）；
             core3    → 留守 [0x80128000] 等最终入口指针
  zboot   @0x80120000（2KB，装機==官方）多核重聚跳板：core3 从这跳
             0x82300000（上下文 0x822ff000）；其余核等 [0x80200000] 新指针
  program 运行 VA 0x06280000（页表映射自 DRAM 装载位 0x86280000 域）
  共享 mailbox（片上 SRAM，全链统一协议）:
             入口槽 0x70029CE0+4*core（-1=未发布）
             到位标志 0x70029CF0（每核 1 字节，逐阶段 bit0/1/2/3 累积）
             阶段标志 0x70029CF4（loader2 本体存"下一级已装载?"探测结果）
             GICD_SGIR 广播 SGI#0 唤醒从核；从核 GICC@0x70002000+core*0x8000
  异常报告（全家族同款）：0x7c0151f4 类型+核号、0x7c015200 故障 PC、
             0x7c0151f0 脉冲 0→1 —— 之后代码落入池区=挂死，恢复=拔电池
```

多核接力协议（每一级同构，已全链实证）：
**core0 清槽→GO 门/发布入口→SGI 广播→从核 wfi 停车→mailbox bx 接力→全核
到位屏障（逐级新 bit）→尾部桩（关 IRQ/cache/MMU）→重入 VA0 引导窗**。
引导窗映射由 `0x7c148000` 握手切换：loader1 trampoline 写 **0x102**、
loader2 本体写 **0x104**（每级把 VA0 窗切到刚装载的下一级镜像）。

## 1. 核心发现

1. **装载协议闭环（笔记 TODO#1 完成）**：NAND 原语家族（loader1@0x31a /
   loader2 头@0x762 / loader2 本体@0x24e2 / loader3@0x5856）同构：
   MMIO 基 0x70021000、参数(逻辑页号,字节数,目标)、2048B 逻辑页、
   R/B# 翻转检测、通道未知时对页 0 裸探（元数据 magic 0xC9 + 模式字 0x92）。
2. **"0x70028000 blob"身份破案（笔记 TODO#2 完成）**：= loader2 头 6KB。
   loader1 发布/跳转的其实是 SRAM trampoline 0x70029D00（非笔记所记 0x70028000）。
3. **boot 链终点闭环（笔记 TODO#3 部分）**：loader3 自建页表 0x86270000 并开 MMU，
   core0-2 → 0x06280004（program.bin），core3 → 0x80128000 槽位等指针；
   zboot 是 core3 的后续跳板（→0x82300000）。
4. **异常=死局的根因**：四级加载器共用 0x7c0151f4/200/1f0 报告后无返回路径，
   且 loader3 的 dabt 入口还解码 DFSR 故障码 —— 崩溃即挂死，恢复只能拔电池。
5. dram_sleep / loader2 本体 / usbcharge 共享同一"双通道模块（0x7c3c0000/
   0x7c3e0000）驱动层"逐指令孪生副本 —— 睡眠收起的就是 boot 期初始化的那对模块。
6. usbcharge 是独立充电 MCU 固件（**【2026-12-10 勘误实证】STM32L0xx 系列 ARM Cortex-M0+**，应用链接于 `0x08000C00` [前 3 KiB 为驻留 BL]，非 STM32F1/F0/M3；含 IOPORT GPIO `0x50000400/800/C00/1C00`、`SCB->VTOR`、`LPUART1`/`LPTIM1`、I2C1 `0x32`、USART1/2 及 USB HID `04DA:2381`，详见 `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.1），与主 SoC boot 链仅共享相机电源域。

## 2. 文件清单

| 文件 | 一句话职责 | 函数数 |
|---|---|---|
| loader1.c | 多核 bring-up + trampoline + NAND 装载 loader2 头 | 7+骨架 |
| loader2.c | 头：DDR 起来+自读自跳；本体：模块训练+装载 image3 | 75+5手工 |
| loader3.c | 建 0x86270000 页表开 MMU，交棒 program.bin/core3 | 11+骨架 |
| zboot.c | 多核重聚跳板（core3→0x82300000） | 1 |
| dram_sleep.c | 深睡微码：模块/PMIC 收起+常开域存恢复上下文+停机 | 16 |
| usbcharge.c | 充电 MCU 固件（入口/初始化链全文+119 函数簇清点表） | 119 |

## 3. 各文件函数清单（新名 | 原地址 | 职责）

### loader1.c（VA=文件偏移，ARM+Thumb）
| 新名 | 原地址 | 职责 |
|---|---|---|
| s5_loader1_reset | 0x0000004c | 多核 bring-up 九步主流程 |
| — 向量表 | 0x00000000-0x1c | 8 条 b 跳转（vec[0]→0x4c、vec[7]→0x38）|
| s5_loader1_exception_entry | 0x0000020c | 异常统一入口：报告后挂死 |
| s5_loader1_nand_burst_read | 0x000002ac | 512B 突发读辅助（Thumb）|
| s5_loader1_nand_read | 0x0000031a | NAND 页读原语（装载协议闭环）|
| s5_loader1_trampoline | 0x70029d00（file 0x6b0）| 全核汇聚+0x7c148000 握手 0x102 |
| s5_loader1_trampoline_tail | 0x70029e34 | 全核关中断/关 MMU 重入 VA0 |

### loader2.c（头部 VA=文件偏移；本体 VA=偏移+0x7B0FF800）
| 新名 | 原地址 | 职责 |
|---|---|---|
| s5_loader2_reset | 0x0000004c | 头部主流程（bit1 汇聚+DDR+自读自跳）|
| s5_loader2_exception_entry | 0x00000248 | 异常报告 |
| s5_loader2_enable_fpu | 0x000006ac | CPACR 开 cp10/11 |
| s5_loader2_scb_transfer | 0x00000338 | SCB 通道轮询传输 |
| s5_loader2_scb_read_regs4 | 0x000000470 | PMIC/gauge 连续读 4 寄存器 |
| s5_loader2_pmic_init | 0x000004ec | 上电序列（0x438/0x488/0x8804）|
| s5_loader2_dram_init | 0x00000af8 | DDR/PHY 上电（0x7c015000 组）|
| s5_loader2_nand_read | 0x00000762 | NAND 原语（头部副本）|
| s5_loader2_body_entry | file 0x1800 | 本体入口（bit2 汇聚+image3 条件装载）|
| s5_loader2_body_tail | file 0x1a3c | 尾部桩（握手 0x104 后重入 VA0）|
| s5_loader2_body_nand_read | file 0x24e2 | NAND 原语（本体副本）|
| s5_loader2_body_serial_config | file 0x5b28 | 串行配置核对改写（手工重建）|
| s5_loader2_body_next_stage_probe | file 0x1de8 | 下一级已装载探测（手工骨架）|
| s5_loader2_body_charge/模块簇 | file 0x2a7c..0x5ae0 | 双通道模块初始化+链路训练（27 函数，见 .c 内分簇注释）|

### loader3.c（VA=0x80000000+偏移）
| 新名 | 原地址 | 职责 |
|---|---|---|
| s5_loader3_reset | 0x80000050 | bit3 汇聚+页表+开 MMU |
| s5_loader3_pagetable_build | 0x800004cc | 建 0x86270000 页表（Ghidra 未导出，capstone）|
| s5_loader3_mmureg_setup | 0x800004b0 | TTBR0/DACR/TLB |
| s5_loader3_dispatch | 0x80000330 | 分核交棒（core0-2→0x06280004，core3→0x80128000 等指针）|
| s5_loader3_spin_lock/unlock | 0x800022a0/0x800054c4 | LDREX 自旋锁 |
| s5_loader3_pin_set/apply/table_apply | 0x800025b8/0x800040d4/0x8000464e | PINCTRL（0x7c015000+0x1d4..0x128）|
| s5_loader3_nand_set_addr/chipselect/burst_read | 0x800057c8/0x80005eec/0x80005856 | NAND 第 4 副本 |
| s5_loader3_cmd_submit / cmd_run | 0x80005f1c/0x800063be | 通道命令引擎（0xBC 指令流）|

### zboot.c / dram_sleep.c / usbcharge.c
见各文件内函数头注释与清点表（usbcharge 119 项按 13 个功能簇全列）。

## 4. 数据结构

- **mailbox 协议区**（片上 SRAM 0x70029CE0..0x70029CF4）：4 入口槽 + 4 到位字节
  + 阶段标志字节（`S5_MB_*` 常量族，loader1/2/3 各文件重复定义）。
- **NAND 控制器寄存器堆**（0x70021000，16 位半字；`s5_nand_regs_t` + 各 .c 内
  "寄存器图"注释：+0x04 触发、+0x14 地址、+0x18 命令 0x30、+0x1c 数据口、
  +0x22 R/B#、+0x40 片选、+0x42 错误位）。
- **SCB 通道指针表**（loader2 file 0xd50，13 项：ch0..6→0x7f04xxxx、
  ch7..12→0x7f02xxxx）。
- **loader2 本体参数表**（0x7B108000..0x7B108B4C，自 image 偏移 0x4458 拷入）：
  模块时钟/PHY/训练用的全部槽位表（0x7b108018.. 逐槽见 .c 注释）。
- **双通道模块上下文**（0x7C3C0000/0x7C3E0000，0x10000 步进寄存器堆 +
  +0x8000 RPC 命令窗：+0x360 命令/+0x364 状态/+0x390 结果）。
- **常开域上下文槽**（0x7C0151F0+4..0x10，16 字节，dram_sleep 睡眠恢复用）。
- **充电 MCU 外设布局**（**STM32L0xx / Cortex-M0+**：RCC `0x40021000` / ADC1 `0x40012400` /
  USART1 `0x40013800` / FLASH-IF `0x40022000` + STM32L0 IOPORT GPIO `0x5000xxxx` 端口窗；
  SRAM 上下文 `0x20000xxx` 族见 `usbcharge.c` 常量，详见 `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.1）。

## 5. 【自定义固件开发要点】

### 5.1 更新器如何烧写这些区（boot 链视角的刷写约束）
- 官方更新器（program.bin 运行态）只能写 **program 区（逻辑 0x80000 起）** 与
  参数区；boot 链区（loader1×4、loader2 0x9800、image3）在正常运行时不会被
  更新器触碰 —— 自定义固件若要改 boot 链，必须自备 NAND 写通道
  （复用 SDD/存储驱动的物理写，或用 NAND 原语家族的寄存器图自造写序列）。
- 物理页 2112B（2048+64 元数据、首扇区 22B 其余 14B、magic c9ff9200）：
  **直接 dd 落盘会破坏元数据布局** —— 烧写工具必须按控制器格式组页，
  否则 loader 的"元数据 magic 0xC9"探测路径会在未知通道下失败。
- loader1 四冗余：更新器写 loader1 必须四副本同写，否则 boot ROM 装到
  坏副本直接起不来（无副本选择逻辑的证据，仅顺序装载）。

### 5.2 伪造容器对 boot 链的影响（注入点选择）
- **最早可控执行权 = loader1 之后**：mask ROM 不可改；loader1 只装载
  "页 8..10"到 0x70028000 并跳 trampoline —— 改写 flash 页 8..10
  （= loader2 头）即可拿到 DRAM 初始化前的执行权，但必须复刻其
  mailbox bit1 汇聚 + DDR init（s5_loader2_dram_init 序列）+ 自读自跳，
  否则链断。头最大 6KB（页 8..10 窗）。
- **次选注入点 = loader2 本体尾**：`[0x70029cf4]!=1` 才读 image3
  （页 27 起 48KB→VA0）—— 想替换 image3 需保证该探测值可控
  （其值来自 s5_loader2_body_next_stage_probe，Ghidra 未全导出，改前先全扫）。
- **VA0 引导窗重映射是硬协议**：0x7c148000 写 0x102/0x104 + (val&0xfff)
  回读握手 —— 任何替换镜像必须 ≤ 窗口大小且入口在偏移 0（VA0 重入约定），
  并保留"尾部桩+mailbox 交棒"骨架，否则从核永远停在 wfi。
- **改 loader3/program 交界最稳**：loader3 交棒点是
  `ldr pc = 0x06280004`（program VA 基 0x06280000）+ core3 等
  [0x80128000] —— 自定义 program.bin 只需保持 VA 0x06280000 入口
  与 MMU 页表假设（0x86270000 由 loader3 建好），core3 交给
  zboot 跳板（[0x80200000]）即可不被打扰。
- zboot 的 [0x80200000]/[0x80128000] 两个槽是**运行态扩展入口**：
  主固件可随时把新入口写给 core3（经 0x80128000）或全体（经 0x80200000），
  是常驻 SD loader 的现成接管点，无需改任何 boot 链文件。

### 5.3 崩溃恢复与风险约束
- **崩溃恢复 = 拔电池**：四级加载器异常报告（0x7c0151f4/200/1f0）后全部
  无返回路径（落入池区/死循环），且无看门狗复位证据 —— boot 链阶段
  的任何死锁都表现为"开机无反应"，唯一恢复是断主电池。
- 深睡（dram_sleep）同样以"存上下文→脉冲→死循环"收尾：睡眠收起期间
  唤醒路径依赖常开域（0x7c0151f4 家族）—— 自定义固件改动 0x7c015xxx
  窗会同时打挂异常报告与睡眠恢复两条命脉。
- 改动 charger MCU（usbcharge）与主 SoC 隔离（独立芯片固件），风险独立；
  但其 bringup 门（s5_chg_bringup 的四条件）依赖主 SoC 电源域状态字
  （0x20000138 族），跨芯片联调时先核对状态字来源。
- **所有"NOTE(推测)"点**（0x7c148000 握手语义、双通道模块身份、
  image3 职责细节、usbcharge 协议族）在动手前需用 capstone 对未导出区
  （见各 .c 的"未导出区"注释）补扫定案 —— 本目录文件头都标注了精确地址。
