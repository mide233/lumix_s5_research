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
7. 注册 0x70028000 → 0x70029ce4/e8/ec 三个 mailbox 指针（入口指针发布）。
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

**其他初步**：@0x2E0 movt r0,#0x7f08、@0x2E8 movt r1,#0x7001 → UART（0x7f08xxxx）与 GIC（0x7001xxxx）地址装配；124 个 bl/blx 调用；@0x30c..0x336 独立小函数（构造命令半字，查表 [table+r0*4] 后写寄存器偏移 0/4/0x10）。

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
