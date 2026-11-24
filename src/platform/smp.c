/*
 * smp.c — PVC03V Linux SMP bring-up 重建（plat-versatile "holding pen" 变体）
 *
 * 来源：output/decompiled/vmlinux/ 三个 .c + 字面量池/ELF 实读
 * 语义骨架 = Linux 3.18 arch/arm/plat-versatile/{platsmp.c,headsmp.S}
 * （S5 厂商树把 pen 比较从 4 位核号改成 24 位 MPIDR 亲和值）
 *
 * 链路总览：
 *   pvc_smp_prepare_cpus（pvc_board.c）把 0x80217168 写进 RAM 第一页
 *   → 从核 phys 视角跳入 pvc_smp_secondary_startup（本文件，pen 轮询）
 *   → pen_release 与自身 MPIDR 匹配后放行 → secondary_startup 通用链
 *   主核侧 pvc_smp_boot_secondary 写 pen_release 并发 IPI，等 pen 归 -1。
 */

#ifndef PVC_SMP_C
#define PVC_SMP_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 关键全局（ELF/字面量池实读；.data/.bss 值为文件态）                   */
/* ------------------------------------------------------------------ */

/*
 * cpu_logical_map[NR_CPUS] @0xc0490dec —— 逻辑 cpu → MPIDR 映射表。
 * 文件态 4 项全为 0xff000000 = ~0x00ffffff = MPIDR_INVALID（无效标记），
 * 运行时由 DT cpus 节点解析回填（3.18 smp_dt_init_cpus 路径）。
 */
static volatile uint32_t cpu_logical_map[4] = {     /* NOTE(推测)：符号名按
                                                      3.18 语义命名，地址
                                                      0xc0490dec 实读     */
    0xff000000u, 0xff000000u, 0xff000000u, 0xff000000u,
};

/* pen_release @0xc0490f14 —— "holding pen" 令牌。
 * 主核写入目标核 MPIDR；从核轮询 == 自身 MPIDR；secondary_init 归 -1。 */
static volatile int32_t pen_release = -1;

/* boot_lock @0xc04a8a30 —— bring-up 串行锁（.bss，运行时 0=解锁态） */
static volatile uint32_t boot_lock;

/* jiffies @0xc0485100（HZ=100，由 boot_secondary 的 +100=1s 超时反推） */
extern volatile uint32_t jiffies;

/* arm_delay_ops @0xc049b048 实读：
 * { +0x00 __loop_delay, +0x04 __loop_const_udelay, +0x08 __loop_udelay } */
struct arm_delay_ops_t {
    void (*delay)(uint32_t);
    void (*const_udelay)(uint32_t);
    void (*udelay)(uint32_t);
};
extern const struct arm_delay_ops_t arm_delay_ops;

/* cpu_bit_bitmap @0xc034b690（kallsyms 实名）——cpumask_of(cpu) 的底层 */
extern const uint32_t cpu_bit_bitmap[];

/* 上游通用链入口（kallsyms：secondary_startup @0xc0008540） */
extern void secondary_startup(void);

/* ------------------------------------------------------------------ */
/* struct smp_operations @0xc0468cb8（3 项指针实读重建）                */
/* ------------------------------------------------------------------ */

typedef struct smp_operations {     /* Linux 3.18 arch.h 标准布局         */
    void (*smp_init_cpus)(void);            /* @0xc0468cb4 = NULL        */
    void (*smp_prepare_cpus)(unsigned int);  /* @0xc0468cb8 = pvc_smp_prepare_cpus   */
    void (*smp_secondary_init)(unsigned int);/* @0xc0468cbc = pvc_smp_secondary_init*/
    int  (*smp_boot_secondary)(unsigned int, void *idle); /* @0xc0468cc0 = pvc_smp_boot_secondary */
    /* 其余成员 NULL */
} smp_operations_t;

/* ------------------------------------------------------------------ */
/* pvc_smp_boot_secondary @0xc001701c                                  */
/* 伪代码源：c001701c_pvc_smp_boot_secondary.c                          */
/* 字面量（池 @0xc00170ec..0xc0017108 实读）：                          */
/*   boot_lock=0xc04a8a30, printk 串@0xc03dfda3 "CPU%d: boot_secondary...\n", */
/*   cpu_logical_map=0xc0490dec, pen_release=0xc0490f14,                 */
/*   cpu_bit_bitmap=0xc034b690, arm_delay_ops=0xc049b048, jiffies=0xc0485100, */
/*   const_udelay 入参=0x10624c                                        */
/* ------------------------------------------------------------------ */

/* VA 0xc001701c */
static int pvc_smp_boot_secondary(unsigned int cpu, void *idle)
{
    int timeout;

    raw_spin_lock(&boot_lock);      /* _raw_spin_lock(0xc04a8a30)         */

    printk("CPU%d: boot_secondary...\n", cpu);

    /* 上游 plat-versatile 此处写 pen_release = cpu（逻辑核号）；
     * S5 改成写 cpu_logical_map[cpu]（完整 MPIDR），与从核侧
     * secondary_startup 的 24 位掩码比较配套。 */
    pen_release = cpu_logical_map[cpu];
    __dmb();                        /* DataMemoryBarrier(10)=写屏障        */
    v7_flush_kern_dcache_area(&pen_release, 4);  /* pen 须写穿物理，从核
                                                   phys 视角可见          */

    /* 发唤醒 IPI；Ghidra 的 (cpu&0x1f)+1)*4+(cpu>>5)*-4 表达式是
     * cpumask_of(cpu) 的位图算术，按源码语义还原 */
    arch_send_wakeup_ipi_mask(cpumask_of(cpu));

    /* 等待从核跳出 pen：pen_release 归 -1，超时 1s（HZ=100 → +100） */
    timeout = jiffies + 100;
    while (((int32_t)jiffies - timeout < 0) && pen_release != -1) {
        __dmb();                    /* smp_rmb                              */
        arm_delay_ops.const_udelay(0x10624c);  /* ≈ udelay(10)            */
    }

    /* Ghidra 的 *lock+=1 + dsb + sev 即内联的 raw_spin_unlock */
    __dmb();
    boot_lock = boot_lock + 1;
    __dsb();
    __sev();                        /* SendEvent：让 pen 中的从核醒来     */

    /* 0xffffffda = -38 = -ENOSYS（上游 plat-versatile 原样返回值） */
    return (pen_release != -1) ? -38 /* -ENOSYS */ : 0;
}

/* ------------------------------------------------------------------ */
/* pvc_smp_secondary_init @0xc001710c                                  */
/* 伪代码源：c001710c_pvc_smp_secondary_init.c                          */
/* printk 串 @0xc03dfdbd 实读："CPU%d: pvc_secondary_init\n"           */
/* ------------------------------------------------------------------ */

/* VA 0xc001710c */
static void pvc_smp_secondary_init(unsigned int cpu)
{
    printk("CPU%d: pvc_secondary_init\n", cpu);

    /* 从核已就位：pen 归 -1 通知主核 */
    pen_release = -1;
    __dmb();                        /* smp_wmb                              */
    v7_flush_kern_dcache_area(&pen_release, 4);

    raw_spin_lock(&boot_lock);     /* 与主核侧 boot_secondary 握手       */
    __dmb();
    boot_lock = boot_lock + 1;      /* 内联 raw_spin_unlock               */
    __dsb();
    __sev();
}

/* ------------------------------------------------------------------ */
/* pvc_smp_secondary_startup @0xc0017168                               */
/* 原型是纯汇编。Ghidra 伪代码把 ldm/sub 的重定位算术搅成了             */
/* "&DAT_c0017190 + (DAT_c0017194 - DAT_c0017190)"，此处按实读指令流    */
/* 还原（capstone/arm-none-eabi-objdump 实测）：                        */
/* ------------------------------------------------------------------ */

/* VA 0xc0017168 —— 从核入口（phys 0x80217168，由 prepare_cpus 发布） */
__asm(
"pvc_smp_secondary_startup:          \n"
"   mrc p15, 0, r0, c0, c0, 5        @ 读 MPIDR                       \n"
"   bic r0, r0, #0xff000000          @ 取 24 位亲和值(Aff0|Aff1|Aff2) \n"
"   add r4, pc, #0x18                @ r4 -> 0xc0017190 字面量对      \n"
"   ldm r4, {r5, r6}                 @ r5=0xc0017190(自引用), r6=pen_release 地址\n"
"   sub r4, r4, r5                   @ r4 = 0（重定位增量）           \n"
"   add r6, r6, r4                   @ pen_release 地址（PIC 重定位） \n"
"pen_loop:                           \n"
"   ldr r7, [r6]                     @ r7 = pen_release               \n"
"   cmp r7, r0                       @ == 我的 MPIDR 亲和值?          \n"
"   bne pen_loop                     @ 否则继续在 pen 中自旋          \n"
"   b   secondary_startup            @ 放行 → 3.18 通用次核启动链     \n"
);

/*
 * 字面量对 @0xc0017190（实读）：
 *   0xc0017190: 0xc0017190   ← ".long ."（head 自身地址，重定位锚）
 *   0xc0017194: 0xc0490f14   ← pen_release 地址
 *
 * NOTE(推测)：上游 plat-versatile headsmp.S 的掩码是 #15（4 位核号）；
 * S5 改为 bic #0xff000000（24 位）+ 写入完整 MPIDR，说明其 pen 令牌
 * 语义按"核的完整亲和元组"设计——与 4×A7 单簇 MPIDR 布局自洽。
 */

#endif /* PVC_SMP_C */
