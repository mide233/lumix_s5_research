/*
 * zboot.c —— Panasonic LUMIX DC-S5 boot 链尾部跳板（zboot，ARM，2048B 单体）
 *
 * 来源：/work/output/decompiled/zboot/（1 函数）+ capstone 核对入口 0x80120000。
 *   VA = 0x80120000 + 文件偏移；官方解密版 == 装机 RAM dump（笔记 §4 已验证）。
 *
 * 职责（一句话）：多核重聚跳板 —— core3 从这里出发进入自己的固件
 *   （跳 0x82300000，上下文/栈 0x822ff000）；其余核在此等 core3 到位后
 *   wfi 挂起，等一个新入口指针写入 0x80200000 再集体跳入。
 *
 * 笔记对应与补充（RE_BOOTCHAIN §4）：
 *   · “无向量表、开头 mcr p15 c7,c5 → SCTLR → bl 0x801200ec、mov r2,#0x8000
 *     两处” —— 全部一致 ✓。
 *   · 笔记称“跳入型位置代码（由 loader3 装载并跳入）”：实测 loader3 的
 *     core3 路径是在 [0x80128000] 等【最终入口指针】（loader3.c 已重建），
 *     zboot @0x80120000 更可能是【后续固件（program 运行态）把 0x80120000
 *     写入 core3 槽】来启用的 —— NOTE(推测): 由 ThreadX 主固件经 0x80128000
 *     槽释放 core3 进入本跳板。
 *   · 字面量池（file 0x150..0x16c）全解析：0x00000f03（MPIDR 掩码对）、
 *     0x80200000（重聚槽）、0x822ff000（core3 上下文/栈）、0x82300000
 *     （core3 固件入口）、0x70002000/0x70002004（GICC）、0x70001f10（SGI
 *     pending 清）、0x000003ff。
 */

/* 多核重聚槽：core3 写 3 表示“已到位”；后续固件写入新入口指针触发全体跳转 */
#define S5_ZBOOT_MEET_SLOT      0x80200000u  /* 池 [file 0x154] */
#define S5_ZBOOT_CORE3_CTX      0x822FF000u  /* 池 [file 0x158]：core3 上下文/栈 */
#define S5_ZBOOT_CORE3_ENTRY    0x82300000u  /* 池 [file 0x15c]：core3 固件入口 */
#define S5_ZBOOT_GICC_CTL(core)  (0x70002000u + (core) * 0x8000u)
#define S5_ZBOOT_GICC_PMR(core)  (0x70002004u + (core) * 0x8000u)
#define S5_ZBOOT_GICD_CPENDSGIR  0x70001F10u  /* +core*0x8000，字节写 0xff 清 pending */

/*
 * s5_zboot_entry —— 单体入口（无向量表）
 * VA 0x80120000 (ARM)
 * 流程（capstone + Ghidra 保真）：
 *   1. cpsid if（关 IRQ/FIQ）。
 *   2. I-cache 全失效（c7,c5,0）+ 分支预测失效（c7,c5,6）→ SCTLR |= 0x1000
 *      开 I-cache → bl 0x801200ec（缓存 way 初始化：CSSELR c0/c15 + c7,c6,2
 *      循环，mov r2,#0x8000 —— 笔记 §4 所指两处即在此子程序内）。
 *   3. SCTLR &= ~0xD（关 MMU/D-cache/……位）→ TLB 全失效（c8,c7,0）。
 *   4. MPIDR & 3 分核：
 *      · core3：[0x80200000] = 3（报到）→ 跳 0x82300000，
 *        参数 (0, 3, 0x822ff000)（固件入口 + 上下文）。
 *      · core0-2：自旋等 [0x80200000] == 3（core3 到位）→ 每核 GICC
 *        CTL=1/PMR=0xf0 → wfi 循环：唤醒后清本核 SGI pending，
 *        直到 [0x80200000] != 3（被写入新入口指针）→ ldr pc 跳入。
 *   即：core3 出发进自己的世界；其余核把 [0x80200000] 当“下一次全体跳转”
 *   的门铃槽。
 */
void s5_zboot_entry(void) /* VA 0x80120000 (ARM) */
{
    uint32_t core, r, sctlr;

    __asm volatile("cpsid if");

    __asm volatile("mcr p15, #0, %0, c7, c5, #6" :: "r"(0));  /* 分支预测失效 */
    __asm volatile("mcr p15, #0, %0, c7, c5, #0" :: "r"(0));  /* I-cache 全失效 */
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(sctlr));
    sctlr |= 0x1000;                                          /* I-cache 开 */
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(sctlr));

    /* bl 0x801200ec：缓存 way 初始化子程序（CSSELR + DCISW 循环）*/
    {
        extern void s5_zboot_cache_way_init(uint32_t);      /* VA 0x801200ec */
        s5_zboot_cache_way_init(sctlr);
    }

    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(sctlr));
    sctlr &= ~0xDu;                   /* 关 MMU/D-cache（位 0/2/3）*/
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(sctlr));
    __asm volatile("mcr p15, #0, %0, c8, c7, #0" :: "r"(0));  /* TLB 全失效 */

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    core &= 3;

    if (core == 3) {
        /* ---- core3：报到后进入自己的固件 ---- */
        *(volatile uint32_t *)S5_ZBOOT_MEET_SLOT = 3;
        __asm volatile("mov r0, #0\n mov r1, #3\n ldr r2, =0x822FF000\n ldr pc, =0x82300000");
        return;
    }

    /* ---- core0-2：等 core3 到位 ---- */
    while (*(volatile uint32_t *)S5_ZBOOT_MEET_SLOT != 3) { }

    *(volatile uint32_t *)S5_ZBOOT_GICC_CTL(core) = 1;
    *(volatile uint32_t *)S5_ZBOOT_GICC_PMR(core) = 0xf0;

    for (;;) {
        __asm volatile("dsb sy");
        __asm volatile("wfi");
        /* 唤醒：清本核 SGI pending（字节 0xff 写 0x70001f10+core*0x8000 偏 1）*/
        *(volatile uint8_t *)(S5_ZBOOT_GICD_CPENDSGIR + core * 0x8000 + 1) = 0xff;
        __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
        r = *(volatile uint32_t *)S5_ZBOOT_MEET_SLOT;
        if (r != 3) {
            /* 新入口指针已写入：全体跳入 */
            __asm volatile("bx %0" :: "r"(r));
        }
    }
}
