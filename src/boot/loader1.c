/*
 * loader1.c —— Panasonic LUMIX DC-S5 boot 链第 1 级（NAND loader1，ARM，VA=文件偏移）
 *
 * 来源：/work/output/decompiled/loader1/（Ghidra 12.2 反编译）
 *       + capstone 全量反汇编核对（/work/output/decrypted/loader1.bin，0x1000B）
 *       + 字面量池逐 u32 解析（池 @0x258-0x2a8 / @0x69c / 拷贝块内嵌池 @0x810-0x83c）
 *       + 装机 NAND dump 交叉验证（/work/output/s5_flash_A_0_2MB.bin）
 *
 * 职责（一句话）：boot ROM 之后的第一级 —— 多核 bring-up、共享 SRAM mailbox 初始化、
 *   从 NAND 装载下一级（= loader2 头 6KB）、发布入口指针、全核汇聚后重入 VA0 引导窗口。
 *
 * ★ 与 notes/RE_BOOTCHAIN.md 的冲突声明（本文件以二进制字节实证为准，笔记三处修正）：
 *   1. 笔记 §2 第 7 步称“注册 0x70028000 → mailbox 指针 / ldr pc 跳 0x70028000”。
 *      实测 pool[0x284] = 0x70029D00（字节 00 9d 02 70，二次核对）：
 *      发布到 mailbox 槽 0x70029ce4/e8/ec 的指针、以及 core0 最终 ldr pc 的跳转目标
 *      都是 0x70029D00 —— 即文件内嵌、被拷到 SRAM 的 trampoline 入口，不是 0x70028000。
 *   2. 笔记 §2 第 4 步称“拷内嵌参数块 file 0x6b0..0x844 → mailbox 消息体区”。
 *      实测该 0x194B 块是【可执行 ARM 代码】（多核汇聚 trampoline，自带字面量池
 *      @file 0x810..0x83c），拷贝目标 0x70029D00..0x70029E94 是其运行地址。
 *   3. 笔记 §2 称“0x70028000 blob ... 不是真 loader2（页 11 起）；身份待对照”。
 *      实测装机 NAND dump：逻辑页 8..10（逻辑 0x4000..0x57FF）的内容与官方
 *      loader2.bin 的前 0x1800 字节【逐字节一致】→ loader1 装载的 6KB 就是
 *      LOADER2 的头部。loader2 镜像实际横跨 flash 逻辑 0x4000..0xD7FF（页 8..26），
 *      0x5800 只是 6KB 头窗口之后本体的起点；image3 紧随其后 @逻辑 0xD800（页 27）。
 *      （笔记 §1 的 "真loader2@0x5800"、"image3@0x15800" 按此修正。）
 *
 * 物理布局佐证：装机 dump 每物理页 2112B = 2048 数据 + 64 元数据（首 512B 扇区后
 *   22B、其余各 14B，元数据头 magic 0xC9 FF 92 00 ...），逻辑页号 N ↔ dump 偏移 N*2112。
 */

/* ========================================================================== */
/* 常量与内存布局（全部来自字面量池解析或反汇编立即数）                        */
/* ========================================================================== */

/* 共享 SRAM mailbox 协议（boot 链每一级共用，loader1/loader2 头/loader2 本体各持一份副本） */
#define S5_MB_SLOT_BASE      0x70029CE0u  /* mailbox 入口指针槽：[base + 4*core_id]，-1=未发布 */
#define S5_MB_SLOT_CORE0     0x70029CE0u
#define S5_MB_SLOT_CORE1     0x70029CE4u
#define S5_MB_SLOT_CORE2     0x70029CE8u
#define S5_MB_SLOT_CORE3     0x70029CECu
#define S5_MB_CORE_FLAGS     0x70029CF0u  /* 每核 1 字节到位标志；按阶段用 bit0/bit1/bit2 累积 */
#define S5_MB_TRAMPOLINE     0x70029D00u  /* 内嵌 trampoline 的 SRAM 运行地址（来自 pool[0x284]）*/
#define S5_MB_TRAMPOLINE_END 0x70029E94u
#define S5_STAGE_STACK_TOP   0x7002BFF0u  /* 片上 SRAM 顶部，core0 的 SP */

/* NAND 装载参数（reset 内的立即数） */
#define S5_L1_LOAD_PAGE      8u           /* NAND 逻辑页 8 = flash 逻辑 0x4000（loader2 头起点）*/
#define S5_L1_LOAD_BYTES     0x1800u      /* 3 页 6KB = loader2 头窗口大小 */
#define S5_L1_LOAD_DEST      0x70028000u  /* 装载目标：片上 SRAM（pool[0x280]） */

/* 内嵌 trampoline 块（file 0x6b0..0x844，拷贝到 0x70029D00） */
#define S5_L1_TRAMP_FILE_OFF   0x6B0u
#define S5_L1_TRAMP_FILE_END   0x844u     /* 0x194 字节，含代码 + 尾部字面量池 */

/* SoC 控制寄存器（0x7c01xxxx/0x7c14xxxx/0x7c16xxxx 系统控制器窗，语义 NOTE(推测)） */
#define S5_SYSCTL_EXC_FLAGS   0x7C0151F4u /* 异常标志：bit8 置位 + core_id<<10 */
#define S5_SYSCTL_EXC_PC      0x7C015200u /* 异常故障 PC 陷阱寄存器 */
#define S5_SYSCTL_EXC_STROBE  0x7C0151F0u /* 异常事件脉冲：先写 0 再写 1 */
#define S5_SYSCTL_BOOT_REMAP  0x7C148000u /* 引导窗握手：写 0x102 后轮询 (val&0xfff)==0x102 */
#define S5_SEC_CORE_GO_GATE    0x7C160148u /* 从核 GO 门：写 0xf 释放全部从核 */

/* GIC（分发器 0x70001000，CPU 接口按核 0x8000 步进） */
#define S5_GICD_BASE          0x70001000u
#define S5_GICD_CTL           (S5_GICD_BASE + 0x000)  /* 分发器 CTL=1 使能 */
#define S5_GICD_SGIR          (S5_GICD_BASE + 0xF00)  /* 软件中断：写 0x01000000 = 向除本核外广播 SGI#0 */
#define S5_GICD_CPENDSGIR     (S5_GICD_BASE + 0xF10)  /* 按核偏移：写 0xff 清 SGI pending */
#define S5_GICC_BASE(core)    (0x70002000u + (core) * 0x8000u) /* 每核 CPU 接口 */
#define S5_GICC_CTL(core)     (S5_GICC_BASE(core) + 0x00)      /* CTL=1 使能 */
#define S5_GICC_PMR(core)      (S5_GICC_BASE(core) + 0x04)     /* PMR=0xf0 优先级门槛 */

/* NAND 控制器 MMIO（pool @0x69c → 0x70021000） */
#define S5_NAND_MMIO_BASE     0x70021000u

typedef volatile uint16_t s5_nand_regs_t;  /* 16 位寄存器堆，按下标访问（下标*2=字节偏移） */

/* ========================================================================== */
/* 向量表（file 0x0..0x1C）—— 注意是 8 条 b 跳转指令而非地址字               */
/*   capstone: vec[0]=ea000011→0x4c  vec[1]=ea000005→0x20  vec[2]=ea000004→0x20 */
/*             vec[3]=ea000009→0x38  vec[4]=ea00000a→0x40  vec[5]=ea00000b→0x48 */
/*             vec[6]=ea000006→0x38  vec[7]=ea000005→0x38                       */
/*   笔记“vec[0]→0x4C、vec[7]→0x38”与此一致。                                   */
/* ========================================================================== */
/* b .+0x44 → reset(0x4c); undef/svc → 0x20; pabt/irq/fiq → 0x38; dabt → 0x40; */
/* notused → 0x48（死循环）                                                      */

/* ========================================================================== */
/* 异常桩（file 0x20 / 0x38 / 0x40）+ 统一异常入口 0x20c                       */
/*   0x20: mrs r4,spsr; tst #0x20; subeq r4,lr,#4 (ARM 态); subne r4,lr,#2    */
/*         (Thumb 态) → b 0x20c   （undef/svc 共用，判定异常时 CPU 的指令态）   */
/*   0x38: sub r4,lr,#4                 （pabt/irq/fiq：lr-4）→ b 0x20c        */
/*   0x40: sub r4,lr,#8                 （dabt：lr-8）→ b 0x20c                */
/* ========================================================================== */

/*
 * s5_loader1_exception_entry —— 异常统一入口（崩溃报告后无返回路径）
 * VA 0x0000020C (ARM)
 * 向 0x7c01xxxx 系统控制器窗报告异常类型/核号与故障 PC，然后脉冲事件寄存器。
 * NOTE(推测): 0x7c0151f4/200/1f0 是“崩溃原因报告”寄存器组（供常开域/看门狗观测）；
 *   报告后代码直接落入字面量池（随机执行）→ 实际效果 = 挂死，唯一恢复手段是拔电池。
 * 这就是 boot 链“崩溃恢复=拔电池”约束的根源。
 */
void s5_loader1_exception_entry(void) /* VA 0x0000020c (ARM)；r4 由异常桩带入 = 故障 PC */
{
    uint32_t core = 0, r; /* MPIDR & 3 */

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    core &= 3;

    /* [0x7c0151f4] = ([reg] & ~0x100) | 0x100 | (core << 10)：置异常标志位 + 核号 */
    r = *(volatile uint32_t *)S5_SYSCTL_EXC_FLAGS;
    r = (r & ~0x100u) | 0x100u | (core << 10);
    *(volatile uint32_t *)S5_SYSCTL_EXC_FLAGS = r;

    /* [0x7c015200] = 故障 PC（r4 = lr-4 / lr-2 / lr-8，由入口异常类型决定） */
    __asm volatile("str %0, [%1]" :: "r"(0 /* r4 */), "r"(S5_SYSCTL_EXC_PC) : "memory");

    /* 事件脉冲：[0x7c0151f0] 先写 0 再写 1 */
    *(volatile uint32_t *)S5_SYSCTL_EXC_STROBE = 0;
    *(volatile uint32_t *)S5_SYSCTL_EXC_STROBE = 1;

    /* 此后无代码：直接落入字面量池 = 挂死（见上） */
    for (;;) { }
}

/* ========================================================================== */
/* 裸机 NAND 读原语（Thumb，与 loader2 头 0x762 / loader2 本体 0x24e2 同族）    */
/* ========================================================================== */

/*
 * s5_loader1_nand_burst_read —— 512B 块突发读辅助
 * VA 0x000002AC (Thumb)
 * 从 [NAND+0x1c]（16 位数据口）连读 13×20 个半字（260 半字 = 512B 数据 + 8B 尾部，
 * 对应物理扇区 512+元数据布局），写入 param_1。
 * 返回：[NAND+0x42] bit8（探测失败标志）→ 1=失败 0=成功。
 */
uint32_t s5_loader1_nand_burst_read(uint16_t *dest) /* VA 0x000002ac (Thumb) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    uint32_t n;

    for (n = 0; n < 13; n++) {
        /* Ghidra 展开 20 次 ldrh/strh [nand+0x1c]；实际为循环展开，语义等价 */
        for (uint32_t j = 0; j < 20; j++)
            *dest++ = nand[0x1c / 2];
    }
    return (uint32_t)((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0); /* bit8 → 失败 */
}

/*
 * s5_loader1_nand_read —— 裸机 NAND 读原语（装载协议闭环，笔记 §2 TODO#1 定论）
 * VA 0x0000031A (Thumb)
 * 参数契约（caller: (8, 0x1800, 0x70028000) → 装载 loader2 头 3 页）：
 *   page  : 起始逻辑页号（2048B/页；page<<2 = 512B 块地址链）
 *   bytes : 字节数（bytes>>11 = 页数；(bytes&0x7ff)!=0 则进位）
 *   dest  : 目标缓冲
 * 寄存器图（base=0x70021000，16 位半字；与笔记 §2 “寄存器图”一致）：
 *   +0x6c 能力（低 nibble=通道号 1/2；bit6 → 触发码 0x30/0x70 变体）
 *   +0x40 片选/命令区（|=0x10 使能；|=1 启动；bit5 就绪）
 *   +0x04 命令/触发（0x1/0x100/0x102/0x200/0x208/0x700，轮询归零=完成）
 *   +0x14 地址寄存器（uVar7 | page_num；uVar7=0 或探测所得 0x92）
 *   +0x18 命令码 0x30（NAND read）
 *   +0x22 R/B# 就绪位（bVar1/bVar2 交替极性 + eor #1 = R/B# 翻转检测）
 *   +0x10/+0x12/+0x16/+0x58 参数寄存器（0xff / 0xfe00 / 0x78e|=变体）
 *   +0x1c 16 位数据口（页数据突发读）
 *   +0x42 bit8 = 出错标志（读失败跳出）
 * 通道自动探测：若能力低 nibble 非 1/2，先对页 0 做一次裸读探针，
 *   校验 [dest+0x200]（第二个 512B 扇区起点）== 0xC9（物理元数据 magic，
 *   与装机 dump 每扇区后 “c9 ff 92 00 ...” 元数据头吻合），
 *   成功后取 [dest+0x202] 的 u16（实测 0x0092）作为地址寄存器附加位重试主读。
 *   NOTE(推测): 0x92 来自 NAND 元数据，疑似“逻辑读模式”开关位。
 * 返回 0 = 成功；失败/无法恢复时原地死循环。
 */
uint32_t s5_loader1_nand_read(uint32_t page, uint32_t bytes, uint16_t *dest) /* VA 0x0000031a (Thumb) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    uint16_t addr_extra = 0;   /* uVar7：地址寄存器附加位（通道 1/2 时 0，探测后 0x92） */
    uint16_t trig_variant;     /* uVar9：0x30 / 0x70 / 0 */
    uint16_t cap = nand[0x6c / 2];
    uint32_t read_done = 0;     /* bVar3 */
    uint32_t block, blocks, k;

    if ((cap & 0xf) == 1 || (cap & 0xf) == 2)
        trig_variant = (cap & 0x40) ? 0x70 : 0x30;
    else
        trig_variant = 0;

    /* ---- 控制器初始化/复位序列（写后轮询归零） ---- */
    nand[0] = nand[0];                       /* 触发一次读改写（自刷新） */
    nand[0xe / 2] |= 0xff00;                 /* 参数 |= 0xff00 */
    while ((nand[6 / 2] & 1) == 0) { }       /* 等待就绪位 */
    nand[4 / 2] = 1;                         /* 触发 1 */
    nand[0x10 / 2] = 0xff;
    nand[0xe / 2] = 0xfe00;
    nand[4 / 2] = 0x100;                     /* 触发 0x100 */
    while (nand[4 / 2] != 0) { }
    nand[4 / 2] = 0x102;                     /* 触发 0x102 */
    while (nand[4 / 2] != 0) { }
    nand[0x12 / 2] = 0;
    nand[0x16 / 2] = 0;
    nand[0x10 / 2] = 0;
    nand[0x18 / 2] = 0x30;                    /* 命令码 0x30 = NAND read */
    nand[0x58 / 2] = 0;

main_read:  /* LAB_00000390 */
    blocks = (((bytes & 0x7ff) != 0) + (bytes >> 0xb)) * 4; /* 512B 块数（每页 4 块） */
    nand[0x40 / 2] |= 0x10;                   /* 片选/使能 |= 0x10 */
    {
        uint32_t rb_toggle = 0;                /* bVar1：R/B# 交替极性 */
        uint32_t in_page = 0;                  /* uVar10：页内 512B 块序号 0..3 */
        uint32_t done_blocks = 0;              /* uVar8 */
        uint32_t rb_toggle2 = 0;               /* bVar2 */
        block = page << 2;                     /* uVar15 = 块地址链 */
        k = page << 2;                         /* uVar16：ECC 检查用副本 */

        for (uint32_t i = 0; i < blocks; i++) {
            volatile s5_nand_regs_t *n = nand;

            /* 页内第 4 块（=下一页边界）：等待控制器、翻转 R/B#、重新片选 */
            if (in_page == 4) {
                if (done_blocks < blocks) {
                    while (nand[4 / 2] != 0) { }
                    done_blocks = (done_blocks + 1) & 0xffff;
                    if (rb_toggle) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1e) >= 0) { } }
                    else           { while ((nand[0x22 / 2] & 1) == 0) { } }
                    rb_toggle ^= 1;
                }
                while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { } /* bit5 就绪 */
                nand[0x40 / 2] |= 1;
                n = nand;
            }

            for (; in_page < 4; in_page++) {
                if ((block & 3) == 0) {
                    /* 页边界：写地址寄存器 = addr_extra | 页号；0x208/0x100 触发；0x78e|变体 读 */
                    nand[0x14 / 2] = addr_extra | (uint16_t)(block >> 2);
                    nand[4 / 2] = 0x208;
                    nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = trig_variant | 0x78e;
                } else {
                    /* 页内顺序读：0x200/0x100 触发；0x700 */
                    nand[4 / 2] = 0x200;
                    nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = 0x700;
                }
                while (nand[4 / 2] != 0) { }
                done_blocks = (done_blocks + 1) & 0xffff;
                block++;
                if (rb_toggle) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1e) >= 0) { } }
                else           { while ((nand[0x22 / 2] & 1) == 0) { } }
                rb_toggle ^= 1;                              /* R/B# 翻转检测 */
                while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { }
                nand[0x40 / 2] |= 1;
            }

            if (done_blocks < blocks) {
                if ((block & 3) == 0) {
                    nand[0x14 / 2] = addr_extra | (uint16_t)(block >> 2);
                    nand[4 / 2] = 0x208;
                    nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = trig_variant | 0x78e;
                } else {
                    nand[4 / 2] = 0x200;
                    nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = 0x700;
                }
                block++;
            }

            if (rb_toggle2) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1c) >= 0) { } }
            else            { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1d) >= 0) { } }
            rb_toggle2 ^= 1;

            /* 512B 突发：16 组 × 16 半字 = 256 半字数据口读 */
            for (uint32_t j = 0; j < 16; j++) {
                for (uint32_t h = 0; h < 16; h++)
                    *dest++ = nand[0x1c / 2];
            }

            /* ECC/格式校验：[+0x42] bit8 出错，或块对齐时首字节 != 0xC9 则跳出 */
            if ((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0 ||
                ((k & 3) == 0 && (char)nand[0x1c / 2] != (char)0xC9))
                goto read_exit;
            k++;
        }
        read_done = 1;   /* 全部块读完 */
    }

read_exit:  /* LAB_000005be */
    nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    if (addr_extra != 0 || read_done) {
        nand[0xe / 2] |= 0xff00;
        if (read_done)
            return 0;    /* 成功 */
        for (;;) { }     /* 探测后仍失败：死循环 */
    }

    /* ---- 通道未知（trig_variant==0）：页 0 裸读探针，最多 8 轮 ---- */
    nand[0x40 / 2] |= 0x10;
    {
        uint16_t probe_page = 0;
        uint32_t rb_toggle = 0, rb_toggle2 = 0, retries = 0, sub = 0;

        for (;;) {
            nand[0x14 / 2] = probe_page;       /* 探针页号 0,1,2... */
            nand[4 / 2] = 0x208;
            nand[4 / 2] = 0x100;
            while (nand[4 / 2] != 0) { }
            nand[4 / 2] = trig_variant | 0x78e;
            while (nand[4 / 2] != 0) { }
            probe_page++;
            if (rb_toggle) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1e) >= 0) { } }
            else           { while ((nand[0x22 / 2] & 1) == 0) { } }
            rb_toggle ^= 1;
            while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { }
            nand[0x40 / 2] |= 1;

            sub++;
            if (sub > 3) {
                /* 每 4 块做一次 512B 裸读 + magic 校验 */
                if (rb_toggle2) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1c) >= 0) { } }
                else            { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1d) >= 0) { } }
                rb_toggle2 ^= 1;
                uint32_t ok = s5_loader1_nand_burst_read(dest);
                if (ok == 0 && *(char *)((uint16_t *)dest + 0x100) == (char)0xC9)
                    break;                    /* 元数据 magic 命中 */
                retries++;
                sub = 0;
            }
            if (retries > 7)
                goto probe_fail;
        }

        /* 探针成功：取元数据 u16（实测 0x0092）作地址寄存器附加位，重试主读 */
        addr_extra = ((uint16_t *)dest)[0x101];
        goto main_read;
    }

probe_fail:  /* LAB_00000684 */
    nand[0xe / 2] |= 0xff00;
    for (;;) { }         /* 探测失败：死循环 */
    return 0;            /* 不可达 */
}

/* ========================================================================== */
/* reset 主流程（多核 bring-up + 下一级装载 + 发布跳转）                        */
/* ========================================================================== */

/*
 * s5_loader1_reset —— reset 入口（笔记 §2 九步的逐条对应）
 * VA 0x0000004C (ARM)
 * 流程：
 *   1. cpsr 关 IRQ/FIQ；SCTLR 关 I-cache/D-cache/MMU。
 *   2. MPIDR&3 分核：core0 → 主路径；其余 → secondary_park。
 * core0 主路径：
 *   ① 清 4 个 mailbox 指针槽（0x70029ce0/ce4/ce8/cec = -1）
 *      —— 笔记只记了 3 个，实测是 4 个（0x70029ce0 是从核槽，亦被清零）。
 *   ② 写 0xf → 0x7c160148（从核 GO 门，释放 3 个从核）。
 *   ③ 重开 I-cache（mcr c7,c5 invalidate + SCTLR |= 0x1000 + isb）。
 *   ④ 清 per-core 到位标志字 [0x70029cf0] = 0。
 *   ⑤ 拷内嵌 trampoline：file 0x6b0..0x844（0x194B，含池）→ 0x70029D00..0x70029E94。
 *   ⑥ SP = 0x7002bff0。
 *   ⑦ blx 0x31a：NAND 读 (页 8, 0x1800B) → 0x70028000 —— 装载 loader2 头 6KB。
 *   ⑧ 发布 trampoline 入口 0x70029D00 → mailbox 槽 ce4/e8/ec。
 *      ★注意：发布的是 0x70029D00，非笔记所称 0x70028000（见文件头声明 1）。
 *   ⑨ GICD CTL=1；GICD_SGIR=0x01000000（向从核广播 SGI#0 唤醒）。
 *   ⑩ ldr pc = 0x70029D00：core0 进入 trampoline。
 * 从核路径（secondary_park）：每核 GICC 使能 + PMR=0xf0 → 轮询 GO 门 == 0xf →
 *   dsb+wfi 挂起 → SGI 唤醒后清 pending、轮询本核 mailbox 槽 != -1 → bx 跳入。
 */
void s5_loader1_reset(void) /* VA 0x0000004c (ARM) */
{
    uint32_t core, r, sctlr;
    volatile uint32_t *src, *dst;

    /* 1. cpsr 关 IRQ/FIQ */
    __asm volatile("cpsid if");

    /* 2. SCTLR 关 I-cache / D-cache / MMU（bic 0x1000 / 0x4 / 0x1） */
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(sctlr));
    sctlr &= ~0x1000u; sctlr &= ~0x4u; sctlr &= ~0x1u;
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(sctlr));

    /* 3. MPIDR 分核 */
    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    if (core & 3)
        goto secondary_park;                 /* b 0x16c */

    /* ---- core0 主路径 @0x84 ---- */
    /* ① 清 mailbox 指针槽 ×4 */
    *(volatile uint32_t *)S5_MB_SLOT_CORE0 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0xFFFFFFFFu;

    /* ② 从核 GO 门：写 0xf 释放全部从核 */
    *(volatile uint32_t *)S5_SEC_CORE_GO_GATE = 0xf;

    /* ④ 清 per-core 到位标志字（给 trampoline 的汇聚屏障用） */
    *(volatile uint32_t *)S5_MB_CORE_FLAGS = 0;

    /* ③ I-cache 重开：invalidate entire I-cache (ICIALLU) + SCTLR |= I + isb */
    __asm volatile("mcr p15, #0, %0, c7, c5, #0" :: "r"(0));
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r | 0x1000));
    __asm volatile("isb sy");

    /* ⑤ 拷贝内嵌 trampoline：file 0x6b0..0x844 → SRAM 0x70029D00（字拷贝 + 字节尾巴） */
    src = (volatile uint32_t *)(uintptr_t)(S5_L1_TRAMP_FILE_OFF);
    dst = (volatile uint32_t *)S5_MB_TRAMPOLINE;
    while ((uintptr_t)dst < S5_MB_TRAMPOLINE_END) {
        if (S5_MB_TRAMPOLINE_END - (uintptr_t)dst >= 4)
            *dst++ = *src++;
        else
            *(volatile uint8_t *)dst++ = *(volatile uint8_t *)(src++);
    }

    /* ⑥ SP = 片上 SRAM 顶部 */
    __asm volatile("mov sp, %0" :: "r"(S5_STAGE_STACK_TOP));

    /* ⑦ NAND 装载：页 8（=flash 逻辑 0x4000）起 3 页 6KB → 0x70028000 */
    (void)s5_loader1_nand_read(S5_L1_LOAD_PAGE, S5_L1_LOAD_BYTES,
                               (uint16_t *)S5_L1_LOAD_DEST);

    /* ⑧ 发布 trampoline 入口 0x70029D00 → mailbox 槽（3 个从核槽） */
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = S5_MB_TRAMPOLINE;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = S5_MB_TRAMPOLINE;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = S5_MB_TRAMPOLINE;

    /* ⑨ GIC：分发器使能 + 广播 SGI#0（唤醒挂起的从核去 trampoline 报到） */
    *(volatile uint32_t *)S5_GICD_CTL = 1;
    *(volatile uint32_t *)S5_GICD_SGIR = 0x01000000;

    /* ⑩ 跳入 trampoline（同址 pool[0x284] = 0x70029D00） */
    __asm volatile("ldr pc, =0x70029D00");
    return;

secondary_park:  /* @0x16c —— 从核停车路径 */
    {
        uint32_t c = core & 3;

        /* 每核 GICC：CTL=1、PMR=0xf0 */
        *(volatile uint32_t *)S5_GICC_CTL(c) = 1;
        *(volatile uint32_t *)S5_GICC_PMR(c) = 0xf0;

        /* 等 core0 写 GO 门 = 0xf（从核在冷启动时被硬件扣住，GO 门放开后才走到这里） */
        while (*(volatile uint32_t *)S5_SEC_CORE_GO_GATE != 0xf) { }

        for (;;) {
            __asm volatile("dsb sy");
            __asm volatile("wfi");                     /* 挂起，等 SGI#0 唤醒 */

            /* 唤醒后：清本核 SGI pending（GICD_CPENDSGIR + core*0x8000，写 0xff） */
            *(volatile uint8_t *)(S5_GICD_CPENDSGIR + c * 0x8000) = 0xff;

            /* 轮询本核 mailbox 槽：!= -1 时跳入发布入口（loader1 轮里 = trampoline） */
            __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
            r = *(volatile uint32_t *)(S5_MB_SLOT_BASE + (core & 3) * 4);
            if (r != 0xFFFFFFFFu) {
                __asm volatile("bx %0" :: "r"(r));
            }
        }
    }
}

/* ========================================================================== */
/* 内嵌 trampoline（file 0x6b0..0x844 → 运行于 0x70029D00..0x70029E94）        */
/* ★ 笔记修正点 2：这是可执行代码（多核汇聚 + 引导窗重映射握手 + 全核重入 VA0）  */
/*   不是“mailbox 消息体/参数块”。字面量池 @file 0x810..0x83c 已解析内联。       */
/* ========================================================================== */

/*
 * s5_loader1_trampoline —— 第 1.5 级（全核汇聚与交接）
 * VA 0x70029D00 (ARM)（运行地址 = SRAM，来源 file 0x6b0）
 * 入口按 MPIDR 分核：
 *   core0 → 等从核全部报到（[0x70029cf0] == 0x01010100，即 3 个从核各置自己的字节=1）
 *           → 清 mailbox 槽 ×4 → 置自己的到位字节（[0x70029cf0] 变 0x01010101）
 *           → 引导窗握手：写 0x102 → [0x7c148000]，轮询 (val & 0xfff) == 0x102
 *             NOTE(推测): 该握手切换 VA0 引导窗的映射目标（mask ROM 装的 loader1
 *             窗口 → 刚装载到 0x70028000 的 loader2 头 6KB 窗口），是链交接的关键。
 *           → 发布 0x70029E34（尾部关中断/关 MMU 桩）→ mailbox 槽 ce4/e8/ec
 *           → GICD_SGIR 广播（第二次唤醒从核）→ ldr pc = 0x70029E34（自己进尾部桩）
 *   从核  → 置自己到位字节 [0x70029cf0+core]=1 → 等四核全齐（== 0x01010101）
 *           → dsb + wfi（第二次停车）→ 唤醒后清 SGI pending
 *           → 轮询本核 mailbox 槽 != -1 → bx 0x70029E34（进尾部桩）
 * 尾部桩 @0x70029E34（core0 经 ldr pc 进入；从核经 mailbox bx 进入；同一份代码）：
 *   cpsr |= 0xc0 关 IRQ/FIQ；SCTLR &= ~(I|C|MMU)；dsb/isb；
 *   ldr pc = 0x00000000 —— 全核干净地重入 VA0 引导窗口 = 进入 loader2 头
 *   （其向量表就在 VA0；文件偏移==VA 的约定即由此而来）。
 */
void s5_loader1_trampoline(void) /* VA 0x70029d00 (ARM) */
{
    uint32_t core, r;
    volatile uint32_t *flags = (volatile uint32_t *)S5_MB_CORE_FLAGS;

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    if (core & 3)
        goto tramp_secondary;

    /* ---- core0：等 3 个从核报到 ---- */
    while (*flags != 0x01010100u) { }

    /* 清 mailbox 槽 ×4 */
    *(volatile uint32_t *)S5_MB_SLOT_CORE0 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0xFFFFFFFFu;

    /* 置自己的到位字节 → 0x01010101（放行从核等待） */
    *(volatile uint8_t *)(S5_MB_CORE_FLAGS + 0) = 1;

    /* 引导窗握手 0x102（见文件头/函数头注释） */
    *(volatile uint32_t *)S5_SYSCTL_BOOT_REMAP = 0x102;
    while ((*(volatile uint32_t *)S5_SYSCTL_BOOT_REMAP & 0xfff) != 0x102) { }

    /* 发布尾部桩入口 0x70029E34 → 从核槽 */
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0x70029E34;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0x70029E34;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0x70029E34;

    /* GIC 写入（保持分发器使能状态，与 loader1 主路径相同的 0x70001f00/0x1000000） */
    *(volatile uint32_t *)S5_GICD_SGIR = 0x01000000;

    /* core0 跳入尾部桩（ldr pc = [pool]=0x70029e34） */
    __asm volatile("ldr pc, =0x70029E34");
    return;

tramp_secondary:  /* @0x70029dac */
    *(volatile uint8_t *)(S5_MB_CORE_FLAGS + (core & 3)) = 1;   /* 报到 */
    while ((*flags & 0x01010101u) != 0x01010101u) { }            /* 等四核全齐 */

    for (;;) {
        __asm volatile("dsb sy");
        __asm volatile("wfi");                                    /* 第二次停车 */

        *(volatile uint8_t *)(S5_GICD_CPENDSGIR + (core & 3) * 0x8000) = 0xff;
        __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
        r = *(volatile uint32_t *)(S5_MB_SLOT_BASE + (core & 3) * 4);
        if (r != 0xFFFFFFFFu) {
            __asm volatile("bx %0" :: "r"(r));                    /* → 尾部桩 */
        }
    }
}

/*
 * s5_loader1_trampoline_tail —— 尾部桩（全核汇合点 → 重入 VA0）
 * VA 0x70029E34 (ARM)
 * 四核都会到这里（core0: ldr pc 直入；从核: mailbox bx 进入）。
 * 全部关中断、关 cache/MMU 后跳 VA 0x00000000 —— 引导窗此时已由 0x7c148000
 * 握手切到 loader2 头（SRAM 0x70028000 的 6KB 窗口），于是全核进入 loader2
 * 的向量表，boot 链进入第 2 级。
 */
void s5_loader1_trampoline_tail(void) /* VA 0x70029e34 (ARM) */
{
    uint32_t r;

    __asm volatile("cpsid if");                       /* cpsr |= 0xc0 */
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    r &= ~0x1000u; r &= ~0x4u; r &= ~0x1u;            /* 关 I-cache/D-cache/MMU */
    __asm volatile("dsb sy");
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r));
    __asm volatile("isb sy");

    __asm volatile("ldr pc, =0x00000000");             /* 重入 VA0 引导窗口 */
}
