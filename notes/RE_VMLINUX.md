# S5 Linux 内核（vmlinux）逆向工程记录（RE_VMLINUX）

> 对象：`output/decrypted_extracted/kernel/vmlinux_from_zimage.bin`（zimage gzip@0x406f 解出 4,851,232B）
> 符号化：`output/rea/vmlinux_with_symbols.elf`（vmlinux-to-elf，5,917,627B，**28,401 符号**；PYTHONPATH=/work/.pylib2）
> 反编译：`output/decompiled/vmlinux/`（Ghidra 农场 17,026 函数 .c）
> 内核版本：Linux 3.18.18 (gcc 4.8.5, Buildroot 2017.02, 构建 2025-06-12, img.yamashita.seiya@imglinux125)

---

## 1. kallsyms 关键符号（DEV_ASSIST_FINDINGS §3 已录，此处 RE 视角补录）

| 符号 | 地址 | RE 价值 |
|---|---|---|
| sys_call_table | 0xc000db64 | 系统调用表（利用链/功能扩展锚点） |
| vector_swi | 0xc000daa0 | SWI 入口 |
| commit_creds / prepare_kernel_cred | 0xc0030f80 / 0xc0031304 | 提权对 |
| call_usermodehelper | 0xc0029294 | 内核态起用户进程 |
| request_firmware_direct | 0xc01af5f0 | **厂商回流符号：协处理器/固件装载入口**（待列全调用者清单） |
| mach 描述族 | pvc_*（§2） | 板级码 |

> 地址勘误（2026-11，ELF symtab 实证）：call_usermodehelper=0xc0029294、request_firmware_direct=0xc01af5f0；旧记 0xc0029468/0xc01af630 为误。

## 2. pvc 板级码（mach=pvc，本轮破案）

### pvc_init_early @0xc0453170
- 读 `DAT_c0453190 + 0x7c`（=3）与 `+0x78`（=0xf）——系统控制器版本/配置字段。
- **DAT_c0453190 = 0xfe001000**（静态映射窗，见下 map_desc[0]）。

### pvc_map_io @0xc0453194 → iotable_init(map_desc@0xc0468c84, 3)
**3 项静态映射（pyelftools 实读）**：

| # | virt | phys | len | type | 判读 |
|---|---|---|---|---|---|
| 0 | 0xfe001000 | **0x7f038000** | 4KB | 0 (MT_DEVICE) | **系统控制器寄存器窗**（init_early 的 cfg 指向它；dtb 的 0x7F058x00 指针/ThreadX 区同 0x7f 段家族） |
| 1 | 0xfe000000 | **0x80200000** | 4KB | 0 | **RAM 第一页 = 从核释放向量页** |
| 2 | 0xfe002000 | **0x60000** | 8KB | 17 (MT_DEVICE_NONSHARED?) | 低地址片上 SRAM 区（loader1 的 0x7002xxxx mailbox 同族低窗） |

### pvc_smp_prepare_cpus @0xc04531a4 → 从核释放机制
- `_DAT_fe000000 = DAT_c04531b8`——**把 0x80217168 写入 fe000000（=phys 0x80200000 第一字）**。
- 从核（phys 视角）轮询 0x80200000 首字非零 → 跳入 **0x80217168** = secondary_startup 链（pvc_smp_boot_secondary@0xc001701c → secondary_init@0xc001710c → secondary_startup@0xc0017168）。
- **与 RTOS 侧 loader1 从核机制对照**（RE_BOOTCHAIN §2）：RTOS 用 0x7c160148 GO 门 + mailbox 指针 0x70029ce4/e8/ec；Linux 用 RAM 第一页指针。两套 bring-up 机制独立，但都印证 4 核 A7 MPIDR 分核结构。

## 3. 板级码对主线的意义

- **phys 0x7f038000 系统控制器窗**：跨 build/跨 RTOS-Linux 的硬件常量（版本/时钟/核数配置），裸机 payload 与 DOOM 移植的底层参考。
- **从核入口 0x80217168**：Linux SMP bring-up 事实；侧载二进制若跑在 Linux 侧（rootfs2 工具链 strace/curl 等）无需关心，裸机 RTOS 侧不涉此页。
- **map_desc[1] phys 0x80200000 = Linux memory@80200000 基址页**（dtb reg 47MiB@0x80200000 自洽）。

## 4. 待办

1. request_firmware_direct 调用者全量 grep（0xc01af5f0 xref）→ Linux 侧固件装载清单（mt6630_patch 等 btdevstart 实例已见 rootfs2）。
2. sys_call_table 内容 dump（提权链视角评估，非攻击——功能扩展视角）。
3. vmlinux 17,026 函数反编译产物的模块级普查（CIFS 365/ath 159/mmc 364 符号群按需）。
4. zimage unused_data 180425B 尾段身份（piggy 后填充？）。

## 环境速查
- pyelftools 读 VA：PYTHONPATH=/work/.pylib2 + elftools.elf.elffile，PT_LOAD vaddr/memsz 定位。
- vmlinux 反编译根 output/decompiled/vmlinux/（_index.csv 17,026 行）。
- kallsyms 离线解析细节见 DEV_ASSIST_FINDINGS.md §3。
