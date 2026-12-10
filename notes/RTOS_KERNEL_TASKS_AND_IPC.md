# Panasonic LUMIX DC-S5 (MC801 / V2.90) — RTOS 内核、任务目录、IPC、内存分配器与 Postboot/ICC 权威技术手册

> **证据标注约定**：
> - `[反汇编]`：经 `/work/output/decrypted/{program,postboot1..5,loader3}.bin` 静态反汇编与符号执行 100% 机器核验。
> - `[真机转储]`：经实机内存转储 `/work/output/{s5_loader_region_ram,s5_program_ram,s5_postboot_ram}.bin` 逐字节核验。
> - `[推测]`：未由机器指令直接锁定的语义推断（本文尽量消除，仅在极少数未追踪子系统角色处显式标注）。
>
> **目标版本**：`MC801 V2.90`（`03_program.bin` 基址 `0x06280000`，大小 `16,674,816 B` = `0x00FE7000`）。

---

## 一、RTOS 内核核心架构（`0x068E4684..0x068F9CFC`）与完整 OSAL 系统调用表

### 1.1 双层内核架构与启动流程 `[反汇编][真机转储]`

DC-S5 CPU0–CPU2 运行 **Express Logic ThreadX SMP/Cortex-A7/RVDS Version G5.6.1.5.1 / v2.0rel2.6**（版本串位于 `.data` 镜像 `0x070D57D0` `[反汇编]`），并在其上封装了一层完整的 **μITRON 4.0（含 T-Kernel 风格命名）OSAL 适配层**。全部应用代码、驱动与 `postboot1/3/5` 均调用 μITRON OSAL，不直接调用裸 `tx_*` 原语。

1. **入口与多核引导（`0x06280000..0x0628015C`）** `[反汇编]`：
   - `0x06280000`：`ldr pc, [pc, #0x70]` → 跳至 `0x068F9A0C`（全局 IRQ 入口，被 `loader3` 异常向量 `0x18 → 0x4C → 0x06280000` 转发）。
   - `0x06280004`（Reset/Boot 入口）：读 `MPIDR & 3` 获取核 ID `r2 ∈ {0,1,2}`，通过 `0x068F9A94` 依次配置各核私有栈（步距 `-0x1000` × `core_id`）：
     - SYS (`0x9F`) / FIQ (`0x91`)：`0x0AC30BC4 - core*0x1000`
     - SVC (`0x93`)：`0x0AC34BC4 - core*0x1000`
     - IRQ (`0x92`)：`0x0AC38BC4 - core*0x1000`
   - `0x0628005C`：调 `0x068F9A84` 清零 `0x08AB4E54`（从核释放标志）。
   - `0x06280060..0x0628008C`：**CPU1 / CPU2** 跳往 `0x068F9C94` 自旋等待启动屏障；**CPU0** 调 Thumb scatter-load `0x06280090`，随后进入 `0x068E4684` → `0x063B0014`（C 运行时 / RVDS 堆初始化）→ `0x063B0070 → 0x063B00F4`（`tx_kernel_enter`）。
2. **RVDS Scatter-Load 表（`0x062800FC..0x0628015C`，6 条 × 16 B）** `[反汇编]`：

| # | 表项 VA | 源 LMA (`src`) | 目标 VMA (`dst`) | 大小 (`size`) | 结束 VMA | 操作 | 归属 |
|:-:|:---:|:---:|:---:|:---:|:---:|:---:|:---|
| 0 | `0x062800FC` | `0x070879B8` | `0x08A67000` | `0x00054FA4` (`348,068 B`) | `0x08ABBFA4` | `COPY` (`0x062800C4`) | `03_program` `.data` |
| 1 | `0x0628010C` | `0x075BDE50` | `0x0B147000` | `0x00086014` (`548,884 B`) | `0x0B1CD014` | `COPY` (`0x062800C4`) | `05_postboot1` `.data`（冷启时尚未装入，后由 TID 254 重拷） |
| 2 | `0x0628011C` | `0x079EC6C4` | `0x0B3C9000` | `0x0000B224` (`45,604 B`) | `0x0B3D4224` | `COPY` (`0x062800C4`) | `07_postboot3` `.data`（同上） |
| 3 | `0x0628012C` | `0x07FB3DD0` | `0x0C11B000` | `0x0000C184` (`49,540 B`) | `0x0C127184` | `COPY` (`0x062800C4`) | `09_postboot5` `.data`（同上） |
| 4 | `0x0628013C` | `0x00020000` | `0x00020000` | `0x000009CC` (`2,508 B`) | `0x000209CC` | `ZERO` (`0x062800E0`) | ThreadX SMP 低 RAM 核间控制结构 |
| 5 | `0x0628014C` | `0x070DC95C` | `0x08ABBFA4` | `0x006E0420` (`7,210,016 B`) | `0x0919C3C4` | `ZERO` (`0x062800E0`) | `03_program` `.bss` (`6.88 MiB`) |

> **关键发现**：`program.bin` 与 `postboot1/3/5` 是由 ARM RVDS `armlink` 在**单一工程镜像**中分 Execution Region 链接而成，故 `postboot1/3/5` 的 `.data` LMA/VMA 直接出现在主程序 scatter-load 表中。

### 1.2 中断入口/退出、VFPv4/NEON 上下文保存与调度器 `[反汇编]`

| 组件 | 入口 VA | ISA | 核心实现与寄存器实证 |
| :--- | :---: | :-: | :--- |
| **IRQ 统一入口** | `0x068F9A0C → 0x068F9C1C` | ARM | `push {r0-r3}; mrs r0, spsr; sub lr, lr, #4; push {r0, sl, ip, lr}`；递增每核嵌套深度 `_tx_thread_system_state[cpu]`（`0x000209C0 + cpu*4`）；若当前无线程（idle/boot）直接丢弃 32 B 帧后跳 `0x068F9A10` |
| **IRQ C 分发保护与 VFPv4 全量保存** | `0x068F9A10..0x068F9A7C` | ARM | 调 C 分发器前：**`vmrs r0, fpscr; str r0, [sp, #-4]!; vpush {d16..d31}; vpush {d0..d15}`**（完整保存全部 32 个 64-bit VFP/NEON 寄存器 + `FPSCR`）；调 `0x068E7EC4` 读 per-CPU `GICC_IAR`（`0x7000200C + cpu*0x8000`），清 `bits[12:10]`（CPU src），递增每核 IRQ 统计 `0x00020980[cpu]`，调 Thumb C 分发器 **`0x065DD080(irq)`**（查表 `0x09119760 + irq*8`），调 `0x068E7EE8` 写 `GICC_EOIR`（`+0x10`），**`vpop {d0..d15}; vpop {d16..d31}; pop {r0}; vmsr fpscr, r0`** 后跳 `0x068F9AAC` |
| **IRQ 退出与抢占保存** | `0x068F9AAC..0x068F9BFC` | ARM | 递减 `0x000209C0[cpu]`，非零则嵌套直接 `movs pc, lr` 返回；归零后检查 `0x00020940+8 == cpu && *(u32*)0x08AB4E68 != 0`（持有内核锁时延迟抢占）及 `_tx_thread_current_ptr[cpu] == _tx_thread_execute_ptr[cpu]`；需抢占时切回 SVC 模式保存 `{r0-r12, lr, pc}` 与 **`vmrs r2, fpscr; vpush {d16..d31}; vpush {d0..d15}`**，压入帧类型标志 **`r3=1`（中断帧）** + `SPSR`，写 `tcb+0x08 = sp`，自旋等待 `_tx_thread_preempt_disable (0x08AB6398) == 0`，置 `tcb+0x98 |= 0x8000`（`dmb sy`），跳调度器 `0x068E4978` |
| **主动任务切换 (`_tx_thread_system_return`)** | `0x068F8E94..0x068F8F38` | ARM | 保存 `{r4-r11, lr}`、**`vmrs r4, fpscr; vpush {d16..d31}; vpush {d8..d15}`**（**注意：主动切换仅保存 `d8..d31 + FPSCR`，不保存 AAPCS caller-saved `d0..d7`!**），压入帧类型 **`r0=0`（主动帧）** + `CPSR`，保存 `sp` 到 `tcb+0x08`，置 `tcb+0x98 |= 0x8000`，强制释放全局 SMP 锁 `0x00020940` 并执行 `dmb sy; sev`，跳调度器 `0x068E4978` |
| **SMP 调度主循环 (`_tx_thread_schedule`)** | `0x068E4978..0x068E4A24` | ARM | 开中断轮询 `_tx_thread_execute_ptr[cpu]`（`0x0002004C + cpu*4`），非空且 `tcb+0x98 & 0x8000` 置位后清该位、`dmb sy`、写 `_tx_thread_current_ptr[cpu]`、递增 `tcb+0x04`（`run_count`）、加载 `sp = tcb+0x08`；弹出 `{type, psr}`：若 `type == 1` 恢复 `d0..d31 + FPSCR` 并 `ldm sp!, {r0-r12, lr, pc}^`；若 `type == 0` 恢复 **`d8..d31 + FPSCR`** 与 `{r4-r11, lr}`，写 `CPSR`，`bx lr` |
| **1 ms 系统节拍 ISR (`_tx_timer_interrupt`)** | **`0x068E8060`**（主体 `0x068E8090`） | ARM | 仅 **CPU0** 执行（`MPIDR & 3 != 0` 直接返回）；加 SMP 锁 `0x068F8CB4` → 递增 **`_tx_thread_preempt_disable (0x08AB6398)`** → 递增 **`_tx_timer_system_clock (0x08AB6394)`**（SP804 `0x7F020000`, 27 MHz / `0x6978` = 1 ms）→ 推进时间轮 `0x08AB63A8`（环 `[0x08AB63A0..0x08AB63A4]`），有到期置 `0x08AB63AC = 1` 并调 `0x064856DC` → 调时间片处理 `0x064855F4` → 递减 `0x08AB6398` → 解 SMP 锁 `0x068F8D44`。SYSTIM 读取封装：`0x0646F3B8`（锁保护读 `0x08AB6394`） |
| **SMP 跨核重调度 IPI** | `0x068E8134 → 0x068E7F0C` | ARM | `0x068E7F0C(sgi, target_mask, filter)` 写 per-CPU `GICD_SGIR` (`0x70001F00 + cpu*0x8000`)；`0x068E8134` 固定传 `(sgi=0, mask=0xF, filter=1)` 向所有其他核广播 **SGI 0** |
| **从核启动等待 (`_tx_thread_smp_core_wait`)** | `0x068F9C94..0x068F9CEC` | ARM | 关中断等待 `0x000209C0[cpu] == 0xF0F0F0F0` → 等 `*(u32*)0x08AB4E54 != 0`（由 CPU0 在 `0x063B0128` 置 1）→ 清零 `0x000209C0[cpu] = 0`（通知 CPU0 就绪）→ 等 `0x000209C0[0] == 0` → 跳 `_tx_thread_schedule (0x068E4978)` |

### 1.3 SMP 自旋锁（`0x068F8CB4` / `0x068F8D44`）与低 RAM 每核控制结构（`0x00020000..0x000209CC`）`[反汇编][真机转储]`

> **注**：实机转储文件 **`/work/output/s5_loader_region_ram.bin`** 对应物理/低虚拟地址 `0x00000000..0x000FFFFF`（1 MiB），而 `s5_low_ram.bin` 内容为未初始化 DRAM 噪声（并非 `0x00000000`）。下表真机活体值全部取自 `s5_loader_region_ram.bin`！

- **`_tx_thread_smp_protect (0x068F8CB4)`**：保存 `CPSR` 至 `r3`，`cpsid i`，读 `MPIDR & 3`。若 `0x00020948 (owning_core) == cpu` 直接递增 `0x0002094C (nest_count)`（支持同核重入）；否则循环 `ldrex/strex` 争抢 `0x00020940 (lock)`（失败时短暂恢复 `CPSR` 避免死锁），获锁后 `dmb sy`，写 `owning_core = cpu`、`owning_thread = _tx_thread_current_ptr[cpu]`、`nest_count++`，返回原 `CPSR`。
- **`_tx_thread_smp_unprotect (0x068F8D44, r0=saved_cpsr)`**：若 `owning_core == cpu`，递减 `nest_count`；归零且 `*(u32*)0x08AB4E68 == 0` 时写 `owning_core = 0xFFFFFFFF`、`dmb sy`、`lock = 0`、`dmb sy`、`sev`；恢复 `CPSR`。
- **`in_isr (0x068F8DB8)`**：关中断读 `0x000209C0[cpu]`（非 0 表示处于中断或启动期）。
- **`thread_current (0x068F8DE4)`**：关中断读 `0x00020040[cpu]`（当前核 `TX_THREAD *`）。

| 地址（`0x00020xxx`） | 大小 | ThreadX SMP 符号 | 实机转储活体值（`s5_loader_region_ram.bin`） | 用途 |
| :---: | :---: | :--- | :--- | :--- |
| `0x00020040..0x0002004B` | 12 B | `_tx_thread_current_ptr[3]` | CPU0=`0x08E0A014`, CPU1=`0x00000000`, CPU2=`0x08DFEC5C` | 每核当前运行线程 TCB 指针 |
| `0x0002004C..0x00020057` | 12 B | `_tx_thread_execute_ptr[3]` | CPU0=`0x08E0A014`, CPU1=`0x08DFEB18`, CPU2=`0x08DFEC5C` | 每核调度目标线程 TCB 指针 |
| `0x00020060..0x0002007F` | 32 B | `_tx_thread_priority_maps[8]` | `[0]=0x00000008, [1]=0x00000080, [2]=0x00810000, [5]=0x0000001C` | 256 级优先级就绪位图（`bit 226/227/228` 对应 3 个 Idle 线程！） |
| `0x00020080..0x0002047F` | 1024 B | `_tx_thread_priority_list[256]` | `0x00020460`: `{0x08DFE9D4, 0x08DFEB18, 0x08DFEC5C}` (pri 248..250/idle 链表头) | 256 级就绪队列头指针数组 |
| `0x00020900..0x0002090B` | 12 B | `_tx_thread_smp_schedule_list[3]` | `0x0911F150`, `0x08DFEB18`, `0x08E14D78` | 每核调度队列/系统栈上下文指针 |
| **`0x00020940..0x0002094F`** | 16 B | `_tx_thread_smp_protection` | `lock=1`, `owner_tcb=0x08E11AD8`, `owner_core=0xFFFFFFFF`, `nest=0` | 全局 SMP 内核递归自旋锁 |
| **`0x00020980..0x0002098B`** | 12 B | `per_cpu_irq_count[3]` | CPU0=`1,922,295 (0x1D54F7)`, CPU1=`981,102 (0xEF86E)`, CPU2=`266,527 (0x4111F)` | 每核累计 IRQ 计数（`0x068F9A3C..4C` 递增） |
| **`0x000209C0..0x000209CB`** | 12 B | `_tx_thread_system_state[3]` | CPU0=`0`, CPU1=`0`, CPU2=`0`（启动期为 `0xF0F0F0F0`） | **每核中断嵌套深度** & 从核启动屏障（CPU3 位 `0x000209CC` 为未触碰噪声 `0xE8EAAEFA`） |

### 1.4 完整 μITRON 4.0 / OSAL 系统调用表与内核对象池 `[反汇编]`

#### 1.4.1 μITRON 4.0 精确错误码枚举（100% 指令实证）

所有 OSAL 函数统一返回标准 **μITRON 4.0 负数错误码**（经 `mvn rX, #imm` 实证）：

| 符号 | 十进制值 | 十六进制值 | 典型 ARM/Thumb-2 编码实证 | 含义 |
| :--- | :---: | :---: | :--- | :--- |
| `E_OK` | `0` | `0x00000000` | `movs r0, #0` | 正常完成 |
| `E_RSATR` | `-11` | `0xFFFFFFF5` | `mvn r0, #0x0A` (`0x063BF4F0`) | 保留属性错误 |
| `E_PAR` | `-17` | `0xFFFFFFEF` | `mvn r0, #0x10` (`0x063BF4CC`, `0x0677BB08`) | 参数错误（空指针 / 非法超时 / 掩码为 0） |
| `E_ID` | `-18` | `0xFFFFFFEE` | `mvn r0, #0x11` (`0x063BF4C6`, `0x0677BAFC`) | 非法对象 ID（超出 `[1..max_id]` 或 `> 0x7FFE`） |
| `E_CTX` | `-25` | `0xFFFFFFE7` | `mvn r0, #0x18` (`0x063BF50C`, `0x0677BA1C`) | 上下文错误（ISR 内调用阻塞 API，或任务上下文调用 `i*` ISR API） |
| `E_NOID` | `-34` | `0xFFFFFFDE` | `mvn r0, #0x21` (`0x0681D73C` `acre_sem`) | `acre_*` 自动分配无可用 ID |
| `E_OBJ` | `-41` | `0xFFFFFFD7` | `mvn r4, #0x28` (`0x06479FC8`, `0x0647ED66`) | 对象状态错误（如重复创建、对非 DORMANT 任务 `sta_tsk`） |
| `E_NOEXS` | `-42` | `0xFFFFFFD6` | `mvn r4, #0x29` (`0x06479FD4`, `0x0677BAD2`) | 对象未创建 |
| `E_QOVR` | `-43` | `0xFFFFFFD5` | `mvn r4, #0x2A` (`0x067292EA`, `0x0674E7F2`) | 队列溢出（`actcnt`/`wupcnt` 达 255 或 `semcnt` 达 `maxsem`） |
| **`E_TMOUT`** | **`-50`** | **`0xFFFFFFCE`** | **`mvn r4, #0x31` (`0x0677BACC`, `0x066F2484`, `0x067756E4`)** | **轮询失败或超时（注意：`~0x31 = -50 = -0x32`，不是 `-31`！）** |

#### 1.4.2 10 类内核对象配置上限与指针表（`.data @ 0x08AA7FD4..0x08AA7FF8`）

| 类 | `max_id` 全局 VA | 最大容量 | 静态已建 | 剩余动态槽 | 对象指针表 BSS VA | 说明 |
| :---: | :---: | :---: | :---: | :---: | :---: | :--- |
| **TSK** | `0x08AA7FD4` | `290` (`0x122`) | `287` | `3` | `0x08E15798` | 任务（`TID 1..287`，`288..290` 可动态创建） |
| **SEM** | `0x08AA7FD8` | `416` (`0x1A0`) | `346` | `70` | `0x08E17CA0` | 计数信号量 |
| **FLG** | `0x08AA7FDC` | `166` (`0x0A6`) | `144` | `22` | `0x08E18D80` | 32-bit 事件标志组 |
| **DTQ** | `0x08AA7FE0` | `293` (`0x125`) | `280` | `13` | `0x08E1B94C` | 32-bit 字数据队列 |
| **MBX** | `0x08AA7FE4` | `30` (`0x01E`) | `20` | `10` | 见 `0x063BF126` | 邮箱（指针链表消息） |
| **MPF** | `0x08AA7FE8` | `99` (`0x063`) | `92` | `7` | `0x08E1E1A4` | 固定大小内存池 |
| **MPL** | `0x08AA7FEC` | `29` (`0x01D`) | `19` | `10` | `0x08E1ECB4` | 可变大小内存池（兼 C heap 后端） |
| **CYC** | `0x08AA7FF0` | `19` (`0x013`) | `10` | `9` | `0x08E1F3FC` | 周期定时器处理程序 |
| **ALM** | `0x08AA7FF4` | `41` (`0x029`) | `41` | `0` | `0x08E1FFD0` | 单次闹钟处理程序 |
| **MTX** | `0x08AA7FF8` | `106` (`0x06A`) | `96` | `10` | `0x08E20DB4` | 互斥锁（支持 `TA_INHERIT`/`TA_CEILING`） |
| **INH** | 固定 `448` (`0x1C0`) | `448` | `448` | — | `0x09119760` | GIC 中断处理函数表（`8 B/项`） |

#### 1.4.3 全部 μITRON / OSAL 系统调用完整清单（Thumb-2 入口偶数地址，调用时 `| 1`）

**A. 任务管理（Task Management — 21 个）**

| μITRON API | 入口 VA | 原型与机器核验要点 |
| :--- | :---: | :--- |
| `cre_tsk` | `0x063BF4AC` | `(ID tid, const T_CTSK *pk_ctsk)`；自动命名 `"uiTSK%03d"` (`0x063BF588`)，最小栈 `0xC8` (200 B)，优先级 `1..511` |
| `sta_tsk` | `0x0647ED1C` | `(ID tid, VP_INT stacd)`；要求 `TTS_DMT (0x10)`，写 `tcb+0xE8=stacd` 后唤醒 |
| `act_tsk` | `0x065A2B2E` | `(ID tid)`；任务上下文激活或累加 `actcnt (tcb+0xF4)` |
| `iact_tsk` | `0x06729284` | `(ID tid)`；ISR 上下文版 `act_tsk`（`tid >= 1`） |
| `ter_tsk` | `0x0658E418` | `(ID tid)`；强制置 `TTS_DMT (0x10)` 并调 `0x0653A1F6` 清理 |
| `chg_pri` | `0x06738C38` | `(ID tid, PRI tskpri)`；`0`=恢复基优先级 `tcb+0xDC`，含互斥锁优先级天花板检查 `tcb+0x140` |
| `get_pri` | `0x0675B788` | `(ID tid, PRI *p_tskpri)`；读 `tcb+0x2C` |
| `slp_tsk` | `0x067465E0` | `(void)`；若 `wupcnt (tcb+0xF8) > 0` 递减返回，否则无限休眠 |
| `tslp_tsk` | `0x066F2484` | `(TMO tmout)`；带毫秒超时休眠，超时返 `E_TMOUT (-50)` |
| `wup_tsk` | `0x0674E754` | `(ID tid)`；唤醒休眠任务或累加 `wupcnt`（上限 255，满返 `E_QOVR=-43`） |
| `iwup_tsk` | `0x066EE0C4` | `(ID tid)`；ISR 上下文版 `wup_tsk`（`tid >= 1`） |
| `can_wup` | `0x06554E3C` | `(ID tid)`；返回并清零 `tcb+0xF8` 挂起唤醒计数 |
| `rel_wai` | `0x06785ED8` | `(ID tid)`；强制解除 `TTS_WAI (4)` / `TTS_WAS (0xC)` 等待态 |
| `sus_tsk` | `0x06535968` | `(ID tid)`；挂起任务（嵌套计数 `tcb+0xFC`） |
| `rsm_tsk` | `0x0654911C` | `(ID tid)`；递减 `tcb+0xFC`，归零恢复运行 |
| `dly_tsk` | `0x066C23E8` | `(RELTIM dlytim)`；当前任务延时 `dlytim` ms（1 ms/tick） |
| `set_tsk_aff` | `0x06479F66` | `(ID tid, uint32_t mask)`；3-bit CPU 掩码（bit0=CPU0..bit2=CPU2），内部取反 `7 & ~mask` 传 ThreadX `0x0644DCB8` |
| `get_tsk_aff` | `0x06479EF8` | `(ID tid, uint32_t *p_mask)`；调 `0x0644DD40` 读排除掩码后取反 `7 & ~excl` |
| `get_tid` | `0x0672923E` | `(ID *p_tskid)`；读当前运行线程对应 μITRON TID |
| `ref_tsk` / `ref_tst` | `0x0648D0B4` / `0x0659CD40` | `(ID tid, T_RTSK/T_RTST *pk)`；查询状态（查 `0x00020040[0..2]` 判 `TTS_RUN=1`）与优先级 |
| 任务自然退出壳 | `0x06403068`（退出段 `0x0640308A`） | `_tx_thread_shell_entry`：固件**未链接 `del_tsk` / `exd_tsk`**；任务函数 `return` 后由 `0x0640308A` 清理并置回 `TTS_DMT` |

**B. 同步与 IPC 原语（SEM / FLG / DTQ / MBX / MTX — 44 个）**

| 类别 | API 名称与入口 VA | 备注 |
| :--- | :--- | :--- |
| **SEM**（9） | `cre_sem 0x065ED592`, `acre_sem 0x0681D73C`, `del_sem 0x067F41AC`, `sig_sem 0x066C2558`, `isig_sem 0x064CDB4C`, `wai_sem 0x066C23AC`, `pol_sem 0x067D1888`, `twai_sem 0x0677BAE2`, `ref_sem 0x065B9524` | 阻塞/轮询/超时三者统一尾跳内部核 `0x0677B9C8(id, tmout)`（`-1`/`0`/`tmout`）；释放统一走 `0x066C2494` |
| **FLG**（10） | `cre_flg 0x065C8E4E`, `acre_flg 0x0656900C`, `del_flg 0x065C8EEC`, `set_flg 0x06576118`, `iset_flg 0x065490E0`, `clr_flg 0x0658DAE4`, `wai_flg 0x0657B8A4`, `pol_flg 0x066F2430`, `twai_flg 0x065B2480`, `ref_flg 0x065B3D24` | `set/iset` 走 `0x06575F58`；`wai/pol/twai` 走 `0x065B231C` |
| **DTQ**（13） | `cre_dtq 0x06412FBE`, `acre_dtq 0x06412EEC`, `del_dtq 0x0641318C`, **`snd_dtq 0x06738DE4`** (`tmout=-1`), **`psnd_dtq 0x0657B7F4`** (`tmout=0`!), **`ipsnd_dtq 0x065968D4`** (ISR `tmout=0`), **`tsnd_dtq 0x066F2716`** (`tmout`), `fsnd_dtq 0x068DAE44`, `ifsnd_dtq 0x068DAE88`, **`rcv_dtq 0x066EE184`** (`tmout=-1`), `prcv_dtq 0x065B94DC` (`tmout=0`), `trcv_dtq 0x06722E1C` (`tmout`), `ref_dtq 0x0656EDB4` | **【重大勘误】** `0x0657B7F4` 实为非阻塞 `psnd_dtq`（`movs r2, #0`），阻塞 `snd_dtq` 在 `0x06738DE4`；`0x066F2716` 实为 `tsnd_dtq`（非 `mbf` 且无 ×10 量化） |
| **MBX**（6） | `cre_mbx 0x063BF126`, `snd_mbx 0x0652FCE4` (`→ 0x0652FBF8`), `rcv_mbx 0x06536248` (`tmout=-1`), `prcv_mbx 0x065494DC` (`tmout=0`), `trcv_mbx 0x06530C82` (`→ 0x06530B54`), `ref_mbx 0x0656D3AC` | 消息指针链表邮箱 |
| **MTX**（6） | `cre_mtx 0x063BF310`, `loc_mtx 0x065B628C` (`tmout=-1`), `ploc_mtx 0x064C0B84` (`tmout=0`), `tloc_mtx 0x0649CA0E` (`tmout`), `unl_mtx 0x065B62C8`, `ref_mtx 0x0657DF4C` | 支持 `TA_TPRI=1` / `TA_INHERIT=2` / `TA_CEILING=3` |

**C. 内存池、周期/闹钟定时器与中断登记（25 个）**

| 类别 | API 名称与入口 VA | 备注 |
| :--- | :--- | :--- |
| **MPF**（9） | `cre_mpf 0x064130DE`, `acre_mpf 0x0654670C`, `del_mpf 0x0654679C`, `get_mpf 0x0659CCF8` (`tmout=-1`), `pget_mpf 0x0656ED6C` (`tmout=0`), `ipget_mpf 0x0651EAA8` (ISR `tmout=0`), `tget_mpf 0x0677581C`, `rel_mpf 0x065A2BE8`, `ref_mpf 0x0657B834` | `get/pget/tget` 统一走 `0x067756E4` |
| **MPL**（6） | `cre_mpl 0x063BF23C`, `get_mpl 0x0646C5BC` (`tmout=-1`), `pget_mpl 0x0658B7D0` (`tmout=0`), `tget_mpl 0x0646C756`, `rel_mpl 0x06554E9C`, `ref_mpl 0x0646A1E4` | 最小池大小 `0x64` B；底层走 `0x0646C608` |
| **CYC**（5） | `cre_cyc 0x063BF03E`, `del_cyc 0x0671AAA0`, `sta_cyc 0x0651D76C`, `stp_cyc 0x0647C1AC`, `ref_cyc 0x0647C12C` | 周期定时器（`+0x50` 启停位） |
| **ALM**（4） | `cre_alm 0x063BEEEE`, `sta_alm 0x0656EE3C`, `stp_alm 0x0657A278`, `ref_alm 0x064DE474` | 单次闹钟（`sta_alm`/`stp_alm` 不拒 ISR） |
| **INH / 锁** | `def_inh 0x065DD09C`, `irq_dispatch 0x065DD080`, `res_lock 0x0668076C`, `res_unlock 0x066807E4` | CPU/调度锁状态位于 `0x08AB4E7C` (`dis_dsp` 标志)、`0x08AB4E80` (`loc_cpu` 标志)、`0x08AB4E68`（内核临界区深度）；OSAL 全局临界区统一直接调用 `_tx_thread_smp_protect (0x068F8CB4)` / `unprotect (0x068F8D44)` |

**D. Cache 维护与 Libc 原语（注意 ARM32 vs Thumb-2 ISA 差异！）**

| 函数 | 入口 VA | ISA | 签名与实现实证 |
| :--- | :---: | :-: | :--- |
| `dcache_clean_inv_range` | `0x0640FDC8` | Thumb | `(void *addr, uint32_t len)`：`mcr p15, 0, r0, c7, c14, 1` (**`DCCIMVAC`**) + `dmb sy`（全固件**无纯 `DCIMVAC` `c7,c6,1`**，DMA 读前统一用 Clean+Inv） |
| `dcache_clean_inv_all` | `0x0640FE02` | Thumb | `(void)`：读 `CLIDR`/`CCSIDR` 遍历全级 Set/Way 执行 **`DCCISW`** (`c7, c14, 2`) + `dsb/isb/dmb` |
| `dcache_clean_inv_level` | `0x0640FEB2` | Thumb | `(uint32_t level)`：单级 **`DCCISW`** (`c7, c14, 2`) |
| `dcache_clean_range` | `0x0640FF3C` | Thumb | `(void *addr, uint32_t len)`：`mcr p15, 0, r0, c7, c10, 1` (**`DCCMVAC`**) + `dmb sy` |
| `dcache_clean_all` | `0x0640FF76` | Thumb | `(void)`：全级 Set/Way **`DCCSW`** (`c7, c10, 2`) |
| `icache_inv_all` | `0x06410026` | Thumb | `(void)`：`dsb sy` + **`ICIALLU`** (`c7, c5, 0`) + **`BPIALL`** (`c7, c5, 6`) + `dsb/isb/dmb` |
| `memcpy` (`__aeabi_memcpy`) | `0x066C259C` | **ARM32** | `(void *dst, const void *src, size_t n)`；带 `pld [r1, #0x80]` 预取（Thumb 调需 `BLX`，偶数地址） |
| `memcpy_small` (`__aeabi_memcpy4/byte`) | `0x066C22B4` | **ARM32** | `(void *dst, const void *src, size_t n)`；短块/非对齐优化版 |
| **`memclr` (`__aeabi_memclr`)** | `0x066C261C` | **ARM32** | **`(void *dst, size_t n)`**（两参清零！使用 NEON `vdup.32 q0/q1, #0; vstmiahs r0!, {d0-d3}`） |
| `strcmp` | `0x066BDD24` | **ARM32** | `(const char *a, const char *b)`；4 字节对齐字比较加速 |
| `memcmp` | `0x0672D660` | Thumb | `(const void *a, const void *b, size_t n)` |
| `sprintf` | `0x066C2284` | Thumb | `(char *buf, const char *fmt, ...)` |

---

## 二、完整 RTOS 任务目录（全部 287 个任务）与核心 IPC ID 表 `[反汇编]`

### 2.1 静态创建总览与 `rodata_rtos_id_tables`（`0x06F48EB0..0x06F49900`）

- 全部 **287 个任务**（`TID 1..287`）、346 信号量、144 事件标志、280 DTQ、20 MBX、92 MPF、19 MPL、10 CYC、41 ALM、96 MTX 及 448 路中断处理函数均在单一函数 **`tx_application_define`（`0x063B015C..0x063BA880`）** 中静态创建。
- 全部 **134 次**静态 CPU 亲和性绑定位于 **`0x063BA886..0x063BAD14`**（由 `uiTSK001` 在 `0x063C88EA` 调用）：
  - 仅 CPU0 (`0x1`)：**7** 任务；仅 CPU1 (`0x2`)：**89** 任务；仅 CPU2 (`0x4`)：**38** 任务；三核任意 (`0x7`)：**153** 任务。
- 入口域分布：`program` **199** 个、`postboot3` **72** 个、`postboot5` **9** 个、`postboot1` **7** 个。
- 静态任务栈总占用：**`3,680,000 B`（`3.51 MiB`）**，分布在 `0x099B1620..0x0A048F98`（与 DTQ/MPF/MPL 静态缓冲区交错排布）。
- **`0x06F48EB0..0x06F49900` 四段 ID 表**：
  - `0x06F48EB0`（259 项 `u32`）：`TID` 列表（`5, 7..287`，排除 `1..4, 6, 16, 17, 23..26, 212, 220..234, 280` 共 28 个常驻/核心任务）。
  - `0x06F492BC`（278 项 `u32`）：`SEMID` 列表（`2, 4..346`）。
  - `0x06F49714`（120 项 `u32`）：`FLGID` 列表（`2..142`）；紧邻其后的 **`0x06F498B4 = 124`**、**`0x06F498B8 = 125`** 为 Postboot 同步事件标志 ID。
  - `0x06F498F4`（3 项 `u32`）：`[1, 2, 3]`。

### 2.2 关键 DTQ 与 Event Flag 定义表

| 类型 | ID (Dec / Hex) | 属性 (`atr`) | 容量 / 初值 | 静态缓冲 VA | 核心用途 |
| :-: | :---: | :---: | :---: | :---: | :--- |
| **DTQ** | `17` (`0x011`) | `0` (`TA_TFIFO`) | `32` 槽 | `0x099CE3D0` | 底层驱动/音频/系统内部消息队列 |
| **DTQ** | `118` (`0x076`) | `0` (`TA_TFIFO`) | `56` 槽 | `0x09AE9BC8` | GUI ↔ `uiTSK066 (0x0675EF84)` 握手请求队列 |
| **DTQ** | `119` (`0x077`) | `0` (`TA_TFIFO`) | `32` 槽 | `0x09AE9CA8` | Sensor VD (IRQ 192/193) → `uiTSK067 (0x06705544)` mode `0x35` 帧同步队列 |
| **DTQ** | `277` (`0x115`) | `0` (`TA_TFIFO`) | `128` 槽 | `0x0A045F98` | 主 UI 事件/按键分发队列 → `uiTSK285 (0x06475DD4)` |
| **FLG** | `124` (`0x07C`) | `3` (`TA_TPRI\|TA_WMUL`) | `0x00000000` | — | **Postboot 加载触发门**（`0x06F498B4`）：`uiTSK001` 置位 `0x1/0x3/0x7/0xF/0x1F` 驱动 TID 254 顺序加载 `postboot1..5` |
| **FLG** | `125` (`0x07D`) | `3` (`TA_TPRI\|TA_WMUL`) | `0x00000000` | — | **Postboot 就绪屏障**（`0x06F498B8`）：TID 254 每完成一步置位，全 5 项完成后置 `0x7FFFFFFF` 解阻塞通道 4 |

### 2.3 全部 287 个 RTOS 任务完整清单（机器符号执行提取自 `0x063B015C..0x063BAD14`）

| TID | 名称 | 入口 VA (Thumb\|1) | 所属模块 | 优先级 | 栈大小 | CPU 亲和性 | 栈起始 VA | 属性 | 角色 / 说明 |
|---:|:---|:---:|:---:|---:|---:|:---:|:---:|:---:|:---|
|   1 | `uiTSK001` | `0x063C88AF` | `program` |   2 | `0x04A00` (18K) | Any (`0x7`) | `0x099B1620` | TA_ACT (`2`) | Early boot master (`uiTSK001`): affinity init (`0x063BA886`), DRAM pool init (`0x067E2E5C`), TID 254 launch, Ch3/Ch4 boot-key gate |
|   2 | `uiTSK002` | `0x063BE899` | `program` | 226 | `0x00400` (1K) | CPU0 (`0x1`) | `0x099B6020` | TA_ACT (`2`) | CPU0 Idle task (pinned CPU0, `0x063BE898`) |
|   3 | `uiTSK003` | `0x063BE899` | `program` | 227 | `0x00400` (1K) | CPU1 (`0x2`) | `0x099B6420` | TA_ACT (`2`) | CPU1 Idle task (pinned CPU1, `0x063BE898`) |
|   4 | `uiTSK004` | `0x063BE899` | `program` | 228 | `0x00400` (1K) | CPU2 (`0x4`) | `0x099B6820` | TA_ACT (`2`) | CPU2 Idle task (pinned CPU2, `0x063BE898`) |
|   5 | `uiTSK005` | `0x067E3683` | `program` |  90 | `0x01000` (4K) | Any (`0x7`) | `0x099B6C20` | `0` | DRAM/system manager worker |
|   6 | `uiTSK006` | `0x067F40B1` | `program` | 197 | `0x01000` (4K) | Any (`0x7`) | `0x099B7C20` | `0` | Core system watchdog / low-pri service (excluded from 259-task suspend list) |
|   7 | `uiTSK007` | `0x0656ECF1` | `program` |  21 | `0x00800` (2K) | Any (`0x7`) | `0x099B8C38` | `0` | `program` task |
|   8 | `uiTSK008` | `0x0648F4ED` | `program` |   8 | `0x00400` (1K) | Any (`0x7`) | `0x099B9438` | `0` | UART RX/TX task A (Ch4 kept-alive) |
|   9 | `uiTSK009` | `0x0648F401` | `program` |   9 | `0x00400` (1K) | Any (`0x7`) | `0x099B9838` | `0` | UART RX/TX task B (Ch4 kept-alive) |
|  10 | `uiTSK010` | `0x06890C2D` | `program` |  38 | `0x00800` (2K) | Any (`0x7`) | `0x099B9C38` | `0` | CDU JPEG hardware encoder CH0 worker |
|  11 | `uiTSK011` | `0x063BE8B5` | `program` |  39 | `0x00800` (2K) | Any (`0x7`) | `0x099BA438` | `0` | CDU JPEG hardware encoder CH1 / still worker |
|  12 | `uiTSK012` | `0x06483061` | `program` | 151 | `0x00800` (2K) | Any (`0x7`) | `0x099BACD8` | `0` | `program` task |
|  13 | `uiTSK013` | `0x0648FCDB` | `program` |  17 | `0x00800` (2K) | Any (`0x7`) | `0x099BB4D8` | `0` | `program` task |
|  14 | `uiTSK014` | `0x0648FD19` | `program` |  24 | `0x00800` (2K) | Any (`0x7`) | `0x099BBCD8` | `0` | `program` task |
|  15 | `uiTSK015` | `0x063BEB97` | `program` | 106 | `0x00C00` (3K) | Any (`0x7`) | `0x099C6CD8` | `0` | `program` task |
|  16 | `uiTSK016` | `0x063BD897` | `program` | 223 | `0x01000` (4K) | Any (`0x7`) | `0x099C8A58` | `0` | Core background idle/monitor (excluded from 259-task list) |
|  17 | `uiTSK017` | `0x063BD89B` | `program` | 224 | `0x01000` (4K) | Any (`0x7`) | `0x099C9A58` | `0` | Core background idle/monitor (excluded from 259-task list) |
|  18 | `uiTSK018` | `0x0647E83F` | `program` | 108 | `0x02800` (10K) | Any (`0x7`) | `0x099CC278` | `0` | Main EGL 1.4 / OpenVG 1.1 GUI renderer (`uiTSK018`) |
|  19 | `uiTSK019` | `0x06598E4F` | `program` |  43 | `0x00A00` (2K) | Any (`0x7`) | `0x099CEB78` | `0` | `program` task |
|  20 | `uiTSK020` | `0x0646E3A7` | `program` | 152 | `0x00C00` (3K) | Any (`0x7`) | `0x099CF578` | `0` | `program` task |
|  21 | `uiTSK021` | `0x064783EB` | `program` |  26 | `0x00A00` (2K) | Any (`0x7`) | `0x099D0190` | `0` | `program` task |
|  22 | `uiTSK022` | `0x06485025` | `program` | 107 | `0x00C00` (3K) | Any (`0x7`) | `0x099D0C10` | `0` | `program` task |
|  23 | `uiTSK023` | `0x06490439` | `program` |  54 | `0x00C00` (3K) | Any (`0x7`) | `0x099D1810` | `0` | Core hardware/SD/boot service (excluded from 259-task list) |
|  24 | `uiTSK024` | `0x063BBBC3` | `program` | 145 | `0x00C00` (3K) | Any (`0x7`) | `0x099D2410` | `0` | Core hardware/SD/boot service (excluded from 259-task list) |
|  25 | `uiTSK025` | `0x064916E1` | `program` | 147 | `0x00C00` (3K) | Any (`0x7`) | `0x099D3010` | `0` | Core hardware/SD/boot service (excluded from 259-task list) |
|  26 | `uiTSK026` | `0x06491C4D` | `program` | 146 | `0x00800` (2K) | Any (`0x7`) | `0x099D3C10` | `0` | Core hardware/SD/boot service (excluded from 259-task list) |
|  27 | `uiTSK027` | `0x0651CFF1` | `program` | 111 | `0x00800` (2K) | Any (`0x7`) | `0x099D5DF8` | `0` | `program` task |
|  28 | `uiTSK028` | `0x0649E6C7` | `program` | 109 | `0x00800` (2K) | Any (`0x7`) | `0x099D6678` | `0` | `program` task |
|  29 | `uiTSK029` | `0x0648E3F7` | `program` |  45 | `0x00800` (2K) | Any (`0x7`) | `0x099D6EF8` | `0` | `program` task |
|  30 | `uiTSK030` | `0x067F3C21` | `program` | 144 | `0x04400` (17K) | Any (`0x7`) | `0x099D76F8` | `0` | `program` task |
|  31 | `uiTSK031` | `0x064CBED9` | `program` |  10 | `0x00800` (2K) | Any (`0x7`) | `0x099DBBC0` | `0` | `program` task |
|  32 | `uiTSK032` | `0x0644DA13` | `program` |  11 | `0x00800` (2K) | Any (`0x7`) | `0x099DC3C0` | `0` | `program` task |
|  33 | `uiTSK033` | `0x066CE107` | `program` |   6 | `0x00800` (2K) | Any (`0x7`) | `0x099DCC60` | `0` | `program` task |
|  34 | `uiTSK034` | `0x06563705` | `program` |  44 | `0x00800` (2K) | Any (`0x7`) | `0x099DD500` | `0` | `program` task |
|  35 | `uiTSK035` | `0x063BB721` | `program` |  53 | `0x00800` (2K) | Any (`0x7`) | `0x099DDD40` | `0` | `program` task |
|  36 | `uiTSK036` | `0x063BB1A5` | `program` | 104 | `0x06A00` (26K) | Any (`0x7`) | `0x099DE580` | `0` | `program` task |
|  37 | `uiTSK037` | `0x066DECE9` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x099E4F80` | `0` | `program` task |
|  38 | `uiTSK038` | `0x066DED03` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x099EDF80` | `0` | `program` task |
|  39 | `uiTSK039` | `0x066DED1F` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x099F6F80` | `0` | `program` task |
|  40 | `uiTSK040` | `0x066DED3B` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x099FFF80` | `0` | `program` task |
|  41 | `uiTSK041` | `0x066DED57` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A08F80` | `0` | `program` task |
|  42 | `uiTSK042` | `0x066DEDF5` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A11F80` | `0` | `program` task |
|  43 | `uiTSK043` | `0x066DEE0F` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A1AF80` | `0` | `program` task |
|  44 | `uiTSK044` | `0x066DEE2B` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A23F80` | `0` | `program` task |
|  45 | `uiTSK045` | `0x066DEE47` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A2CF80` | `0` | `program` task |
|  46 | `uiTSK046` | `0x066DEE63` | `program` | 105 | `0x09000` (36K) | Any (`0x7`) | `0x09A35F80` | `0` | `program` task |
|  47 | `uiTSK047` | `0x07914FE1` | `postboot3` | 112 | `0x03E00` (15K) | Any (`0x7`) | `0x09A7E658` | `0` | `postboot3` task |
|  48 | `uiTSK048` | `0x07893377` | `postboot3` | 195 | `0x06200` (24K) | Any (`0x7`) | `0x09A82458` | `0` | `postboot3` task |
|  49 | `uiTSK049` | `0x0783FC85` | `postboot3` | 196 | `0x05400` (21K) | Any (`0x7`) | `0x09A88658` | `0` | `postboot3` task |
|  50 | `uiTSK050` | `0x0783D967` | `postboot3` | 209 | `0x05400` (21K) | Any (`0x7`) | `0x09A8DA58` | `0` | `postboot3` task |
|  51 | `uiTSK051` | `0x077074D3` | `postboot3` | 210 | `0x05400` (21K) | Any (`0x7`) | `0x09A92E58` | `0` | `postboot3` task |
|  52 | `uiTSK052` | `0x0675AD27` | `program` |  33 | `0x05000` (20K) | Any (`0x7`) | `0x09A9C628` | `0` | `program` task |
|  53 | `uiTSK053` | `0x063BE81D` | `program` |  37 | `0x00400` (1K) | Any (`0x7`) | `0x09AA1628` | `0` | `program` task |
|  54 | `uiTSK054` | `0x063BE6FD` | `program` |  33 | `0x05000` (20K) | Any (`0x7`) | `0x09AA1A28` | `0` | `program` task |
|  55 | `uiTSK055` | `0x063BE5F9` | `program` |  37 | `0x05000` (20K) | Any (`0x7`) | `0x09AA6A28` | `0` | `program` task |
|  56 | `uiTSK056` | `0x0677A3C7` | `program` |  40 | `0x00800` (2K) | Any (`0x7`) | `0x09AABA28` | `0` | `program` task |
|  57 | `uiTSK057` | `0x063BD7D1` | `program` |  41 | `0x00800` (2K) | Any (`0x7`) | `0x09AAC228` | `0` | `program` task |
|  58 | `uiTSK058` | `0x063BD7A9` | `program` |  32 | `0x00C00` (3K) | Any (`0x7`) | `0x09AACA28` | `0` | `program` task |
|  59 | `uiTSK059` | `0x064AAA27` | `program` |  34 | `0x00800` (2K) | Any (`0x7`) | `0x09AAD628` | `0` | `program` task |
|  60 | `uiTSK060` | `0x064AAD01` | `program` |  34 | `0x00800` (2K) | Any (`0x7`) | `0x09AADE28` | `0` | `program` task |
|  61 | `uiTSK061` | `0x064AADC5` | `program` |  34 | `0x00800` (2K) | Any (`0x7`) | `0x09AAE628` | `0` | `program` task |
|  62 | `uiTSK062` | `0x064AAEEB` | `program` |  34 | `0x00800` (2K) | Any (`0x7`) | `0x09AAEE28` | `0` | `program` task |
|  63 | `uiTSK063` | `0x063BCC7F` | `program` |  34 | `0x00800` (2K) | Any (`0x7`) | `0x09AAF628` | `0` | `program` task |
|  64 | `uiTSK064` | `0x063BDABF` | `program` | 204 | `0x00E00` (3K) | Any (`0x7`) | `0x09AAFE28` | `0` | `program` task |
|  65 | `uiTSK065` | `0x0681EE9D` | `program` | 218 | `0x0C000` (48K) | Any (`0x7`) | `0x09AC0A28` | `0` | Firmware Updater / UPD-v2 worker (48 KiB stack, `0x0681EE9C`) |
|  66 | `uiTSK066` | `0x0675EF85` | `program` |  56 | `0x02600` (9K) | Any (`0x7`) | `0x09ACCA48` | `0` | GUI/AVIO handshake worker (DTQ `0x76` → `0x115`, `0x0675EF84`) |
|  67 | `uiTSK067` | `0x06705545` | `program` |  22 | `0x07800` (30K) | Any (`0x7`) | `0x09ACF048` | `0` | Sensor VD mode `0x35` worker (IRQ 192/193 → DTQ `0x77`, `0x06705544`) |
|  68 | `uiTSK068` | `0x063BAE95` | `program` |  55 | `0x02600` (9K) | Any (`0x7`) | `0x09AD6848` | `0` | `program` task |
|  69 | `uiTSK069` | `0x06562F8D` | `program` | 198 | `0x02E00` (11K) | Any (`0x7`) | `0x09AD8E48` | `0` | `program` task |
|  70 | `uiTSK070` | `0x0677A8B5` | `program` |  18 | `0x02000` (8K) | Any (`0x7`) | `0x09ADBC48` | `0` | `program` task |
|  71 | `uiTSK071` | `0x06794B5B` | `program` | 199 | `0x02000` (8K) | Any (`0x7`) | `0x09ADDC48` | `0` | `program` task |
|  72 | `uiTSK072` | `0x06794B6F` | `program` | 199 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09ADFC48` | `0` | `program` task |
|  73 | `uiTSK073` | `0x06794B83` | `program` | 199 | `0x02000` (8K) | CPU2 (`0x4`) | `0x09AE1C48` | `0` | `program` task |
|  74 | `uiTSK074` | `0x0651E045` | `program` |  28 | `0x04800` (18K) | Any (`0x7`) | `0x09AE3C48` | `0` | `program` task |
|  75 | `uiTSK075` | `0x0678522F` | `program` |  65 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09AE8448` | `0` | `program` task |
|  76 | `uiTSK076` | `0x063BDE09` | `program` |  66 | `0x02000` (8K) | Any (`0x7`) | `0x09AEA448` | `0` | `program` task |
|  77 | `uiTSK077` | `0x063C90A5` | `program` |  74 | `0x02000` (8K) | Any (`0x7`) | `0x09AECF48` | `0` | `program` task |
|  78 | `uiTSK078` | `0x063BD871` | `program` |  75 | `0x02000` (8K) | Any (`0x7`) | `0x09AEEF48` | `0` | `program` task |
|  79 | `uiTSK079` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09AF0F88` | `0` | `program` task |
|  80 | `uiTSK080` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09AF4F88` | `0` | `program` task |
|  81 | `uiTSK081` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09AF8F88` | `0` | `program` task |
|  82 | `uiTSK082` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09AFCF88` | `0` | `program` task |
|  83 | `uiTSK083` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B00F88` | `0` | `program` task |
|  84 | `uiTSK084` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B04F88` | `0` | `program` task |
|  85 | `uiTSK085` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B08F88` | `0` | `program` task |
|  86 | `uiTSK086` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B0CF88` | `0` | `program` task |
|  87 | `uiTSK087` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B10F88` | `0` | `program` task |
|  88 | `uiTSK088` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B14F88` | `0` | `program` task |
|  89 | `uiTSK089` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B18F88` | `0` | `program` task |
|  90 | `uiTSK090` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B1CF88` | `0` | `program` task |
|  91 | `uiTSK091` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B20F88` | `0` | `program` task |
|  92 | `uiTSK092` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B24F88` | `0` | `program` task |
|  93 | `uiTSK093` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B28F88` | `0` | `program` task |
|  94 | `uiTSK094` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B2CF88` | `0` | `program` task |
|  95 | `uiTSK095` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B30F88` | `0` | `program` task |
|  96 | `uiTSK096` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B34F88` | `0` | `program` task |
|  97 | `uiTSK097` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B38F88` | `0` | `program` task |
|  98 | `uiTSK098` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B3CF88` | `0` | `program` task |
|  99 | `uiTSK099` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B40F88` | `0` | `program` task |
| 100 | `uiTSK100` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B44F88` | `0` | `program` task |
| 101 | `uiTSK101` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B48F88` | `0` | `program` task |
| 102 | `uiTSK102` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B4CF88` | `0` | `program` task |
| 103 | `uiTSK103` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B50F88` | `0` | `program` task |
| 104 | `uiTSK104` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B54F88` | `0` | `program` task |
| 105 | `uiTSK105` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B58F88` | `0` | `program` task |
| 106 | `uiTSK106` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B5CF88` | `0` | `program` task |
| 107 | `uiTSK107` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B60F88` | `0` | `program` task |
| 108 | `uiTSK108` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B64F88` | `0` | `program` task |
| 109 | `uiTSK109` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B68F88` | `0` | `program` task |
| 110 | `uiTSK110` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B6CF88` | `0` | `program` task |
| 111 | `uiTSK111` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B70F88` | `0` | `program` task |
| 112 | `uiTSK112` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B74F88` | `0` | `program` task |
| 113 | `uiTSK113` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B78F88` | `0` | `program` task |
| 114 | `uiTSK114` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B7CF88` | `0` | `program` task |
| 115 | `uiTSK115` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B80F88` | `0` | `program` task |
| 116 | `uiTSK116` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B84F88` | `0` | `program` task |
| 117 | `uiTSK117` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B88F88` | `0` | `program` task |
| 118 | `uiTSK118` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B8CF88` | `0` | `program` task |
| 119 | `uiTSK119` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B90F88` | `0` | `program` task |
| 120 | `uiTSK120` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B94F88` | `0` | `program` task |
| 121 | `uiTSK121` | `0x06664FE1` | `program` |   2 | `0x04000` (16K) | Any (`0x7`) | `0x09B98F88` | `0` | `program` task |
| 122 | `uiTSK122` | `0x0676B7F3` | `program` |  62 | `0x01000` (4K) | CPU0 (`0x1`) | `0x09B9CF88` | `0` | `program` task |
| 123 | `uiTSK123` | `0x06546BAD` | `program` | 205 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09B9DF88` | `0` | `program` task |
| 124 | `uiTSK124` | `0x06546BE3` | `program` | 205 | `0x02000` (8K) | CPU2 (`0x4`) | `0x09B9FF88` | `0` | `program` task |
| 125 | `uiTSK125` | `0x067C0651` | `program` |  63 | `0x01000` (4K) | CPU0 (`0x1`) | `0x09BA1F88` | `0` | `program` task |
| 126 | `uiTSK126` | `0x067F033D` | `program` | 206 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09BA2F88` | `0` | `program` task |
| 127 | `uiTSK127` | `0x063C9FAF` | `program` |  64 | `0x01000` (4K) | CPU0 (`0x1`) | `0x09BA4F88` | `0` | `program` task |
| 128 | `uiTSK128` | `0x063CA0ED` | `program` | 208 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09BA5F88` | `0` | `program` task |
| 129 | `uiTSK129` | `0x067E2C97` | `program` |  86 | `0x01000` (4K) | Any (`0x7`) | `0x09BA7FC8` | `0` | `program` task |
| 130 | `uiTSK130` | `0x06787879` | `program` |  85 | `0x01000` (4K) | Any (`0x7`) | `0x09BA8FC8` | `0` | `program` task |
| 131 | `uiTSK131` | `0x067C1BB9` | `program` |  83 | `0x01000` (4K) | Any (`0x7`) | `0x09BA9FC8` | `0` | `program` task |
| 132 | `uiTSK132` | `0x067C1DA7` | `program` |  81 | `0x01000` (4K) | Any (`0x7`) | `0x09BAAFC8` | `0` | `program` task |
| 133 | `uiTSK133` | `0x067C29BD` | `program` |  79 | `0x01000` (4K) | Any (`0x7`) | `0x09BABFC8` | `0` | `program` task |
| 134 | `uiTSK134` | `0x067E8AC7` | `program` |  78 | `0x01000` (4K) | Any (`0x7`) | `0x09BACFC8` | `0` | `program` task |
| 135 | `uiTSK135` | `0x063BB10B` | `program` |  73 | `0x01000` (4K) | Any (`0x7`) | `0x09BAE108` | `0` | `program` task |
| 136 | `uiTSK136` | `0x0673CC47` | `program` |  72 | `0x01000` (4K) | Any (`0x7`) | `0x09BAF108` | `0` | `program` task |
| 137 | `uiTSK137` | `0x063C5591` | `program` |  71 | `0x01000` (4K) | Any (`0x7`) | `0x09BB0108` | `0` | `program` task |
| 138 | `uiTSK138` | `0x063C5599` | `program` |  70 | `0x01000` (4K) | Any (`0x7`) | `0x09BB1108` | `0` | `program` task |
| 139 | `uiTSK139` | `0x063C55A1` | `program` |  69 | `0x01000` (4K) | Any (`0x7`) | `0x09BB2108` | `0` | `program` task |
| 140 | `uiTSK140` | `0x067E8F21` | `program` |  76 | `0x01000` (4K) | CPU0 (`0x1`) | `0x09BB3108` | `0` | `program` task |
| 141 | `uiTSK141` | `0x067E8F71` | `program` |  77 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09BB4108` | `0` | `program` task |
| 142 | `uiTSK142` | `0x063C9A73` | `program` | 202 | `0x02000` (8K) | CPU0 (`0x1`) | `0x09BB5108` | `0` | `program` task |
| 143 | `uiTSK143` | `0x063C9AA3` | `program` | 203 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09BB7108` | `0` | `program` task |
| 144 | `uiTSK144` | `0x063C9AD3` | `program` | 225 | `0x02000` (8K) | CPU2 (`0x4`) | `0x09BB9108` | `0` | `program` task |
| 145 | `uiTSK145` | `0x067BDD9B` | `program` |  68 | `0x01000` (4K) | Any (`0x7`) | `0x09BBB108` | `0` | `program` task |
| 146 | `uiTSK146` | `0x067BDDD1` | `program` |  67 | `0x01000` (4K) | Any (`0x7`) | `0x09BBC108` | `0` | `program` task |
| 147 | `uiTSK147` | `0x067CE31D` | `program` | 160 | `0x01000` (4K) | CPU0 (`0x1`) | `0x09BBD108` | `0` | `program` task |
| 148 | `uiTSK148` | `0x067CE33F` | `program` | 161 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09BBE108` | `0` | `program` task |
| 149 | `uiTSK149` | `0x063BCF7B` | `program` |  87 | `0x01000` (4K) | Any (`0x7`) | `0x09BBF148` | `0` | `program` task |
| 150 | `uiTSK150` | `0x063BCFF5` | `program` |  88 | `0x02000` (8K) | Any (`0x7`) | `0x09BC0148` | `0` | `program` task |
| 151 | `uiTSK151` | `0x063BD339` | `program` |  89 | `0x01000` (4K) | Any (`0x7`) | `0x09BC2148` | `0` | `program` task |
| 152 | `uiTSK152` | `0x067D0A1D` | `program` | 197 | `0x01000` (4K) | Any (`0x7`) | `0x09BC3148` | `0` | `program` task |
| 153 | `uiTSK153` | `0x063BD52F` | `program` | 213 | `0x01000` (4K) | Any (`0x7`) | `0x09BC4148` | `0` | `program` task |
| 154 | `uiTSK154` | `0x06797535` | `program` |  93 | `0x01000` (4K) | Any (`0x7`) | `0x09BC5148` | `0` | `program` task |
| 155 | `uiTSK155` | `0x0726701D` | `postboot1` |  96 | `0x06600` (25K) | Any (`0x7`) | `0x09BC6148` | `0` | `postboot1` GUI/OSD worker (`0x0726701C`) |
| 156 | `uiTSK156` | `0x07F768B5` | `postboot5` | 103 | `0x07A00` (30K) | Any (`0x7`) | `0x09BCC758` | `0` | `postboot5` PTP/USB/update worker (`0x07F768B4`) |
| 157 | `uiTSK157` | `0x07F7686D` | `postboot5` | 102 | `0x04200` (16K) | Any (`0x7`) | `0x09BD4158` | `0` | `postboot5` PTP/USB/update worker (`0x07F7686C`) |
| 158 | `uiTSK158` | `0x064AB95D` | `program` |  16 | `0x02000` (8K) | Any (`0x7`) | `0x09BD8520` | `0` | `program` task |
| 159 | `uiTSK159` | `0x064AB997` | `program` |  15 | `0x02000` (8K) | Any (`0x7`) | `0x09BDA520` | `0` | `program` task |
| 160 | `uiTSK160` | `0x064AB983` | `program` |  15 | `0x02000` (8K) | Any (`0x7`) | `0x09BDC520` | `0` | `program` task |
| 161 | `uiTSK161` | `0x064AB96B` | `program` |  15 | `0x02000` (8K) | Any (`0x7`) | `0x09BDE520` | `0` | `program` task |
| 162 | `uiTSK162` | `0x064AB9EB` | `program` | 201 | `0x02000` (8K) | Any (`0x7`) | `0x09BE0520` | `0` | `program` task |
| 163 | `uiTSK163` | `0x067AFC2D` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE2520` | `0` | `program` task |
| 164 | `uiTSK164` | `0x067AFC45` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE2D20` | `0` | `program` task |
| 165 | `uiTSK165` | `0x067AFC5D` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE3520` | `0` | `program` task |
| 166 | `uiTSK166` | `0x067AFC75` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE3D20` | `0` | `program` task |
| 167 | `uiTSK167` | `0x067AFC8D` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE4520` | `0` | `program` task |
| 168 | `uiTSK168` | `0x067AFCA5` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE4D20` | `0` | `program` task |
| 169 | `uiTSK169` | `0x067AFCBD` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE5520` | `0` | `program` task |
| 170 | `uiTSK170` | `0x067AFCD5` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE5D20` | `0` | `program` task |
| 171 | `uiTSK171` | `0x067AFCED` | `program` |  14 | `0x00800` (2K) | Any (`0x7`) | `0x09BE6520` | `0` | `program` task |
| 172 | `uiTSK172` | `0x066DFBDB` | `program` | 207 | `0x00800` (2K) | Any (`0x7`) | `0x09BE6D20` | `0` | `program` task |
| 173 | `uiTSK173` | `0x063BBC61` | `program` | 162 | `0x04000` (16K) | Any (`0x7`) | `0x09BE7540` | `0` | `program` task |
| 174 | `uiTSK174` | `0x0658B6B9` | `program` | 129 | `0x00800` (2K) | CPU1 (`0x2`) | `0x09BEB8D0` | `0` | `program` task |
| 175 | `uiTSK175` | `0x064C587B` | `program` | 124 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09BEC450` | `0` | `program` task |
| 176 | `uiTSK176` | `0x063BE38D` | `program` | 126 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09BF67D0` | `0` | `program` task |
| 177 | `uiTSK177` | `0x0787EDC3` | `postboot3` |  48 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C007D0` | `0` | `postboot3` task |
| 178 | `uiTSK178` | `0x07890F2B` | `postboot3` |  25 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C01810` | `0` | `postboot3` task |
| 179 | `uiTSK179` | `0x07890F93` | `postboot3` |  25 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C02810` | `0` | `postboot3` task |
| 180 | `uiTSK180` | `0x077083AD` | `postboot3` | 122 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09C03810` | `0` | `postboot3` task |
| 181 | `uiTSK181` | `0x077DE793` | `postboot3` | 123 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C05810` | `0` | `postboot3` task |
| 182 | `uiTSK182` | `0x077083DB` | `postboot3` | 105 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09C06810` | `0` | `postboot3` task |
| 183 | `uiTSK183` | `0x07786D69` | `postboot3` | 130 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C08810` | `0` | `postboot3` task |
| 184 | `uiTSK184` | `0x077BD241` | `postboot3` | 130 | `0x03800` (14K) | CPU1 (`0x2`) | `0x09C09810` | `0` | `postboot3` task |
| 185 | `uiTSK185` | `0x077084B9` | `postboot3` | 131 | `0x04400` (17K) | CPU1 (`0x2`) | `0x09C0D010` | `0` | `postboot3` task |
| 186 | `uiTSK186` | `0x0770843D` | `postboot3` | 173 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C11410` | `0` | `postboot3` task |
| 187 | `uiTSK187` | `0x07786DC5` | `postboot3` | 105 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C12410` | `0` | `postboot3` task |
| 188 | `uiTSK188` | `0x07709EF9` | `postboot3` | 122 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C13410` | `0` | `postboot3` task |
| 189 | `uiTSK189` | `0x07709F11` | `postboot3` | 122 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C14410` | `0` | `postboot3` task |
| 190 | `uiTSK190` | `0x07709F29` | `postboot3` | 122 | `0x04400` (17K) | CPU1 (`0x2`) | `0x09C15410` | `0` | `postboot3` task |
| 191 | `uiTSK191` | `0x07709F41` | `postboot3` | 122 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C19810` | `0` | `postboot3` task |
| 192 | `uiTSK192` | `0x07709F59` | `postboot3` | 122 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C1A810` | `0` | `postboot3` task |
| 193 | `uiTSK193` | `0x07709F71` | `postboot3` | 122 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09C1B810` | `0` | `postboot3` task |
| 194 | `uiTSK194` | `0x07709B39` | `postboot3` | 174 | `0x04400` (17K) | CPU1 (`0x2`) | `0x09E3A9D0` | `0` | `postboot3` task |
| 195 | `uiTSK195` | `0x077246AB` | `postboot3` | 175 | `0x04400` (17K) | CPU1 (`0x2`) | `0x09E3EDD0` | `0` | `postboot3` task |
| 196 | `uiTSK196` | `0x077085E3` | `postboot3` | 176 | `0x12400` (73K) | CPU1 (`0x2`) | `0x09E431D0` | `0` | `postboot3` VCL/CFS primary controller (73 KiB stack — largest in system!) |
| 197 | `uiTSK197` | `0x078BA061` | `postboot3` | 177 | `0x09400` (37K) | CPU1 (`0x2`) | `0x09E57A08` | `0` | `postboot3` task |
| 198 | `uiTSK198` | `0x078BA067` | `postboot3` | 178 | `0x09400` (37K) | CPU1 (`0x2`) | `0x09E60E08` | `0` | `postboot3` task |
| 199 | `uiTSK199` | `0x078BA06D` | `postboot3` | 179 | `0x09400` (37K) | CPU1 (`0x2`) | `0x09E6A208` | `0` | `postboot3` task |
| 200 | `uiTSK200` | `0x078BA1AB` | `postboot3` | 119 | `0x05000` (20K) | CPU1 (`0x2`) | `0x09E9B6C8` | `0` | `postboot3` task |
| 201 | `uiTSK201` | `0x078D0119` | `postboot3` | 120 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09EB8708` | `0` | `postboot3` HEVC/VCL video pipeline worker #1 (40 KiB stack) |
| 202 | `uiTSK202` | `0x078D011D` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09EC2708` | `0` | `postboot3` HEVC/VCL video pipeline worker #2 (40 KiB stack) |
| 203 | `uiTSK203` | `0x078D0121` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09ECC708` | `0` | `postboot3` HEVC/VCL video pipeline worker #3 (40 KiB stack) |
| 204 | `uiTSK204` | `0x078D0125` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09ED6708` | `0` | `postboot3` HEVC/VCL video pipeline worker #4 (40 KiB stack) |
| 205 | `uiTSK205` | `0x078D0129` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09EE0708` | `0` | `postboot3` HEVC/VCL video pipeline worker #5 (40 KiB stack) |
| 206 | `uiTSK206` | `0x078D012D` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09EEA708` | `0` | `postboot3` HEVC/VCL video pipeline worker #6 (40 KiB stack) |
| 207 | `uiTSK207` | `0x078D0131` | `postboot3` | 121 | `0x0A000` (40K) | CPU1 (`0x2`) | `0x09EF4708` | `0` | `postboot3` HEVC/VCL video pipeline worker #7 (40 KiB stack) |
| 208 | `uiTSK208` | `0x0770764F` | `postboot3` | 117 | `0x08000` (32K) | CPU1 (`0x2`) | `0x09EFEE80` | `0` | `postboot3` task |
| 209 | `uiTSK209` | `0x0770793D` | `postboot3` |   5 | `0x00800` (2K) | CPU1 (`0x2`) | `0x09F08880` | `0` | `postboot3` task |
| 210 | `uiTSK210` | `0x078D4C6D` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F09080` | `0` | `postboot3` task |
| 211 | `uiTSK211` | `0x078D4C87` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0A080` | `0` | `postboot3` task |
| 212 | `uiTSK212` | `0x078D4C87` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0B080` | `0` | `postboot3` high-pri VCL/HLG worker (excluded from 259-task list) |
| 213 | `uiTSK213` | `0x078D4CD5` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0C080` | `0` | `postboot3` task |
| 214 | `uiTSK214` | `0x078D4CEF` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0D080` | `0` | `postboot3` task |
| 215 | `uiTSK215` | `0x078D4D09` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0E080` | `0` | `postboot3` task |
| 216 | `uiTSK216` | `0x078D4D23` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F0F080` | `0` | `postboot3` task |
| 217 | `uiTSK217` | `0x078D4C25` | `postboot3` | 118 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F10080` | `0` | `postboot3` task |
| 218 | `uiTSK218` | `0x078FFF1D` | `postboot3` |  46 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F11080` | `0` | `postboot3` task |
| 219 | `uiTSK219` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F13080` | `0` | `postboot3` task |
| 220 | `uiTSK220` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F15080` | `0` | `postboot3` shared worker pool #1 (`0x0790D210`, excluded from 259-task list) |
| 221 | `uiTSK221` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F17080` | `0` | `postboot3` shared worker pool #2 (`0x0790D210`, excluded from 259-task list) |
| 222 | `uiTSK222` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F19080` | `0` | `postboot3` shared worker pool #3 (`0x0790D210`, excluded from 259-task list) |
| 223 | `uiTSK223` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F1B080` | `0` | `postboot3` shared worker pool #4 (`0x0790D210`, excluded from 259-task list) |
| 224 | `uiTSK224` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F1D080` | `0` | `postboot3` shared worker pool #5 (`0x0790D210`, excluded from 259-task list) |
| 225 | `uiTSK225` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F1F080` | `0` | `postboot3` shared worker pool #6 (`0x0790D210`, excluded from 259-task list) |
| 226 | `uiTSK226` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F21080` | `0` | `postboot3` shared worker pool #7 (`0x0790D210`, excluded from 259-task list) |
| 227 | `uiTSK227` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F23080` | `0` | `postboot3` shared worker pool #8 (`0x0790D210`, excluded from 259-task list) |
| 228 | `uiTSK228` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F25080` | `0` | `postboot3` shared worker pool #9 (`0x0790D210`, excluded from 259-task list) |
| 229 | `uiTSK229` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F27080` | `0` | `postboot3` shared worker pool #10 (`0x0790D210`, excluded from 259-task list) |
| 230 | `uiTSK230` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F29080` | `0` | `postboot3` shared worker pool #11 (`0x0790D210`, excluded from 259-task list) |
| 231 | `uiTSK231` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F2B080` | `0` | `postboot3` shared worker pool #12 (`0x0790D210`, excluded from 259-task list) |
| 232 | `uiTSK232` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F2D080` | `0` | `postboot3` shared worker pool #13 (`0x0790D210`, excluded from 259-task list) |
| 233 | `uiTSK233` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F2F080` | `0` | `postboot3` shared worker pool #14 (`0x0790D210`, excluded from 259-task list) |
| 234 | `uiTSK234` | `0x0790D211` | `postboot3` | 118 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F31080` | `0` | `postboot3` shared worker pool #15 (`0x0790D210`, excluded from 259-task list) |
| 235 | `uiTSK235` | `0x07707F19` | `postboot3` | 116 | `0x02000` (8K) | CPU1 (`0x2`) | `0x09F393A8` | `0` | `postboot3` task |
| 236 | `uiTSK236` | `0x0770DDB9` | `postboot3` | 116 | `0x05400` (21K) | CPU1 (`0x2`) | `0x09F3B3A8` | `0` | `postboot3` task |
| 237 | `uiTSK237` | `0x078D4CA1` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F805E8` | `0` | `postboot3` task |
| 238 | `uiTSK238` | `0x078D4CBB` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F815E8` | `0` | `postboot3` task |
| 239 | `uiTSK239` | `0x078D4D3D` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F825E8` | `0` | `postboot3` task |
| 240 | `uiTSK240` | `0x078D4D57` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F835E8` | `0` | `postboot3` task |
| 241 | `uiTSK241` | `0x078D4D71` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F845E8` | `0` | `postboot3` task |
| 242 | `uiTSK242` | `0x078D4D8B` | `postboot3` |  49 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09F855E8` | `0` | `postboot3` task |
| 243 | `uiTSK243` | `0x0670EA51` | `program` |  13 | `0x04000` (16K) | CPU1 (`0x2`) | `0x09F86658` | `0` | `program` task |
| 244 | `uiTSK244` | `0x063BB821` | `program` | 216 | `0x04000` (16K) | CPU1 (`0x2`) | `0x09F8A658` | `0` | `program` task |
| 245 | `uiTSK245` | `0x063BB87D` | `program` | 215 | `0x04000` (16K) | CPU1 (`0x2`) | `0x09F8E668` | `0` | `program` task |
| 246 | `uiTSK246` | `0x063C5FF1` | `program` | 162 | `0x04000` (16K) | CPU1 (`0x2`) | `0x09F92678` | `0` | `program` task |
| 247 | `uiTSK247` | `0x063EAFA7` | `program` |  99 | `0x05000` (20K) | CPU1 (`0x2`) | `0x09F96688` | `0` | `program` task |
| 248 | `uiTSK248` | `0x063EAFA7` | `program` |  99 | `0x05000` (20K) | CPU1 (`0x2`) | `0x09F9B890` | `0` | `program` task |
| 249 | `uiTSK249` | `0x063EAFA7` | `program` |  99 | `0x05000` (20K) | CPU1 (`0x2`) | `0x09FA0A98` | `0` | `program` task |
| 250 | `uiTSK250` | `0x0656E75B` | `program` | 198 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09FA5CA0` | `0` | `program` task |
| 251 | `uiTSK251` | `0x067C1BD7` | `program` |  84 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09FA6CA0` | `0` | `program` task |
| 252 | `uiTSK252` | `0x067C1DC5` | `program` |  82 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09FA7CA0` | `0` | `program` task |
| 253 | `uiTSK253` | `0x067C29DB` | `program` |  80 | `0x01000` (4K) | CPU1 (`0x2`) | `0x09FA8CA0` | `0` | `program` task |
| 254 | `uiTSK254` | `0x0654908F` | `program` | 217 | `0x00800` (2K) | CPU2 (`0x4`) | `0x09FA9CA0` | `0` | Postboot 1..5 dynamic NAND loader & Event 124/125 Ch4 gate (`0x0654908E`) |
| 255 | `uiTSK255` | `0x063BF5BD` | `program` | 100 | `0x08000` (32K) | CPU2 (`0x4`) | `0x09FAA4A0` | `0` | `program` task |
| 256 | `uiTSK256` | `0x063BF5BD` | `program` | 100 | `0x08000` (32K) | CPU2 (`0x4`) | `0x09FB24A0` | `0` | `program` task |
| 257 | `uiTSK257` | `0x063BF5BD` | `program` | 100 | `0x08000` (32K) | CPU2 (`0x4`) | `0x09FBA4A0` | `0` | `program` task |
| 258 | `uiTSK258` | `0x063BF5BD` | `program` | 100 | `0x08000` (32K) | CPU2 (`0x4`) | `0x09FC24A0` | `0` | `program` task |
| 259 | `uiTSK259` | `0x063EAF47` | `program` | 114 | `0x05000` (20K) | CPU2 (`0x4`) | `0x09FCA5A0` | `0` | `program` task |
| 260 | `uiTSK260` | `0x063EAF47` | `program` | 114 | `0x05000` (20K) | CPU2 (`0x4`) | `0x09FCFEE0` | `0` | `program` task |
| 261 | `uiTSK261` | `0x063EAF47` | `program` | 114 | `0x05000` (20K) | CPU2 (`0x4`) | `0x09FD5820` | `0` | `program` task |
| 262 | `uiTSK262` | `0x063CA6FF` | `program` | 114 | `0x01000` (4K) | CPU2 (`0x4`) | `0x09FDB160` | `0` | `program` task |
| 263 | `uiTSK263` | `0x063BE2E9` | `program` | 114 | `0x01000` (4K) | CPU2 (`0x4`) | `0x09FDC160` | `0` | `program` task |
| 264 | `uiTSK264` | `0x0786488D` | `postboot3` | 172 | `0x09000` (36K) | CPU2 (`0x4`) | `0x09FDD160` | `0` | `postboot3` task |
| 265 | `uiTSK265` | `0x07267101` | `postboot1` | 181 | `0x00800` (2K) | CPU2 (`0x4`) | `0x09FE6160` | `0` | `postboot1` OSD/UI service (`0x07267100`) |
| 266 | `uiTSK266` | `0x064E0349` | `program` | 180 | `0x00800` (2K) | CPU2 (`0x4`) | `0x09FE6960` | `0` | `program` task |
| 267 | `uiTSK267` | `0x072847D5` | `postboot1` | 183 | `0x04000` (16K) | CPU2 (`0x4`) | `0x09FE7160` | `0` | `postboot1` OSD/UI service (`0x072847D4`) |
| 268 | `uiTSK268` | `0x07284635` | `postboot1` | 184 | `0x01000` (4K) | CPU2 (`0x4`) | `0x09FEB160` | `0` | `postboot1` OSD/UI service (`0x07284634`) |
| 269 | `uiTSK269` | `0x07293B43` | `postboot1` | 185 | `0x04000` (16K) | CPU2 (`0x4`) | `0x09FEC160` | `0` | `postboot1` OSD/UI service (`0x07293B42`) |
| 270 | `uiTSK270` | `0x0727CF9D` | `postboot1` | 182 | `0x05000` (20K) | CPU2 (`0x4`) | `0x09FF0320` | `0` | `postboot1` OSD/UI service (`0x0727CF9C`) |
| 271 | `uiTSK271` | `0x0736384F` | `postboot1` | 192 | `0x01000` (4K) | CPU2 (`0x4`) | `0x09FF5420` | `0` | `postboot1` OSD/FDL font/string service (`0x0736384E`) |
| 272 | `uiTSK272` | `0x07F0E091` | `postboot5` | 168 | `0x06500` (25K) | CPU2 (`0x4`) | `0x09FF6420` | `0` | `postboot5` GOT/network/PTP service (`0x07F0E090`) |
| 273 | `uiTSK273` | `0x07F20F65` | `postboot5` | 169 | `0x04000` (16K) | CPU2 (`0x4`) | `0x09FFEDA0` | `0` | `postboot5` GOT/network/PTP service (`0x07F20F64`) |
| 274 | `uiTSK274` | `0x07F21165` | `postboot5` | 169 | `0x08000` (32K) | CPU2 (`0x4`) | `0x0A002DF8` | `0` | `postboot5` GOT/network/PTP service (`0x07F21164`) |
| 275 | `uiTSK275` | `0x07F22C87` | `postboot5` | 171 | `0x08000` (32K) | CPU2 (`0x4`) | `0x0A00ADF8` | `0` | `postboot5` GOT/network/PTP service (`0x07F22C86`) |
| 276 | `uiTSK276` | `0x07F332B5` | `postboot5` | 171 | `0x04000` (16K) | CPU2 (`0x4`) | `0x0A012DF8` | `0` | `postboot5` GOT/network/PTP service (`0x07F332B4`) |
| 277 | `uiTSK277` | `0x07F4D7BF` | `postboot5` | 171 | `0x08000` (32K) | CPU2 (`0x4`) | `0x0A016DF8` | `0` | `postboot5` GOT/network/PTP service (`0x07F4D7BE`) |
| 278 | `uiTSK278` | `0x07F21251` | `postboot5` | 169 | `0x04000` (16K) | CPU2 (`0x4`) | `0x0A020168` | `0` | `postboot5` GOT/network/PTP service (`0x07F21250`) |
| 279 | `uiTSK279` | `0x065C0F7D` | `program` | 171 | `0x08000` (32K) | CPU2 (`0x4`) | `0x0A024180` | `0` | `program` task |
| 280 | `uiTSK280` | `0x064762E9` | `program` | 134 | `0x00800` (2K) | CPU2 (`0x4`) | `0x0A02C180` | `0` | Core CPU2 service (excluded from 259-task list) |
| 281 | `uiTSK281` | `0x0644CDFF` | `program` | 165 | `0x00800` (2K) | CPU2 (`0x4`) | `0x0A02C9A8` | `0` | Core-3 Linux boot (`zboot` + SGI2) & ICC init launcher (`0x0644CDFE`) |
| 282 | `uiTSK282` | `0x063BADA5` | `program` | 165 | `0x00A00` (2K) | CPU2 (`0x4`) | `0x0A02D1A8` | `0` | `program` task |
| 283 | `uiTSK283` | `0x063BADE1` | `program` | 165 | `0x00A00` (2K) | CPU2 (`0x4`) | `0x0A02DBA8` | `0` | `program` task |
| 284 | `uiTSK284` | `0x063BAD8B` | `program` | 165 | `0x01000` (4K) | CPU2 (`0x4`) | `0x0A02E5A8` | `0` | `program` task |
| 285 | `uiTSK285` | `0x06475DD5` | `program` | 142 | `0x0C400` (49K) | CPU2 (`0x4`) | `0x0A031B98` | `0` | Main UI event & key dispatch loop (DTQ `0x115`, 49 KiB stack, `0x06475DD4`) |
| 286 | `uiTSK286` | `0x063BC707` | `program` | 154 | `0x05800` (22K) | CPU2 (`0x4`) | `0x0A03DF98` | `0` | `program` task |
| 287 | `uiTSK287` | `0x063BC731` | `program` | 153 | `0x05800` (22K) | CPU2 (`0x4`) | `0x0A043798` | `0` | `program` task |

---

## 三、完整内存分配器体系与全局 RAM 版图

### 3.1 官方 1.75 GiB 统一动态 DRAM 分配器（`0x067E2E5C` / `0x0646ADF0`）`[反汇编][真机转储]`

开机由 `uiTSK001` 调 `0x067E2E5C`（守卫标志 **`0x08AB0F98`**，初始化后置 `1`）一次性执行三步初始化：`0x0646ADF0`（建 1.75 GiB 主池）→ `0x0646A428`（注册 7 个 Tag 类）→ `0x0646A7A8`（执行 8 项开机静态预分配）。

1. **物理池范围与数据结构**：
   - **主池区间**：`0x0FC00000 .. 0x7FFDFFFF`（大小 `0x703E0000 = 1,883,111,424 B = 1,795.875 MiB ≈ 1.75 GiB`），跨 **Bank 0 (`0x0FC00000..0x3FFFFFFF`)** 与 **Bank 1 (`0x40000000..0x7FFDFFFF`)**，共 `39` (`0x27`) 个超级块（`0x08AB1044 = 0x27`）。
   - **状态头**：`0x08AB103C`（`+0x00` 已注册类数 `7`，`+0x01..03` 初始化子标志，`+0x04` 环形日志索引，`+0x08` 主池句柄，`+0x24` 句柄池高 4-bit 基址掩码 `0x00000000`）。
   - **句柄槽位池**：`0x090504A8 .. 0x090B9A78`，共 **`1,000` (`0x3E8`) 槽 × `0x1B0` B（`432 B/槽`）**；活动标记表 `0x090B9C28[1000]`。
   - **句柄编解码（`0x0646BDD8` / `0x0646BDE8` / `0x0646BDF4`）**：
     `handle = (slot_ptr & 0x0FFFFFFF) | ((slot[+0x15] & 0xF) << 28)`（高 4 位为 4-bit 释放代际计数器，防 UAF 悬挂句柄）。
   - **线程安全锁**：全部 4 个外层 API 自动加解资源锁 `0x0668076C(0x14)` / `0x066807E4(0x14, saved)`。

2. **4 个官方 Thumb-2 API 与对齐/守卫规则**：
   - **`dram_alloc (0x067E2E80)`**：`(uint32_t size, uint32_t tag, uint32_t flags)`
     - 未初始化返回 `0xFFFF00FE`；`size == 0` 返回 `0xFFFF00FF`；失败返回 `0`。
     - **128 B 强制向上对齐**：`size = (size + 0x7F) & ~0x7F`。
     - **特殊 Tag 头部偏移（`+0x400` = 1 KiB）**：`tag ∈ {0x0D, 0x11, 0x41, 0x51}` 时多分配 `0x400` B；`dram_get_addr` 返回 `base + 0x400`，`dram_get_size` 返回 `raw_size - slack - 0x400`。
     - **尾部余量（slack）**：常规 `+0x80` B，`tag ∈ {5, 6}` 时 `+0x100` B；若加余量后分配失败自动回退 `slack = 0` 重试。
     - **256 MiB 边界不跨越约束（`0x0646AECC..AEDE`）**：默认拒绝跨越 `0x10000000`（256 MiB）对齐边界的分配块。
     - **`flags` 策略位（`0x0646A530`）**：`bit 4 (0x10) == 0` 优先策略 5；`bit 5 (0x20) == 1` 回退策略 6，否则回退策略 2。
   - **`dram_free (0x067E2F40)`**：`(uint32_t handle)` → 成功返 `>= 0`，未初始化返 `0xFFFF00FE`，非法句柄返 `0xFFFF00FF`，内部错误返 `0xFFFF00FD`。
   - **`dram_get_addr (0x067E30C8)`** / **`dram_get_size (0x067E310C)`**：返回有效基址与净大小（含对 `0x0D/0x11/0x41/0x51` 的 `±0x400` 调整）。

3. **7 个 Tag 类（`0x0646A428 → 0x090481F8`, 20 B/项）与 8 项静态预分配（`.data @ 0x08AB0FCC`）**：
   - Class 0..6 决定 Bank 0 向上分配 vs Bank 1 向下分配与碎片合并策略：`tag = 1`（Class 0）从 Bank 0 低端向上分配（返回 `0x0FC00000..0x3FFFFFFF`，CPU 可直接 Cached Low-VA 读写）；`tag = 0x11 / 0x31 / 0x41 / 0x51 / 0x61` 映射至 Bank 1（`>= 0x40000000`，**无低 VA 映射**，CPU 访问必须 `+0x80000000` 走 `0xC0000000..0xFFFFFFFF` Uncached 窗口）。
   - `0x0646A7A8` 开机静态预分配 8 块（位于 `.data @ 0x08AB0FCC..0x08AB1028`，遇哨兵 `0x10` 终止）：
     `tag 0x0A` × 5 块（`0xCB000 + 0x1F000 + 0x58800 + 0x400000 + 0x400000 = 9.26 MiB`）+ `tag 0x0B` × 3 块（`0x600000 + 0x200000 + 0xA00 = 8.00 MiB`）= **`18,100,736 B`（`17.26 MiB`）**。

### 3.2 地址空间翻译核（`0x06680838`）与完整 `0x06FF11B0` 映射表 `[反汇编]`

`0x06680838(addr, src_col, &out_addr, dst_col)` 遍历 `0x06FF11B0`（4 × 16 B）：若 `out_addr` 合法且 **64-byte 对齐**（`addr & 0x3F == 0`）返 `0`，合法未对齐返 `2`，越界或命中 `0x0000DEAD` 返 `3`。

| 槽位 | VA | `+0x00` `size` | `+0x04` Col 1 (DMA/Bus PA) | `+0x08` Col 2 (CPU Cached VA) | `+0x0C` Col 3 (CPU Uncached VA) | 说明 |
| :-: | :---: | :---: | :---: | :---: | :---: | :--- |
| 0 | `0x06FF11B0` | `0x40000000` (1 GiB) | `0x00000000` | `0x00000000` | `0x80000000` | **Bank 0**（支持 Cached/Uncached/DMA 全双向） |
| 1 | `0x06FF11C0` | `0x40000000` (1 GiB) | `0x40000000` | **`0x0000DEAD`** | `0xC0000000` | **Bank 1**（**禁止低 VA Cached 映射**，仅合法 Uncached `0xC0000000+`） |
| 2 | `0x06FF11D0` | `0x00000000` | `0x0000DEAD` | `0x0000DEAD` | `0x0000DEAD` | 未启用 |
| 3 | `0x06FF11E0` | `0x00000000` | `0x0000DEAD` | `0x0000DEAD` | `0x0000DEAD` | 未启用 |

6 个公开包装入口：`0x0668089E` (`2→3` Cached→Uncached)、`0x066808A6` (`3→2` Uncached→Cached)、`0x066808AE` (`2→1` Cached→DMA)、`0x066808B6` (`1→2` DMA→Cached)、`0x066808BE` (`3→1` Uncached→DMA)、`0x066808C6` (`1→3` DMA→Uncached)。

### 3.3 C 堆、RVDS Heap、MPL 可变内存池与 RTOS 内部对象池 `[反汇编]`

1. **ARM RVDS C 库堆**：`0x063B001E → 0x064E625E` 调 `0x064F5DF8`（`__user_initial_stackheap`，堆顶指针 `0x08ABBF64`，扩展器 `0x064F5E0E`，初始化 `0x064F5D46`/`0x064F5DBA`）。
2. **MPL 驱动型通用 `malloc`/`free`**：
   - `0x066373D0`（`malloc`，68 处调用）/ `0x066373F8`（`free`，127 处调用）：底层使用 **MPL #15**（ID 存于 `0x06F49D80 = 15`，`64 KiB @ 0x09E8B608`），调 `pget_mpl (0x0658B7D0)` / `rel_mpl (0x06554E9C)`，分配计数 `0x08ABBF04`。
   - `0x065C71A0` (`alloc`) / `0x065C71B4` (`realloc`) / `0x065C71E2` (`free`)：通用面向对象分配器虚表（按 `ctx+4` 指定的 MPL ID 调 `pget_mpl`/`rel_mpl`）。
3. **ThreadX 内部控制块字节池**：`0x065085B6` 创建 `4 KiB` (`0x1000`) 字节池控制块于 `0x0911A560`。
4. **全部 19 个静态 MPL（可变大小内存池，总计 `1,001.6 KiB`）**：

| MPL ID | 缓冲区起始 VA | 大小 | 属性 | 用途 |
| :---: | :---: | :---: | :---: | :--- |
|  1 | `0x09D85E90` | `0x004000` (16,384 B / 16.0 KiB) | `0` | Subsystem variable pool |
|  2 | `0x09D89E90` | `0x010000` (65,536 B / 64.0 KiB) | `0` | Subsystem variable pool |
|  3 | `0x09D99E90` | `0x048400` (295,936 B / 289.0 KiB) | `0` | Subsystem variable pool |
|  4 | `0x09DE2290` | `0x020000` (131,072 B / 128.0 KiB) | `0` | Subsystem variable pool |
|  5 | `0x09E02290` | `0x010000` (65,536 B / 64.0 KiB) | `0` | Subsystem variable pool |
|  6 | `0x09E12290` | `0x002000` (8,192 B / 8.0 KiB) | `0` | Subsystem variable pool |
|  7 | `0x09E14290` | `0x00A000` (40,960 B / 40.0 KiB) | `0` | Subsystem variable pool |
|  8 | `0x09E1E290` | `0x002000` (8,192 B / 8.0 KiB) | `0` | Subsystem variable pool |
|  9 | `0x09E20290` | `0x005000` (20,480 B / 20.0 KiB) | `0` | Subsystem variable pool |
| 10 | `0x09E25290` | `0x004000` (16,384 B / 16.0 KiB) | `0` | Subsystem variable pool |
| 11 | `0x09E29290` | `0x00A000` (40,960 B / 40.0 KiB) | `0` | Subsystem variable pool |
| 12 | `0x09E33290` | `0x002000` (8,192 B / 8.0 KiB) | `0` | Subsystem variable pool |
| 13 | `0x09E35290` | `0x005000` (20,480 B / 20.0 KiB) | `0` | Subsystem variable pool |
| 14 | `0x09E73608` | `0x018000` (98,304 B / 96.0 KiB) | `0` | Subsystem variable pool |
| 15 | `0x09E8B608` | `0x010000` (65,536 B / 64.0 KiB) | `0` | C heap (`0x066373D0` malloc / `0x066373F8` free, `0x06F49D80`) |
| 16 | `0x09EA06C8` | `0x018000` (98,304 B / 96.0 KiB) | `0` | Subsystem variable pool |
| 17 | `0x09EFE708` | `0x000200` (512 B / 0.5 KiB) | `0` | Subsystem variable pool |
| 18 | `0x0A02F5A8` | `0x000080` (128 B / 0.1 KiB) | `0` | Subsystem variable pool |
| 19 | `0x0A02F628` | `0x001400` (5,120 B / 5.0 KiB) | `0` | Subsystem variable pool |

### 3.4 `0x06280000..0x063B0000`（1.19 MiB RAM 头部区）活体映射表 `[真机转储][反汇编]`

对比 `/work/output/s5_program_ram.bin` 与 `/work/output/decrypted/program.bin` 前 `0x130000` B（`1,245,184 B`）逐字节差异确认：

| 虚拟地址区间 | 大小 | 镜像初值 vs 真机活体 | 内容与用途（严禁误作代码洞） |
| :--- | :---: | :--- | :--- |
| `0x06280000..0x0628015B` | `348 B` | 一致 | IRQ 转发桩 + `crt0` 多核栈初始化 + 6 项 RVDS Scatter-Load 表 |
| `0x0628015C..0x06280383` | `552 B` | 镜像全 `0xFF` → RAM 非零链表 | 启动期填充的 24 B 记录链表（活体数据，禁写） |
| `0x062A0000..0x062BFFFF` | `128 KiB` | 多处活体运行态差异 | **`[11] eep_ow_a` 活体镜像**，内含： |
| ↳ `0x062A9000..0x062A92EF` | `752 B` | 镜像全 0 → RAM 实时遥测 | 全局控制块 + 实时电池电压 `0x062A9200` (`u16` mV/10) + 温度 `0x062A9222/26/30` |
| ↳ `0x062AF000..0x062AFF8F` | `~4 KiB` | 镜像全 0 → RAM `49 00 12 01...` | **EVM 90 项 5-bit 打包工程参数**与工程菜单区 |
| ↳ `0x062B5C00..0x062B5C73` | `116 B` | 镜像全 0 → RAM `01 00 00 00...` | S5/S5D 机型区域标志 (`+0x00/+0x28`)、A/B 序号 (`+0x16`)、服务模式标志 (`+0x26=2`) |
| ↳ `0x062B6000..0x062B6BFF` | `3 KiB` | 一致（头 `0x0001BEEF`） | 原厂 V-Log_709 监看 **3D-LUT 槽 0**（9³ × 4 B） |
| ↳ `0x062BF000..0x062BF011` | `18 B` | 镜像全 0 → RAM `57 00 00 00 f2 01...` | **`0x062BF004` 机械快门计数**（真机样本 `0x01F2 = 498` 次）与开机计数 |
| `0x062C0000..0x062DFFFF` | `128 KiB` | 活体影子镜像（含 `"MIDE"`/`"User1"`） | **`[12] eep_ow_b` 活体镜像**（与 `eep_ow_a` 互为 A/B 冗余槽） |
| `0x062E0000..0x062FFFFF` | `128 KiB` | 镜像全 0 → RAM 含机身序列号 (`JX2L0526...`) | **`[13] eep_adj` 每机唯一工厂校准镜像**（关机可经 `0x068323E6` 回写 NAND，高危红区） |
| `0x06300000..0x0631FFFF` | `128 KiB` | 仅 `0x063181E6`（构建时间戳）有差异 | **`[14] eep_fix` 固定参数镜像**（含 `0x063029D0` 双原生 ISO、`0x0630AE64` MSHUT、`0x06318000` 更新控制块、`0x06319100` 电池阈值表、`0x0631ACB0/EE0` 音频包络表、`0x0631C000` `"DC-S5"` 型号串） |
| `0x06320000..0x063203FF` | `1 KiB` | 镜像全 `0xFF` → RAM `01 00 01 00...` | **`[15/16] eep_act` A/B 活动槽影子** |
| `0x06320400..0x063503FF` | `192 KiB` | 镜像全 `0xFF` → RAM 活体历史记录 | **`[17] history` DMA 镜像**（`0x06832340` 载入 / `0x068321F4` 回写） |
| `0x06350400..0x0635FFFF` | `63 KiB` | 镜像与 RAM 均全 `0xFF` | 未占用间隙（历史原型曾用，但现代 Luminol 统一用尾洞 `0x070DD000+`） |
| `0x06360000..0x063AFFFF` | `320 KiB` | 镜像全 `0xFF` → RAM 全 `0x00` | **`[18] lens_hist` 实时 DMA 镜像**（每次 `0x068324CA` 写回 NAND，严禁写入） |
| `0x063B0000..0x063B0013` | `20 B` | 版本 `0x0290` 一致，构建时间戳微异 | 机身显示版本号（`+0x00/+0x02 = 0x0290`）与构建日期字 |

### 3.5 `.data`（`0x08A67000..0x08ABBFA4`）与关键 `.bss` 聚类图 `[反汇编]`

| RAM 区间 | 大小 | 类型 | 核心内容 |
| :--- | :---: | :-: | :--- |
| `0x08A67000..0x08ABBFA4` | `348,068 B` | `.data` | LMA `0x070879B8..0x070DC95C`。含：视频菜单表 `0x08A6836C`、固件更新菜单对象 `0x08A749BC`（状态字 `0x08A749BE`）、ISP/LUT/WFM 指针 `0x08A9D47C`/`0x08A9D560`、RTC `0x08AA047A`、关机 FSM `0x08AA10FC`、UI 屏态 `0x08AA45B5`/`0x08AA45E0`、**10 类 RTOS `max_id` 表 `0x08AA7FD4..0x08AA7FF8`**、23 项按键矩阵 `0x08AA89E4`、镜头强刷标志 `0x08AA96F4`、DRAM 分配器标志/预分配表/状态头 `0x08AB0F98..0x08AB1054`、MSHUT `0x08AB0EB4`、7 路 PL022 SPI 基址表 `0x08AB472C`、内核临界区/调度/CPU 锁 `0x08AB4E68/7C/80`、**3 组 AES-5 密钥槽 `0x08AB4E88/98/A8`**、**1 ms SYSTIM `0x08AB6394` & `_tx_thread_preempt_disable` `0x08AB6398` & 定时器轮 `0x08AB63A0..AC`**、MPL #15 计数 `0x08ABBF04`、RVDS 堆顶 `0x08ABBF64` |
| `0x08ABBFA4..0x0919C3C4` | `6.88 MiB` | `.bss` (`program`) | Scatter-load 清零区。核心簇：`0x08AF57C8` SD 卡信息 `sdd_card_info_t`、`0x08BDC310/14` View Assist 类型、`0x08CA967C/AC` 输入锁存包与电源开关、`0x08CC1864` `photo_style`、`0x08CC576A..6C` LUT/VA 开关、`0x08CDFD38` NAND FTL L2P 表、`0x08DFE9D4..0x08E15797` ThreadX TCB 对象实体、**`0x08E15798..0x08E20DB4` 10 类 μITRON 对象指针表**、`0x08E20F74/7C` & `0x08E21132/54` 按键/ADC 原始值、`0x090481F8` DRAM 7 类表、`0x090504A8..0x090B9A78` DRAM 1,000 句柄池、`0x090B9C28` 活动标志、`0x09119760` 448 路 IRQ 处理表、`0x0911A560` RTOS 内部字节池、`0x0911EFE8` 每核时间片数组 |
| `0x099B1620..0x0A048F98` | `~6.6 MiB` | 静态池/栈区 | 287 任务栈（`3.51 MiB`）+ 280 DTQ 缓冲 + 92 MPF + 19 MPL 静态池 |
| `0x0B147000..0x0B3C5434` | `2.49 MiB` | `postboot1` | `.data` (`0x0B147000..0x0B1CD014`) + `.bss` (`0x0B1CD014..0x0B3C5434`)；含 FDL 引擎上下文 `0x0B14BF4C`、语言 ID `0x0B1C3D68`、LCD 显示描述表 `0x0B352DE8` |
| `0x0B3C9000..0x0BFA5B60` | `11.86 MiB` | `postboot3` | `.data` (`0x0B3C9000..0x0B3D4224`) + `.bss` (`0x0B3D4224..0x0BFA5B60`)；含 EXIF IFD0 可写表 `0x0B3CC530`/`0x0B3CCAA0` |
| `0x0C11B000..0x0C225474` | `1.04 MiB` | `postboot5` | `.data` (`0x0C11B000..0x0C127184`) + `.bss` (`0x0C127184..0x0C225474`)；含更新器全局结构 `0x0C11DA38`/`0x0C2110A4` |

---

## 四、Postboot 加载器（TID 254）、跨模块跳板桩与 Core-3 ICC 架构 `[反汇编]`

### 4.1 `TID 254 (0x0654908E)` 完整执行链与 `LOAD` 头部精确定义

1. **主入口 `0x0654908E`**：
   - 依次调用 5 次 **`0x06548F6A(idx)`**（`idx = 0, 1, 2, 3, 4` 对应 `postboot1..5`）。
   - 全 5 项完成后，读 `0x06F498B8 (= 125)`，调 `0x06469EE8(flgid=125, ptn=0x7FFFFFFF)` 置位事件标志 125 全部低 31 位并更新系统状态位图（通过资源锁 `0x1F`），若失败则 `slp_tsk (0x067465E0)` 永久挂起；成功则尾跳 `0x0674A108` 退出。
2. **分阶段加载器 `0x06548F6A(idx)`**：
   - 通过 `TBB` 跳转表为每项绑定触发位与完成位：
     - `idx=0 (pb1)`：等 FLG 124 位 `0x01` → 调 `0x06549440(0)` → 置 FLG 125 位 `0x01/0x02/0x04`
     - `idx=1 (pb2)`：等 FLG 124 位 `0x03` → 调 `0x06549440(1)` → 置 FLG 125 位 `0x08/0x10/0x20`
     - `idx=2 (pb3)`：等 FLG 124 位 `0x07` → 调 `0x06549440(2)` → 置 FLG 125 位 `0x40/0x80/0x100`
     - `idx=3 (pb4)`：等 FLG 124 位 `0x0F` → 调 `0x06549440(3)` → 置 FLG 125 位 `0x200/0x400/0x800`
     - `idx=4 (pb5)`：等 FLG 124 位 `0x1F` → 调 `0x06549440(4)` → 置 FLG 125 位 `0x1000/0x2000/0x4000`
   - **通道 4 死锁根因**：`uiTSK001 (0x063C8C10)` 置位 FLG 124 后在 `0x063C8C18` 无限等待 FLG 125；若 `postboot1..5` 任一分区的 `"LOAD"` 魔数损坏，`0x06549440` 返回 `0`，`0x06548F6A` 在 `0x06549040` 执行 **`bl 0x067465E0 (slp_tsk)` 永久死锁**，导致永远不会发出 FLG 125。
3. **`LOAD` 头部解析器 `0x06549440(idx)` 逐指令实证**：
   - 查表 **`0x06F52BB0 + idx * 16`**（`{nand_sva, ram_dst, hdr_va, size}`），调用 `nand_read_cached (0x068099B6)`（按 2048 B 页向上对齐）读入 DRAM（热启若 `0x0642C0FA && 0x0642C106` 成立则跳过重读）。
   - `0x0654946C..72`：校验 **`w0 = *(u32*)(hdr_va + 0x00) == 0x44414F4C` (`"LOAD"`)**，不符返 `0`。
   - `0x06549478..90`：将 **`[w1 .. w2)`**（`hdr+0x04` 至 `hdr+0x08`，经 `0x066C1A64` 变换）**逐字清零（`.bss`）**。
   - `0x06549492..A8`：将 **`[w5 .. w6)`**（`hdr+0x14` 至 `hdr+0x18` = **`.data` LMA**）**逐字拷贝至 `w3`**（`hdr+0x0C` = **`.data` VMA**）！
   - `0x065494AA..AE`：调 `0x066C21B6`（D-Cache 刷洗）与 `0x066C2226`（I-Cache 失效），返回 `1`。

| 分区 | 表 `0x06F52BB0` (`nand_sva`, `ram_dst`, `size`) | `w1` (`.bss` 始) | `w2` (`.bss` 终) | `w3` (`.data` VMA 始) | `w4` (`.data` VMA 终) | `w5` (`.data` LMA 始) | `w6` (`.data` LMA 终) |
| :--- | :--- | :---: | :---: | :---: | :---: | :---: | :---: |
| **`postboot1`** | `0x40000000`, `0x07267000`, `0x480000` (4.5M) | `0x0B1CD014` | `0x0B3C5434` (`2.0M`) | `0x0B147000` | `0x0B1CD014` (`536K`) | **`0x075BDE50`** | `0x07643E64` |
| **`postboot2`** | `0x40480000`, `0x076E7000`, `0x020000` (128K) | `0x0B3C7000` | `0x0B3C7000` (`0`) | `0x0B3C7000` | `0x0B3C7000` (`0`) | `0x076E701C` | `0x076E701C` |
| **`postboot3`** | `0x404A0000`, `0x07707000`, `0x7E0000` (7.88M) | `0x0B3D4224` | `0x0BFA5B60` (`12.4M`) | `0x0B3C9000` | `0x0B3D4224` (`44.5K`) | **`0x079EC6C4`** | `0x079F78E8` |
| **`postboot4`** | `0x40C80000`, `0x07EE7000`, `0x020000` (128K) | `0x0C119000` | `0x0C119000` (`0`) | `0x0C119000` | `0x0C119000` (`0`) | `0x07EE701C` | `0x07EE701C` |
| **`postboot5`** | `0x40CA0000`, `0x07F07000`, `0x0E0000` (896K) | `0x0C127184` | `0x0C225474` (`1.0M`) | `0x0C11B000` | `0x0C127184` (`48.4K`) | **`0x07FB3DD0`** | `0x07FBFF54` |

> **铁证**：`w6 - w5 == w4 - w3` 全部精确相等，且与 `program.bin` scatter-load 表条目 1/2/3 完全一致——证明 `LOAD` 头部**根本没有入口点字段**，`hardware-and-fw.md` 将 `w5` 误标为「入口」、将 `w3` 误标为「BSS」！

### 4.2 全部 33 个跨模块跳板桩（`0x068E5948..0x068E59C8`）与 `postboot1` 导入表

- **性质**：因 Thumb-2 `BL` 寻址范围为 `±16 MiB`，`postboot3`（`0x07707000+`）距 `0x064D3xxx..0x064D4xxx` 超过 `16 MiB`，RVDS 链接器在 `0x068E5948..0x068E59C8` 生成了 **33 条 `b.w` 远跳桩**（全固件共 149 次调用，其中 **`postboot3` 占 148 次**，`program` 占 1 次）。

| # | Low-VA 桩址 | High-VA 桩址 | 目标 VA | 目标功能摘要 |
| :-: | :---: | :---: | :---: | :--- |
|  0 | `0x068E5948` | `0x868E5948` | `0x064D3C9A` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  1 | `0x068E594C` | `0x868E594C` | `0x064D3DBC` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  2 | `0x068E5950` | `0x868E5950` | `0x064D3DF6` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  3 | `0x068E5954` | `0x868E5954` | `0x064D3E3A` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  4 | `0x068E5958` | `0x868E5958` | `0x064D38FA` | VFS path/handle check (`0x064D38FA` → `0x065D47FA`, err `0xA401`) |
|  5 | `0x068E595C` | `0x868E595C` | `0x064D3E54` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  6 | `0x068E5960` | `0x868E5960` | `0x064D3E62` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  7 | `0x068E5964` | `0x868E5964` | `0x064D3ED4` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  8 | `0x068E5968` | `0x868E5968` | `0x064D43DC` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
|  9 | `0x068E596C` | `0x868E596C` | `0x064D3EEC` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 10 | `0x068E5970` | `0x868E5970` | `0x064D43F8` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 11 | `0x068E5974` | `0x868E5974` | `0x064D3EFA` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 12 | `0x068E5978` | `0x868E5978` | `0x064D3F2A` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 13 | `0x068E597C` | `0x868E597C` | `0x064D41FE` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 14 | `0x068E5980` | `0x868E5980` | `0x064D3F88` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 15 | `0x068E5984` | `0x868E5984` | `0x064D3704` | No-op stub (`return 0`) |
| 16 | `0x068E5988` | `0x868E5988` | `0x064D3F96` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 17 | `0x068E598C` | `0x868E598C` | `0x064D3FBC` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 18 | `0x068E5990` | `0x868E5990` | `0x064D4182` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 19 | `0x068E5994` | `0x868E5994` | `0x064D3700` | No-op stub (`return 0`) |
| 20 | `0x068E5998` | `0x868E5998` | `0x064D36F8` | No-op stub (`return 0`) |
| 21 | `0x068E599C` | `0x868E599C` | `0x064D36F0` | No-op stub (`return 0`) |
| 22 | `0x068E59A0` | `0x868E59A0` | `0x064D4414` | Message ID / VFS log dispatcher (`0x064D4414`, 16 callers in pb3) |
| 23 | `0x068E59A4` | `0x868E59A4` | `0x064D4356` | VFS helper (`0x064D4356` → `0x065D3BD2`) |
| 24 | `0x068E59A8` | `0x868E59A8` | `0x064D438C` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 25 | `0x068E59AC` | `0x868E59AC` | `0x064D36D4` | No-op stub (`return 0`) |
| 26 | `0x068E59B0` | `0x868E59B0` | `0x064D3F10` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 27 | `0x068E59B4` | `0x868E59B4` | `0x064D3F3C` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 28 | `0x068E59B8` | `0x868E59B8` | `0x064D3F7A` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 29 | `0x068E59BC` | `0x868E59BC` | `0x064D36EC` | No-op stub (`return 0`) |
| 30 | `0x068E59C0` | `0x868E59C0` | `0x064D44F2` | VFS helper (`0x064D44F2` → `0x065D3AE0`) |
| 31 | `0x068E59C4` | `0x868E59C4` | `0x064D3796` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |
| 32 | `0x068E59C8` | `0x868E59C8` | `0x064D3824` | VFS/CFS/Log service (`0x064D3xxx..4xxx`) |

- **`postboot1` 跨模块导入/跳板表（实际范围 `0x073111F0..0x07311E40`，共 788 项！）**：
  - 并非仅从 `0x07311B00` 起「100+ 项」——完整连续 `b.w` veneer 表自 **`0x073111F0`** 起至 **`0x07311E40`** 止，共计 **`788` 条 `b.w` 跳板**（`0x07311B00` 位于第 580 项）：
    - 指向 `03_program`：**460** 条（起始 `0x07311200 → 0x066EE0C4` `iwup_tsk`）
    - 指向 `09_postboot5`：**322** 条（起始 `0x07311B00 → 0x07F34244`，末项 `0x07311E3C → 0x07F675B4`）
    - 指向 `07_postboot3`：**6** 条（起始 `0x073111F0 → 0x07916DC8`）

### 4.3 Core-3 核间通信（ICC）完整协议、共享内存拓扑与 SGI 14 实证 `[反汇编]`

1. **API 与校验规则**：
   - **`s5_fw_icc_write (0x068DA728)`**：`(uint16_t dst_ch_id, const void *buf, uint32_t len, int32_t timeout)` → 调 `0x064ABE78`。
     - **频道 ID 编码（`0x068DA7F2` / `0x064ABEA8..C4`）**：`ch_id = ((cpu & 3) << 14) | sub_ch`，其中 **`sub_ch ∈ [1..15]`**（每核 15 通道：CPU0=`0x0001..0x000F`、CPU1=`0x4001..0x400F`、CPU2=`0x8001..0x800F`、**CPU3 Linux=`0xC001..0xC00F`**）。禁止同核自发。
     - **单包载荷上限**：`len <= 128 B` (`0x80`)，底层封装 4 B 包头 `{u16 dst_ch_id, u16 aligned_len}`（4 B 向上对齐），总长 `<= 132 B` (`0x84`)。
     - **超时重试**：环满返回 `-3` 时按 `timeout` 每次 `tslp_tsk(1)` 重试。
   - **`s5_fw_icc_reg_cb (0x068DA7B0)`** / **`s5_fw_icc_unreg_cb (0x068DA7D6)`**：`(uint16_t local_ch_id, void *cb)` → 调 `0x064A8D74`，要求 `local_ch_id` 归属当前运行核，写回调至本地槽并置位共享内存 **`0x80121000 + 8 + cpu*4`** 对应位图。
   - **大块共享内存（`icsm`）**：`0x068DAA14` (`alloc`) / `0x068DAA52` (`free`)，配硬件自旋锁 `0x068DA834`（`ldrex/strex` 于 **`0x00060200`**）。
2. **4×3 全互联 12 条定向共享内存环（`0x064ABD94`）**：
   - 控制与通道注册位图：`0x80121000`；默认环参数模板 `0x06FF1220`（`base=0x80124000, sz=0x200, align=8`）。
   - 12 条有向环描述符地址（每项 `0x10` B）：
     - `CPU0 → CPU1/2/3`：`0x80121018` / `0x80121028` / `0x80121038`
     - `CPU1 → CPU0/2/3`：`0x80121318` / `0x80121328` / `0x80121338`
     - `CPU2 → CPU0/1/3`：`0x80121348` / `0x80121358` / **`0x80121368`**（主 RTOS→Linux TX 环）
     - `CPU3 → CPU0/1/2`：`0x80121648` / `0x80121928` / **`0x80121938`**（主 Linux→RTOS RX 环）
3. **中断触发机制（关键勘误：运行时为 SGI 14，非 SGI 2！）**：
   - **Linux 冷启动唤醒**（`TID 281 → 0x0644CE56 → 0x0644CF44`）：写启动邮箱 `0x80128000 = 0x80120000` 后发 **SGI 2**（`GICD_SGIR = 0x00080002`），仅开机用一次。
   - **运行时 ICC 通知**（`0x064ABF32..5E`）：查表 **`0x06FF11F0 = {0x0E, 0x0E, 0x0E, 0x0E}`**，向 per-CPU `GICD_SGIR` (`0x70001F00 + src_cpu*0x8000`) 写入 **`((1 << dst_cpu) << 16) | 0x0E`**——即发往 CPU3 写入 **`0x0008000E`（SGI 14）**！
4. **全固件（`program` + `postboot1/3/5`）原厂 ICC 通道全量扫描结果**：
   - 全 4 个模块中**仅有一对原厂业务调用点**（`0x068D8BCE` 与 `0x068D8BF2`，即 `icsm`/NWA 桥接层）：
     - **RTOS 接收通道**：**`0x8001`**（CPU2 Ch1，注册于 `0x068D8BD6 → 0x068DA7B0`，回调 `0x068D8B3C`）
     - **Linux 发送通道**：**`0xC001`**（CPU3 Ch1，发送于 `0x068D8C14 → 0x068DA728`，固定 `0x14` B 消息体）
   - 其余 14 个通道（`0xC002..0xC00F` / `0x8002..0x800F`）原厂全空，故自定义固件可无冲突使用 `0xC002`/`0x8002`（如 Luminol `/dev/icc2`）。

---

## 五、现有文档与注册表勘误总表（Errata & Discrepancies）`[反汇编][真机转储]`

| # | 出处文件与位置 | 原文档错误描述 | 二进制/转储实证真值与指令证据 |
| :-: | :--- | :--- | :--- |
| **1** | `Luminol/docs/reference/hardware-and-fw.md` L95–97 | 将 `postboot1/3/5` 的 `w5`（`0x075BDE50` / `0x079EC6C4` / `0x07FB3DD0`）标为「**入口**」，将 `w3`（`0x0B147000` / `0x0B3C9000` / `0x0C11B000`）标为「**BSS**」 | **`LOAD` 头无入口点字段！** `0x06549478..A8` 与 `program.bin` scatter-load 表 `0x0628010C..38` 双重证实：`w5..w6` 为 **`.data` LMA**，`w3..w4` 为 **`.data` VMA**，`w1..w2` 才是 **`.bss`**（`0x0B1CD014` / `0x0B3D4224` / `0x0C127184`）。 |
| **2** | `Luminol/registry/s5_v29.json` L159 & `hardware-and-fw.md` L230/264 | 将 `0x0657B7F4` 命名为 `s5_fw_rtos_snd_dtq`（阻塞发送） | `0x0657B828: movs r2, #0; b.w 0x066F254C` 传 `TMO_POL=0`——实为**非阻塞轮询 `psnd_dtq`**！真正的阻塞 **`snd_dtq`**（`mov.w r2, #-1`）位于 **`0x06738DE4`**。 |
| **3** | `Luminol/docs/reference/hardware-and-fw.md` L230 | 称 `twai_sem (0x0677BAE2)` 忙时返回 **`-31` / `E_TMOUT`** | `0x0677BACC: 6ff03104` 为 `mvn r4, #0x31` = **`~0x31 = -0x32 = -50`（标准 μITRON 4.0 `E_TMOUT`）**！原文档误把立即数 `0x31` 当作十进制 `-31`。 |
| **4** | `Luminol/docs/reference/hardware-and-fw.md` L264 | 注释称 `0x08AB6398` 为「**中断嵌套深度**」，`0x068E8090` 为节拍 ISR 入口 | ① `0x08AB6398` 实为 ThreadX **`_tx_thread_preempt_disable`**（在 `0x068E8080/FC` 增减、在 `0x068F9B0C` 拦截抢占）；每核中断嵌套深度在 **`0x000209C0[0..2]`** (`_tx_thread_system_state`)。② 节拍 ISR 实际入口为 **`0x068E8060`**（含 CPU0 过滤与加锁）。 |
| **5** | `Luminol/docs/reference/hardware-and-fw.md` L23 / L165 | 将 RTOS↔Linux 运行时 ICC 机制笼统归为 **SGI2** | **SGI 2 (`0x00080002`)** 仅用于开机唤醒 CPU3 启动 `zboot`（`0x0644CF44`）；**运行时 ICC (`0x068DA728 → 0x064ABE78`) 使用 SGI 14 (`0x0E`)**（查表 `0x06FF11F0 = {0xE, 0xE, 0xE, 0xE}`，写 `0x0008000E` 至 `GICD_SGIR`）。 |
| **6** | `Luminol/docs/reference/hardware-and-fw.md` L41 | 称主动任务切换也完整保存/恢复「全部 `d0..d31` 与 `FPSCR`」 | **IRQ 抢占**（`0x068F9A14..20`, `0x068F9B74..80`, `0x068E49F8..A04`）确实保存/恢复全量 **`d0..d31 + FPSCR`**；但**主动切换**（`0x068F8E98..A4` & `0x068E4A0C..18`）仅保存/恢复 **`d8..d31 + FPSCR`**（`d0..d7` 为 AAPCS caller-saved，不跨系统调用保留）。 |
| **7** | `Luminol/docs/reference/hardware-and-fw.md` L233 | 称 `postboot1` 在 `0x87311B00` 维护「100+ 项导入表」 | 完整 `b.w` 跳板表实际始于 **`0x073111F0`** 止于 **`0x07311E40`**，共 **`788` 项**（`460` → `program`、`322` → `postboot5`、`6` → `postboot3`）；`0x07311B00` 仅是第 580 项的中间位置。 |
| **8** | `/work/src/system/system_services.md` L41 | 将 `0x066F2716` 判为「`mbf` 型定时消息投递；超时按 ×10 量化」 | `0x066F2716` 校验 `0x08AA7FE0` (`max_dtqid=293`) 并直接尾跳 `0x066F254C`，实为标准 **`tsnd_dtq(dtqid, data, tmout)`**，非 `mbf` 且无 ×10 量化（×10 量化在 `0x06469E22` 等业务封装层而非 OSAL）。 |
| **9** | `/work/src/system/system_services.md` L27 & L37 | 将 `0x066C261C` 标为 `NOTE(推测):memset0`、将 `0x0672923E` 标为 `NOTE(推测)` | 已 100% 反汇编实证：`0x066C261C` 为 **ARM32 NEON 两参 `__aeabi_memclr(dst, n)`**（Thumb 调须 `BLX`）；`0x0672923E` 为 **`get_tid(ID *p_tskid)`**。 |
| **10** | `/work/notes/RE_SUBSYSTEMS.md` L279 | 将 `FUN_06479F66` 误标为「音效播放控制」 | `0x06479F66` 实为 **`set_tsk_aff(tid, cpu_mask)`**（`VERIFIED_FACTS.md` §14 已提要，现已完整反汇编实证，其错误码 `ffee/ef/d6/d7/e7` 即标准 μITRON `E_ID/E_PAR/E_NOEXS/E_OBJ/E_CTX`）。 |
| **11** | 转储文件命名误区（`s5_low_ram.bin`） | 易误以为 `s5_low_ram.bin` 对应 `0x00000000..0x002FFFFF` | 逐字节核验确认 **`s5_loader_region_ram.bin`**（1 MiB）才是 `0x00000000..0x000FFFFF` 真机活体转储（含 `loader3` 向量与 `0x00020040..0x000209CC` ThreadX SMP 实时核间结构）；`s5_low_ram.bin` 全区为未初始化 DRAM 噪声。 |
