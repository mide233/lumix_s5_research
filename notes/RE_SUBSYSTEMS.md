# DC-S5 (MC801 V2.90) 子系统逆向合集（RE_SUBSYSTEMS）

> 本文由原 `RE_BOOTCHAIN.md`、`RE_PROGRAM.md`、`RE_EXFAT.md`、`RE_PSM_CGI.md`、`RE_VMLINUX.md` 合并整理，保留全部原始反汇编分析与地址证据；最新真机修正（含 1.75 GiB DRAM 分配器、48 kHz 音频时钟、CDU JPEG 等）以 [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) 为准。

## 目录
- 1. Boot 链逆向（loader1 / loader2 / image3 / loader3）
- 2. 主固件 `03_program` 核心子系统逆向
- 3. 原生 exFAT / FAT32 存储驱动逆向
- 4. 网络 / PSM / CGI 协议逆向
- 5. Core-3 Linux 3.18.18 (`zimage` / `vmlinux`) 逆向

---

## 1. Boot 链逆向（loader1 / loader2 / image3 / loader3）

<!-- source: notes/RE_BOOTCHAIN.md -->

# S5 boot 链逆向工程记录（RE_BOOTCHAIN）

> 任务背景：全量逆向/反编译所有松下固件二进制（P0-P5 路线见仓库文档体系）。
> 本文 = P2 boot 链阶段成果。素材：`output/decrypted/`（官方 V29 明文）+ `output/rea/disasm/*.lst`（capstone sweep）。
> 反汇编线性扫读产物已就位；Ghidra headless 农场使用 Ghidra 12.2（`application.java.min=25`，需 JDK 25），深度反编译产物落地后补 §6。
> 基址约定：loader1/2 文件偏移=VA；loader3 VA=0x80000000+off；zboot VA=0x80120000+off；program VA=0x06280000+off。

---

## 1. 装机 boot 链总图（NAND 直读实证，背景事实）

```
flash(NAND):
  loader1@0x0        (4KB, 四冗余备份区)
  真loader2@0x5800   (官方 38912B=0x9800)
  image3@0x15800    (条件装载块；MMU 页表 0x86270000 实由 loader3 建立——勘误见 §7)
  program@0x80000
RAM:
  loader3@0x80000000 (49152B, 装机 RAM dump == 官方 V29 解密版 IDENTICAL)
  zboot@0x80120000   (2048B, == 官方 V29 解密版 IDENTICAL)
  dtb 装机近亲版本 (差异仅 0x800..0xFFF 单段)
```

- loader1/2/3 同族向量表模板（细节变异：loader3 vec[0]→+0x50、vec[7]→+0x4c；loader1/2 vec[0]→+0x4c、vec[7]→+0x38）。
- flash 无独立 loader3 分区（此前名为 s5_flash_loader3_plain 的 dump 实为 image3 区，文件名误导已澄清）。

## 2. loader1 完整工作原理（全解码，38912B 中有效 0x844B）

**结构**：ARM 向量表 @0x0-0x1C（vec[0]→0x4C reset；异常统一入口 +0x20c，mrs spsr 判 Thumb）；有效内容到 0x844，0x848-0xFFF 全 FF padding。

### reset @0x4C
1. `cpsr` 关 IRQ/FIQ（orr #0xc0）。
2. SCTLR 关 I-cache/D-cache/MMU（bic 0x1000/0x4/0x1）。
3. MPIDR&3 分核：core0 → 0x84；其余核 → 0x16C。

### core0 路径 @0x84-0x168（九步）
1. 写 0xFFFFFFFF 清 **0x70029ce4/0x70029ce8/0x70029cec**（mailbox 指针寄存器组清零）。
2. 写 0xf → **0x7c160148**（从核 GO 门寄存器）。
3. 重开 I-cache + invalidate（mcr c7,c5）。
4. **拷内嵌参数块 file 0x6b0..0x844（0x194B）→ 0x70029d00..0x70029e94**（mailbox 消息体区）。
5. SP = 0x7002bff0（片上 SRAM 顶部）。
6. **blx 0x31a（Thumb 函数）参数 (r0=8, r1=0x1800, r2=0x70028000)** = 从 NAND 页 8 读 3 页 6KB（= loader2 头，与官方 loader2.bin 逐字节一致）到片上 SRAM 0x70028000。
7. 注册 **`0x70029D00`**（从核跳板，旧误记 `0x70028000`）→ `0x70029ce4/e8/ec` 三个 mailbox 指针（入口指针发布，此前先清零 `0x70029ce0` 与 `0x70029cf0`）。
8. 写 1 → 0x70001000（GIC distributor）、0x01000000 → 0x70001f00。
9. **ldr pc 跳 0x70029D00**（SRAM trampoline；0x70028000 是 loader2 头数据区——旧记 0x70028000 勘误）。

### 从核路径 @0x16C
per-core GICC@0x70002000+core*0x8000（CTL=1、PMR=0xf0）→ 轮询 0x7c160148==0xf（等 core0 GO）→ dsb+wfi 挂起。

### 字面量池 @0x258-0x29C
0x70029ce4/e8/ec、0x7c160148、0x70029d00、0x6b0、0x7002bff0、0x70028000、0x70001000、0x70001f00、0x70002000、0x70002004。

### 0x31a Thumb 函数 = 裸机 NAND 读原语（2026-11-24 capstone 全解码破案）

**寄存器图**（base = [literal@0x69C]，MMIO）：
- base+0x6c：能力寄存器（bit6 标志）；base 低 nibble==1/2 → 通道判定（`cmp r3,#1/#2`）
- base+0x40：命令区（bit4=片选/使能 `orr #0x10`；bit0 启动 `orr #1`）
- base+4：命令/触发（写 0x100/0x102/0x700，轮询归零=完成）
- base+2：控制（0x200/0x208）；base+0x14：地址寄存器（`orr.w r6, ip, r0, lsr #2` 命令|参数>>2 复合）
- base+0x18：**命令码 0x30**（NAND read）
- base+0x22：R/B# 就绪位（lsls #0x1e bpl 轮询 + **eor #1 toggle 检测**）
- base+0x10/0x12/0x16/0x58：参数寄存器（0xff、0x30、0xfe00、0x78e|=r4）
- base+6：就绪位（lsls #0x1f beq 自循环）

**页参数证据**：caller r1（字节数）`asr #11` = 页数 → **2048B 逻辑页**（与装机 NAND 实测 2176B 物理页=2048+OOB 一致）；r1=0x1800 → 3 页 6KB；r0=8 → `lsls #2`=32 列/命令参数，`add.w r0,r0,r1,asr#11` 复合进地址链。

**caller (8, 0x1800, 0x70028000) 破案**：从 NAND **页 8（flash 0x4000）读 3 页 6KB** → 0x70028000 片上 SRAM。**该 6KB 就是 loader2 头，与官方 loader2.bin 逐字节一致**；镜像整体横跨 flash 0x4000..0xD7FF，image3 实际在逻辑地址 0xD800（旧“疑早期 SRAM 级/协处理器启动微码”判勘误）。loader1 发布/跳转的是 SRAM trampoline **0x70029D00**，不是 0x70028000。

**loader1 定性**：boot ROM 后第一级 —— 多核 bring-up + 共享 SRAM mailbox 初始化 + 从存储加载下一级 blob + 发布入口指针 + 跳转。

## 3. loader2 工作原理（2026-11-24 capstone 破案）

**ARM caller @0x1A0-0x1B4 契约**：

```asm
0x1a0  mov r0, #0xb          ; NAND 页号 11 = flash 0x5800/0x800
0x1a4  mov r1, #0x8000       ; 32KB 字节数（16 页）
0x1a8  ldr r2, [pc,#0x114]   ; → [0x2C4] = 0x7B100000（DRAM 目标）
0x1ac  blx 0x762             ; Thumb NAND 读原语
0x1b4  ldr pc,[pc,#0x108]    ; → [0x2C4] = 0x7B100000 同址跳入刚加载的 blob
```

- **(0xb, 0x8000, 0x7B100000) = 从 NAND 页 11（= loader2 自身所在 flash 0x5800）读 32KB（覆盖 0x5800..0xD800）到 0x7B100000 再跳入** → loader2 的下一级 blob 紧跟 loader2 之后；装机 dump loader2@0x5800 仅 20480B 是截断，链实际使用 32KB 窗。
- **[0x2C4]=0x7B100000 既作 r2 目标又作 ldr pc 跳转目标（同址复用）**。

**字面量池**：@0x2B0：0x70029800×4（mailbox 区）；@0x2C0：0x00000dd4、0x7B100000、0x02020202、0x70001f10（GIC）；@0x2D0：0x7c0151f4/0x7c015200/0x7c0151f0（**存储控制器 MMIO 候选窗**，与 0x762 原语的 base+0x6c 寻址族待对拍）。

**0x762 Thumb 函数（与 loader1 0x31a 同族 NAND 读原语）**：push.w 全寄存器+sub sp,#0x18；literal 取 MMIO base（实例值 0x70021000 @0x0ae8）后 adds #0x6c；寄存器偏移 +0/+2/+4/+6/+0xc/+0xe/+0x10/+0x14/+0x1c/+0x22/+0x40/+0x42/+0x58；控制值 0x200/0x700/0x100/0x102/0x208/0x78e；[base+0x40] bit5 就绪轮询；**0x90a..0x990 块传输循环**：[base+0x1c] 读半字→r7 post-inc 2，cmp #0xc9，按 0x200（512B 块）递增；pop.w 尾 @0x0ae0。
- **capstone 坑：从 0x762 精确起始反汇编会空输出（对齐/入口问题），须从 0x700 起始**。
- 外设归属（NAND 控制器 exact MMIO 窗）、方向、完整参数契约待 Ghidra 反编译定论。

**其他初步（2026-12-10 勘误）**：`@0x2E0 movt r0,#0x7f08`、`@0x2E8 movt r1,#0x7001` 实为 **GPIO/Pinmux 寄存器 (`0x7F08xxxx`) 与 32 位引脚配置值 (`0x70010110`)**（非 UART 与 GIC）；124 个 bl/blx 调用；@0x30c..0x336 独立小函数（构造命令半字，查表 [table+r0*4] 后写寄存器偏移 0/4/0x10）。

## 4. loader3 / zboot / dram_sleep 初步

### loader3（49152B，VA 0x80000000）
- 向量表变体（vec[0]→+0x50、vec[7]→+0x4c）；官方解密版尾部全 FF padding（RAM dump 版 0xA000 后全 0，二者代码区 IDENTICAL）。
- 早期实证（b1）：0x0-0xA000 为 boot/MMU/cache/多核启动代码；无 AES S-box/SHA/P-256 常量 → 不含软件 crypto（解密不在 loader3 静态代码内）。

### zboot（2048B，VA 0x80120000）
- **无向量表**：开头直接 mcr p15 c7,c5（invalidate I/D-cache）→ SCTLR 写 → bl 0x801200ec —— 跳入型位置代码（由 loader3 装载并跳入）。
- mcr p15,2,sl,c0,c0（CSSELR）+ mcr c7,c6,#2 循环 = 典型 cache way 初始化。
- mov r2,#0x8000 两处（0x8012007C/0x801200C4）。
- 装机 RAM 0x80120000 == 官方解密版 IDENTICAL。

### dram_sleep（6144B，Thumb）
- 0xb51f push {r0-r4,lr} 起手 + bl 序列 = 睡眠态 DDR 保持微码（b1 画像）。

## 5. 与主线的关系

- boot 链全明文在手 + 上述工作原理 = 后续"往哪一级注入常驻 SD loader"的判据基础（改哪级能拿到最早执行权）。
- loader1 的 0x31a 存储读原语一旦 Ghidra 定型（参数语义 = 命令/偏移/长度），boot 链数据装载协议即闭环。
- **注意（跨 build 铁律）**：旧地址事实（hook 0x8647994C、SDD_Read 0x863C0505、0x8631801A、0x88AB4E88 槽）全部系**装机 build**；V29 官方文件同名代码须重新定位（1.2MB 头部改动区），不可混用。

## 6. 待办（Ghidra 农场产物落地后）

1. 0x31a / 0x762（loader1/2 的 Thumb 存储原语）反编译 → 装载协议定论。
2. ~~0x70028000 blob 身份~~ **已破案**：= loader2 头 6KB（与官方 loader2.bin 逐字节一致）；见 §7。
3. ~~loader3 → zboot → image3 的跳转链与 MMU 建表~~ **已破案**：MMU 页表 0x86270000 由 loader3 建立，loader3 直接交棒 program.bin @0x06280004（src/boot/loader3.c）。
4. key 模板（program file 0xE55840）搬运者数据流追踪（program 项目定向反编译）。

## 7. Ghidra 运行环境

- Ghidra 12.2 的 `Ghidra/application.properties` 明确设置 `application.java.min=25`、`application.java.compiler=25`；JDK 17 和 21 均不满足要求。此前按“JDK 21+”配置导致启动被拒，现按实际配置使用 JDK 25。
- `ghidra_farm.sh` 优先尊重外部 `JAVA_HOME`；未设置时默认选 `/work/tools_re/jdk25/jdk-25*`。安装包/JDK/项目和反编译输出均为可重建产物，不入库。

## 7. 勘误（src/boot 全量重建后，2026-11）

1. **loader1 发布/跳转的是 SRAM trampoline 0x70029D00**，不是 0x70028000（0x70028000 存放 loader2 头数据）。
2. **flash 页 8..10（0x70028000 "blob"）= loader2 头 6KB**，与官方 loader2.bin 逐字节一致；loader 镜像整体横跨 flash 0x4000..0xD7FF，image3 实际在逻辑 0xD800。
3. **MMU 页表 0x86270000 由 loader3 建立**（非 image3），loader3 直接交棒 program.bin @0x06280004。

---

## 2. 主固件 `03_program` 核心子系统逆向

<!-- source: notes/RE_PROGRAM.md -->

# S5 主固件 program 逆向工程记录（RE_PROGRAM）

> 对象：官方 V29 `output/decrypted/program.bin`（16,674,816B，VA 基址 0x06280000，Thumb/ARM 混合 ThreadX）。
> 反编译产物：`output/decompiled/program/`（24,163 函数 .c + _index.csv）。
> 本文 = P0 阶段成果：字面量池消费链 + 更新器主循环破案 + 音效/koutei 链入口。
> 结论日期：2026-11-24。

---

## 1. Ghidra 伪代码引用规律（方法论）

- **`ldr literal` 引用在反编译里呈现为 `DAT_<字面量池地址>`，值不内联**——直接 grep 目标值（如 `0x6318000`）零命中 ≠ 零引用。
- 正确流程：① Python 扫 program.bin 找目标值的字面量池位置（file off + 0x06280000 = 池 VA）→ ② grep `DAT_<池VA>` 找引用函数。
- **真正的主力引用形态是 16 位 ADR（±1KB 池邻串）**：全 program 实测字符串引用 4,203 处中 ADR 占 4,071（97%），u32 字面量池扫描仅得 1,040 处（漏 3/4）；**MOVW+MOVT 配对实测为 0**——`movw r7,#0x140` 是 320/240 画幅数值常量而非地址拼接（旧判修正）。导航“谁引用 X”应从 ADR 半字扫描起步，池扫描与直查立即数各作补充。
- 反编译文件名 = `<8位入口VA>_FUN_*.c`；`_index.csv` = name,address,body_file 共 24,163 行。

## 2. 字面量池命中总表（Python u32 全扫）

| 目标值 | 池 VA | 引用函数 | 身份 |
|---|---|---|---|
| 0x06318000 更新控制 | 0x644925c | 0x06448ea6（0x06448caa 状态机族内） | 真消费者；FUN_0644912e 只消费池 0x6449270=0x08ab1410 |
| 0x06318000 | 0x681eb7c | FUN_0681e6ba | 消费者 |
| 0x06318000 | 0x681efb0 | 0x681ee9c | 真消费者；FUN_0681ef40 实消费 0x08aa700c+8 |
| **0x06318000** | **0x6867740** | **FUN_0686740e** | **USBCHARGE 表项判定（更新器）** |
| 0x06318000 | 0x68c38d0 | 六个模板函数 068c37dc..068c3892 | 真消费者；FUN_068c347c 是哈希对象输出装配器（不读控制块） |
| 0x06318000 | 0x68c71cc | 0x68c7048（大 worker 验签开关读取） | 真消费者；0x68c6dfc 命中为 push.w 中间半字假阳性 |
| 0x06318000 | 0x68c75bc | 0x68c750e（0x68c74fe 门函数） | 真消费者；thunk@068c73cc 只是 veneer b.w 0x78948da |
| **0x08AB4E88 slot88 key** | **0x6867750** | 更新器主循环 0x686749e | **容器 AES key 槽** |
| `0x08AB4E00` **5 路轮询 I²C 表** | `0x644dcb4` | `0x0644DB7C` / `0x0644DC42` | **【勘误 2026-12-10】** `ROM 0x070D57B8` 实证为 `{0x7F058000..0x7F058400}` 5 路轮询 I²C 基址表（`dram_sleep` 关机写 PMIC/充电器 `0xD0`/`0xD6`，非 UART） |
| `0x06E35100` 音效表 | `0x6479eec` | `FUN_06479e5e` | 音效表读取函数 |
| `0x00F00140` koutei buf | （池零命中） | `FUN_06771864:192` | ADR/立即数型，koutei 解析器 |
| `0x06F1003C` 按键事件表 | **`0x0664C04C`** | **`0x0664BF94`** | **【勘误 2026-12-10】** 真实起点 `0x06F1003C` `{u32 code; char *name}`，存在直接静态字面量池引用 `0x0664C04C`，由 `0x0664BF94` 遍历 `[0..124]` 并投递 `0x0011F002` 至队列 `0x115` |
| 0x070D57AD 模板区头 | 0x06caecfc | （无引用） | **高熵数据流偶现误判，已排除——见 §7** |

> 注：上表 5 处归属已按 src/updater 的 pc 相对回扫实证修正（2026-11），证据见 `src/updater/update_control.c` 文件头。

## 3. 🔥 V29 官方更新器主循环破案（0x686749E）

**主函数入口 = 0x686749E**（`push.w {r0,r1,r4-r8,sb,sl,fp,lr}`）——与装机版 full updater **0x8686749E 同地址零漂移**：官方 V29 program 与装机 build 更新器代码字节级一致（VA==PA-0x80000000）。

### 解密/验签现场（capstone Thumb 线扫 0x6867400..0x6867c00）

```asm
0x6867570 bl 0x6867cc4            ; 前置（疑 SHA/读）
0x6867578 ldr r1,[pc,#0x1d4]      → r1=0x08AB4E88 slot88 key 指针
0x686757a movs r2,#0x10           ; key 长度 16
0x686757c mov r0,sp               ; ctx（栈上）
0x686757e bl 0x68c69ec           ; 【set-key(ctx, slot88_ptr, 16)】
0x6867582 ldr r1,[pc,#0x1d0]      → r1=0x06f53764 ECDSA 公钥 VA
0x6867586 bl 0x68c72de           ; 【ECDSA 公钥设置(ctx, pubkey)】
0x686758a ldr r0,[sp,#0x168]      ; 条目加密位（flags&1）
0x686758c cbz r0,0x68675aa       ; 明文条目跳过 set-IV
0x6867592 ldr r1,[pc,#0x1c4]      → 0x06867477
0x68675ac mov r0,sp; bl 0x68c72aa ; 【AES 完整初始化（含 IV sp+0xbc 装配）】
0x68675cc bl 0x6867d8c           ; 条目应用（r1=1, r3=0x32）
0x68675d8 bl 0x68604fe           ; 日志/进度
```

→ 与 DECRYPTION_WORKLOG §4/§5 的 AES 对象 vtable 语义（+0x08=IV / +0x0C=key）及 slot88 key 破案完全自洽。**更新器从 RAM 槽 0x08AB4E88 读 key、从 program 内 0x06F53764 读 ECDSA 公钥**（公钥在明文 program 里）。

### 池区 0x6867724..0x6867790（更新器数据段）

- 字符串族：`eep_ow_a / eep_ow_b / eep_adj / USBCHARGE / loader1 / loader2 / loader3 / program / storage`（48 表项名比较族；旧读 EXTF/RLXU/INT 系误读，见 §3 勘误）。
- 指针族：**0x06318000 更新控制**、0x062a9000、0x08aa700c、0x703e0000、**0x08ab4e88 slot88**、**0x06f53764 ECDSA 公钥**、0x06867477。

### 辅助函数族

| 地址 | 身份 |
|---|---|
| 0x6867310 | push.w r4-r8,sb,lr（包装） |
| **0x686740e** | **USBCHARGE 表项判定**：FUN_068f905c(entry,"USBCHARGE",0xb) + 0x06318000+8/+10 状态与版本门 + DAT_06867744+0x288 比较 |
| 0x6867476 | push {r4,lr}（小包装） |
| **0x6867b4e** | **表项应用分发器**：读 blob 0x20000 → FUN_0686740e → `FUN_068608d0(DAT_06867c1c+0x10)` flash 编程，0x20001 尺寸门 |
| 0x68c69ec | set-key（ctx+0x34 ← slot88） |
| 0x68c72de | ECDSA 公钥设置 |
| 0x68c72aa | AES 完整初始化（IV 装配） |
| 0x68c347c | 更新控制消费者 |

### 主函数反编译全解（program_seed/0686749e_entry_686749e.c，417 行全文已读）

> seed 已完成（CreateFunc 686749e:t → FarmSeed 项目全量重导出 24163 文件）。以下为完整控制流。

**阶段 1（容器打开 + AES/ECDSA 装配）**
- `uStack_108 = (*pcRam06867748 != 0)`——0x6867748 池字指向 RAM **0x08AA700C**（"严格/USB"标志，由控制块 +0x1E 泵入），**不是验签开关**；验签跳过开关真身见本节末尾「勘误」。
- 来源分流：`param_1[7]==0` → flash 基址 0xfc00000 + iRam0686774c；否则 `param_1[8]`（USB/SD 路径）；`*param_1!=0` → FUN_0685c660 USB 更新分支；FUN_066c1ae8(基址,1)=开容器。
- AES/ECDSA 对象链（与 §asm 现场一一对应）：068c697c(new)→068c69ce(init)→068c69b6/068c698c(set-IV)→068c6a16 → **068c69ec(obj, slot88=0x08AB4E88, 0x10)=set-key** → **068c72de(obj, 0x06f53764)=ECDSA 公钥** → 068c72aa(obj,cfg)=完整配置（USB 更新 cfg 含 0x6867758+计数 100+0x32）。
- func_06867cc4(iStack_138, param_1, uStack_108)=**签名验证（带跳过开关）**；成功 → 06867d8c 进度日志。

**阶段 2（48 表项第一遍：分类扫描 + 五项集齐门）**
- func_068c72f6(obj)=表项总数；FUN_068c7306(obj,i,&desc)=取 24B 描述符；FUN_066bdd24 按名分流 loader1/loader2/loader3/program/storage 到 5 个栈槽。
- flags 位：`*(desc+0x20)<<0xe<0`=加密位（bit17）；`<<0xf<0`=bit16。
- **五项集齐门（code_r0x0686778e）**：loader1+loader2+loader3+program+storage 五槽**全非零才进第二遍**——loader 家族完整性门，缺一即中止。
- storage 基址：缺省 0x92<<0x11=**0x1240000**；表内有 storage → 用其 flash 地址字段>>0x11。

**阶段 3（第二遍：逐项应用）**
- loader1/2/3 → 特殊路径（code_r0x06867938）；**eep_ow_a/eep_ow_b/eep_adj**（池串 0x6867b8c/b98/ba4，旧读 EXTF/RLXU/INT 系误读）→ func_068c351c(基址,开关,flags&0xf)=**EEPROM 实时影子刷新**——写 flash 前一律用机身影子（0x062A0000/0x062E0000/0x06320000/0x06300000/0x0631C020 "DC-S5"）覆盖容器镜像。
- **eep_fix**（flags==4 特判）：FUN_066c22b4(+0x1c020, iRam06867c14, 0x10)+FUN_066c22b4(+0x1c040, +0x20, 6)+func_06867e0a(0xbf)+func_06867e0a(0xff)——EEPROM 参数修复。
- eep_act_a/b → 068c37ce；**flags=2 数据模板六项**（history/lens_hist/fileinfo/ninsho_db/wifi_info/menu_save）→ 068c37dc/3802/3826/384a/386e/3892（带尺寸+flags&0xf）。

**阶段 4（flash 编程三步）**
- func_06867da4(obj,总数)=全表结果检查。
- ① loader1+2+3 flash 地址串联（iStack_94+7c+64）→ **func_06860a52 + FUN_06860964(1) 写第一片**。
- ② program+storage → **func_0680970a(0, uVar5-4) + func_0680972e 写第二片**。
- ③ 第三遍循环：其余表项 → **func_06809758((偏移>>9, 尺寸>>9, 基址))** 按 512B 扇区连写。

**收尾**：进度 100%+FUN_066c23e8(1000) 延时+06867d6e；flags&0xf!=4 → func_0642c112()；param_1[3]!=0 → 0683918e/0685fcca/06878f74 特殊模式链；错误码 DAT_06867b88/-0x58。

### 对主线的意义

- **验签跳过开关真身 = u16@0x06318000+0x1A**（读点 0x68c7048；==1 时同时跳 ECDSA 与全部分区 SHA）；0x6867748 池字实为 0x08AA700C"严格/USB"标志（泵入 +0x1E）。O3 路线（主动调用免验签更新器）以此开关为准（V29 VA；装机 RAM 视角 +0x80000000）。
- **五项集齐门 + 三步 flash 编程** = 伪造容器的最小充分结构：loader1/2/3/program/storage 五项齐全 + 其余 43 项任意子集即可走完整更新器路径。
- eep_fix/eep_ow_a/eep_ow_b/eep_adj 特判 = 容器内非标准分区的应用钩子（EEPROM 影子改写族）。

### 勘误（src/updater 全量重建后，2026-11）

- **验签开关**：真身 = `u16@0x06318000+0x1A`（==1 同时跳 ECDSA 与全部分区 SHA）；旧判 `0x6867748` 实为 RAM `0x08AA700C` 的"严格/USB"标志指针，仅泵入控制块 +0x1E。
- **池区字符串**：`0x6867b8c/b98/ba4` = `eep_ow_a / eep_ow_b / eep_adj`（全 bin 无 EXTF/RLXU）；068c351c = EEPROM 实时影子刷新。
- **五项集齐门**：仅在 hdr+0x20 bit17 置位、或 storage 基址非缺省且 bit16 置位时生效；storage 缺省基址 0x92 时免门直通（V29 官方容器实际走免门路径）。storage 条目必须 size==0。
- **验签链几何**：签名=文件 0x220、被签区 0x2A0..0x142C（长 0x4C+92N）、条目=payload+0xEC+92i、IV=entry+0x3C、SHA=entry+0x1C、头自校验 SHA-256(payload) vs hdr+0x40。

## 4. 音效链（SOUND_TABLE.md 官方版交叉验证）

- **FUN_06479E5E = 音效表读取函数**：`DAT_06479eec + id*0x20` 表步进（28 项，`param_1<0x1c`）；`+4`=采样 VA、`+0x14`=PCM 字节数（采样点×2，16-bit）。
- `FUN_06479F66` = **【勘误 2026-12-10】实为 μITRON `set_tsk_aff(tid, cpu_mask)`**（非音效播放控制；错误码 `ffee/ef/d6/d7/e7` 为标准 `E_ID/E_PAR/E_NOEXS/E_OBJ/E_CTX`）。
- 与 SOUND_TABLE.md（装机实测表）**完美吻合**：表结构/步进/28 项/16-bit PCM 全一致——官方 V29 与装机音效链同源。

## 5. 🔥 keyevent_tbl 按键事件表（129 项全 dump + 4B 结构体勘误 + 零静态引用终判）

> **【字节级勘误 2026-12-10】**：直接核验 `output/decrypted/program.bin` 确认本表**真实起始地址为 VA `0x06F1003C`（file `0xC9003C`），布局为 `{u32 event_code; u32 name_ptr}`**（共 129 项，至 `0x06F10444`），而非旧记录的 `0x06F10040` `{name_ptr, event_code}`！早期按 `0x06F10040` 读取导致全部 129 项事件码整体向后错位 1 项（例如真值为 `KEY_UP=0x4, KEY_DOWN=0x8, KEY_LEFT=0x1, KEY_RIGHT=0x2, KEY_CENTER=0x10, KEY_PLAY=0x20, KEY_DISPLAY=0x40, KEY_DELETE=0x80, KEY_SHUTTER_HALF=0x100`，与真机 `cooked` 按键位图 100% 吻合）。引用码值时请按 `0x06F1003C` `{code, name_ptr}` 解析，切勿直接照搬下方旧错位表！

- **表本体 = VA 0x06F1003C..0x06F10444（file 0xc9003c..0xc90444）**：8B/项 **`{u32 event_code; u32 name_ptr}`**，共 **129 项**；名字指针指向 0x0708xxxx 字符串簇（FORMAT_SD_CARD@0x07084d5e 等）。
- **破案方法**：字面量/movw/movt 对表基址全负（movw #0x4e6a 仅 2 处数值巧合、movt #0x0708 全文件零）→ **把按键名字符串 VA 当指针值全文件反搜**，53 名全部命中 file 0xc90xxx。旧"字符串簇旁零指针表"误判系搜索窗口错（真表在 0x06F1xxxx）。
- **消费者静态引用已实证（推翻旧“零静态引用”结论）**：早期因按错位地址 `0x06F10040` 搜索才得零命中；以真实基址 **`0x06F1003C`** 搜索立即命中字面量池 **`0x0664C04C`**，消费者函数 **`0x0664BF94`** 遍历 `[0..124]` (`cmp r4, #0x7d`) 匹配名称并向队列 `0x115` 投递 `0x0011F002`（`[125..128]` 为动作修饰符 `OPEN/TRIGGER/REPEAT/ONE_SHOT`）。**完整 129 项精确码值表见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §1.5**（下方旧表已作废，仅作历史对照存档）。

### 物理按键位图段
| 键 | 码 | | 键 | 码 |
|---|---|---|---|---|
| DOWN | 0x1 | | SHUTTER_HALF | **0x200** |
| LEFT | 0x2 | | MOVIE | 0x400 |
| POWER_OFF | 0x4 | | **SHUTTER_FULL** | **0x800** |
| KEY_UP | 0x8（初判 4 待核） | | EXPOSE | 0x1000 |
| RIGHT | 0x10 | | AF_AE_LOCK | 0x2000 |
| CENTER | 0x20 | | Q_MENU | **0x4000** |
| PLAY | 0x40 | | LCD_EVF | 0x8000 |
| DISPLAY | 0x80 | | FILM | 0x10000 |
| DELETE | 0x100 | | LPSW | 0x20000 |
| IA | 0x80000 | | AF_MF | 0x40000 |
| FUNCTION_1..5 | 0x100000..0x800000（5=0x80000000） | | ISO | 0x1000000 |
| WB | 0x2000000 | | KURU_PON | 0x4000000 |
| CONTROL_DIAL_L/R | 0x8000000/0x10000000 | | ZOOM_WIDE/TELE | 0x20000000/0x40000000 |
| WAIT | 0x20000000 | | CAPTURE_SCREEN | 0 |

### 转盘/拨杆段
FRONT/REAR_DIAL、GRIP_FRONT/REAR_DIAL、FUNCTION_LEVER、RING_DIAL×2、STROBO_POP_UP、ND_FILTER、JOYSTICK 8 向+CENTER、GRIP_JOYSTICK 8 向。

### 模式/驱动转盘档位
- MODE_DIAL：IA=0xb、P=0x10、A=0x11、S=0x12、M=0xd、MOVIE=0x17、CUSTOM_1/2/3=0x18/0x1a/0x1e、PANORAMA=0x13、SCENE=9、CREATIVE_CONTROL=2。
- DRIVE_DIAL：SINGLE=0、BURST=5、4K_PHOTO=6、POST_FOCUS=3、SELF=4、INTERVAL=1、BURST2=0。

### 功能命令段（隐藏工程功能名字实锤）
NEXT/PREV_LANGUAGE、SET_OSDDSPMODE/PC/MSG(_ONE_SHOT)/MD、CLEAR_OSDMSG、LED_POWER/SELF/WIFI/SD_CARD1/2、**COLOR_BAR、TEST_TONE、FORMAT_SD_CARD**、SYSTEM_FREQUENCY、ASPECT、PICTURE_SIZE/QUALITY、MOVIE_FORMAT、NOTIFY_OVERHEAT=7、FRONT_FN_LEVER、KEY_VIEW_MODE、STATUS_LCD_BACKLIGHT_SWITCH、FUNCTION_SW、OPEN、TRIGGER、REPEAT、ONE_SHOT、KEY_RESET/SET/TRIELMAR/4K_PHOTO/MODE/OIS。

### 主线价值
- **按键模拟直接资产**：侧载二进制可用这些码做 DOOM 输入/遥控 UI；隐藏工程功能（COLOR_BAR/TEST_TONE 等）入口名字+码在手。
- 与 DEV_ASSIST_FINDINGS 旧 96 名称表交叉吻合（SHUTTER_HALF=0x200/FULL=0x800/Q_MENU=0x4000）。

## 6. koutei.dyc 解析器（入口定位）

- **【2026-12-10 勘误】** `DYC0` 头 `+0x0C = 0x00F00140` 并非虚拟地址，而是小端打包宽高 **`{ u16 width=320 (0x0140), u16 height=240 (0x00F0) }`**！`0x06771864` 实为活体人脸裁切/缩放提取器，真正的 `A:\koutei.dyc` / `DYC0` 消费函数位于 **`0x06772BDC..0x06772CA2`**（未压缩 320×240 8-bit 灰度人脸测试图，详见 [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §4.1）。
- 待深挖：解析器完整流程（TV_PIC/LCD_PIC DYC 格式字段消费）。

## 7. key 模板搬运者（负结果 + 修正）

- ~~模板区头 0x070D57AD 的池引用 @0x06caecfc~~——**判定为高熵数据流偶现，非字面量引用**（0x06caecfc 周边 ±36B 全是 0xc6c98000/0x59ecfe7 类随机 u32，且 Thumb ldr literal 线扫 0x06cae000..0x06caf000 零命中指向它）。
- **终判：program 内对 key 模板区（0x070D5780..0x070D59FF）的字面量级引用为零**（全文件 u32 窗口扫描唯一命中已排除）。
- 搬运者已破案（2026-12-10）：`0x070D5780..0x070D59FF` 本身为 `03_program.bin` 的 `.data` 初始化镜像片段（整体区间 `0x070879B8..0x070DC95C`），开机由 `0x06280090` RVDS scatter-load 表（`0x062800FC`）成片搬运至 `0x08A67000..0x08ABBFA4`（故 `0x070D5840` 自然落于 RAM `0x08AB4E88`！详见 [`RTOS_KERNEL_TASKS_AND_IPC.md`](RTOS_KERNEL_TASKS_AND_IPC.md) §1.1；且 `postboot1..5` 亦非压缩体）。
- 模板区本身（file 0xE55700..0xE55900）两 build 字节级一致的事实不变（DECRYPTION_WORKLOG §5.1）。

## 8. 待办清单

1. CreateFunc seed 0x686749e → 更新器主函数完整反编译（48 表项循环/版本门/签名开关）。
2. ~~0x06caecfc 引用者追踪~~ **已破案（2026-12-10）**：`0x070D5840`（AES key）等位于 `.data` 初始镜像 `0x070879B8..0x070DC95C`，由开机 scatter-load（`0x06280090`）成片拷贝至 `0x08A67000..0x08ABBFA4`（故无需单点搬运引用；且 `postboot1..5` 并非压缩体）。
3. ~~按键表 0x06F1003C（旧误记 0x06F10040）消费链~~ **已彻底闭合（2026-12-10）**：静态池引用 `0x0664C04C → 0x06F1003C`，消费者 `0x0664BF94` 遍历 `[0..124]` 并向队列 `0x115` 投递 `0x0011F002`；完整 129 项真值见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §1.5。
4. 0x06318000 更新控制其余消费者（FUN_0681e6ba/0681ef40/068c347c）逐个定性。
5. EVM 工程菜单/工厂模式入口（DEV_ASSIST_FINDINGS §2 线索）。

## 环境速查

- program 反编译根：`output/decompiled/program/`（24,163 文件）。
- capstone 双参 `Cs(CS_ARCH_ARM, CS_MODE_THUMB)`；literal 目标=(addr+4)&~3+imm（Thumb）。
- CreateFunc.java 参数 `<hexaddr[:t]>`（:t=Thumb TMode）。

---

## 3. 原生 exFAT / FAT32 存储驱动逆向

<!-- source: notes/RE_EXFAT.md -->

# SD 侧载 exFAT 方案（RE_EXFAT）

> 目标：SD 卡侧载用户二进制只支持 **exFAT**（不再要求 FAT32）。
> 结论：相机 RTOS 固件**原生带 exFAT 驱动**（program 0x0642xxxx 区），exFAT-only
> 在固件层完全成立；侧载 payload 改用 `exfat_load.c`（1.5 KiB，ABI/内存/标记契约
> 与 fat_load 完全一致），并已用 Unicorn 跑真实 ARM 代码通过 7 个离线用例。
> 日期：2026-11-24。相机未参与（全离线）。

---

## 1. 固件原生 exFAT 驱动（program 0x0642xxxx）

### 1.1 区域归属

| 区域 | 身份 | 证据 |
|---|---|---|
| 0x0640xxxx | FAT32 **格式化器** | `FUN_0640d368` 逐字节构造 BPB，并在 +0x52 写 `"FAT32   "` |
| **0x0642xxxx** | **FAT/exFAT 文件系统驱动** | VBR 校验、挂载、字段解析、目录/簇访问全家 |

### 1.2 `FUN_06429db2` — EXFAT VBR 合法性校验

- `param_1` = 挂载控制块（ushort*）；`param_2` = 引导扇区缓冲（传 0 时按
  `DAT_06429fa4 + *param_1 * DAT_06429fa0 * 0x10 + 0x40` 计算）。
- `FUN_066878ba(param_2+3, "EXFAT   ", 8) == 0` 命中 FSName；
- 检查 VBR+0xB..+0x3F（53 字节保留区）全零；
- `*(char*)(param_2+0x5C) == 0 && FUN_065b9798(param_2+0x5D) == 0` →
  **ClusterCount == 0 判非法**；
- 失败：`param_1[0x76D] |= 1`，返回 **0xA602**（未识别文件系统）；成功返回 0。

### 1.3 `FUN_06429e1c` — 挂载：主/备引导扇区双尝试

- 清 `param_1[0x768]`（文件系统类型位）与 `[0x780]`（引导扇区来源）；
- 从描述符 +0x1C6/+0x1C7 取 16 位扇区号，边界比对 `*(uint*)(param_1+0x76A)`；
- `FUN_06687472(..., uVar4, ...)` 读该扇区；失败 `[0x76D] |= 2` → **0xA004**；
- 先 `FUN_06429052(param_1, param_3, 1)`（FAT 解析尝试），成功则
  `[0x768] |= 0xB, [0x780] = 1` → 0；
- 否则 `FUN_06429db2`（EXFAT 校验），成功同样 `|= 0xB`；
- 主引导全败 → 清位后对**备用引导**再做 `FUN_06429052(param_1, 0, 1)` +
  `FUN_06429db2(param_1, 0)`：成功 `[0x768] |= 0x14, [0x780] = 2`；
- 全败 `[0x76D] = 1` → 0xA602。

→ **挂载层就是“先 FAT 后 exFAT”，主/备引导双保险**。exFAT 不是附加功能，
而是与 FAT 平级的内建文件系统。

### 1.4 `FUN_0642978a` — exFAT VBR 字段解析

- 每盘缓冲 `iVar4 = DAT_06429a80 + DAT_06429a7c * *param_1 * 0x10`；
  `iVar4+0x43` 对应 VBR+3 的 FSName：
  - `"EXFAT   "` → `*(u8*)(param_1+0x3C) = 8`（exFAT 类型码）
  - 否则 → 10（FAT 类型码）
- 字段（VBR 偏移 → 控制块字段）：
  | VBR | 含义 | 控制块 |
  |---|---|---|
  | +0x40..0x47 | PartitionOffset (u64) | +0x40/+0x42 |
  | +0x48..0x4F | VolumeLength (u64) | +0x44/+0x46 |
  | +0x50 | FatOffset | +0x48 |
  | +0x54 | FatLength | +0x4A |
  | +0x58 | ClusterHeapOffset | +0x4C |
  | +0x5C | ClusterCount | +0x4E |
  | +0x60 | FirstClusterOfRootDirectory | +0x50 |
  | +0x64 | VolumeSerialNumber | +0x24 |
  | +0x68 | FileSystemRevision | +0x33 |
  | +0x6A | VolumeFlags | +0x52 |
  | +0x6C | BytesPerSectorShift | → `1 << shift` 存入 +0x10 |
  | +0x6D | SectorsPerClusterShift | → `1 << shift` 存入 +0x12（+0x77E 缓存） |
  | +0x6E | NumberOfFats | +0x19 |
  | +0x6F | DriveSelect | +0x53（0xFF 特殊处理） |
- `+0x14 = 每簇扇区数 × 每扇区字节数` = 簇字节数；
- 簇字节数 - 0x200 < `DAT_06429a98` → 清字段、`[0x768] |= 0x28`、返回 0；
  否则 `[0x76D] |= 1`、返回 0xA602（几何非法）。

### 1.5 对侧载的意义

- 相机自己格式化 SD 卡就是 exFAT，侧载不再需要用户改卡；
- 但 payload 直接复用固件 VFS 需要挂载态/锁/服务上下文，且要跨文件句柄 ABI，
  因此仍选择 **payload 内最小 exFAT 读取器**（只依赖已实证的 SDD_Read 扇区原语）。

---

## 2. `exfat_load.c` 设计

源码：`notes/repos/Lumix_Tool/payloads/exfat_load.c`（约 1.5 KiB Thumb）。

### 2.1 继承的契约（与 fat_load 完全一致）

- 加载地址 0x86370000，naked `_start` 保存 r0-r3/ip/lr，`bl body`，返回恢复。
- `SDD_Read(r0=ctx, r1=&SDParam, r2=扇区数, r3=LBA)`，函数指针 0x863C0505；
  `SDParam = { u32 DMA 缓冲; u8 unit=1; u8 pad[3] }`，DMA 缓冲 bit31=0。
- ctx 扫描：`card_info = *(u32*)(0x88AB0774+0x30)`，在 0x88AB0000..0x88AB1000
  找 `[W]==card_info && [W+4]==1`。
- 内存：SEC 0x86371000（DMA 0x06371000）；OUT 0x86382000（DMA 0x06382000，
  最大 0x2E000）；标记 0x8F300040；调试槽 0x8F300050..0x06C。
- 状态：B1B1 启动、B2B2 VBR 解析完、B0B0 已加载跳转。

### 2.2 exFAT 读取流程

1. **卷定位**：读 LBA0；若 +3 == `"EXFAT   "` 且 +510 == 0xAA55 → superfloppy
   （part_lba=0）；否则按 MBR 4 个分区项逐个读起始 LBA，**直接看 FSName**，
   不依赖分区类型字节（exFAT 常标 0x07）。
2. **VBR 解析**：`BytesPerSectorShift`（只支持 9..12 = 512..4096 B）、
   `SectorsPerClusterShift`（簇 ≤32 MiB）、FatOffset/FatLength/
   ClusterHeapOffset/ClusterCount/FirstClusterOfRootDirectory。
   逻辑扇区换算成 512 B LBA：`× 2^(bps-9)`。
3. **目录扫描**：不再使用簇缓冲。根目录每簇按 512 B 逐扇区读入 SEC，
   32 B 目录项状态机跨扇区/跨簇保持：
   - `0x00` 目录结束；`0x85` 文件项（开始新集合）；
   - `0xC0` 流扩展：flags(+1) 的 bit1 = NoFatChain、NameLength(+3)、
     FirstCluster(+20)、DataLength(+24, u64)；
   - `0xC1` 文件名项：+2 起 15 个 UTF-16LE 字符，与目标名大小写不敏感比较；
   - 其它 EntryType（0x81 位图/0x82 大写表/0x83 卷标/删除项）重置状态。
   - 目录簇用 FAT 链串联（根目录没有 NoFatChain 概念）。
4. **文件拷贝**：按簇链或连续簇推进；每簇内按 ≤64 扇区（32 KiB）分块
   直读 `OUT_DMA + copied`，不做整簇缓冲；越界/断链 → E009。
5. **交棒**：`mark[0]=B0B0`，调用 `(OUT_PHYS|1)`。

### 2.3 目标文件名与两个变体

编译期宏 `TARGET_NAME`（默认 `"LUMIX.BIN"`）：

| 产物 | 目标名 | 用途 |
|---|---|---|
| `exfat_load.bin`（1518 B） | `LUMIX.BIN` | 通用用户二进制 |
| `exfat_load_sfx.bin`（1522 B） | `LUMIX_SFX.BIN` | 音效替换 payload（sfx_patch + PCM） |

构建：`payloads/build_exfat.sh`（Linux）或 `payloads/build.ps1`（Windows）。

### 2.4 错误码

| 值 | 含义 |
|---|---|
| E001 | 读扇区 0 失败 |
| E002 | 找不到 exFAT 卷（superfloppy + 4 个 MBR 分区都试过） |
| E003 | VBR 坏（签名/FAT 长度/根簇/簇数非法） |
| E004 | 根目录没有目标文件 |
| E005 | 文件空 / >184 KiB / 64 位长度超限 |
| E006 | 目录或数据扇区读失败 |
| E007 | SD ctx 无效 |
| E008 | 不支持的扇区/簇几何（bps 非 9..12 或簇 >32 MiB） |
| E009 | 簇链非法（越界/断链） |

---

## 3. 离线验证（真实 ARM 代码 + 合成 exFAT 镜像）

- 工具：`notes/repos/Lumix_Tool/tools/test_exfat_emul.py`
- 方法：Python 构造 MBR/superfloppy + VBR + FAT + 目录项 + 文件数据；
  Unicorn 2.1.4 加载 `exfat_load.bin` 到 0x86370000，真实执行 Thumb 代码；
  在 0x863C0504 用 hook 模拟 SDD_Read（写 DMA 地址与 +0x80000000 CPU 镜像）。
- 用例（全部 PASS）：
  1. MBR + NoFatChain + 目录项集合跨 512 B 扇区边界 + 150000 B 文件；
  2. superfloppy + 碎片 FAT 链（4→7）+ 根目录跨两簇（3→6）；
  3. 文件不存在 → 0xE004；
  4. 文件 200000 B 超 OUT_MAX → 0xE005；
  5. FSName 错误 → 0xE002；
  6. 4096 B 逻辑扇区（bps_shift=12）+ 128 KiB 簇 → 成功；
  7. `exfat_load_sfx.bin` + `LUMIX_SFX.BIN` → 成功。
- 覆盖点：128 KiB 簇、目录项跨扇区、跨簇状态机、FAT 链与连续簇、
  两个编译期目标名。

---

## 4. 待真机验证与已知边界

1. **真机 exFAT 卡尚未跑**（等用户 FAT32 卡改为任意 exFAT 卡即可，无需专门格式化
   成 FAT32）。预期判据不变：0x8F300040 = B0B0/0/文件大小/首簇。
2. 只读主引导扇区，不尝试 exFAT 备份引导（VBR+12 扇区）；主 VBR 损坏的卡会
   E002/E003。固件自身支持备份引导，必要时可补。
3. 文件名比较只做 ASCII 大小写折叠，不加载 exFAT UpCase 表；`LUMIX.BIN` /
   `LUMIX_SFX.BIN` 均为 ASCII，够用。
4. OUT 上限仍为 184 KiB；更大用户程序需要扩大 OUT 或分块执行。
5. 128 KiB 簇下目录扫描是逐扇区读，首次读根目录约 256 次 SDD_Read；
   实测耗时可接受，如过慢可加 4 KiB 小缓冲。

---

## 5. 相关文件

| 路径 | 内容 |
|---|---|
| `notes/repos/Lumix_Tool/payloads/exfat_load.c` | exFAT 加载器源码 |
| `notes/repos/Lumix_Tool/payloads/build_exfat.sh` / `build.ps1` | 构建（两个目标名变体） |
| `notes/repos/Lumix_Tool/tools/test_exfat_emul.py` | Unicorn 离线仿真（6 用例） |
| `notes/repos/Lumix_Tool/docs/SD_TEST_RUNBOOK.md` | v3.0 exFAT-only 操作手册 |
| `notes/repos/Lumix_Tool/payloads/README.md` | payload 说明 |
| `output/decompiled/program/06429db2_FUN_06429db2.c` | 固件 EXFAT VBR 校验 |
| `output/decompiled/program/06429e1c_FUN_06429e1c.c` | 固件主/备引导挂载 |
| `output/decompiled/program/0642978a_FUN_0642978a.c` | 固件 VBR 字段解析 |

---

## 4. 网络 / PSM / CGI 协议逆向

<!-- source: notes/RE_PSM_CGI.md -->

# psm CGI 协议逆向（RE_PSM_CGI）

> 对象：官方 V29 `rootfs2/usr/pvc/bin/psm`（475844B stripped ELF）+ `rootfs1/etc/www/cam.fcgi`（10616B）。
> 反编译产物：`output/decompiled/{psm,cam_fcgi}/`（Ghidra 12.2，JDK25，1059/85 函数）。
> 结论日期：2026-11-24。旧"psm 菜单溢出 @0x4ef50"P1 路线语义修正：0x4ef50 是内部 XML 生成器非攻击面；psm CGI 层实测边界良好，其主线价值 = **238 类型全量遥控 API（功能增强调用面）**。

---

## 1. 全链拓扑

```
smartphone/browser
  → Wi-Fi AP / LAN
    → lighttpd (rootfs1)
      → cam.fcgi (FCGI, /cam.cgi)
        → AF_UNIX /tmp/unix_sockstream_psm_cgi
          → psm PsmEvt_Request (FUN_0003a3f4, 4339 行主分发器)
            → 0x6000 PsmEvt_CgiRequest (GET)
            → 0x601e PsmEvt_GetShmid_CgiRequest (POST)
```

- 消息固定 **488B(0x1e8) 双向**：send 0x1e8 / recv 必须收满 0x1e8。
- 请求布局：`+0x00` 命令码（GET=0x6000 / POST=0x601e）、`+0x10` REMOTE_ADDR（≤15B）、`+0x64` boundary（POST）、`+0xB0` CONTENT_LENGTH 指针、`+0xB8` URL 解码后 QUERY_STRING。
- 响应布局：`+0x10` type（**0=内联数据 / 1=SysV shm id@+0x18 / 3=X-LIGHTTPD-send-file 下载**）、`+0x14` len、`+0x18` data/shm_id。
- GET `mode=getstate` 特例：socket 超时 2s（其余 5s）。

## 2. cam_fcgi 层（薄转发器，边界审计 PASS）

| 函数 | 职责 | 边界 |
|---|---|---|
| FUN_00010abc | FCGI 主循环（Accept→GET/POST→QUERY 解析→socket 488B 双向→type 0/1/3 响应） | — |
| FUN_00011c74 | GET/POST 共用初始化 | REMOTE_ADDR strlen<0x10；QUERY strlen<0xc0(192B) 才 URL 解码（%XX 只会变短）→ 安全 |
| FUN_00011e78 | POST 初始化 | CONTENT_LENGTH→strtol；boundary strcpy 进消息 +0x64 |
| FUN_00011db8 | boundary 解析 | 带引号 ≤0x48 / 不带 ≤0x47 → 76B 栈缓冲安全 |
| FUN_000119f4 | POST chunk 泵 | 锁文件 flock(EX) 串行化；chunk=min(剩余长度, psm 给的缓冲)（psm 侧控制）；读满为止 |

**终判：cam_fcgi 自身无溢出**；真实处理在 psm 侧。

## 3. psm 分发链（GET）

### 3.1 入口 PsmEvt_CgiRequest
- 访问控制：IP=="127.0.0.1" 直通；非本机 → FUN_0001ff5c(ip) 配对检查 → 未配对且 `mode!=0x17` → `"Deny access because the password-less mode"`；已配对且 mode!=0x12 → kick smartphone。
- 处理前有 FUN_00048408() 状态门控。

### 3.2 三级解析器（全部有界）

| 函数 | 名字 | 机制 | 边界 |
|---|---|---|---|
| FUN_00036c9c | PsmCgi_GetMode | "mode=" → 28 项名称表 @0x6cd6c/0x6cd70（值 u32+名指针×8B） | 24B 栈缓冲（0x18 上限） |
| FUN_00037304 | PsmCgi_GetType | "type=" → **236 项类型表 @0x6d4f4/0x6d4f8**（即 psm_type_table.json 全集入口） | 31B（0x1f 上限） |
| FUN_00036b2c | PsmCgi_GetQueryString（参数读取原语） | strstr 参数名→'='→复制到 '&' | **先写后查，写满 param_4 即 return 2 不再写**；自然结束补 NUL；值长==param_4 时 return 2 且**不补 NUL**（唯一边角：缓冲未终止） |
| FUN_0003718c/37248 | PsmCgi_GetValueString/2 | 读 "value"/"value2" → 调 FUN_00036b2c | 长度由调用者传（CgiRequest 层 0x80=128B） |

### 3.3 mode 分支
- **mode 0**：FUN_000303c8 → 0x67/0x68/0x69/默认 四分支（FUN_0002b8e0 / FUN_0001c37c / FUN_0001c184 / FUN_0001bec0）。
- **mode 1（getstate/setstate 主体）**：FUN_00037304 类型码 → switch 分派（0xd2/0xda/0xe4/0x107/0x10c..0x112/0x114/0xb9/0xc9/0xb7/0x43/0x5a/0x5b/0x57..0x59/0x89/0xac/0xdf/0x2/0x3/0x0 → FUN_0002bc50/2b38c/2b518/2b698/2c36c 等）。
- 值查找 FUN_00030348 有界：`param_2 < max[表@0x62168+param_1*0xc]` 才查表，越界/type>0xed → 空串。

### 3.4 类型处理器抽查（3/236，全部安全）

| 处理器 | 类型码 | 值用法 | 判定 |
|---|---|---|---|
| FUN_0002bc50 PsmCmd_SetupSetsetting | 0x57/0x58/0x59/0x5b | FUN_0002ba34/2baa4/2bb14 值→数值转换（0x7fffffff 失败哨兵）→定长消息结构 FUN_00044808 发送 | 安全（无字符串拼接） |
| FUN_0002b518 | 0x16f..0x173 | switch 数值映射（1/5/10/15/30）→FUN_00043eb8 | 安全 |
| FUN_0002c36c PsmCmd_SetupSetsettingClock | 时钟类 | **`*(u8*)(buf+0x7f)=0` 强制 NUL 终止**（设计者防 FUN_00036b2c return-2 边角）→9 个数值转换器 | 安全 |

模式统一：值缓冲 → FUN_0002bxxx/2cxxx 数值转换器 → 488B 栈消息（memset 0x3e0 清零）→ FUN_00044808 提交。**未发现 sprintf/strcat/strcpy 二次拼接**。

## 4. POST 链
- PsmEvt_GetShmid_CgiRequest：query 无 → 拒；`mode==0x1a` 特例响应 0xf014；否则取/建 SysV shm → 响应（shm id+尺寸）给 cam_fcgi。
- body 进 shm 后由 psm 侧 multipart 解析器消费（boundary ≤71B 传入）——**待深挖（本表之外）**。

## 5. 0x4ef50 判定修正（旧 P1 路线翻案）
- FUN_0004ef50 = 菜单 XML item 生成器（`<item id="menu_item_id_%s" enable="%s" value="%s"/>`）：第一层无界 sprintf/strcat 到 .bss 静态缓冲（DAT_0009d024/0x9d824），**但输入三重受控**：id=硬编码菜单字符串、选项表=.data 常量、值=FUN_00030348 有界查表返回。→ **内部状态驱动，非 HTTP 输入可达**。
- 旧"psm 菜单溢出 @0x4ef50 远程可达"判定作废；psm 真正的远程面 = 本文档 §3 分发链（实测边界良好）。

## 6. 主线意义
1. **psm = 238 类型全量遥控 API**：mode=1 getstate/setstate 覆盖相机设置全谱（类型表 analysis/psm_type_table.json）；自定义客户端无需官方 app，直接 HTTP GET `/cam.cgi?mode=1&type=X&value=Y`（需配对或 127.0.0.1/USB 侧）。
2. **侧载二进制的网络通道**：psm 协议理解完整后，用户二进制可复用同款 socket 协议接入 lighttpd 暴露面。
3. **DOOM/增强功能**：相机状态（getstate 类型簇）+ 遥控（setstate）+ POST 上传（shm 链）均可程序化驱动。
4. 溢出路线降级：可见链边界良好；剩余候选 = 未抽查的 ~200 类型处理器（模式统一的数值转换，风险低）、POST multipart 解析器、0x4ef50 字节级对拍（装机版是否同版，待 rootfs2 RAM dump 对拍）。

## 7. 待办
- [ ] POST multipart 解析器（psm 侧）边界审计
- [ ] 装机 psm（output/s5_rootfs2_ram.bin）vs 官方 V29 psm 字节对拍（0x4ef50 及分发链是否同版）
- [ ] 236 类型处理器全量 grep（sprintf/strcat/strcpy 在值缓冲上的使用）——离线可跑
- [ ] 类型表 236 项名称 dump（DAT_0006d4f8 指针串）→ 补全 psm_type_table.json
- [ ] mode 表 28 项名称 dump（DAT_0006cd70）

---

## 5. Core-3 Linux 3.18.18 (`zimage` / `vmlinux`) 逆向

<!-- source: notes/RE_VMLINUX.md -->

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
3. `vmlinux` 全量 28,401 个 `kallsyms` 符号已于 2026-12-10 解码普查（见 [`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §3.1；**【勘误】旧记 "CIFS 365" 系误判，`cifs_* = 0`，实为 `squashfs_*` 352 符号**）。
4. zimage unused_data 180425B 尾段身份（piggy 后填充？）。

## 环境速查
- pyelftools 读 VA：PYTHONPATH=/work/.pylib2 + elftools.elf.elffile，PT_LOAD vaddr/memsz 定位。
- vmlinux 反编译根 output/decompiled/vmlinux/（_index.csv 17,026 行）。
- kallsyms 离线解析细节见 DEV_ASSIST_FINDINGS.md §3。

---

