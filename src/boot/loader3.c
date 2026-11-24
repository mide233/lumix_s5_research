/*
 * loader3.c —— Panasonic LUMIX DC-S5 boot 链第 3 级（RAM 镜像，ARM）
 *
 * 来源：/work/output/decompiled/loader3/（11 函数）
 *       + capstone 补齐 Ghidra 未导出的入口骨架（向量表/reset/MMU/分核派发）
 *       + 字面量池逐 u32 解析（池 @file 0x440-0x498 等）。
 *
 * 身份与运行环境：
 *   · VA = 0x80000000 + 文件偏移；镜像 48KB（0xC000）；与装机 RAM dump 逐字节一致
 *     （笔记 §1/§4 已验证）。RAM 里紧邻 zboot @0x80120000（2048B）。
 *   · 向量表变体：vec[0]→+0x50（reset）、vec[7]→+0x38（笔记 §1 的 "vec[0]→+0x50、
 *     vec[7]→+0x4c" 中 vec[7] 实测为 +0x38，vec[6]→+0x4c —— 笔记笔误按此修正）。
 *   · 有效内容：0x0..0xA000 代码（笔记 §4 b1 结论一致），无任何 crypto 常量
 *     （AES S-box/SHA/P-256 均无 → 不含软件解密 —— 笔记结论维持）。
 *   · 自带 MMU：reset 内 bl 0x800004cc 建【页表 @0x86270000】、bl 0x800004b0 设
 *     TTBR0=0x86270000 / DACR=0xFFFFFFFF，随后 SCTLR |= 5 开 MMU+D-cache。
 *
 * ★ 与 notes/RE_BOOTCHAIN.md 的冲突声明（以二进制字节实证为准）：
 *   1. 笔记 §1 称 image3 “建 MMU 页表 0x86270000 + 装 program 0x86280000”。
 *      实测【页表 0x86270000 由 loader3 的 reset 路径建立】（bl 0x800004cc，
 *      池字 [0x800010d0]=0x86270000、[0x80000464]=0x86270000）。
 *      image3（flash 页 27，40KB）的职责按本修正重新定性：它是 loader3 之前的
 *      装载级（把 loader3/zboot 等搬入 RAM），页表与 program 装载归 loader3。
 *   2. boot 链终点实证：loader3 末尾发布 VA 0x330（分核派发桩）→
 *      core0/1/2：bl 0x80002160 → bl 0x80002084(0x800) → ldr pc = 0x06280004
 *      【= program.bin（ThreadX 主固件）VA 基址 0x06280000 的 reset 入口】；
 *      core3：向 [0x80128000] 写 -1 后 wfi 轮询，等最终入口指针写入再跳转。
 *      页表把 VA 0x06280000 映到 program 的 DRAM 物理装载位（0x86280000 域）。
 *   3. loader3 的低地址虚拟窗：.bss/.data/栈/状态字节都在 VA 0x0000D000-0x0001xxxx
 *      （例：NAND 片选状态字节 @VA 0xD024）—— 即页表把低 128KB 虚拟窗映射到
 *      SRAM 划痕区。解析 Ghidra 的 0xD024/0x60000 等地址时必须按“MMU 已开”理解。
 *
 * 职责（一句话）：多核第四轮汇聚 + 建 MMU 页表并开启缓存 + Pin 控制器/NAND/
 *   通道命令引擎驱动层就位 + 分核派发：core0-2 交棒 program.bin（0x06280004），
 *   core3 留守 0x80128000 等最终入口。
 */

/* ========================================================================== */
/* 常量（字面量池解析值）                                                       */
/* ========================================================================== */

#define S5_L3_PAGE_TABLE     0x86270000u  /* 池 [0x800010d0] / [0x80000464]：TTBR0 */
#define S5_L3_PROGRAM_ENTRY 0x06280004u  /* 池 [0x800004a4]：program.bin reset 入口 */
#define S5_L3_CORE3_MAILBOX  0x80128000u  /* 池 [0x800004a0]：core3 最终入口槽 */

#define S5_MB_SLOT_CORE1     0x70029CE4u  /* mailbox 协议（与 loader1/2 同约定）*/
#define S5_MB_SLOT_CORE2     0x70029CE8u
#define S5_MB_SLOT_CORE3     0x70029CECu
#define S5_MB_CORE_FLAGS     0x70029CF0u  /* loader3 用 bit3 汇聚（掩码 0x08080800）*/
#define S5_MB_STAGE_FLAG     0x70029CF4u  /* 读 loader2 本体留下的阶段标志 */
#define S5_GICD_SGIR         0x70001F00u
#define S5_GICD_CPENDSGIR    0x70001F10u
#define S5_GICC_CTL(core)    (0x70002000u + (core) * 0x8000u)
#define S5_GICC_PMR(core)     (0x70002004u + (core) * 0x8000u)

/* SoC 系统控制器 / 异常报告（家族地址，loader1/2 同款） */
#define S5_SYSCTL_BASE       0x7C015000u  /* 池 [0x800026d4] / [0x80004824]：PIN/系统寄存器窗 */
#define S5_SYSCTL_EXC_FLAGS  0x7C0151F4u
#define S5_SYSCTL_EXC_PC     0x7C015200u
#define S5_SYSCTL_EXC_STROBE 0x7C0151F0u

/* NAND（第 4 份家族原语；池 [0x80005bc4]=0x70021000）*/
#define S5_NAND_MMIO_BASE    0x70021000u
#define S5_L3_NAND_STATE     0x0000D024u  /* 池 [0x80005bc0]：虚拟窗内状态字节
                                             （+0 = 片选号，+1 = 控制器模式 '`'/0x90）*/

/* 通道命令引擎（NOTE(推测)：DMA/显示/输入类命令序列器，0xBC 记录式指令流）*/
#define S5_L3_CH0_CTRL       0x7F000D00u  /* 池 [0x80006384]：+0 状态 +1 GO +2 模式 +3 命令缓冲地址 */
#define S5_L3_CH1_CTRL       0x7F001D00u  /* 池 [0x80006388] */
#define S5_L3_CH2_CTRL       0x7F002D00u  /* 池 [0x8000638c] */
#define S5_L3_CH0_STAT       0x7F000000u  /* 池 [0x8000637c]：+idx*8，状态在 +0x100 */
#define S5_L3_CH1_STAT       0x7F001000u  /* 池 [0x80006380] */
#define S5_L3_CMD_BUF        0x70029000u  /* 池 [0x800063f8]：命令流缓冲（SRAM）*/

typedef volatile uint16_t s5_nand_regs_t;
typedef volatile uint32_t s5_l3_reg_t;

/* ========================================================================== */
/* 向量表（file 0x0..0x1C，b 跳转指令）                                        */
/*   vec[0]→0x50 reset   vec[1]/vec[2]→0x20   vec[3]/vec[7]→0x38              */
/*   vec[4]→0x40 (dabt) vec[5]→0x48          vec[6]→0x4c (irq)                */
/*   异常报告家族与 loader1/2 同（0x7c0151f4/200/1f0），dabt 入口 0x800003c8    */
/*   另解码 DFSR(c5,c0) 故障码写入 0x7c0151f4 bit12-16（比前两级更细）。       */
/* ========================================================================== */

/*
 * s5_loader3_mmureg_setup —— TTBR0/DACR/TLB 装订（Ghidra 未导出，capstone 重建）
 * VA 0x800004B0 (ARM)；r0 = 页表基（caller 传 0x86270000）
 *   invalidate entire unified TLB (mcr c8,c7,0) → TTBR0 = r0 → DACR = 0xFFFFFFFF。
 */
void s5_loader3_mmureg_setup(uint32_t ttbr0) /* VA 0x800004b0 (ARM) */
{
    __asm volatile("mcr p15, #0, %0, c8, c7, #0" :: "r"(0));
    __asm volatile("mcr p15, #0, %0, c2, c0, #0" :: "r"(ttbr0));
    __asm volatile("mcr p15, #0, %0, c3, c0, #0" :: "r"(0xFFFFFFFFu));
}

/*
 * s5_loader3_pagetable_build —— 建 0x86270000 页表（Ghidra 未导出，骨架已验）
 * VA 0x800004CC (ARM)
 * 入口立即数：r3=0、r5=0xff、r6=0x100000、r2=[0x800010d0]=0x86270000、
 *   r4=[0x800010d4]=0x00015C06（映射描述符参数）。
 * 建表内容（NOTE(推测): 按 VA 0x06280000↔0x86280000 program 映射 + 0x80000000
 *   自身恒等 + MMIO 恒等 + 低 128KB 虚拟窗→SRAM 划痕推导）。
 */
void s5_loader3_pagetable_build(void) /* VA 0x800004cc (ARM) */
{
    volatile uint32_t *pt = (volatile uint32_t *)S5_L3_PAGE_TABLE;

    /* 映射循环体位于 0x800004cc..0x800010e7（未导出区），基址/粒度参数如上。
       保真注：完整逐描述符序列未反编译导出，勿据此重写固件 —— 需要时用
       capstone 对 0x800004cc..0x800010e7 全扫后补。*/
    (void)pt;
}

/* ========================================================================== */
/* reset 主流程（Ghidra 未导出，capstone 全量核对）                             */
/* ========================================================================== */

/*
 * s5_loader3_reset —— 第四轮多核汇聚 + MMU 开启 + 交棒 program.bin
 * VA 0x80000050 (ARM)
 * 流程（capstone 逐指令）：
 *   1. 关 IRQ/FIQ；SCTLR 关 MMU/I-D cache；SP = 0x13000（低虚拟窗栈顶）。
 *   2. MPIDR 分核：core0 → 主路径；从核 → 0x80000240 停车（bit3 协议）。
 *   3. 等 3 个从核置 bit3（[0x70029cf0]&0x08080800==0x08080800）→ 清 mailbox
 *      槽 ×4 → I-cache 重开。
 *   4. bl 0x800004cc：建页表 @0x86270000。
 *   5. bl 0x800004b0(0x86270000)：TTBR0/DACR/TLB。
 *   6. ACTLR |= 0x40；SCTLR |= 5（MMU+D-cache 开！）+ dsb + bl 0x800068e4
 *      （缓存/TLB 维护）→ isb。
 *   7. bss 清零 VA 0xD044..0xE144；数据拷贝 VA 0xD000..0xD044 ← file 0x9868。
 *   8. blx 0x800010e8（Thumb 初始化）→ 每核 GICC CTL=1/PMR=0xf0。
 *   9. 置自己 flag bit3（→0x08080808）→ bl 0x80001148 → blx 0x80001cf4 →
 *      blx 0x80001e64（驱动/子系统初始化，未导出区）。
 *  10. 读 [0x70029cf4]（loader2 本体阶段标志）→ 清 [0x7c0151f4] 低字节
 *      （异常标志复位）→ blx 0x80005eac(标志) → bl 0x80006850。
 *  11. 发布分核派发桩 VA 0x330 → mailbox 槽 ce4/e8/ec → SGIR 广播 →
 *      ldr pc = 0x330（自己进派发桩）。
 */
void s5_loader3_reset(void) /* VA 0x80000050 (ARM) */
{
    uint32_t core, r, sctlr;
    volatile uint32_t *s, *d;

    __asm volatile("cpsid if");
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(sctlr));
    sctlr &= ~0x1000u; sctlr &= ~0x4u; sctlr &= ~0x1u;
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(sctlr));

    __asm volatile("mov sp, %0" :: "r"(0x13000u));      /* 低虚拟窗栈顶 */

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    if (core & 3)
        goto l3_secondary_park;

    while ((*(volatile uint32_t *)S5_MB_CORE_FLAGS & 0x08080800u) != 0x08080800u) { }

    *(volatile uint32_t *)0x70029CE0u = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0xFFFFFFFFu;

    __asm volatile("mcr p15, #0, %0, c7, c5, #0" :: "r"(0));
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r | 0x1000));
    __asm volatile("isb sy");

    s5_loader3_pagetable_build();                        /* bl 0x800004cc */
    s5_loader3_mmureg_setup(S5_L3_PAGE_TABLE);           /* bl 0x800004b0 */

    __asm volatile("mrc p15, #0, %0, c1, c0, #1" : "=r"(r));
    if (!(r & 0x40)) {
        r |= 0x40;                                      /* ACTLR bit6 */
        __asm volatile("mcr p15, #0, %0, c1, c0, #1" :: "r"(r));
    }
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    r |= 5;                                              /* SCTLR: MMU + D-cache */
    __asm volatile("dsb sy");
    /* bl 0x800068e4：缓存/TLB 维护（未导出区） */
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r));
    __asm volatile("isb sy");

    /* bss 清零 VA 0xD044..0xE144 */
    d = (volatile uint32_t *)0x0000D044u;
    {
        volatile uint32_t *end = (volatile uint32_t *)0x0000E144u;
        while ((uintptr_t)end - (uintptr_t)d >= 4) *d++ = 0;
        while (d != end) *(volatile uint8_t *)d++ = 0;
    }
    /* 数据拷贝 VA 0xD000..0xD044 ← file 0x9868 */
    s = (volatile uint32_t *)(uintptr_t)0x80009868u;
    d = (volatile uint32_t *)0x0000D000u;
    {
        volatile uint32_t *end = (volatile uint32_t *)0x0000D044u;
        while ((uintptr_t)end - (uintptr_t)d >= 4) *d++ = *s++;
        while (d != end) *(volatile uint8_t *)d++ = *(volatile uint8_t *)s++;
    }

    /* blx 0x800010e8（Thumb 初始化，未导出区） */
    *(volatile uint32_t *)S5_GICC_CTL(core & 3) = 1;
    *(volatile uint32_t *)S5_GICC_PMR(core & 3) = 0xf0;

    *(volatile uint8_t *)S5_MB_CORE_FLAGS |= 8;          /* bit3 报到 → 0x08080808 */
    /* bl 0x80001148 / blx 0x80001cf4 / blx 0x80001e64：驱动初始化（未导出区）*/

    r = *(volatile uint8_t *)S5_MB_STAGE_FLAG;           /* loader2 本体留下的标志 */
    *(volatile uint32_t *)S5_SYSCTL_EXC_FLAGS &= ~0xFFu; /* 异常标志低字节复位 */
    /* blx 0x80005eac(r) / bl 0x80006850：按标志分支的初始化（未导出区）*/

    /* 发布分核派发桩 0x330 并广播 */
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0x330;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0x330;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0x330;
    *(volatile uint32_t *)S5_GICD_SGIR = 0x01000000;
    __asm volatile("ldr pc, =0x330");
    return;

l3_secondary_park:  /* VA 0x80000240 */
    {
        uint32_t c = core & 3;
        *(volatile uint8_t *)(S5_MB_CORE_FLAGS + c) |= 8;
        for (;;) {
            __asm volatile("dsb sy");
            __asm volatile("wfi");
            *(volatile uint8_t *)(S5_GICD_CPENDSGIR + c * 0x8000) = 0xff;
            __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
            r = *(volatile uint32_t *)(0x70029CE0u + (core & 3) * 4);
            if (r != 0xFFFFFFFFu)
                __asm volatile("bx %0" :: "r"(r));
        }
    }
}

/*
 * s5_loader3_dispatch —— 分核派发桩（boot 链终点交棒）
 * VA 0x80000330 (ARM)
 * core0/1/2 → bl 0x80002160 → bl 0x80002084(0x800) → ldr pc = 0x06280004
 *   （program.bin = ThreadX 主固件的 reset 入口，VA 基 0x06280000）。
 * core3 → [0x80128000] = -1 → dsb+wfi → 唤醒清 SGI pending →
 *   轮询 [0x80128000] != -1 → 跳入（最终入口指针由后续固件写入）。
 */
void s5_loader3_dispatch(void) /* VA 0x80000330 (ARM) */
{
    uint32_t core;

    __asm volatile("cpsid if");
    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    core &= 3;

    if (core == 3) {
        /* core3：留守 0x80128000 最终入口槽 */
        for (;;) {
            *(volatile uint32_t *)S5_L3_CORE3_MAILBOX = 0xFFFFFFFFu;
            __asm volatile("dsb sy");
            __asm volatile("wfi");
            *(volatile uint8_t *)(S5_GICD_CPENDSGIR + core * 0x8000) = 0xff;
            uint32_t r = *(volatile uint32_t *)S5_L3_CORE3_MAILBOX;
            if (r != 0xFFFFFFFFu) {
                __asm volatile("mov pc, %0" :: "r"(r));
            }
        }
    }

    /* core0/1/2：交棒 program.bin */
    /* bl 0x80002160 / bl 0x80002084(0x800)：末段初始化（未导出区）*/
    __asm volatile("ldr pc, =0x06280004");
}

/* dabt 异常入口（VA 0x800003C8 起的家族扩展）：解码 DFSR(c5,c0) 故障码 →
   写入 0x7c0151f4 bit12-16，bit8+core<<10 置位，故障 PC → 0x7c015200，
   脉冲 0x7c0151f0 —— 比前两级的异常报告多带故障状态码。 */

/* ========================================================================== */
/* Pin 控制器驱动（0x7c015000 系统控制器 PINCTRL 窗）                           */
/* ========================================================================== */

/*
 * s5_loader3_spin_lock —— 独占自旋锁获取（LDREX/STREX）
 * VA 0x800022A0 (ARM)
 * 锁字地址 = 0x60000 + channel*0x40（低虚拟窗内的锁组）。
 * 关 IRQ + DMB → LDREX 抢锁位 bit0 → 成功置 1；失败自旋。
 * 出口把 apsr 保存值写入 *saved（保真保留原控制流）。
 */
void s5_loader3_spin_lock(int channel, uint32_t *saved) /* VA 0x800022a0 (ARM) */
{
    volatile uint32_t *lock = (volatile uint32_t *)(0x60000 + channel * 0x40);
    uint32_t tmp;

    __asm volatile("cpsid if");
    __asm volatile("dmb sy");
    do {
        __asm volatile("ldrex %0, [%1]" : "=r"(tmp) : "r"(lock));
        if (tmp & 1)
            continue;                      /* 已被占用 */
        __asm volatile("strex %0, %1, [%2]" : "=&r"(tmp) : "r"((uint32_t)((*lock) | 1)), "r"(lock) : "memory");
    } while (tmp != 0);
    __asm volatile("dmb sy");
    *saved = 0;                            /* 保真：原文写回 apsr 快照位组 */
}

/* s5_loader3_spin_unlock —— 释放锁字（0）并返回保存值
 * VA 0x800054C4 (ARM) */
uint32_t s5_loader3_spin_unlock(int channel, uint32_t *saved) /* VA 0x800054c4 (ARM) */
{
    volatile uint32_t *lock = (volatile uint32_t *)(0x60000 + channel * 0x40);
    uint32_t v = *saved;
    __asm volatile("dmb sy");
    *lock = 0;
    __asm volatile("dmb sy");
    return v;
}

/*
 * s5_loader3_pin_set —— PINCTRL 位设置/清除
 * VA 0x800025B8 (ARM)；寄存器组 0x7c015000 + 0x1d4..0x1e4
 * pin_id < 0x100 → 0x1d4（8 位宽，掩码 1<<(pin&0xff)）
 * pin_id < 0x200 → 0x1d8；< 0x300 → 0x1dc；< 0x401 → 0x1e0；其余 → 0x1e4（均 32 位宽）
 * enable=1 置位 / 否则清位。
 */
void s5_loader3_pin_set(uint32_t *pin_cfg) /* VA 0x800025b8 (ARM) */
{
    volatile s5_l3_reg_t *base = (volatile s5_l3_reg_t *)S5_SYSCTL_BASE;
    uint32_t pin = pin_cfg[0], enable = pin_cfg[1];
    uint32_t bit, reg;

    if (pin < 0x100)      { bit = 1u << (pin & 0xff); reg = 0x1D4; }
    else if (pin < 0x200) { bit = 1u << (pin & 0x1f); reg = 0x1D8; }
    else if (pin < 0x300) { bit = 1u << (pin & 0x1f); reg = 0x1DC; }
    else if (pin < 0x401) { bit = 1u << (pin & 0x1f); reg = 0x1E0; }
    else                  { bit = 1u << (pin & 0x1f); reg = 0x1E4; }

    if (enable == 1)
        base[reg / 4] = base[reg / 4] | bit;
    else
        base[reg / 4] = base[reg / 4] & ~bit;
}

/*
 * s5_loader3_pin_apply —— 加锁应用一条 PIN 配置（锁通道 2）
 * VA 0x800040D4 (ARM)；返回常量 400（原码字面值）
 */
uint32_t s5_loader3_pin_apply(uint32_t pin, uint32_t enable, uint32_t a, uint32_t b) /* VA 0x800040d4 (ARM) */
{
    uint32_t cfg[2] = { pin, enable };
    s5_loader3_spin_lock(2, cfg);          /* 保真：原码以栈槽传锁保存值 */
    s5_loader3_pin_set(cfg);
    (void)s5_loader3_spin_unlock(2, cfg);
    (void)a; (void)b;
    return 400;
}

/*
 * s5_loader3_ctx_write —— 按标志把 cfg[0..0x1c] 写入系统控制器上下文窗
 * VA 0x800044DA (ARM)；窗口 0x7c015000 + {0x74,0x78,0x80,...,0x128}
 * cfg[0x1d..0x39] 逐项为“是否写对应槽位”的开关（==1 才写）。
 * 映射表（原序）：cfg[0]→+0x74  cfg[1]→+0x78  cfg[2]→+0x80  cfg[3]→+0x88
 *   cfg[4]→+0x8c  cfg[5]→+0x90  cfg[6]→+0xa0  cfg[7]→+0xa4  cfg[8]→+0xa8
 *   cfg[9]→+0xb0  cfg[10]→+0xb4 cfg[11]→+0xb8 cfg[12]→+0xbc cfg[13]→+0xc0
 *   cfg[14]→+0xc4 cfg[15]→+0xc8 cfg[16]→+0xcc cfg[17]→+0xd0 cfg[19]→+0xdc
 *   cfg[20]→+0xe0 cfg[22]→+0xec cfg[23]→+0x100 cfg[24]→+0x114 cfg[25]→+0x11c
 *   cfg[26]→+0x120 cfg[27]→+0x124 cfg[28]→+0x128
 */
void s5_loader3_ctx_write(uint32_t *cfg) /* VA 0x800044da (ARM) */
{
    volatile s5_l3_reg_t *ctx = (volatile s5_l3_reg_t *)S5_SYSCTL_BASE;
    static const uint8_t off[29] = {   /* 槽位号 → 上下文偏移（原序保真）*/
        0x74,0x78,0x80,0x88,0x8C,0x90,0xA0,0xA4,0xA8,0xB0,
        0xB4,0xB8,0xBC,0xC0,0xC4,0xC8,0xCC,0xD0,0x00,0xDC,
        0xE0,0x00,0xEC,0x00,0x100,0x00,0x114,0x11C,0x120,
    };
    uint32_t slots[] = { 0x1D,0x1E,0x1F,0x20,0x21,0x22,0x23,0x24,0x25,0x26,
                         0x27,0x28,0x29,0x2A,0x2B,0x2C,0x2D,0x2E,0x30,0x31,
                         0x33,0x34,0x35,0x36,0x37,0x38,0x39 };
    uint32_t val[]  = { 0,1,2,3,4,5,6,7,8,9,0xA,0xB,0xC,0xD,0xE,0xF,0x10,0x11,0x13,0x14,0x16,0x17,0x18,0x19,0x1A,0x1B,0x1C };

    for (uint32_t i = 0; i < sizeof(slots)/sizeof(slots[0]); i++) {
        if (cfg[slots[i]] == 1 && off[val[i]] != 0)
            ((volatile uint32_t *)((uintptr_t)ctx + off[val[i]]))[0] = cfg[val[i]];
    }
}

/*
 * s5_loader3_pin_table_apply —— 引脚功能表应用（PINCTRL 大开关）
 * VA 0x8000464E (ARM)
 * cfg[0] = 功能命令码（0x100..0x14B / 0x12B..0x133 / 0x137..0x14B），
 * 其余 cfg[1..0x1c] 为上下文值；按命令码点亮“哪些槽位要写”的标志组，
 * 再经 s5_loader3_ctx_write 落到系统控制器。
 * （保真：0x140/0x145/0x146 与 0x148..0x14b 两个 case 组同写两标志——
 *   原码 case 落穿行为保留。）
 */
void s5_loader3_pin_table_apply(uint32_t *cfg) /* VA 0x8000464e (ARM) */
{
    uint32_t out[0x1D + 1];
    uint32_t i;

    for (i = 0; i <= 0x1A; i++) out[i] = 0;      /* local_ec..local_88：值区 */
    for (; i <= 0x39; i++) out[i] = 0;           /* 标志区清零 */

    out[0] = cfg[1]; out[1] = cfg[2];  out[2] = cfg[3];  out[3] = cfg[4];
    out[4] = cfg[5]; out[5] = cfg[6];  out[6] = cfg[7];  out[7] = cfg[8];
    out[8] = cfg[9]; out[9] = cfg[10]; out[10] = cfg[11]; out[11] = cfg[12];
    out[12] = cfg[13]; out[13] = cfg[14]; out[14] = cfg[15]; out[15] = cfg[16];
    out[16] = cfg[17]; out[17] = cfg[18]; out[18] = cfg[19]; out[19] = cfg[20];
    out[20] = cfg[21]; out[21] = cfg[22]; out[22] = cfg[23]; out[23] = cfg[24];
    out[24] = cfg[25]; out[25] = cfg[26]; out[26] = cfg[27]; out[27] = cfg[28];
    /* 原码取到 cfg[0x1c]（local_80）止；0x1d..0x39 为标志位区 */

    switch (cfg[0]) {
    case 0x100: out[0x13] = 1; break;                       /* local_44 */
    case 0x101: out[0x14] = 1; break;                       /* local_3c */
    case 0x102: out[0x15] = 1; break;                       /* local_40 */
    case 0x103: out[0x16] = 1; break;                       /* local_48 */
    case 0x104: out[0x17] = 1; break;                       /* local_4c */
    case 0x105: case 0x106: out[0x18] = 1; break;           /* local_50 */
    case 0x107: out[0x21] = 1; break;                       /* local_10 */
    case 0x108: case 0x109: case 0x10A: out[0x1E] = 1; break; /* local_1c */
    case 0x10B: case 0x119: out[0x1A] = 1; break;          /* local_58 */
    case 0x10C: case 0x10D: case 0x10E: case 0x10F: case 0x11D:
        out[0x20] = 1; break;                               /* local_64 */
    case 0x110: out[0x1F] = 1; break;                       /* local_68 */
    case 0x111: case 0x112: case 0x113: case 0x114: case 0x115:
    case 0x116: case 0x117: case 0x11F: case 0x120:
        out[0x22] = 1; break;                               /* local_6c */
    case 0x118: out[0x23] = 1; break;                       /* local_18 */
    case 0x11A: case 0x11E: case 0x127: case 0x128:
        out[0x1B] = 1; break;                               /* local_5c */
    case 0x11B: out[0x24] = 1; break;                       /* local_14 */
    case 0x11C: out[0x1D] = 1; break;                       /* local_60 */
    case 0x123: out[0x25] = 1; break;                       /* local_70 */
    case 0x124: out[0x1C] = 1; break;                       /* local_78 */
    case 0x125: out[0x12] = 1; break;                       /* local_34 */
    case 0x126: out[0x13+0] = 1; break;                     /* local_38（同槽 0x13）*/
    case 0x129: case 0x12A: out[0x27] = 1; break;            /* local_8  */
    case 0x12B: case 0x12C: out[0x26] = 1; break;           /* local_20（0x12B/0x12C=299/300）*/
    case 0x12D: case 0x12E: case 0x12F: case 0x130: case 0x131:
    case 0x132: case 0x133: case 0x134: case 0x135: case 0x136:
    case 0x138: case 0x13A: case 0x13B: case 0x13D: case 0x13E:
    case 0x13F: out[0x28] = 1; break;                       /* local_c  */
    case 0x137: case 0x13C: out[0x19] = 1; break;           /* local_74 */
    case 0x139: out[0x11] = 1; break;                       /* local_54 */
    case 0x140: case 0x145: case 0x146: out[0x0A] = 1;      /* local_2c（落穿）*/
        /* fallthrough */
    case 0x141: case 0x142: case 0x143: case 0x144: out[0x0B] = 1; break; /* local_28 */
    case 0x148: case 0x149: case 0x14A: case 0x14B: out[0x0A] = 1; break;
    default: break;
    }
    s5_loader3_ctx_write(out);
}

/* ========================================================================== */
/* NAND 原语（第 4 份家族副本；基 0x70021000）                                  */
/* ========================================================================== */

/*
 * s5_loader3_nand_set_addr —— 行/列地址装订（含 16 位数据口模式差异）
 * VA 0x800057C8 (ARM)
 * 控制器模式字节 @VA 0xD025：'`'(0x60) / 0x90(-0x70) 两类
 *   —— 0x90：地址寄存器 +0x12 只装低 8 位（param_2 & 0xff）
 *   —— 其他：地址寄存器 +0x12 装 16 位
 * 行地址 → +0x14（低 16 位），页内高位 → +0x16（(param_1>>16)&0xff）。
 */
void s5_loader3_nand_set_addr(uint32_t row, uint16_t col) /* VA 0x800057c8 (ARM) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    uint8_t mode = *(volatile uint8_t *)(S5_L3_NAND_STATE + 1);

    if (mode != 0x60) {   /* '`' */
        if (mode == 0x90) {
            nand[0x12 / 2] = col & 0xff;   /* 老控制器：8 位地址口 */
            return;
        }
        nand[0x12 / 2] = col;              /* 16 位地址口 */
    }
    nand[0x14 / 2] = (uint16_t)row;
    nand[0x16 / 2] = (uint16_t)((row >> 0x10) & 0xff);
}

/*
 * s5_loader3_nand_chipselect —— 片选切换（0/1/2）
 * VA 0x80005EEC (ARM)
 * 片选状态字节 @VA 0xD024；切换时 +0x0e |= 0xff00 且清 (0x100 << cs)。
 */
void s5_loader3_nand_chipselect(uint32_t cs) /* VA 0x80005eec (ARM) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;

    if (cs < 3 && *(volatile uint8_t *)S5_L3_NAND_STATE != cs) {
        *(volatile uint8_t *)S5_L3_NAND_STATE = (uint8_t)cs;
        nand[0xE / 2] = (uint16_t)((nand[0xE / 2] | 0xFF00) & ~(0x100 << cs));
    }
}

/*
 * s5_loader3_nand_burst_read —— 单扇区裸读（520B：512 数据 + 8 元数据尾）
 * VA 0x80005856 (ARM)
 * 序列：+0x40|=0x10 片选使能 → +0x10=0 → 模式字节置 0x30 → +0x18=0x30
 *   → chipselect(0) → set_addr(param_1, 0) → +0x0e&=~2 → +0x02=0x208
 *   → +0x04=0x100 轮询归零 → 触发 [模式窗+10]|0x78e → R/B# 轮询 +0x22
 *   → +0x40|=1（三次，各带 bit5 就绪轮询）→ +0x40|=0x1000 →
 *   13×20 半字突发（+0x1c 数据口）→ 返回 [+0x42] bit8（失败标志）。
 */
uint32_t s5_loader3_nand_burst_read(uint32_t row, uint16_t *dest) /* VA 0x80005856 (ARM) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    uint32_t n;

    nand[0x40 / 2] |= 0x10;
    nand[0x10 / 2] = 0;
    *(volatile uint8_t *)(S5_L3_NAND_STATE + 1) = 0x30;   /* 模式字节置读命令 */
    nand[0x18 / 2] = 0x30;                                /* 命令码 0x30 */
    s5_loader3_nand_chipselect(0);
    s5_loader3_nand_set_addr(row, 0);
    nand[0xE / 2] &= ~2u;

    nand[2 / 2] = 0x208;                                  /* +0x02 = 0x208（地址相）*/
    nand[4 / 2] = 0x100;
    while (nand[4 / 2] != 0) { }
    nand[4 / 2] = *(volatile uint16_t *)((uintptr_t)0xD024u + 10) | 0x78E;  /* 触发读 */
    while (nand[4 / 2] != 0) { }

    while ((nand[0x22 / 2] & 1) == 0) { }                 /* R/B# 就绪 */
    for (uint32_t k = 0; k < 3; k++) {
        nand[0x40 / 2] |= 1;
        while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { }
    }
    while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1d) >= 0) { }  /* 等 R/B# 翻转 */
    nand[0x40 / 2] |= 0x1000;

    for (uint32_t blk = 0; blk < 13; blk++)              /* 13 组 × 20 半字突发 */
        for (uint32_t h = 0; h < 20; h++)
            *dest++ = nand[0x1c / 2];

    return (uint32_t)((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0);
}

/* ========================================================================== */
/* 通道命令引擎（0xBC 记录式命令流 + 三通道提交口）                              */
/* ========================================================================== */

/*
 * s5_loader3_cmd_submit —— 构造命令流并提交到通道引擎
 * VA 0x80005F1C (ARM)
 * cfg 布局（int*）：[0]=通道 0/1/2，[1]=通道内槽号，[2]/[3]=两段载荷，
 *   [4]/[5]=配置位，[6]/[7]=收发宽（8/0x10/0x20/0x40→0..3，其他=4），
 *   [8]=字节率基准，[9]=模式字节，[10]=命令流缓冲（=0x70029000）。
 * 通道寄存器（四字组）：ch0 0x7f000d00 / ch1 0x7f001d00 / ch2 0x7f002d00：
 *   +0 状态(bit0 忙)、+1 GO（写 0 启动）、+2 模式（槽号<<24|0xa00000）、
 *   +3 命令流地址（字节序反转装订）。
 * 命令流（NOTE(推测): 0xBC=记录头、01/02=记录类型、0x20/0x22=变长字段头、
 *   04 08 38 <rel> / 3C <rel> = 跳转/循环骨架、0x13 00 = 结束）。
 * 长度适配：uVar11 = cfg[8] / ((分频+1)*(cfg[6]>>3))，>0x100 时用 0x22 双字节
 *   长度码（并补 0x20 0xFF 溢出段），否则 0x20 单字节。
 * 完成判定：轮询状态窗（ch0 0x7f000000/ch1 0x7f001000/ch2 0x7f002000，+槽*8+0x100）
 *   的低 4 位；非零 = 完成，返回 0。
 */
uint32_t s5_loader3_cmd_submit(int *cfg, uint32_t a2, uint32_t *a3, uint32_t a4) /* VA 0x80005f1c (ARM) */
{
    volatile s5_l3_reg_t *ctrl, *stat;
    uint8_t *buf = (uint8_t *)(uintptr_t)cfg[10];
    uint32_t len_rate, div_a, div_b, code, ch = cfg[0], n, p = 0x12;

    (void)a2; (void)a3; (void)a4;

    /* 收发宽 → 0..4 编码 */
    div_a = (cfg[6] == 8) ? 0 : (cfg[6] == 0x10) ? 1 : (cfg[6] == 0x20) ? 2
          : (cfg[6] == 0x40) ? 3 : 4;
    div_b = (cfg[7] == 8) ? 0 : (cfg[7] == 0x10) ? 1 : (cfg[7] == 0x20) ? 2
          : (cfg[7] == 0x40) ? 3 : 4;

    /* 通道忙等待 + 初次模式装订（+2 = 槽号*0x10001）*/
    ctrl = (volatile s5_l3_reg_t *)(ch == 0 ? S5_L3_CH0_CTRL : ch == 1 ? S5_L3_CH1_CTRL : S5_L3_CH2_CTRL);
    while (ctrl[0] & 1) { }
    ctrl[2] = cfg[1] * 0x100 + 0x10001;   /* 保真：原文两处不同基数并存 */
    ctrl[1] = 0;

    /* 分频比：取收发两侧小者，算 (小<<4)/大 - 1 */
    if (cfg[7] < cfg[6])      { code = 0xF; n = (((cfg[7] & 0xFFFF) << 4) / (cfg[6] & 0xFFFF) - 1) & 0xFFFF; }
    else if (cfg[6] < cfg[7]) { code = (((cfg[6] & 0xFFFF) << 4) / (cfg[7] & 0xFFFF) - 1) & 0xFFFF; n = 0xF; }
    else                      { code = 0xF; n = 0xF; }

    len_rate = (uint32_t)cfg[8] / ((n + 1) * ((uint32_t)cfg[6] >> 3));

    /* 控制字（位域拼装，池 [0x80006390] = 0x06801A00 作底）*/
    {
        uint32_t ctl = (uint32_t)(uint8_t)cfg[9] << 0x1C | code << 0x12 | div_b << 0x0F
                     | cfg[5] << 0x0E | n << 4 | div_a << 1 | cfg[4] | 0x06801A00;

        buf[0] = 0xBC; buf[1] = 0x01;                       /* 记录 01：控制字 */
        buf[2] = (uint8_t)ctl; buf[3] = (uint8_t)(ctl >> 8);
        buf[4] = (uint8_t)(ctl >> 0x10); buf[5] = (uint8_t)(ctl >> 0x18);
        buf[6] = 0xBC; buf[7] = 0x00;                        /* 记录 02 前缀 */
        buf[8] = (uint8_t)cfg[2]; buf[9] = (uint8_t)((uint32_t)cfg[2] >> 8);
        buf[10] = (uint8_t)((uint32_t)cfg[2] >> 0x10); buf[11] = (uint8_t)((uint32_t)cfg[2] >> 0x18);
        buf[12] = 0xBC; buf[13] = 0x02;
        buf[14] = (uint8_t)cfg[3]; buf[15] = (uint8_t)((uint32_t)cfg[3] >> 8);
        buf[16] = (uint8_t)((uint32_t)cfg[3] >> 0x10); buf[17] = (uint8_t)((uint32_t)cfg[3] >> 0x18);

        /* 长度字段：短码 0x20 <len-1>；长码 0x22 <len>>8 -1> + 溢出补 0x20 0xFF */
        int again = 1, start = 0;
        while (again) {
            again = 0;
            if (len_rate < 0x101) {
                if (start) { buf[p] = 0x20;
                             buf[p + 1] = (len_rate & 0xff) ? (uint8_t)(len_rate - 1) : 0xFF; }
            } else {
                if (!start) { buf[p] = 0x22; buf[p + 1] = (uint8_t)((len_rate >> 8) - 1); p += 2; start = 1; }
                if (start) { buf[p] = 0x20; buf[p + 1] = 0xFF; }
            }
            p += 2;
            buf[p++] = 0x04; buf[p++] = 0x08;
            buf[p] = 0x38; buf[p + 1] = (uint8_t)(p - 0x12 - 2 + 2); p += 2;
            if (len_rate > 0x100 && !start) { buf[p] = 0x3C; buf[p + 1] = (uint8_t)(p - 0x12 - 2); p += 2; }
            if (len_rate > 0x100 && !start) again = 1;
        }
        buf[p] = 0x13; buf[p + 1] = 0;                       /* 结束记录 */
    }

    /* 提交：等忙清 → +2 = 槽号*0x1000100 + 0xA00000 → +3 = 缓冲地址（字节反转）*/
    while (ctrl[0] & 1) { }
    {
        uint32_t addr = (uint32_t)(uintptr_t)buf;
        ctrl[2] = (uint32_t)cfg[1] * 0x1000100 + 0xA00000;
        ctrl[3] = ((addr & 0xFF) << 0x18) | ((addr & 0xFF0000) >> 8)
                | ((addr & 0xFF00) << 8) | ((addr & 0xFF000000) >> 0x18);
        ctrl[1] = 0;                                         /* GO */
    }

    /* 完成轮询：状态窗 + 槽*8 + 0x100 低 4 位非零 */
    stat = (volatile s5_l3_reg_t *)(ch == 0 ? S5_L3_CH0_STAT : ch == 1 ? S5_L3_CH1_STAT : S5_L3_CH1_STAT + 0x1000);
    for (;;) {
        uint32_t s = stat[cfg[1] * 2 + 0x40] & 0xF;          /* +0x100（四字步）*/
        if (s != 0)
            return 0;
    }
}

/*
 * s5_loader3_cmd_run —— 通道 0 单提交包装
 * VA 0x800063BE (ARM)；cfg = {ch=0, slot=0, 载荷=param_1, 参数2|0x80000000,
 *   0, 1, 0x10, 0x10, 0x200, 模式=0, 缓冲=0x70029000}
 */
void s5_loader3_cmd_run(uint32_t param_1, uint32_t param_2) /* VA 0x800063be (ARM) */
{
    int cfg[11] = {
        0,                                  /* 通道 0 */
        0,                                  /* 槽号 0 */
        (int)param_1,                       /* 载荷 A */
        (int)(param_2 & 0xFFFFFFF | 0x80000000),  /* 载荷 B（bit31 标志）*/
        0, 1, 0x10, 0x10, 0x200, 0,
        (int)S5_L3_CMD_BUF,                 /* 命令流缓冲 0x70029000 */
    };
    (void)s5_loader3_cmd_submit(cfg, 0, 0, 0);
}
