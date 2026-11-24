# S5 boot 链逆向工程记录（RE_BOOTCHAIN）

> 任务背景：全量逆向/反编译所有松下固件二进制（P0-P5 路线见仓库文档体系）。
> 本文 = P2 boot 链阶段成果。素材：`output/decrypted/`（官方 V29 明文）+ `output/rea/disasm/*.lst`（capstone sweep）。
> 反汇编线性扫读产物已就位；Ghidra headless 农场（Ghidra 12.2 + JDK21）在跑，深度反编译产物落地后补 §6。
> 基址约定：loader1/2 文件偏移=VA；loader3 VA=0x80000000+off；zboot VA=0x80120000+off；program VA=0x06280000+off。

---

## 1. 装机 boot 链总图（NAND 直读实证，背景事实）

```
flash(NAND):
  loader1@0x0        (4KB, 四冗余备份区)
  真loader2@0x5800   (官方 38912B=0x9800)
  image3@0x15800    (建 MMU 页表 0x86270000 + 装 program 0x86280000 的 boot 程序)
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
6. **blx 0x31a（Thumb 函数）参数 (r0=8, r1=0x1800, r2=0x70028000)** = 加载 blob 到片上 SRAM 0x70028000。
7. 注册 0x70028000 → 0x70029ce4/e8/ec 三个 mailbox 指针（入口指针发布）。
8. 写 1 → 0x70001000（GIC distributor）、0x01000000 → 0x70001f00。
9. **ldr pc 跳 0x70028000**（core0 进入刚加载的 blob）。

### 从核路径 @0x16C
per-core GICC@0x70002000+core*0x8000（CTL=1、PMR=0xf0）→ 轮询 0x7c160148==0xf（等 core0 GO）→ dsb+wfi 挂起。

### 字面量池 @0x258-0x29C
0x70029ce4/e8/ec、0x7c160148、0x70029d00、0x6b0、0x7002bff0、0x70028000、0x70001000、0x70001f00、0x70002000、0x70002004。

### 待定项（Ghidra 反编译后闭环）
- **0x31a Thumb 函数**（@0x318 bx lr 前函数尾 + 0x31a push.w 起）= 存储读原语（SPI/NAND?）。参数 (8, 0x1800, 0x70028000) 语义未定：r1=0x1800=6144B 与真 loader2@flash 0x5800（dump 20480B）不匹配，可能 r0=8=命令码/页号或 blob 为另一阶段。
- 0x70028000 blob 身份（真 loader2? 另一 SRAM 阶段? 协处理器固件?）待定。

**loader1 定性**：boot ROM 后第一级 —— 多核 bring-up + 共享 SRAM mailbox 初始化 + 从存储加载下一级 blob + 发布入口指针 + 跳转。

## 3. loader2 初步（38912B=0x9800）

- 向量表同族：vec[0]→0x4C reset；异常统一入口 +0x248。
- @0x1A4 `mov r1,#0x8000`、@0x1AC **blx 0x762（Thumb 函数）** —— 与 loader1 的 blx 0x31a 同款"ARM 主体调 Thumb 存储原语"模式。
- @0x2E0 movt r0,#0x7f08、@0x2E8 movt r1,#0x7001 → **UART（0x7f08xxxx）与 GIC（0x7001xxxx）地址装配**。
- linear sweep 有乱码段（字面量池被当代码解）；124 个 bl/blx 调用。
- 深挖待 Ghidra（P2 农场产物）。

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
2. 0x70028000 blob 身份（对照真 loader2@0x5800 内容）。
3. loader3 → zboot → image3 的跳转链与 MMU 建表流程反编译。
4. key 模板（program file 0xE55840）搬运者数据流追踪（program 项目定向反编译）。
