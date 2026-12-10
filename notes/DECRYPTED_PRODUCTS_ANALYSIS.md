# S5 官方 V29 解密产物逐项分析（DECRYPTED_PRODUCTS_ANALYSIS）

> 生成：2026-11-24。对象：`output/decrypted/`（48 表项 = 41 加密 + 6 明文 + 1 空 storage）。
> 上游：`DECRYPTION_WORKLOG.md` §5.1（key 破案配方）、`VERIFIED_FACTS.md`（容器/更新器实证）。
> 原始明细：`output/decrypted_analysis_raw.txt`（未入库）。

---

## 1. 产物正确性验证（第四次独立全量，48/48 PASS）

不信任既有 manifest，从容器重新解析 48 表项独立复算：

- **41 个加密条目**：HostCodec **独立重解密**（key `194364775255595d04e48de2b15e5c2c`、rounds=5、IV=entry+0x3C、数据 off=0x200+tag32、n=size&~0xF）→ 与磁盘文件**逐字节相等**，SHA-256 与官方签名表全 PASS。
- **6 个明文条目**（flags bit0=0）：磁盘文件 == 容器原切片，SHA 全 PASS。
- **storage**：size=0 空项，无文件，符合预期。
- manifest.json 的 size/sha/iv 字段与复算全一致。**failures: NONE**。

四次独立验证累计：①三槽覆盖验证 ②41 条目复验脚本 ③全容器解密 ④本次字节级复算。

### 1.1 交叉对拍（独立明文来源互证）

| # | 对拍 | 结果 | 结论 |
|---|---|---|---|
| 1 | 旧仓库 keystream 法 `music` 明文（已并入 `output/decrypted/music.bin`）vs dec/music | **IDENTICAL**（3538944B） | 两条完全独立的技术路线产出同一明文——解密正确性铁证 |
| 2 | `output/s5_loader3_ram.bin`（RAM 0x80000000 运行时 dump）vs dec/loader3 | **IDENTICAL**（49152B） | 装机运行字节 == V29 官方 loader3 |
| 3 | dec/zboot vs `s5_boot_region_ram.bin[0x20000:0x20800]`（RAM 0x80120000） | **IDENTICAL**（2048B） | 同上 |
| 4 | dec/dtb vs 装机 boot_region @0x20800 | 前 2KB 相同，first-diff@2048；V29 totsize=3081 | 装机 dtb 为近亲版本；V29 分区带尾填充（3081<4096） |
| 5 | flash loader1@0x0（NAND 直读）vs dec/loader1 | **差 1513/4096B** | 装机 loader1 是旧版本——机身 2.90 从未刷过 V29（V29 是更新包不是装机盘镜像） |
| 6 | flash loader2 dump@0x5800（20480B）vs dec/loader2（38912B） | first-diff@0 | 装机旧版（dump 亦可能截断） |
| 7 | `s5_flash_loader3_plain.bin`（flash @0x15800 区 49KB）vs dec/loader3 | 差 44184/49152B | **该 flash 区实为 image3**（建 MMU+装 program 的 boot 程序），文件名 loader3 是历史误导，flash 无独立 loader3 分区 |
| 8 | program 装机 RAM dump vs dec/program | 同长 16674816B，差 548251B (3.3%) | 见 §3.1 差异结构分析 |

> 环境注：`output/_s5codec`（HostCodec 库缓存）随上轮清理被删，重跑需先 `mkdir -p output/_s5codec`（秒级重建，已重建）。

---

## 2. 47 项总表

| name | size | enc | 熵 | 类型判定 |
|---|---|---|---|---|
| loader1 | 4096 | E | 4.24 | ARM boot 代码（向量表头） |
| loader2 | 38912 | E | 4.72 | ARM boot 代码 |
| loader3 | 49152 | E | 5.32 | ARM boot 代码（==装机 RAM） |
| zboot | 2048 | E | 1.61 | ARM 微码（==装机 RAM） |
| dtb | 4096 | E | 3.54 | FDT v17 设备树 |
| zimage | 2621440 | E | 7.97 | Linux zImage（gzip 压缩内核） |
| program | 16674816 | E | 1.43 | 主固件（ThreadX+全部相机逻辑） |
| postboot1 | 4718592 | E | 7.17 | **RTOS 无压缩 LOAD 模块**（GUI/OpenVG/FDL/HSP + 788 项 veneer 岛；非 Linux） |
| postboot2 | 131072 | E | — | 空 LOAD 占位 slot（`0x00..0x1B` 含有效 28 B `"LOAD"` 头，`0x1C` 后全 `0xFF`） |
| postboot3 | 8257536 | E | 7.10 | **RTOS 无压缩 LOAD 模块**（VCL 视频/SPC/STC/CFS/EXIF/RW2/HSP 编码） |
| postboot4 | 131072 | E | — | 空 LOAD 占位 slot（`0x00..0x1B` 含有效 28 B `"LOAD"` 头，`0x1C` 后全 `0xFF`） |
| postboot5 | 917504 | E | 6.37 | **RTOS 无压缩 LOAD 模块**（`Netmw`/`NLW` 与 USB-C PTP/`GOT_*`/更新 worker） |
| rootfs1 | 3145728 | E | 7.0+ | squashfs 4.0 lzo（Linux root A） |
| rootfs2 | 10485760 | E | 7.0+ | squashfs 4.0 lzo（Linux root B） |
| music | 3538944 | E | 6.39 | 8-bit unsigned (`0x80` 中心) 相册幻灯片背景音乐（与 `0x06E35100` 48 kHz 16-bit 提示音无关） |
| osddata | 11010048 | E | 6.25 | OSD 主图形资源 |
| osdover | 10485760 | E | 7.26 | OSD 字体库（"FDL Font"） |
| koutei_kao | 114688 | E | 5.83 | DYC0 校正/测试图（koutei.dyc 同族） |
| dram_sleep | 6144 | E | 5.05 | Thumb 微码（睡眠态 DDR 保持） |
| usbcharge | 131072 | E | 2.82 | "USBCHARGE" 充电参数固件 |
| eep_ow_a/b | 131072×2 | E | 低 | EEPROM 模板（**解密后字节相等**） |
| eep_act_a/b | 2048×2 | E | — | EEPROM 模板（字节相等） |
| eep_adj | 131072 | E | ~0 | EEPROM 调整模板（近零） |
| eep_fix | 131072 | E | 低 | EEPROM 固定参数（含 DMC-G7 残留串） |
| ipu_code/data | 65536/262144 | E | 0.71/0 | IPU 协处理器固件（data 全零） |
| rc_code/data | 65536/262144 | E | 5.66/0 | RC 协处理器固件 |
| nr_code/data | 65536/262144 | E | 3.64/0 | NR 协处理器固件 |
| hm_c_prog/hm_d_prog | 65536/262144 | E | 低 | HM 协处理器程序 |
| hm_c_ddr/hm_d_ddr | 3145728/1048576 | E | 6.65/高 | HM DDR 代码（含 MC891 hudet 源路径串） |
| hm_d_nw / hm_d_nw_sng | 4194304×2 | E | 6.58/高 | **CDNN AI 检测网络权重**（PVANET-lite） |
| hr_c_prog/hr_d_prog | 65536/262144 | E | 3.10/低 | HR 协处理器程序 |
| hr_c_ddr | 524288 | E | 5.72 | HR DDR 代码 |
| history | 262144 | P | 0 | 全零模板 |
| lens_hist | 393216 | P | 0 | 全零模板 |
| fileinfo | 917504 | P | 0 | **全 0xFF**（擦除态模板） |
| ninsho_db | 655360 | P | 0 | 全零模板 |
| wifi_info | 131072 | P | 0 | 全零模板 |
| menu_save | 131072 | P | 0 | **全 0xFF**（擦除态模板） |

---

## 3. 分组逐项分析

### 3.1 boot 链（loader1/2/3、zboot、dtb、zimage）

**头部向量对照**（三者均为 ARM 向量表起手，但细节互异）：

- loader1 头：`110000ea 050000ea 040000ea 090000ea 0a0000ea 0b0000ea 060000ea 050000ea 00404fe1…`
- loader2 头：前 48B 与 loader1 几乎相同（loader2 != loader1[:0x1000]）。
- loader3 头：`120000ea … 0b0000ea`（vec[0]/vec[7] 均异于 loader1/2）；loader2 vs loader3 first-diff@0。
- zboot：`c0000cf1 0000a0e3…` ARM 代码。

**dtb（★新事实：SoC 平台名）**：FDT v17，totsize=3081，root compatible = **`panasonic,pvc03v`** —— **S5 的 SoC 平台名为 PVC03V**（此前未知）。关键节点：
- GIC：`interrupt-controller@70001000`（arm,cortex-a7-gic）→ **4×Cortex-A7 + GIC-400 架构确认**
- timer：`timer@7f02a000`（arm,sp804）
- UART：**5 路** PL011：`uart@7f050000 / 7f051000 / 7f052000 / 7f053000 / 7f054000`（**实证勘误**：`uart@7f050000` 标为 `status = "okay"` 且 `loader3` 路由 INTID 85 至 CPU3，仅发行版 `vmlinux` 未编入 `amba-pl011`；其余 4 路为 `disabled`，RTOS 使用 UART2=`usbcharge` 与 UART3=热靴/XLR1；`0x7F058000..400` 实为 5 路 I²C，非 UART）。

**zimage**：Linux ARM zImage（LE），strings 含 `Uncompressing Linux...` / `done, booting the kernel.` / stack-protector 串；**已解压**（gzip @0x406f → vmlinux 4851232B；版本串 **Linux 3.18.18 (gcc 4.8.5 Buildroot 2017.02) #1 SMP Thu Jun 12 14:54**，构建者 img.yamashita.seiya@imglinux125），产物见 §7.2。

### 3.2 program + 装机 diff 结构

- 头 `70f09fe5 b02f10ee…` = `ldr pc,…` 向量跳转头；strings 含 `DMC-G7`（跨机型复用模板残留，同 eep_fix）。
- **装机 RAM program vs V29 program 逐 64KB diff**：
  - `0x0..0xFFFF`：仅差 **457B**（头部几乎相同）
  - **`0x10000..0x130000`：差异主体**（各 64KB 块差值 547794→…→65547 随偏移递减，~1.2MB）
  - `0x130000`：11B；`0x140000..0x1FFFFF`：恒 5B/块（计数器级）
  - **`0x200000..0xFE6FFFF`：零差异**（资源区完全一致）
- **结论**：V29 相对装机版只改了头部 ~1.2MB 的代码/表区；0x200000+ 全部为不变资源。这条信息约束了"V29 到底改了什么"的研究范围，也为 psm 漏洞在 V29 是否仍然存在提供快速判据。

### 3.3 postboot1-5（无压缩 LOAD 容器格式，2026-12-10 反汇编全解）

由 `TID 254 (0x0654908E → 0x06549440)` 加载验证（详见 [`POSTBOOT_IMAGING_VIDEO_LENS.md`](POSTBOOT_IMAGING_VIDEO_LENS.md) §1 与 [`RTOS_KERNEL_TASKS_AND_IPC.md`](RTOS_KERNEL_TASKS_AND_IPC.md) §4.1）：**全系零压缩**（与 `s5_postboot_ram.bin` 13.6 MiB 逐字节 0 差异），28 B 头 `w0..w6` = `magic "LOAD"`, `bss_start`, `bss_end`, `data_vma_start`, `data_vma_end`, `data_lma_start`, `data_lma_end`（**头内无入口点字段**，早期误将 `w5` 标为入口、将 `w3` 标为 BSS，现已纠正）：

| 项 | 装载 VA | `w1..w2` (`.bss`) | `w3..w4` (`.data` VMA) | `w5..w6` (`.data` LMA) | 尾部 `0xFF` 空洞 |
|---|---|---|---|---|---|
| postboot1 | `0x07267000` | `0x0B1CD014..0x0B3C5434` (`2,017 KiB`) | `0x0B147000..0x0B1CD014` (`549 KB`) | `0x075BDE50..0x07643E64` | `652.4 KiB` |
| postboot2 | `0x076E7000` | 空 (`0x0B3C7000`) | 空 (`0x0B3C7000`) | 空 (`0x076E701C`) | `128 KiB` (`0x1C+`) |
| postboot3 | `0x07707000` | `0x0B3D4224..0x0BFA5B60` (`12,102 KiB`) | `0x0B3C9000..0x0B3D4224` (`45.6 KB`) | `0x079EC6C4..0x079F78E8` | `4.935 MiB` |
| postboot4 | `0x07EE7000` | 空 (`0x0C119000`) | 空 (`0x0C119000`) | 空 (`0x07EE701C`) | `128 KiB` (`0x1C+`) |
| postboot5 | `0x07F07000` | `0x0C127184..0x0C225474` (`1,016 KiB`) | `0x0C11B000..0x0C127184` (`49.5 KB`) | `0x07FB3DD0..0x07FBFF54` | `156.2 KiB` |

- **postboot2/4 为空占位 `LOAD` 桩**（均含 28 B 有效 `"LOAD"` 头，`0x1C` 后全 `0xFF`）——S5 实际运行 1/3/5，但通道 4 启动门禁会逐一校验 5 个分区的 `"LOAD"` 魔数。
- postboot1/3/5 均直接映射到 `0x07267000..0x07FE6FFF`，`.data`/`.bss` 落于 `0x0B147000..0x0C225474`（旧事实 `G=0x0C11DA38` 落在 `postboot5` `.data` 区间）。
- postboot1 完整地图、postboot3（526 个 C++ RTTI 类 `Stc/Vcl/CAvpi/Spc/Asc/Sco`）与 postboot5（`Netmw`/`NLW`/`GOT_*`/64 项 PTP 操作码）详见 [`POSTBOOT_IMAGING_VIDEO_LENS.md`](POSTBOOT_IMAGING_VIDEO_LENS.md) §1。

### 3.4 Linux 侧（rootfs1/2 + zimage）

- **rootfs1**：squashfs 4.0 LE，lzo 压缩，fs size 2539859B，**555 inodes**，block 131072，18 fragments，4 ids，**created 2025-06-12 05:56:40 UTC**。
- **rootfs2**：squashfs 9826740B，**437 inodes**，50 fragments，2 ids，created 2025-06-12 05:56:42 UTC；strings `/lib/ld-linux.so.3`。
- ★ **V29 build 日期实锤 2025-06-12**（两个 rootfs 时间戳相差 2 秒，同一构建流水线连续产出）。
- **已提取完成（见 §7.1）**：`unsquashfs -d` 文件树落地 `output/decrypted_extracted/rootfs1/2/`；**官方版 psm（rootfs2 实体 475844B，经 /mnt/rfs2 挂载）与 cam.fcgi（rootfs1 实体 10616B）已到手**，与装机 RAM 版对拍、验证 V29 是否已修 psm 菜单溢出的入口就绪。

### 3.5 协处理器固件（ipu/rc/nr/hm/hr，10 项 + 2 网络权重）

统一容器头：12B 零 + `00c0a092`@0x0c（LE u32 0x92a0c000，疑装载地址）+ `c03c00…`@0x28 区。

- **ipu**：code 64KB 熵 0.71 nz6.01%（小代码）；**data 256KB 全零**（占位）。
- **rc**：code 64KB 熵 5.66 nz69.14%（真代码）；data 头 `01000000…f8ffffff`（表结构）。
- **nr**：code 64KB 熵 3.64 nz38.68%；data 头递增模式 `0101..0202..0303` + `00026f00 a0016f00`。
- **hm**（human detect 相关，推测）：
  - hm_d_ddr strings 实锤 AI 链：**`C:/Users/4034139/Desktop/MC891_100/trunk/hudet/src/detect.c`**（★MC891=内部工程代号、hudet=human detect）、`CDNNManager`、`CDNNBuffer`、`UserInputBuffer`、`EXTERNAL_USER_MEM`、标准 assert 格式串 → **CDNN=松下 DNN 推理框架**。
  - **hm_d_nw**：头 magic `CDNN`(0x43444e4e)+0x1f80；类别串（`+0x20..+0xFF`，32 B 步进，共 7 项 = 6 前景类 + 背景） **`__background__ person person_face animal animal_face bird bird_face`**（早先漏记 `+0xC0` 的 `bird`）+ `PVANET-lite inc3a/pool1 inc3a/conv1 uconv312 slice313…` → S5 的被写体识别 AI 模型实物（详见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §4.2）。
  - **hm_d_nw_sng**：头 CDNN+尺寸字段不同（0xf0000200 vs 0xc0010600）；类别只有 `__background__ person person_face` → `_sng`=单人/人像精简版网络。
- **hr**：c_prog 熵 3.10 nz32.17%、c_ddr 熵 5.72 nz69.27%。
- **指令集终判（2026-12-10 实证）**：`ipu_code`、`rc_code`、`nr_code`、`hm_c_prog`/`hm_c_ddr`、`hr_c_prog`/`hr_c_ddr` **全系共享 CEVA-XM4 VLIW DSP 指令集**（详见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §4.2–4.3）。

### 3.6 EEPROM（5 组）

- **eep_ow_a/b**：两条目 **IV 不同但解密后字节完全相等** —— 同内容用不同 IV 加密两次，**5 轮 AES 解密的强旁证**（若 key/算法错不可能碰巧相等）。
- eep_act_a/b 2KB：同样字节相等。
- eep_adj：近零内容（nz0.18%）。
- eep_fix：strings `FZ(<K_FZ2 KZ2d2< PPPPPPPPPPPP … ?ffffff` + **`DMC-G7`（前后全零包围）**——跨机型复用模板残留（松下在 G7 模板基础上派生 S5 参数）。

### 3.7 用户数据模板（flags=2 明文，★修正旧认知）

| 项 | 内容 | 语义 |
|---|---|---|
| history / lens_hist / ninsho_db / wifi_info | **全 0x00** | 初始态模板（更新时刷成"出厂空"） |
| **fileinfo / menu_save** | **全 0xFF** | **擦除态模板** |

★ 修正旧认知"flags=2 分区全 0x00"（原 STATUS.md 说法）：实为 **4 项全零 + 2 项全 FF**。含义：fileinfo/menu_save 的"重置"语义是把分区擦成 FF 态而非写零。

### 3.8 music / OSD / 杂项

- **music** 3.5MB：头全 0x80（unsigned PCM 静音中点）；sample@0x1000=`80828487898b89888989888786848282` → **unsigned 8-bit PCM 相册幻灯片背景音乐**（**【勘误】与 `03_program @ 0x06E35100` 的 28 槽 16-bit signed LE 48 kHz 对焦/快门提示音完全独立**，后者样本直接内嵌在 `program.bin` `0x06A82500..0x06E350FF`）。
- **osddata** 10.5MB（VA `0x07FE7000..0x08A66FFF`）：已完整解码为预编译 **OpenVG 矢量图标路径与原始光栅纹理**，由 `postboot1 @ 0x074E461C` 23,560 项指针表直引（详见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §1.4）。
- **osdover** 10MB（VA `0x0F000000..0x0F9FFFFF`）：已完整解码为 **7 套 `FDL Font\0` 字库**（`+0x000000..+0x2FFFFF`）+ **29 语种指针表**（`+0x300000..`，13,622 项/语种）+ **29 语种 UTF-16LE 字符串池**（`+0x473ECC..`）。
- **koutei_kao** 112KB：头 magic **`DYC0`** + 512 B 头（**【2026-12-10 勘误】**`+0x0C = 0x00F00140` 并非虚拟地址 `0x00F00140`，而是小端 **`{ u16 width=320 (0x0140), u16 height=240 (0x00F0) }`**，`y_off=0x200`, `size=0x12C00` = 未压缩 320×240 8-bit 灰度人脸测试图，供工厂人脸自检 `0x067874E6` 经 `0x06772BDC..CA2` 消费，详见 [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §4.1）。
- **usbcharge** 128KB：头 magic `USBCHARGE` + 38,722 B 外部 **STM32L0xx (Cortex-M0+)** 应用固件（链接基址 `0x08000C00`，含 I2C1 `0x32`、USART1/2 与 USB HID `04DA:2381`，详见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §4.1）。
- **dram_sleep** 6KB：**Thumb 代码**（`b51f` push {r0-r4,lr} 起手 + bl 密集）→ 睡眠态 DDR 保持微码（独立小固件）。

---

## 4. 对主线的意义

1. **伪造容器原料齐**：41 分区官方明文 + 5 轮 AES 配方 → 可产出任意内容的合法密文（O3 路线/实验包用）。
2. **psm 交叉验证入口就绪**：官方版 **psm = rootfs2/usr/pvc/bin/psm（475844B 实体）**、**cam.fcgi = rootfs1/etc/www/cam.fcgi（10616B 实体）**已提取（§7.1）→ 与装机 RAM 版对拍、验证 V29 是否已修 psm 菜单溢出（结合 §3.2 的 1.2MB 改动区判据：溢出点 @0x4ef50 是否落在改动区内即可离线判定）。
3. **V29 真实改动区已锁定**：program 头部 ~1.2MB；0x200000+ 资源不变 → 未来任何"松下改了什么"研究只需聚焦该区。
4. **下游应用素材**：music=自定义音效直接原料（LUMIX_SFX.BIN 已构建待侧载）；dtb=GIC/UART 地址权威来源（服务模式 0x7f051000 输出印证）；CDNN 网络权重=AI 功能研究的起点。
5. **新平台事实**：SoC=`panasonic,pvc03v`（4×A7+GIC-400）、内部代号 MC891、构建日期 2025-06-12。

## 5. 方法论沉淀

- 同内容异 IV 双条目（eep_ow_a/b、eep_act_a/b）是解密正确性的免费自检；类似结构（双拷贝分区）以后遇到应自动对拍。
- "flags=2=全零"类经验结论必须逐项实测，不能由一两例外推（本次 fileinfo/menu_save 全 FF 即反例）。
- 文件名 ≠ 内容（`s5_flash_loader3_plain.bin` 实为 image3 dump）：交叉对拍是唯一可靠判据。

## 6. 开放问题（按价值排序）

> 原 #1（rootfs 文件树提取）与 #2（zimage 内核版本串）已于 2026-11-24 完成并闭环，产物与结论见 §7。

1. postboot LOAD 头 f1/f2/f5 精确语义（反汇编 postboot1/3 验证段/入口关系）。
2. hm/hr 全称、ipu/rc/nr 与具体硬件 IP 的对应（dtb 节点交叉）。
3. 装机 dtb 与 V29 dtb 的 2KB+ 差异内容（近亲版本差异点）。
4. osddata 头部 u32 结构与 0x7fe7084 等字段含义（OSD 资源索引格式）。

---

## 7. 展开层：`output/decrypted_extracted/`（2026-11-24）

> 解密产物中可展开的格式已全部平展为文件树（104MB，未入库；`decrypted/` 仍为权威原始层）。目录总览与复现配方见树内 `README.md`。

### 7.1 rootfs1/rootfs2 → squashfs 文件树

- **rootfs1：171 文件 / 67 目录**（标准 Linux root：bin dev etc lib…）；**rootfs2：384 文件 / 53 目录**（bin lib libexec media sbin usr）。工具：`unsquashfs` 4.6.1（/usr/bin，原生 lzo 支持）。
- ★ **双 rootfs 架构实锤**：rootfs1 `etc/init.d/netstart` 第 4 行 `mount -t squashfs -n -r /dev/mtdblock1 /mnt/rfs2` → rootfs2（mtdblock1）开机**只读挂载于 `/mnt/rfs2`**；rootfs1/usr/pvc/bin 27 项 = **1 实体 + 26 符号链接**（→ /mnt/rfs2/…），rootfs2/usr/pvc/bin 为 26 个实体——rootfs1=root+壳，rootfs2=装载实体。
- ★ **官方版 psm 实体 = `rootfs2/usr/pvc/bin/psm`（475844B）**（rootfs1 侧为符号链接）；**官方版 cam.fcgi = `rootfs1/etc/www/cam.fcgi`（实体 10616B）**——此前只有 RAM 提取版，psm 溢出线（@0x4ef50）从此可离线对拍 V29 是否已修。
- pvc/bin 27 项守护清单：bt bt_drv dlna get_noise hci_cmd hostapd hostapd_cli ipdiagDup link linuxutil lvdp mtkbt myMsleep mySleep myTouch net nwa nws picm psm ptpip usleep wifitest wmt_launcher_sdio wmt_tool wpa_cli wpa_supplicant。
- 坑：unsquashfs 偶发失败时勿 `>/dev/null 2>&1` 静默吞错（rootfs2 首跑静默失败，重跑成功）。

### 7.2 zimage → vmlinux

- gzip magic `1f8b08` @ **0x406f**，`zlib.decompressobj(16+MAX_WBITS)` 解出 **vmlinux 4,851,232B** → `kernel/vmlinux_from_zimage.bin`（unused_data 180425B 为 piggy 后段，正常）。
- ★ **内核版本串（Linux 侧实锤）**：`Linux 3.18.18 (img.yamashita.seiya@imglinux125) (gcc 4.8.5 Buildroot 2017.02) #1 SMP Thu Jun 12 14:54`（UTC，构建者 yamashita seiya）——与 rootfs 时间戳同日 2025-06-12，同一构建流水线。

### 7.3 program → 28 项音效 PCM

- 依据 SOUND_TABLE.md §2 实测 28 项表（program @0x86E35100，每项 32B）：**偏移 = 采样虚拟地址 − 0x06280000，长度 = 表项 +0x14**（16-bit PCM 字节数）。
- 全部切出 → `audio/sfx/sfx_id00..27.pcm`；**id01 = sfx_id01_focus.pcm（实测 = 半按快门对焦音）**；id20 已证伪非快门音；id8==id24 同地址复用。
- 用途：`LUMIX_SFX.BIN`（自定义对焦/快门音，46148B）的编辑基准——替换对应 PCM 后重打包即得新音效包。

### 7.4 raw/ 归组树

- 44 个裸二进制按 11 组归档：av_osd / boot（loader1/2/3 zboot dtb dram_sleep）/ coproc_hm / coproc_hr / coproc_ipu / coproc_nr / coproc_rc / eeprom / main（program）/ postboot（1..5，2/4 空 slot）/ userdata_template（= 47 项减 rootfs1/2/zimage）。

### 7.5 格式解码现状更新（2026-12-10）

- `music` / `osddata` / `osdover` / `usbcharge` / `postboot1..5` `LOAD` 头 / `CEVA-XM4` 协处理器家族均已于 2026-12-10 完成解码，详见 [`POSTBOOT_IMAGING_VIDEO_LENS.md`](POSTBOOT_IMAGING_VIDEO_LENS.md) 与 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md)。
- 仍留待进一步拆解项：`0x7B` 双核伴随 DSP 的完整 ISA 助记符手册（其余 `music`/`osddata`/`osdover`/`usbcharge`/`postboot1..5`/`CDNN`/`DYC0` 均已 100% 字节级解完）。
