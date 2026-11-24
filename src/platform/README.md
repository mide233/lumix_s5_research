# platform — vmlinux 板级/SMP/系统调用面重建（Linux 3.18.18 ARM, mach=pvc）

**一句话职责**：把 S5 的 Linux 内核里"机器相关"的部分——pvc 板级映射、从核
bring-up、machine_ops、SWI 入口与 sys_call_table、提权/固件装载函数——从
Ghidra 伪代码合并清理成可读注释源码，作为自定义固件开发的底层参考。

## 核心发现

1. **SoC 平台 = PVC03V**：machine_desc 名 "Panasonic PVCPF (Device Tree)"，
   dt_compat 唯一项 `panasonic,pvc03v`（串与 dtb 互证）。板是 DT-only
   （nr=0xffffffff），init_irq/init_time/restart 等 machine_desc 尾成员全
   NULL，驱动全靠 DT + arm_pm_restart/pm_power_off 运行时注册。
2. **三窗静态映射**（map_desc@0xc0468c84，iotable_init 3 项实读）：
   - `0xfe001000 → phys 0x7f038000`（4KB，系统控制器寄存器窗；pvc_init_early
     写 [+0x7c]=3、[+0x78]=0xf——版本/配置与使能位组）
   - `0xfe000000 → phys 0x80200000`（4KB，RAM 第一页＝从核释放页）
   - `0xfe002000 → phys 0x60000`（8KB，type=17，低地址片上 SRAM 窗）
3. **Linux 侧 SMP bring-up 全链闭合**：pvc_smp_prepare_cpus 把
   `0x80217168` 写进 phys 0x80200000 首字 → 从核跳入
   pvc_smp_secondary_startup（"holding pen" 自旋，令牌=pen_release vs
   自身 MPIDR 低 24 位）→ secondary_startup 通用链；主核侧
   pvc_smp_boot_secondary 写 `pen_release = cpu_logical_map[cpu]`（文件态
   全 0xff000000=MPIDR_INVALID，运行时由 DT 回填）、发唤醒 IPI、1 秒等
   pen 归 -1，失败返回 -ENOSYS。pen_release@0xc0490f14、boot_lock@0xc04a8a30。
4. **sys_call_table@0xc000db64，NR_syscalls=388**：vector_swi 以
   `add r8,pc,#0x7c` 装载表基址并 `ldrcc pc,[r8,r7,lsl#2]` 分发（实测指令
   流），前 96 项已全量 dump（syscall_hooks.c）。无 audit/seccomp 符号，
   sys_call_table 为 W 可写段——内核态 hook 面干净。
5. **地址勘误（声明）**：笔记 DEV_ASSIST_FINDINGS §3 的
   `call_usermodehelper=0xc0029468` 与 `request_firmware_direct=0xc01af630`
   与其共同数据源（kallsyms→ELF symtab）矛盾；ELF 实读为
   `call_usermodehelper=0xc0029294`、`request_firmware_direct=0xc01af5f0`
   （0xc0029468=__usermodehelper_set_disable_depth、
   0xc01af630=request_firmware_work_func）。两个旧地址指向的函数也一并在
   syscall_hooks.c 重建。**其余笔记地址全部复核一致。**
6. **machine_ops 尾部**：arm_pm_restart@0xc04a8750 / pm_power_off@0xc04a874c
   均在 .bss（第二 PT_LOAD filesz=0 实证），文件态 NULL；machine_restart
   兜底 do_kernel_restart(cmd)，失败宽限 ≈1s（1000×const_udelay(0x66665b0)，
   arm_delay_ops@0xc049b048 实读），最后 `Reboot failed -- System halted`。

## 与 RTOS 侧 loader1 的两套 bring-up 对照（"自定义固件跑在哪个世界"）

| | **RTOS 侧（program/loader1）** | **Linux 侧（vmlinux）** |
|---|---|---|
| 世界 | ThreadX 实时核（4 核全占） | Linux 3.18.18 SMP（Linux 只见自己那部分 RAM） |
| 从核门 | `0x7c160148` GO 门寄存器（写 0xf） | RAM 第一页指针（phys 0x80200000 首字 = 入口 0x80217168） |
| 从核等待 | 轮询 0x7c160148==0xf → dsb+wfi 挂起 | pen 自旋：pen_release == 自身 MPIDR&0xffffff |
| 通信设施 | mailbox 0x70029ce4/e8/ec + 0x70029d00 区 | GIC IPI（arch_send_wakeup_ipi_mask）+ 内存令牌 |
| 低窗家族 | 0x7002xxxx 片上 SRAM（NAND/ mailbox） | fe002000→phys 0x60000（8KB type17，同族低窗） |
| 谁先跑 | boot ROM → loader1（页0/2/4/6 四冗余）→ loader2 → … | postboot 链装载 zimage → Linux 起来后 SMP |
| 结论 | 两套 bring-up **完全独立**；Linux 不感知 GO 门，ThreadX 不涉 RAM 首页 | |

**对自定义固件的直接含义**：跑在 **Linux 世界**（rootfs2 有 arm 工具链、
strace/curl；串口免密 root）→ 完全不用碰上面的 bring-up；跑在 **RTOS 世界**
（侧载裸机 payload）→ 要走 loader1 的门（0x7c160148 GO 门 + mailbox
0x70029xxxx），参考 notes/RE_BOOTCHAIN.md §2；**双世界共存/接管从核** →
Linux 侧的 pen 机制（cpu_logical_map/pen_release）与 RTOS 侧 mailbox 互不
冲突，但 phys 0x80200000 首页被 Linux 当作"从核释放页"，裸机 payload 不能
占用该页，否则 Linux SMP 起核即错乱。

## 文件/函数清单

| 文件 | 函数 | VA | 一句话 |
|---|---|---|---|
| pvc_board.c | pvc_init_early | 0xc0453170 | 系统控制器窗 [+0x7c]=3 / [+0x78]=0xf |
| | pvc_map_io + map_desc[3] | 0xc0453194 | iotable_init 三窗静态映射 |
| | pvc_smp_prepare_cpus | 0xc04531a4 | 写 0x80217168 → phys 0x80200000 首字 |
| | machine_desc 重建 | (0xc0467c8c) | DT-only 板，"Panasonic PVCPF (Device Tree)" |
| | machine_shutdown/halt/power_off/restart | 0xc000e3d0/3d4/3e8/410 | ops 尾 + pm_power_off/arm_pm_restart/.bss 判读 |
| smp.c | pvc_smp_boot_secondary | 0xc001701c | pen 令牌 + 唤醒 IPI + 1s 超时 + -ENOSYS |
| | pvc_smp_secondary_init | 0xc001710c | pen 归 -1 + boot_lock 握手 |
| | pvc_smp_secondary_startup | 0xc0017168 | 纯汇编 pen 自旋 → secondary_startup |
| | smp_operations 重建 | (0xc0468cb8) | 3 指针表 |
| syscall_hooks.c | vector_swi | 0xc000daa0 | SWI 入口指令流 + r7→tbl[scno] 分发 |
| | sys_call_table[0..95] | 0xc000db64 | 96 项 dump（全表 388 项可脚本复现） |
| | commit_creds | 0xc0030f80 | 提权对·落账侧（cred 双槽 + keyring 引用） |
| | prepare_kernel_cred | 0xc0031304 | 提权对·取 kernel 身份（init_cred 拷贝清 cap） |
| | call_usermodehelper | 0xc0029294 | 内核态起用户进程（勘误地址） |
| | __usermodehelper_set_disable_depth | 0xc0029468 | umhelper 开关深度 + 唤醒等待者 |
| | request_firmware_direct | 0xc01af5f0 | 厂商回流：直装固件（绕用户态 helper） |
| | request_firmware_work_func + firmware_work | 0xc01af630 | 异步固件装载 worker（结构反推） |

## 数据结构

- `map_desc_t`（3.18 标准 16B×3，表 @0xc0468c84）
- `machine_desc_t`（部分重建：nr/name/atag_offset/dt_compat/map_io/init_early
  偏移 0/4/8/0xc/0x48/0x4c；尾成员 NULL 实证）
- `smp_operations_t`（@0xc0468cb8：init_cpus=NULL/prepare/secondary_init/boot）
- `struct cred`（关键字段：usage/uid 族/fsuid·fsgid 通知/0x5c session_keyring）
- `struct key`（usage @+4）
- `struct firmware_work`（work[4]/module/name/device/context/cont/opt，
  偏移 0x00/0x10/0x14/0x18/0x1c/0x20/0x24，由 work_func 访问反推）
- 关键全局地址表：pen_release 0xc0490f14、cpu_logical_map 0xc0490dec
  （0xff000000=MPIDR_INVALID）、boot_lock 0xc04a8a30、jiffies 0xc0485100
  （HZ=100）、arm_delay_ops 0xc049b048、cpu_bit_bitmap 0xc034b690、
  reboot_mode 0xc0492f24（=2）、pm_power_off 0xc04a874c、
  arm_pm_restart 0xc04a8750、printk/字符串区 0xc03dfda3/0xc03dfdbd/0xc03dfd92 等。

## 自定义固件开发要点

1. **Linux 侧扩展走 rootfs2 + LKM**：sys_call_table 在可写段、无
   seccomp/audit 面；`call_usermodehelper(0xc0029294)` +
   `commit_creds(0xc0030f80)/prepare_kernel_cred(0xc0031304)` 地址已
   实证——内核态起进程/提权链无需任何板级配合。
2. **协处理器固件装载口**：`request_firmware_direct(0xc01af5f0)` 与
   `request_firmware_work_func(0xc01af630)` 是 Linux 侧把 rc/nr/hm/hr 等
   blob 送进协处理器 DMA 窗（0x92a0c000 族）的入口；替换协处理器固件
   （如 CDNN 网络 hm_d_nw）时，顺着这两个符号的调用者即可找到全部
   装载点（notes 待办 #6 的入口已备好）。
3. **裸机 payload 记住三个地址**：phys 0x7f038000（系统控制器，时钟/核
   配置）、phys 0x80200000（**Linux 的从核释放页，勿占**）、
   0x7c160148（RTOS 的 GO 门）。跨世界侧载先决定"跑在哪个世界"再选门。
4. **重启/停机语义**：arm_pm_restart 在 .bss 文件态 NULL——若最终由
   watchdog 驱动注册，重启走寄存器路径；自定义内核模块提供自己的
   arm_pm_restart 即可接管 machine_restart。
5. **kallsyms 勘误已声明**（README §核心发现 5）：以 ELF symtab 为准的
   地址是后续所有 hook/patch 的正确锚点。
