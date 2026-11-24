/*
 * pvc_board.c — Panasonic LUMIX DC-S5 (SoC 平台 PVC03V) Linux 3.18.18 板级码重建
 *
 * 来源：output/decompiled/vmlinux/（Ghidra 农场，kallsyms 真名）
 *       + output/rea/vmlinux_with_symbols.elf（pyelftools 实读字面量池/map_desc/machine_desc）
 * 板名："Panasonic PVCPF (Device Tree)"，dt_compat = "panasonic,pvc03v"
 * （SoC 平台名来自 dtb，见 notes/DECRYPTED_PRODUCTS_ANALYSIS.md §3.1）
 */

#ifndef PVC_BOARD_C
#define PVC_BOARD_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 常量（全部 pyelftools 实读验证）                                    */
/* ------------------------------------------------------------------ */

/*
 * 静态映射窗（pvc_map_io 的 iotable_init 3 项，表在 VA 0xc0468c84）。
 * 结构 = Linux 3.18 struct map_desc { virtual, pfn, length, type }（16B/项）。
 * pfn 为物理页帧号：phys = pfn << 12。
 */
#define PVC_SYSCTL_VIRT     0xfe001000u   /* 项[0]：系统控制器寄存器窗        */
#define PVC_SYSCTL_PHYS     0x7f038000u   /*   ← pfn 0x0007f038 实读          */
#define PVC_SYSCTL_LEN      0x1000u       /*   4KB，type=0 (MT_DEVICE)        */

#define PVC_RELEASE_VIRT    0xfe000000u   /* 项[1]：RAM 第一页 = 从核释放页    */
#define PVC_RELEASE_PHYS    0x80200000u   /*   ← pfn 0x00080200 实读          */
#define PVC_RELEASE_LEN     0x1000u       /*   4KB，type=0 (MT_DEVICE)         */

#define PVC_SRAM_VIRT       0xfe002000u   /* 项[2]：低地址片上 SRAM 窗        */
#define PVC_SRAM_PHYS       0x00060000u   /*   ← pfn 0x00000060 实读           */
#define PVC_SRAM_LEN        0x2000u       /*   8KB，type=17                    */

/* 系统控制器窗内 pvc_init_early 访问的字段（RE_VMLINUX.md §2） */
#define PVC_SYSCTL_OFF_CONFIG    0x7c     /* 写 3：配置/核数字段               */
#define PVC_SYSCTL_OFF_SOMETHING 0x78     /* 写 0xf：功能使能位组              */

/* 从核入口指针：pvc_smp_prepare_cpus 写入 RAM 第一页（phys 0x80200000）首字 */
#define PVC_SECONDARY_ENTRY     0x80217168u

/* ------------------------------------------------------------------ */
/* map_desc 表 @0xc0468c84（3 项，按文件字节实读重建）                 */
/* ------------------------------------------------------------------ */

typedef struct map_desc {            /* Linux 3.18 ARM 标准布局           */
    uint32_t virtual;                /* 虚拟地址                           */
    uint32_t pfn;                    /* 物理页帧号（phys = pfn<<12）      */
    uint32_t length;                 /* 映射长度（字节）                   */
    uint32_t type;                   /* MT_DEVICE(0) / 17                 */
} map_desc_t;

/* VA 0xc0468c84：pvc_map_io 的 iotable_init 输入表 */
static const map_desc_t pvc_io_desc[3] = {
    { PVC_SYSCTL_VIRT,  0x0007f038u, PVC_SYSCTL_LEN,  0  }, /* 系统控制器   */
    { PVC_RELEASE_VIRT, 0x00080200u, PVC_RELEASE_LEN, 0  }, /* 从核释放页   */
    { PVC_SRAM_VIRT,    0x00000060u, PVC_SRAM_LEN,    17 }, /* 片上 SRAM    */
};

/* ------------------------------------------------------------------ */
/* pvc_init_early @0xc0453170                                          */
/* 伪代码源：c0453170_pvc_init_early.c                                  */
/* 字面量 DAT_c0453190 = 0xfe001000（实读）→ 系统控制器窗基址           */
/* ------------------------------------------------------------------ */

/* VA 0xc0453170 */
static void pvc_init_early(void)
{
    volatile uint32_t *sysctl = (volatile uint32_t *)PVC_SYSCTL_VIRT;

    __dsb();                        /* DataSynchronizationBarrier(0xe)      */
    sysctl[PVC_SYSCTL_OFF_CONFIG / 4] = 3;   /* [+0x7c]=3：版本/配置字段    */
    __dsb();
    sysctl[PVC_SYSCTL_OFF_SOMETHING / 4] = 0xf; /* [+0x78]=0xf：使能位组   */
}

/* ------------------------------------------------------------------ */
/* pvc_map_io @0xc0453194                                              */
/* 伪代码源：c0453194_pvc_map_io.c（DAT_c04531a0=0xc0468c84 实读）      */
/* ------------------------------------------------------------------ */

/* VA 0xc0453194 */
static void pvc_map_io(void)
{
    iotable_init(pvc_io_desc, 3);   /* 3 项静态映射，见上表                 */
}

/* ------------------------------------------------------------------ */
/* pvc_smp_prepare_cpus @0xc04531a4                                    */
/* 伪代码源：c04531a4_pvc_smp_prepare_cpus.c                            */
/* 字面量 DAT_c04531b8 = 0x80217168（实读）                             */
/*                                                                     */
/* 从核释放机制（与 RTOS 侧 loader1 的 0x7c160148 GO 门为两套独立      */
/* bring-up，对照见 src/platform/README.md §对照表）：                  */
/*   把 secondary_startup 链入口 0x80217168 写到 VA 0xfe000000           */
/*   = phys 0x80200000（RAM 第一页）首字；从核在 phys 视角轮询该字      */
/*   非零后跳入。                                                      */
/* ------------------------------------------------------------------ */

/* VA 0xc04531a4 */
static void pvc_smp_prepare_cpus(unsigned int max_cpus)
{
    __dsb();                        /* DataSynchronizationBarrier(0xe)      */
    *(volatile uint32_t *)PVC_RELEASE_VIRT = PVC_SECONDARY_ENTRY;
    /* max_cpus 参数未被使用（伪代码无引用）——S5 固定为 4 核 A7         */
}

/* ------------------------------------------------------------------ */
/* machine_desc @0xc0467c8c（按文件实读重建，仅列非零成员）             */
/* 布局 = Linux 3.18 struct machine_desc；偏移以实读值反推             */
/* ------------------------------------------------------------------ */

typedef struct machine_desc {
    uint32_t   nr;                 /* +0x00 架构号：0xffffffff（DT-only 板）*/
    const char *name;              /* +0x04 "Panasonic PVCPF (Device Tree)"
                                      串 @0xc03dfd74 实读                 */
    uint32_t   atag_offset;        /* +0x08 = 0                            */
    const char **dt_compat;        /* +0x0c → 0xc034b5b4:
                                      {"panasonic,pvc03v", NULL}
                                      （串 @0xc03dfd92 实读）             */
    /* ...+0x10..+0x47 全零（nr_irqs/video_offset 等）...               */
    void       (*map_io)(void);             /* +0x48 = pvc_map_io         */
    void       (*init_early)(void);         /* +0x4c = pvc_init_early     */
    /* ...+0x50..+0xb0 全零：init_irq/init_time/init_machine/init_late/
       smp_init_cpus(=0)/restart/halt/power_off 等全部为 NULL          */
} machine_desc_t;

/* NOTE(推测)：smp_prepare_cpus/secondary_init/boot_secondary 三个非零
 * 指针（0xc04531a4/0xc001710c/0xc001701c）不在此结构内，而是聚在独立
 * 的 struct smp_operations @0xc0468cb8（3.18 标准做法，见 smp.c）。    */

/* ------------------------------------------------------------------ */
/* machine_ops 族（0xc000e3d0..0xc000e410）                             */
/* 伪代码源：c000e3d0/3d4/3e8/410 四个 .c；ARM 汇编级实测配合 ELF 实读  */
/*                                                                     */
/* 关键全局（.bss，filesz=0 实测，运行时才填）：                        */
/*   pm_power_off    @0xc04a874c（machine_power_off 经 [0xc04a86c8+0x84] */
/*                    调用；导出字符串 __kstrtab_pm_power_off@0xc0416c33 */
/*                    实证符号存在，地址为基址+0x84 反推，NOTE(推测)）  */
/*   arm_pm_restart  @0xc04a8750（machine_restart 经 [+0x88] 调用）     */
/*   reboot_mode     @0xc0492f24（文件值=2；3.18 enum reboot_mode 的     */
/*                    REBOOT_HARD——NOTE(推测)）                        */
/* 0xc04a86c8 本身是 .bss 里一个字面量基址（两家共用同一池化基址，      */
/* 编译器把两个相邻全局合并寻址），不另建结构。                        */
/* ------------------------------------------------------------------ */

/* VA 0xc000e3d0 */
void machine_shutdown(void)
{
    /* 空实现（伪代码原样：直接返回）——3.18 上游此处通常有
     * smp_send_stop()/关外设，S5 厂商树把它清空了，停机路径全部
     * 依赖 machine_halt/power_off/restart 各自内联 local_irq_disable+
     * smp_send_stop。 */
}

/* VA 0xc000e3d4 */
void machine_halt(void)
{
    local_irq_disable();            /* cpsid i（两次，首尾各一次）        */
    smp_send_stop();
    local_irq_disable();
    for (;;)
        ;                           /* 死循环挂起（伪代码：do{}while(1))  */
}

/* VA 0xc000e3e8 */
void machine_power_off(void)
{
    local_irq_disable();
    smp_send_stop();
    if (pm_power_off != NULL)       /* [0xc04a86c8+0x84]，.bss 运行时填   */
        pm_power_off();
    /* 若为 NULL：直接返回（不挂死）——上游行为一致 */
}

/* VA 0xc000e410 */
void machine_restart(const char *cmd)
{
    int i;

    local_irq_disable();
    smp_send_stop();

    if (arm_pm_restart != NULL) {   /* [0xc04a86c8+0x88]，.bss 运行时填   */
        arm_pm_restart(reboot_mode /* *(uint32_t *)0xc0492f24 = 2 */, cmd);
    } else {
        do_kernel_restart(cmd);     /* 内核通用重启回调链兜底 */
    }

    /* 失败宽限期：1000 次 arm_delay_ops.const_udelay(0x66665b0)，
     * 每次约 1ms，合计约 1 秒（上游 3.18 为 mdelay(250)，厂商树加长，
     * NOTE(推测)：为重启失败日志留窗口）。
     * arm_delay_ops @0xc049b048 实读：{__loop_delay, __loop_const_udelay,
     * __loop_udelay}，const_udelay 索引=+4，入参 0x66665b0。 */
    for (i = 0; i < 1000; i++)
        arm_delay_ops.const_udelay(0x66665b0);

    printk("Reboot failed -- System halted\n");   /* 串@0xc03dd9f7 实读 */

    local_irq_disable();
    for (;;)
        ;
}

#endif /* PVC_BOARD_C */
