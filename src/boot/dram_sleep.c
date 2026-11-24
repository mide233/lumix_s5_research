/*
 * dram_sleep.c —— Panasonic LUMIX DC-S5 深睡微码（dram_sleep，Thumb，6144B，基址 0）
 *
 * 来源：/work/output/decompiled/dram_sleep/（16 项）+ capstone 补齐 Ghidra 未识别的
 *       入口子调用（file 0x106 / 0x2fa / 0x4a0 / 0x4e8 / 0x6fe）与池解析。
 *
 * 职责（一句话）：深度睡眠执行体 —— 按参数收起双通道模块与 PMIC 电源轨、
 *   把恢复上下文存进常开域（0x7c0151f0+4..0x10 槽）并脉冲通知，然后核心
 *   原地停机到下一次硬复位。
 *
 * 笔记对应（RE_BOOTCHAIN §4 “睡眠态 DDR 保持微码” b1 画像）：
 *   · “0xb51f push {r0-r4,lr} 起手 + bl 序列” ✓（入口内部 0x534 等处以
 *     push.w 全寄存器开场的睡眠/缓存子程序族）。
 *   · 模块驱动层（0xa50..0xdf0）是 loader2 本体同名函数【逐指令孪生副本】
 *     （reg_or/and/poll、mod_reset、mod_wait、dma_setup、irq_status/ack、
 *     win_sel —— 错误码 0x000aaf86/0x000aaf9e/0x000aafa3 亦同源），连同
 *     0x7c3c/0x7c3e 双通道窗口一起，说明睡眠收起操作作用在 boot 期
 *     loader2 初始化过的同一对外设模块上。
 *
 * 恒等池（file 0x698 / 0x74 / 0xe0c..0xe34）：
 *   0x7c0151f0（常开域上下文+脉冲窗）、0x7f081000（串行控制器状态窗）、
 *   0x00047ce5 / 0x0006ef91（轮询超时上限）、0x02020202（mod_reset 模式字）、
 *   0x7c3c8968 / 0x7c3e8968（模块 IRQ 状态）、0x7c3c896c（模块 IRQ ACK）。
 */

/* 常开域“睡眠上下文 + 事件脉冲”窗（与 loader1/2/3 的异常报告寄存器同址家族：
 * 0x7c0151f0 = 脉冲位，+4..+0x10 = 16 字节恢复上下文槽）*/
#define S5_DS_AON_CTX       0x7C0151F0u
#define S5_DS_SYSCTL_DDR    0x7C0151D8u   /* 睡眠序列写 0xdffffeff（DDR 保持配置）*/
#define S5_DS_SER_BASE      0x7F081000u   /* 串行控制器（睡眠前最后写 +0x50）*/
#define S5_DS_PMIC_REG      0x488u        /* PMIC 电源控制寄存器（经 SCB ch3）*/

/* 双通道模块窗口（= loader2 本体 0x7c3c0000 / 0x7c3e0000）*/
#define S5_DS_MOD0          0x7C3Cu      /* 通道上下文常量（左移 16 位成基址）*/
#define S5_DS_MOD1          0x7C3Eu

/* ========================================================================== */
/* 入口（睡眠态主流程）                                                         */
/* ========================================================================== */

/*
 * s5_dram_sleep_entry —— 深睡入口（4 个参数 = 睡眠配置，收编为栈上下文）
 * VA 0x00000000 (Thumb)
 * 流程（Ghidra + capstone 保真）：
 *   1. 栈上保存 4 参数；bl 0x4e8 = 从常开域槽（0x7c0151f0+4..0x10）读回
 *      16 字节 —— 若常开域留有“恢复上下文”则覆盖参数区（暖启动恢复）。
 *   2. NG 标志为 0 时把返回 PC 存入 [ctx+0x4f]（字节装订，保真保留）。
 *   3. NEON/浮点上下文：mrc/mcr c14,cr1（FPEXC 族）+ SCTLR 高 32 位
 *      & ~5（关 MMU/D-cache 的上半运算，见 0x6fe 缓存维护序列）。
 *   4. bl 0x6fe：缓存/TLB 维护（内部 bl 0x7d6，DC 逐路清刷，mov #0x200000）。
 *   5. bl 0x106：双通道模块睡眠序列（mod_reset(1) ×2 → 模块操作 0x80 →
 *      0x18c → mod_wait(0) → [0x7c0151d8] = 0xdffffeff DDR 保持配置）。
 *   6. 若参数 bit9 置位且 [0x7f081000] bit4 清（串行控制器已静默）：
 *      参数 |= 0x100 后 bl 0x4a0 —— 上下文存常开域 + 脉冲 0→1 + 【原地死循环】
 *      （正式睡死点）。
 *   7. bl 0x2fa：PMIC 0x488 电源轨收起（掉电序列 + 0x698 拍延时循环）。
 *   8. r5 → [0x7f081000+0x50]（串行控制器最后一笔状态写）。
 *   9. 原地死循环（等硬复位/唤醒源）。
 */
void s5_dram_sleep_entry(uint32_t cfg0, uint32_t cfg1, uint32_t cfg2, uint32_t cfg3) /* VA 0x00000000 (Thumb) */
{
    uint32_t ctx[4] = { cfg0, cfg1, cfg2, cfg3 };
    uint32_t restored;

    /* bl 0x4e8：常开域槽 → ctx[0..3]（返回恢复标志）*/
    restored = s5_ds_aon_ctx_restore(ctx);

    /* 保真：原文条件分支把返回 PC 写入 [ret+0x4f]（字节越界装订保留原样）*/
    if (!(restored & 0x80000000u)) {     /* in_NG 判定（保真）*/
        *(volatile uint32_t *)((uintptr_t)&restored + 0x4f) = 0;  /* = unaff_pc */
    }

    /* NEON/浮点上下文（FPEXC mrc/mcr c14,cr1 族）—— 保真两条 coproc 读写 */
    __asm volatile("vmrs r0, fpexc" ::: "r0");
    {
        uint32_t v = ((uint32_t)(uintptr_t)&restored >> 0) & 0xFFFFFFFAu;
        __asm volatile("vmsr fpexc, %0" :: "r"(v));
        (void)v;
    }

    (void)s5_ds_cache_maintain();                 /* bl 0x6fe */
    s5_ds_module_sleep();                        /* bl 0x106 */

    if (((int32_t)(ctx[0] << 0x16) < 0) &&
        (-1 < (int32_t)((uint32_t)*(volatile uint16_t *)0x7F081000u << 0x1b))) {
        ctx[0] |= 0x100;
        s5_ds_sleep_dead(ctx);                    /* bl 0x4a0：存上下文+脉冲+睡死 */
    }

    s5_ds_pmic_sleep();                          /* bl 0x2fa */

    *(volatile uint32_t *)(0x7F081000u + 0x50) = 0;  /* 保真：r5（睡眠序号）落入 +0x50 */
    for (;;) { }                                 /* 终点：原地停机 */
}

/* 异常桩（VA 0x0C/0x10/0x18/0x1C，Thumb）：pabt/dabt/irq/fiq 全部为
 * “读上下文/脉冲后 halt_baddata”的残桩 —— 睡眠态不预期任何异常/中断，
 * 到达即等价停机（保真保留 Ghidra 的截断语义）。 */

/* ========================================================================== */
/* 睡眠子序列（Ghidra 未识别，capstone 重建）                                   */
/* ========================================================================== */

/* 常开域上下文：存 4 字 → [0x7c0151f0+4..0x10]，脉冲 0→1，然后原地死循环 */
static void s5_ds_sleep_dead(uint32_t *ctx) /* VA 0x000004a0 (Thumb) */
{
    volatile uint32_t *aon = (volatile uint32_t *)S5_DS_AON_CTX;

    aon[1] = ctx[0]; aon[2] = ctx[1]; aon[3] = ctx[2]; aon[4] = ctx[3];
    *aon = 0;                                   /* 脉冲：先 0 */
    *aon = 1;                                   /*      后 1（通知常开域）*/
    for (;;) { }                                 /* 睡死点（b .）*/
}

/* 常开域上下文读回：[0x7c0151f0+4..0x10] → ctx[0..3]，返回 0 */
static uint32_t s5_ds_aon_ctx_restore(uint32_t *ctx) /* VA 0x000004e8 (Thumb) */
{
    volatile uint32_t *aon = (volatile uint32_t *)S5_DS_AON_CTX;

    ctx[0] = aon[1]; ctx[1] = aon[2]; ctx[2] = aon[3]; ctx[3] = aon[4];
    return 0;
}

/* 缓存/TLB 维护入口（内部 bl 0x7d6：DC 逐路清刷，块粒度 0x3f，步进 0x200000）*/
static uint32_t s5_ds_cache_maintain(void) /* VA 0x000006fe (Thumb) */
{
    /* 0x708..：bic r6,r0,#0x3f … mov.w r8,#0x200000 … rsbs 循环 —— 逐路
       缓存维护的典型骨架；完整循环体见 file 0x708..0x7d6。*/
    return 0;
}

/*
 * s5_ds_module_sleep —— 双通道模块睡眠序列
 * VA 0x00000106 (Thumb)
 * 流程（capstone 逐指令）：
 *   mod_reset(0x7c3c,1) → mod_reset(0x7c3e,1)（双通道软复位+0x8084 模式字）
 *   → bl 0x80 / bl 0x18c（模块关断操作，未导出区）
 *   → mod_wait(0)（等两通道 0x120 bit31 归零）
 *   → [0x7c0151d8] = 0xdffffeff（DDR 保持/睡眠配置写入系统控制器）。
 */
static void s5_ds_module_sleep(void) /* VA 0x00000106 (Thumb) */
{
    if (s5_ds_mod_reset(S5_DS_MOD0, 1) != 0) goto out;
    if (s5_ds_mod_reset(S5_DS_MOD1, 1) != 0) goto out;
    /* bl 0x80(0x7c3c) / bl 0x18c(0x7c3e)：通道关断（未导出区）*/
    if (s5_ds_mod_wait(0) != 0) goto out;
    *(volatile uint32_t *)S5_DS_SYSCTL_DDR = 0xDFFFFEFFu;
out:
    return;
}

/*
 * s5_ds_pmic_sleep —— PMIC 电源轨收起
 * VA 0x000002FA (Thumb)
 * 流程（capstone）：0x488 读改写掉电位（& 0xfd 系掩码 / 或 2）+
 *   0x698 拍延时（经 0x48c(1) 节拍读），收尾 b 0x2de 落入串行控制器
 *   收线序列（0x77010010 → [0x7f080050]）。
 */
static void s5_ds_pmic_sleep(void) /* VA 0x000002fa (Thumb) */
{
    /* 保真骨架：param=0 路径写 (0x488 & 0xfd)|0；非 0 路径先 0xff|2 再延时。
       细节展开于 0x304/0x322/0x352..（SCB 读写 + 0x77010010 收线）。*/
}

/* ========================================================================== */
/* 模块驱动层（loader2 本体 0x5740..0x5ae0 的逐指令孪生副本）                   */
/* ========================================================================== */

static void s5_ds_reg_or(uint32_t ch, uint32_t off, uint32_t bits)  /* VA 0x00000a50 */
{
    *(volatile uint32_t *)(ch * 0x10000 + off) |= bits;
}
static void s5_ds_reg_and(uint32_t ch, uint32_t off, uint32_t mask) /* VA 0x00000a64 */
{
    *(volatile uint32_t *)(ch * 0x10000 + off) &= mask;
}
static uint32_t s5_ds_reg_poll(uint32_t ch, uint32_t off, uint32_t mask, uint32_t want) /* VA 0x00000a78 */
{
    uint32_t n = 0;
    while ((*(volatile uint32_t *)(ch * 0x10000 + off) & mask) != want) {
        if (++n > 0x47CE5)  /* DAT_00000e0c */
            break;
    }
    return n > 0x47CE5;
}
static void s5_ds_ptr_poll(volatile uint32_t *p, uint32_t mask, uint32_t want) /* VA 0x00000ae0 */
{
    uint32_t n = 0;
    while ((*p & mask) != want) {
        if (++n > 0x6EF91)  /* DAT_00000e14 */
            break;
    }
}
static void s5_ds_spin(uint32_t mult) /* VA 0x00000b14 */
{
    for (volatile uint32_t i = 0; i < mult * 0x270; i++) { }
}

/* 模块软复位（= loader2 body 0x5828）：0x124 |= 0x4000000 → 0x19c &= 0xfeffffff
 * → 延时 3 → 0x8084=0x02020202 → 0x8080=0x100 → 轮询 0x8090&1 */
static uint32_t s5_ds_mod_reset(uint32_t ch, uint32_t p2) /* VA 0x00000b38 */
{
    s5_ds_spin(1);
    (void)p2;
    s5_ds_reg_or(ch, 0x124, 0x4000000);
    s5_ds_reg_and(ch, 0x19C, 0xFEFFFFFF);
    s5_ds_spin(3);
    *(volatile uint32_t *)(ch * 0x10000 + 0x8084) = 0x02020202;  /* DAT_00000e1c */
    *(volatile uint32_t *)(ch * 0x10000 + 0x8080) = 0x100;
    if (s5_ds_reg_poll(ch, 0x8090, 1, 0)) return 0x000AAF86;      /* DAT_00000e20 */
    return 0;
}

/* 模块等待（= 0x58a4）：等两通道 0x120 bit31 到 want */
static uint32_t s5_ds_mod_wait(uint32_t param) /* VA 0x00000bb4 */
{
    uint32_t want = (param == 0) ? 0 : 0x80000000;
    if (s5_ds_reg_poll(S5_DS_MOD0, 0x120, 0x80000000, want)) return 0x000AAF9E;
    if (s5_ds_reg_poll(S5_DS_MOD1, 0x120, 0x80000000, want)) return 0x000AAFA3;
    return 0;
}

/* DMA 描述窗装订（= 0x58f8）：win 0 → 0x8300 组、win 1 → 0x8320 组 */
static void s5_ds_dma_setup(uint32_t win, uint32_t ch, uint32_t start, uint32_t end,
                            uint32_t flags, uint32_t a, uint32_t b) /* VA 0x00000c08 */
{
    uint32_t stamp = s5_ds_win_sel(1);
    volatile uint32_t *base = (volatile uint32_t *)(ch * 0x10000 + (win ? 0x8320 : 0x8300));

    if (win > 1) return;
    base[0] = 0;
    *(volatile uint32_t *)(ch * 0x10000 + 0x896C) = stamp;
    if (flags == 0) return;
    base[1] = start;
    base[2] = end;
    base[4] = (flags & 0x10) ? 0xFFFFFFFF : 0;
    base[3] = (flags & 0x20) ? 0xFFFFFFFF : 0;
    base[0] = (flags | a | b) & 7;
}

/* 两通道 IRQ 状态位（0x7c3c8968 / 0x7c3e8968）*/
static uint32_t s5_ds_irq_status(void) /* VA 0x00000d90 */
{
    uint32_t stamp = s5_ds_win_sel(1);
    uint32_t r = 0;
    if (*(volatile uint32_t *)0x7C3C8968u & stamp) r |= 1;
    if (*(volatile uint32_t *)0x7C3E8968u & stamp) r |= 0x10;
    return r;
}

/* 两通道 IRQ ACK（时间戳写 0x7c3c896c / 0x7c3e896c(+0x8000 域)）*/
static void s5_ds_irq_ack(void) /* VA 0x00000dd4 */
{
    uint32_t stamp = s5_ds_win_sel(1);
    *(volatile uint32_t *)0x7C3C896Cu = stamp;
    *(volatile uint32_t *)(0x7C3E896Cu + 0x8000) = stamp;
}

/* 窗口选择：0→0x100，1→0x200 */
static uint32_t s5_ds_win_sel(uint32_t param) /* VA 0x00000df0 */
{
    if (param == 0) return 0x100;
    if (param == 1) return 0x200;
    return 0;
}
