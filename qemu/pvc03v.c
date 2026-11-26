/*
 * Panasonic LUMIX DC-S5 (pvc03v) board emulation
 *
 * Minimal machine model for bringing up the official firmware boot chain:
 *   4x Cortex-A7, 512 MiB DDR at 0x80000000, on-chip SRAM at 0x70000000,
 *   GIC-400 at 0x70001000, SP804 timers, PL011 UARTs, NAND controller stub,
 *   and RAM-backed stubs for the system-control windows.
 *
 * The machine intentionally does not use arm_load_kernel(): the firmware
 * images are raw binaries linked at absolute addresses (loader1 at 0,
 * loader3 at 0x80000000, program at 0x86280000).  -kernel loads the image
 * at 0x80000000 and starts every CPU there; additional images (program.bin)
 * can be placed with -device loader,file=...,addr=0x86280000.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 */

#include "qemu/osdep.h"
#include "qemu/units.h"
#include "qapi/error.h"
#include "qemu/error-report.h"
#include "hw/boards.h"
#include "hw/char/serial.h"
#include "chardev/char.h"
#include "hw/qdev-properties.h"
#include "hw/sysbus.h"
#include "hw/arm/boot.h"
#include "target/arm/cpu.h"
#include "hw/intc/arm_gic.h"
#include "hw/loader.h"
#include "hw/misc/unimp.h"
#include "hw/irq.h"
#include "exec/address-spaces.h"
#include "sysemu/reset.h"
#include "sysemu/sysemu.h"
#include "qemu/timer.h"
#include "net/net.h"
#include "ui/console.h"
#include "ui/input.h"

#define PVC03V_NUM_CPUS        4
#define PVC03V_RAM_BASE        0x80000000ULL
#define PVC03V_RAM_SIZE        (512 * MiB)
#define PVC03V_LOW_RAM_BASE    0x00000000ULL
#define PVC03V_LOW_RAM_SIZE    (1 * MiB)
#define PVC03V_SRAM_BASE       0x70000000ULL
#define PVC03V_SRAM_SIZE       (4 * MiB)  /* bring-up: RTOS message ring at 0x70100Axx */
#define PVC03V_SYSCTL_BASE     0x7C000000ULL
#define PVC03V_SYSCTL_SIZE     (4 * MiB)  /* bring-up: per-mode context save banks at 0x7C3C/0x7C3E */
#define PVC03V_PERIPH_BASE     0x7F000000ULL
#define PVC03V_PERIPH_SIZE     (2 * MiB)

#define PVC03V_GIC_DIST        0x70001000ULL
#define PVC03V_GIC_CPUIF       0x70002000ULL
#define PVC03V_GIC_CPU_STRIDE  0x8000ULL
#define PVC03V_UART_BASE       0x7F050000ULL
#define PVC03V_UART_STRIDE     0x1000ULL
#define PVC03V_SP804_BASE      0x7F020000ULL
#define PVC03V_SP804_STRIDE    0x1000ULL
#define PVC03V_SP804_COUNT     13
/* Firmware-private serial channels (loader3 table at low RAM 0x97f8). */
#define PVC03V_FWUART_BASE     0x7F040000ULL
#define PVC03V_FWUART_STRIDE   0x1000ULL
#define PVC03V_FWUART_COUNT    7
/* Free-running microsecond counter used by the loader3 delay engine.
 * loader3 reads [0x6ff8] as a pointer and then [ptr + 4] as the counter,
 * so the table is programmed with (counter_base - 4). */
#define PVC03V_TICK_BASE       0x7F02F000ULL
/* Backing store for the NAND part.  The boot chain addresses it
 * through the controller at 0x70021000; the RAM itself is mapped at
 * 0x30000000 so it can be filled with -device loader or PVC03V_FLASH.
 * 65536 physical pages of 2112 bytes (132 MiB) covers all 1024 eraseblocks
 * (blocks 0..1023) of the 1 Gbit NAND part. */
#define PVC03V_NAND_FLASH_BASE 0x30000000ULL
#define PVC03V_NAND_PAGE_SIZE  2112
#define PVC03V_NAND_FLASH_SIZE (65536ULL * PVC03V_NAND_PAGE_SIZE)
/* Boot window switch (loader1 writes 0x102, loader2 writes 0x104). */
#define PVC03V_BOOTWIN_BASE    0x7C148000ULL
/* loader2's DDR handshake register. */
#define PVC03V_DDR_HANDSHAKE   0x7C015210ULL
/* DDR PHY register block touched by the loader2 body. */
#define PVC03V_DDR_PHY_BASE    0x7C3C0000ULL
#define PVC03V_DDR_PHY_SIZE    0x10000
/* loader2 body is linked at 0x7B100000, DDR offset 0x0B000000. */
#define PVC03V_DRAM_LOW_BASE   0x7B100000ULL
#define PVC03V_DRAM_LOW_SIZE   (2 * MiB)
#define PVC03V_DRAM_LOW_OFFSET 0x0B000000ULL
/* Media/DSP microcode window: the stage-job builder copies blobs from
 * program data to 0x7B000000..0x7B030000.  This 1 MiB is the gap just
 * below the loader2 DDR alias; without it the first copy store takes a
 * synchronous external abort (DFAR 0x7B020000) and the RTOS dies in its
 * abort dispatcher. */
#define PVC03V_MEDIA_RAM_BASE  0x7B000000ULL
#define PVC03V_MEDIA_RAM_SIZE  (1 * MiB)
/* SP804 is private to hw/timer/arm_timer.c (no public header). */
#define TYPE_SP804 "sp804"

/* GIC SPI numbers (INTID = 32 + SPI).  From the official DTB. */
/* The RTOS enables IRQ 36 while programming SP804 timer 0 as its
 * periodic system tick (CTRL=0xF2, LOAD=0x6978), so the real SP804
 * IRQ base is 36, not 24.  (24 is never enabled by the guest.) */
#define PVC03V_IRQ_SP804       36
#define PVC03V_IRQ_UART0       53
#define PVC03V_IRQ_UART1       54
#define PVC03V_IRQ_UART2       262
#define PVC03V_IRQ_UART3       263
#define PVC03V_IRQ_UART4       264
#define PVC03V_IRQ_KEY         100

/* Enough lines for UART4 (264) plus the internal 32. */
#define PVC03V_GIC_NUM_IRQ     544

/* OSD scanout: two 1024x768 BGRA planes in DDR (stride 4096).  The
 * firmware/service payloads write pixels directly; the machine model
 * scans plane A into the QEMU console. */
#define PVC03V_OSD_A_BASE      0x8DC00000ULL
#define PVC03V_OSD_WIDTH       1024
#define PVC03V_OSD_HEIGHT      768
#define PVC03V_OSD_STRIDE      4096
#define PVC03V_OSD_RAM_OFFSET  (PVC03V_OSD_A_BASE - PVC03V_RAM_BASE)

/* Virtual key controller used by the QEMU keyboard and test payloads.
 * Register layout (32-bit):
 *   +0x00 pressed bitmap      (RO)
 *   +0x04 press-event latch   (W1C)
 *   +0x08 IRQ enable mask     (RW)
 *   +0x0c IRQ status / ack    (RO / W1C)
 * The bitmap uses the firmware's keyevent codes (LEFT=2, RIGHT=0x10,
 * UP=8, DOWN=1, CENTER=0x20, Q_MENU=0x4000, ...). */
#define PVC03V_KEY_BASE        0x7F03F000ULL
#define PVC03V_DEMO_BASE       0x88000000ULL

/* Bring-up: per-channel control-register shim (see pvc03v_chan_ctl_write). */
typedef struct PVC03VChanCtl {
    void *s;
    int ch;
} PVC03VChanCtl;

/*
 * Bring-up: SoC timer-IRQ pulse shaper.
 *
 * The RTOS system-tick ISR (program VA 0x6485178, called for INTID 36)
 * counts ten interrupts and then runs the scheduler tick, but it never
 * writes the SP804 TimerXIntClr register.  The SP804's INTR output is
 * therefore a level that stays high, while QEMU's GIC only latches a new
 * interrupt when the input level changes (gic_set_irq returns early when
 * the level is unchanged).  The observed result is exactly one tick and
 * a parked 2-tick sleep.  The real SoC integrates these PrimeCell timers
 * behind a pulse shaper, so each timer event produces a fresh GIC edge.
 * Model that shaper here: forward the raise, then drop the line again a
 * microsecond later so the next timer period is a new edge.  This does
 * not touch the SP804's own RIS/MIS state, which the guest can still
 * read faithfully.
 */
typedef struct PVC03VTimerPulse {
    qemu_irq out;
    QEMUTimer *lower;
} PVC03VTimerPulse;

/*
 * Faithful GIC-400 CPU-interface window proxy.  This SoC decodes one
 * independent GICC window per core (the firmware writes fixed bases such
 * as 0x7001A000 for core 3, and the park routine 0x64A8580 selects the
 * base from the current core), but QEMU's CPU-interface MemoryRegion is
 * banked by current_cpu.  Aliasing the single banked region would route a
 * cross-core write into the caller's bank (observed: a core-3 CTLR=0
 * write from cpu0 disabled cpu0's interface instead).  These proxies
 * borrow the matching vCPU identity for the duration of the access.
 */
typedef struct PVC03VGicCpuWin {
    void *s;
    int cpu;
} PVC03VGicCpuWin;

typedef struct PVC03VState {
    MachineState parent_obj;

    ARMCPU cpus[PVC03V_NUM_CPUS];
    int num_cpus;
    DeviceState *gic;
    DeviceState *timer[PVC03V_SP804_COUNT];
    MemoryRegion low_ram;
    MemoryRegion low_alias;
    MemoryRegion sram;
    MemoryRegion sram_window;
    /* Bring-up: entry stub for the resource-partition SRAM helper. */
    MemoryRegion sram_helper;
    MemoryRegion sysctl;
    MemoryRegion stage_status;
    /* Bring-up: five firmware serial/DMA channel control windows. */
    MemoryRegion chan_ctl[5];
    uint32_t chan_ctl_regs[5][4];
    PVC03VChanCtl chan_ctl_ctx[5];
    /* Faithful per-core GICC windows (see PVC03VGicCpuWin). */
    MemoryRegion gic_cpu_win[PVC03V_NUM_CPUS];
    PVC03VGicCpuWin gic_cpu_win_ctx[PVC03V_NUM_CPUS];
    MemoryRegion sysctl_ddr;
    MemoryRegion bootwin;
    MemoryRegion dram_low;
    MemoryRegion media_ram;
    MemoryRegion periph;
    MemoryRegion nand;
    MemoryRegion nand_flash;
    /* Length of the NAND image actually loaded into nand_flash (bytes).
     * Reads beyond this return erased-flash 0xFF semantics, matching real
     * NAND behaviour for pages never captured in our dump. */
    uint64_t nand_flash_len;
    uint8_t nand_regs[0x1000];
    uint16_t nand_id;       /* bring-up: fabricated chip ID (see write) */
    uint32_t nand_addr;
    uint32_t nand_page;
    uint32_t nand_block;
    uint32_t nand_pos;
    /* NAND read pipeline: loader1 issues commands for several 512-byte
     * blocks before draining the data port, so the controller behaves
     * like a command FIFO whose entries are consumed in issue order. */
    uint32_t nand_fifo[64];
    uint32_t nand_adv_pushed;
    uint32_t nand_spare_off;      /* RTOS copy DMA: user-spare window base */
    uint8_t nand_spare_left;      /* and how many bytes remain in it */
    bool nand_spare_mask_b7;      /* mask BCH tail byte on quarters 1..3 */
    MemoryRegion nand_dma_ipc;    /* IPC channel 0 @ 0x7F000D00 for NAND DMA */
    uint32_t nand_dma_ipc_regs[4];
    MemoryRegion pwr_gpio;        /* Power-lever GPIO @ 0x7F081000 */
    uint32_t pwr_gpio_reg;
    MemoryRegion media_dsp_hs;    /* Media DSP #0 handshake @ 0x7B004000 */
    MemoryRegion media_dsp1_hs;   /* Media DSP #1 handshake @ 0x7B044200 */
    uint32_t nand_fifo_head;
    uint32_t nand_fifo_tail;
    uint32_t nand_fifo_count;
    uint32_t nand_blk_off;
    uint32_t nand_blk_pos;
    bool nand_blk_active;
    bool nand_meta_active;
    uint32_t nand_meta_pos;
    uint32_t bootwin_code;
    uint32_t ddr_handshake;
    MemoryRegion ddr_phy;
    uint32_t ddr_phy_regs[PVC03V_DDR_PHY_SIZE / 4];
    MemoryRegion tick;
    MemoryRegion fwuart;
    uint32_t fwuart_regs[PVC03V_FWUART_COUNT][0x20];
    uint8_t fwuart_rx[PVC03V_FWUART_COUNT][64];
    uint8_t fwuart_rx_head[PVC03V_FWUART_COUNT];
    uint8_t fwuart_rx_tail[PVC03V_FWUART_COUNT];
    /* Minimal system-controller model at 0x7F038000.  The firmware
     * writes 0xffffffff across +0x000..0x0ec (clock/PLL defaults) and
     * then polls +0x32c bit 9 as "PLL ready" with a 90-unit timeout
     * (driver at program VA 0x6499042).  Linux pvc_init_early reads
     * +0x78 (=0xf) and +0x7c (=3) as version/config fields. */
    MemoryRegion syscon;
    uint32_t syscon_regs[0x1000 / 4];
    MemoryRegion key;
    qemu_irq key_irq;
    uint32_t key_state;
    uint32_t key_latch;
    uint32_t key_irq_enable;
    QemuInputHandlerState *key_handler;
    QemuConsole *osd_con;
    QEMUTimer *osd_timer;
    /* Bring-up: periodic SGI-0 to all cores (see the timer setup in
     * pvc03v_machine_init). */
    QEMUTimer *sched_timer;
    /* Bring-up: completes the missing resource-service request. */
    QEMUTimer *res_timer;
    /* Bring-up: periodic SGI-14 tick source (see pvc03v_tick_sgi14). */
    QEMUTimer *tick_sgi_timer;
    /* Bring-up: LCD VD event-state shim (see pvc03v_lcd_vd_shim). */
    QEMUTimer *lcd_vd_timer;
    uint32_t lcd_vd_phase;
    /* Bring-up experiment: official factory OSD self-test (see
     * pvc03v_osd_selftest). */
    QEMUTimer *osd_selftest_timer;
    uint32_t osd_selftest_phase;
    /* Bring-up: SP804 timer-IRQ pulse shapers (see PVC03VTimerPulse). */
    PVC03VTimerPulse sp804_pulse[PVC03V_SP804_COUNT];
    uint8_t *osd_ptr;
    bool kernel_loaded;
    bool boot_loader1;
    bool demo_mode;
    /* Bring-up experiment: media-init calls elided at runtime. */
    bool media_patch_done;
    bool res_patch_done;
    bool park_patch_done;
    bool console_patch_done;
    bool svc_wait_patch_done;
} PVC03VState;

#define TYPE_PVC03V_MACHINE "pvc03v-machine"
OBJECT_DECLARE_SIMPLE_TYPE(PVC03VState, PVC03V_MACHINE)

static bool pvc03v_nand_trace_enabled(void);

/*
 * Debug helper for the GIC CPU-interface trace: return the guest PC of
 * the vCPU performing the current MMIO access.  arm_gic.c cannot call
 * cpu_get_pc() (not linked into libcommon) nor include target/arm/cpu.h,
 * so it calls back into the machine model, which has the ARM CPU state.
 * Only used by the env-gated PVC03V_GICC_TRACE diagnostics.
 */
unsigned long pvc03v_gicc_writer_pc(void);

unsigned long pvc03v_gicc_writer_pc(void)
{
    CPUState *cs = current_cpu;

    if (!cs) {
        return 0;
    }
    return (unsigned long)ARM_CPU(cs)->env.regs[15];
}

static MemTxResult pvc03v_gic_cpu_win_read(void *opaque, hwaddr offset,
                                           uint64_t *data, unsigned size,
                                           MemTxAttrs attrs)
{
    PVC03VGicCpuWin *w = opaque;
    CPUState *saved = current_cpu;
    MemTxResult r;

    current_cpu = qemu_get_cpu(w->cpu);
    r = address_space_read(&address_space_memory,
                           PVC03V_GIC_CPUIF + offset, attrs, data, size);
    current_cpu = saved;
    return r;
}

static MemTxResult pvc03v_gic_cpu_win_write(void *opaque, hwaddr offset,
                                            uint64_t value, unsigned size,
                                            MemTxAttrs attrs)
{
    PVC03VGicCpuWin *w = opaque;
    CPUState *saved = current_cpu;
    MemTxResult r;

    current_cpu = qemu_get_cpu(w->cpu);
    r = address_space_write(&address_space_memory,
                            PVC03V_GIC_CPUIF + offset, attrs, &value, size);
    current_cpu = saved;
    return r;
}

static const MemoryRegionOps pvc03v_gic_cpu_win_ops = {
    .read_with_attrs = pvc03v_gic_cpu_win_read,
    .write_with_attrs = pvc03v_gic_cpu_win_write,
    .endianness = DEVICE_LITTLE_ENDIAN,
    .valid.min_access_size = 1,
    .valid.max_access_size = 8,
};

static void pvc03v_sp804_pulse_lower(void *opaque)
{
    PVC03VTimerPulse *p = opaque;

    qemu_irq_lower(p->out);
}

static void pvc03v_sp804_pulse(void *opaque, int n, int level)
{
    PVC03VTimerPulse *p = opaque;

    if (level) {
        qemu_irq_raise(p->out);
        timer_mod(p->lower,
                  qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) + 1000);
    } else {
        timer_del(p->lower);
        qemu_irq_lower(p->out);
    }
}

static uint64_t pvc03v_tick_read(void *opaque, hwaddr offset, unsigned size)
{
    /* 1 MHz free-running counter: the loaders compare two samples. */
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000;
}

static void pvc03v_tick_write(void *opaque, hwaddr offset,
                              uint64_t value, unsigned size)
{
    /* 1 MHz free-running counter: the loaders compare two samples.
     * Bring-up trace: see whether the RTOS programs this block as its
     * periodic tick source (IRQ 36 is the only timer-ish SPI it
     * enables, and the 13th SP804 is never programmed). */
    if (pvc03v_nand_trace_enabled()) {
        fprintf(stderr, "pvc03v.tick: write off=%#x val=%#x size=%u\n",
                (unsigned)offset, (unsigned)value, size);
    }
}

static const MemoryRegionOps pvc03v_tick_ops = {
    .read = pvc03v_tick_read,
    .write = pvc03v_tick_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Bring-up shim: SRAM helper entry stub (PVC03V_SRAM_HELPER_STUB,
 * default enabled, =0 to disable).
 *
 * After the five staged resource files complete, the RTOS loads a
 * 0x1800-byte helper routine from the resource partition (sector
 * 0x100 onward) into a RAM buffer at 0x8c98940, copies it to
 * SRAM+0x28000 and calls it (blx 0x70028001).  This emulator's
 * resource partition beyond the five staged files is synthetic, so
 * the loader's lookup returns 0xffff, the helper buffer is filled
 * with 0xff, and executing it as Thumb raises an undefined-instruction
 * exception that ends in the firmware's fatal fault logger (which
 * itself faults in its literal pool and spins on cpu0).  Until the
 * real resource dump is available, replace the helper entry with a
 * minimal Thumb routine that restores the caller's pre-switch stack
 * and returns.  The loader pivots SP to SRAM+0x2a3f0 before the call
 * (0x68e8040 = "mov sp,r0; bx lr") and expects the helper to put SP
 * back on the caller's frame before returning: the continuation
 * 0x644fae8 reads its locals through SP.  A plain "bx lr" leaves
 * SP on the SRAM stack, so the caller's epilogue pops zeroes and
 * cpu0 restarts from the reset vector, re-running the SMP
 * rendezvous and wedging the boot.  The stub below is:
 *
 *   ldr r0, =0x099b5f40
 *   ldr r1, =0x0644fc25
 *   cmp lr, r1
 *   bne 1f
 *   mov sp, r0
 * 1: bx lr
 *
 * The loader calls the helper twice.  The first call (lr=0x644fabd)
 * must leave SP on the SRAM frame so the continuation reads the
 * helper's OUT parameters (zeroed here); the second call
 * (lr=0x644fc25) must restore SP to the caller's frame so the
 * epilogue at 0x644fc24 pops the real continuation (0x63c88ab).
 * 0x099b5f40 is the caller's frame base measured at the pivot
 * (SP before 0x68e8040); it is 0x108 above the thread's saved
 * dispatch SP (TCB+8 = 0x099b5e38 in the same run).  Only the
 * uiTSK001 resource-loader path reaches this call, so the fixed
 * value is stable for the current bring-up; replace it with the
 * real blob when the resource partition is dumped.
 *
 * The overlay is transparent while SRAM holds real content (boot
 * loads through this very address): only when the entry word reads
 * back as 0xffffffff (the failed resource fill) does it answer the
 * stub.  Writes always pass through to SRAM.
 */
static uint64_t pvc03v_sram_helper_read(void *opaque, hwaddr offset,
                                        unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *p = memory_region_get_ram_ptr(&s->sram) + 0x28000;
    static const uint8_t stub[20] = {
        0x02, 0x48,             /* ldr r0, [pc, #8]  */
        0x03, 0x49,             /* ldr r1, [pc, #12] */
        0x8e, 0x45,             /* cmp lr, r1        */
        0x00, 0xd1,             /* bne 1f            */
        0x85, 0x46,             /* mov sp, r0        */
        0x70, 0x47,             /* 1: bx lr          */
        0x40, 0x5f, 0x9b, 0x09, /* 0x099b5f40        */
        0x25, 0xfc, 0x44, 0x06, /* 0x0644fc25        */
    };
    uint32_t word, vec = 0;
    uint64_t v = 0;
    unsigned i;

    address_space_read(&address_space_memory, 0x448,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    memcpy(&word, p, 4);
    if (vec == 0x06280000u &&
        (word == 0xffffffffu || word == 0x4606b51fu) &&
        offset < sizeof(stub)) {
        for (i = 0; i < size && offset + i < sizeof(stub); i++) {
            v |= (uint64_t)stub[offset + i] << (8 * i);
        }
        return v;
    }
    memcpy(&v, p + offset, size);
    return v;
}

static void pvc03v_sram_helper_write(void *opaque, hwaddr offset,
                                     uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *p = memory_region_get_ram_ptr(&s->sram) + 0x28000 + offset;

    memcpy(p, &value, size);
}

static const MemoryRegionOps pvc03v_sram_helper_ops = {
    .read = pvc03v_sram_helper_read,
    .write = pvc03v_sram_helper_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Bring-up: resource-stage completion status.
 *
 * The RTOS phase-3 stage processor polls a status word at 0x7c160000
 * (descriptor table entry 0 at 0x06fefaa0: status pointer 0x7c160000,
 * control pointer 0x7c1600c0; the poll loop is at 0x644f1b0 and exits
 * when bit0 and bit1 are set).  The word sits in the sysctl RAM
 * window, so plain RAM reads stay zero forever.  On real hardware the
 * resource-partition helper -- the 0x1800-byte blob at L=108 that is
 * absent from our synthetic flash image -- signals completion through
 * these bits.  Until the real resource partition can be dumped,
 * report the completion bits once the RTOS exception vectors are
 * live; boot code is unaffected because the gate fails there.
 * PVC03V_STAGE_STATUS_STUB=0 disables.
 */
#define PVC03V_STAGE_STATUS_ADDR     0x7C160000ULL
#define PVC03V_STAGE_STATUS_RAM_OFF  0x160000

static uint64_t pvc03v_stage_status_read(void *opaque, hwaddr offset,
                                         unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *p = memory_region_get_ram_ptr(&s->sysctl) +
                 PVC03V_STAGE_STATUS_RAM_OFF;
    uint32_t vec = 0;
    uint64_t v = 0;

    address_space_read(&address_space_memory, 0x448,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    memcpy(&v, p + offset, size);
    if (vec == 0x06280000u) {
        if (offset == 0 ||
            (offset >= 0x14 && offset <= 0x5c && (offset & 3) == 0) ||
            (offset >= 0x6c && offset <= 0x78 && (offset & 3) == 0) ||
            (offset >= 0x7c && offset <= 0x98 && (offset & 3) == 0)) {
            /* Bits 4..7 are the domain request bits written by 0x644e882;
             * bits 0..3 report the corresponding domain state back to
             * 0x644e8d6 (both power-up 0x644f1b0 and power-down 0x644e9e2). */
            return (v & ~0x0full) | ((v >> 4) & 0x0full);
        }
        if (offset >= 0xc0 && offset < 0x140) {
            /* Command registers: after the guest sets start (bit0),
             * the hardware reports accepted/done in bits 4 and 8
             * (0x644eeea); after the guest clears bit0 to stop a
             * channel (0x644ebba), bits 4 and 8 clear too. */
            return (v & 1) ? (v | 0x110u) : (v & ~0x110ull);
        }
    }
    return v;
}

static void pvc03v_stage_status_write(void *opaque, hwaddr offset,
                                      uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *p = memory_region_get_ram_ptr(&s->sysctl) +
                 PVC03V_STAGE_STATUS_RAM_OFF + offset;

    memcpy(p, &value, size);
}

static const MemoryRegionOps pvc03v_stage_status_ops = {
    .read = pvc03v_stage_status_read,
    .write = pvc03v_stage_status_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Bring-up: firmware serial/DMA channel abort shim.
 *
 * The RTOS drives five channels through register windows based at
 * 0x7f050000 + ch*0x1000.  It queues a transfer into a software
 * channel block (base 0x9112738 + ch*0x48), then a TX-pump worker
 * clears the block's busy byte once all bytes have been pushed to the
 * data register.  The external devices behind these channels are not
 * modelled, so the pump never runs and a transfer never completes.
 * The sender then times out and runs its abort sequence: it clears
 * control bit 9 and sets bit 0 (start/idle) in the +0x30 control
 * register.  On real hardware that aborts the channel and its ISR
 * clears the busy byte.  Here the abort write performs the same
 * bookkeeping: clear the software busy byte and set the completion
 * byte at 0x8ab1212, so the sender observes completion and the boot
 * flow continues instead of spinning in the restart path.  The
 * channel's data/status registers remain the PL011 model.  Gate:
 * RTOS exception vectors live (PA 0x448).  PVC03V_CHAN_STUB=0
 * disables.
 */
#define PVC03V_CHAN_COUNT       5
#define PVC03V_CHAN_STATE_BASE  0x9112738ULL
#define PVC03V_CHAN_DONE_ADDR   0x8AB1212ULL

static uint64_t pvc03v_chan_ctl_read(void *opaque, hwaddr offset,
                                     unsigned size)
{
    PVC03VChanCtl *c = opaque;
    PVC03VState *s = c->s;
    unsigned idx = offset >> 3;

    if (idx < 4) {
        return s->chan_ctl_regs[c->ch][idx];
    }
    return 0;
}

static void pvc03v_chan_ctl_write(void *opaque, hwaddr offset,
                                  uint64_t value, unsigned size)
{
    PVC03VChanCtl *c = opaque;
    PVC03VState *s = c->s;
    unsigned idx = offset >> 3;
    uint32_t vec = 0;

    if (idx < 4) {
        s->chan_ctl_regs[c->ch][idx] = value;
    }
    address_space_read(&address_space_memory, 0x448,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec != 0x06280000u) {
        return;
    }
    /*
     * Abort/idle marker: bit0 set while bit9 is clear.  The start
     * sequence sets bit9 before bit0, so only the stop sequence
     * matches.
     */
    if (offset == 0 && (value & 1) && !(value & 0x200)) {
        uint32_t busy = 0;
        uint8_t zero = 0, one = 1;
        hwaddr st = PVC03V_CHAN_STATE_BASE + c->ch * 0x48;

        address_space_read(&address_space_memory, st,
                           MEMTXATTRS_UNSPECIFIED, &busy, 1);
        if ((busy & 0xff) == 1) {
            address_space_write(&address_space_memory, st,
                                MEMTXATTRS_UNSPECIFIED, &zero, 1);
            address_space_write(&address_space_memory,
                                PVC03V_CHAN_DONE_ADDR,
                                MEMTXATTRS_UNSPECIFIED, &one, 1);
            /*
             * The external device would have replied by now; feed a
             * single ACK byte into the UART's RX path so an installed
             * RX handler runs and the service thread can finish.
             */
            if (serial_hd(c->ch)) {
                uint8_t ack = 0;
                qemu_chr_be_write(serial_hd(c->ch), &ack, 1);
            }
        }
    }
}

static const MemoryRegionOps pvc03v_chan_ctl_ops = {
    .read = pvc03v_chan_ctl_read,
    .write = pvc03v_chan_ctl_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Firmware-private serial block (0x7f040000..0x7f046000, 7 channels).
 *
 * loader3's putc/getc engine treats each channel as a 16-bit register bank:
 *   +0x04 control, +0x08 data, +0x0c status (bit0 TX ready, bit3 RX ready).
 * The channels are polled, so returning "TX always ready, no RX" is enough
 * to let the early boot code emit its diagnostics.  Data bytes are forwarded
 * to the first QEMU serial backend (the -nographic console).
 */
static uint64_t pvc03v_fwuart_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC03VState *s = opaque;
    unsigned ch = offset / PVC03V_FWUART_STRIDE;
    unsigned reg = (offset % PVC03V_FWUART_STRIDE) >> 2;

    if (ch >= PVC03V_FWUART_COUNT || reg >= 0x20) {
        return 0;
    }
    if ((reg << 2) == 0x0c) {
        uint8_t head = s->fwuart_rx_head[ch];
        uint8_t tail = s->fwuart_rx_tail[ch];

        /* Status bits used by loader3's serial helper:
         *   bit0 = controller ready (must be 1)
         *   bit1 = TX ready
         *   bit2 = RX data available
         *   bit3 = TX busy (must stay 0, otherwise the TX loop stalls).
         * The helper shifts status left by 29 and tests N, i.e. it polls
         * bit2 for RX, not bit3. */
        return 0x0003 | (head != tail ? 0x0004 : 0);
    }
    if ((reg << 2) == 0x08) {
        uint8_t head = s->fwuart_rx_head[ch];
        uint8_t tail = s->fwuart_rx_tail[ch];
        if (head != tail) {
            uint8_t c = s->fwuart_rx[ch][head];
            s->fwuart_rx_head[ch] = (head + 1) & 63;
            return c;
        }
        return 0;
    }
    return s->fwuart_regs[ch][reg];
}

static void pvc03v_fwuart_write(void *opaque, hwaddr offset,
                                uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    unsigned ch = offset / PVC03V_FWUART_STRIDE;
    unsigned reg = (offset % PVC03V_FWUART_STRIDE) >> 2;
    Chardev *chr;

    if (ch >= PVC03V_FWUART_COUNT || reg >= 0x20) {
        return;
    }

    if ((reg << 2) == 0x08) {
        uint8_t c = value;
        uint8_t head = s->fwuart_rx_tail[ch];
        uint8_t next = (head + 1) & 63;

        chr = serial_hd(0);
        if (chr) {
            qemu_chr_write_all(chr, &c, 1);
        }
        /* Bring-up experiment: return a zero ACK byte instead of
         * looping the command back.  Many firmware serial protocols
         * treat 0 as "ready/success"; echoing the command may look
         * like an invalid reply and trigger endless retries. */
        if (next != s->fwuart_rx_head[ch]) {
            s->fwuart_rx[ch][head] = 0;
            s->fwuart_rx_tail[ch] = next;
        }
        return;
    }
    s->fwuart_regs[ch][reg] = value;
}

static const MemoryRegionOps pvc03v_fwuart_ops = {
    .read = pvc03v_fwuart_read,
    .write = pvc03v_fwuart_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Minimal NAND flash controller model for the firmware boot path.
 *
 * The loader/program poll +0x04 for command completion, +0x06 for ready,
 * +0x22 for R/B status and +0x40/+0x42 for controller ready/error.  The
 * data port at +0x1c currently returns the programmed register bytes (all
 * ones after reset); a real page stream can be added once the probe path
 * reaches it.
 */
static uint32_t pvc03v_nand_block_offset(uint32_t block)
{
    static const uint32_t off[4] = { 0, 534, 1060, 1586 };
    return block < 4 ? off[block] : PVC03V_NAND_PAGE_SIZE;
}

static uint32_t pvc03v_nand_col_to_block(uint16_t col)
{
    switch (col) {
    case 534:
        return 1;
    case 1060:
        return 2;
    case 1586:
        return 3;
    default:
        return 0;
    }
}

/* The loader issues all block commands for one batch first and only then
 * drains the 512-byte blocks, so the controller has to deliver blocks in
 * command order: a small FIFO of block offsets. */
static void pvc03v_nand_fifo_clear(PVC03VState *s)
{
    memset(s->nand_fifo, 0, sizeof(s->nand_fifo));
    s->nand_fifo_head = 0;
    s->nand_fifo_tail = 0;
    s->nand_fifo_count = 0;
    s->nand_adv_pushed = 0;
    s->nand_spare_left = 0;
    s->nand_spare_mask_b7 = false;
    s->nand_blk_active = false;
    s->nand_meta_active = false;
    s->nand_meta_pos = 0;
    s->nand_blk_pos = 0;
}

static void pvc03v_nand_fifo_push(PVC03VState *s, uint32_t off)
{
    if (s->nand_fifo_count >= 64) {
        return;
    }
    s->nand_fifo[s->nand_fifo_tail] = off;
    s->nand_fifo_tail = (s->nand_fifo_tail + 1) % 64;
    s->nand_fifo_count++;
}

static void pvc03v_nand_end_block(PVC03VState *s)
{
    s->nand_blk_active = false;
    s->nand_meta_active = false;
    s->nand_meta_pos = 0;
    s->nand_blk_pos = 0;
}

/* Debug aid (PVC03V_NAND_TRACE=1): log every controller MMIO access with
 * the PC of the accessing instruction.  Bring-up only, off by default. */
static bool pvc03v_nand_trace_enabled(void)
{
    static int cached = -1;

    if (cached < 0) {
        cached = getenv("PVC03V_NAND_TRACE") != NULL;
    }
    return cached;
}

static void pvc03v_nand_trace(const char *dir, hwaddr offset,
                              uint64_t value, unsigned size)
{
    CPUState *cs = current_cpu;

    if (!cs) {
        fprintf(stderr, "pvc03v.nand: %s off=%#x size=%u val=%#x (no cpu)\n",
                dir, (int)offset, size, (uint32_t)value);
        return;
    }
    fprintf(stderr, "pvc03v.nand: cpu%d pc=%#x %s%#x size=%u val=%#x\n",
            cs->cpu_index, (uint32_t)ARM_CPU(cs)->env.regs[15],
            dir, (int)offset, size, (uint32_t)value);
}

static uint64_t pvc03v_nand_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC03VState *s = opaque;
    uint32_t v = 0;
    unsigned i;

    if (offset + size > 0x1000) {
        return 0;
    }

    /* The data port streams 512-byte blocks in command order.  Page-start
     * blocks are followed by their spare area, where byte 0 is the 0xC9
     * magic checked by both the boot loader and the RTOS driver's probe
     * (0x6404688 spare-chain search).  Bring-up: the same FIFO serves the
     * boot-loader1 path and the RTOS driver; both issue the 0x78e-class
     * page triggers and 520-byte (512 data + 8 spare) transfers. */
    if (offset == 0x1c || offset == 0x1d) {
        uint8_t *flash = memory_region_get_ram_ptr(&s->nand_flash);

        /* RTOS media-copy spare window: the copy's DMA path (see
         * pvc03v_nand_dma_ipc_write) popped the 512-byte sector from
         * nand_fifo and positioned the port at that quarter's 8-byte
         * user spare; serve it without touching the block ring. */
        if (s->nand_spare_left) {
            for (i = 0; i < size; i++) {
                unsigned pos = 8 - s->nand_spare_left;
                uint32_t p = s->nand_spare_off + pos;
                uint8_t b = 0xff;
                if (p < s->nand_flash_len) {
                    b = flash[p];
                }
                if (pos == 7 && s->nand_spare_mask_b7) {
                    b = 0xff;
                }
                v |= (uint32_t)b << (8 * i);
                s->nand_spare_left--;
            }
            return v;
        }

        /* Bring-up diagnostic: FIFO boundary snapshot on data-port reads
         * taken while no block is being streamed.  Catches which flash
         * bytes the RTOS "spare check" reads (8 bytes after the 0x100
         * trigger at 0x6405b0e) actually come from. */
        if (pvc03v_nand_trace_enabled() && !s->nand_blk_active) {
            CPUState *cs = current_cpu;
            fprintf(stderr,
                    "pvc03v.nfifo: cpu%d pc=%#x RD0x%02x size=%u cnt=%u "
                    "head=%u off=%#x pos=%u meta=%u mpos=%u\n",
                    cs ? cs->cpu_index : -1,
                    cs ? ARM_CPU(cs)->env.regs[15] : 0,
                    (unsigned)offset, size,
                    s->nand_fifo_count, s->nand_fifo_head,
                    s->nand_blk_off, s->nand_blk_pos,
                    s->nand_meta_active, s->nand_meta_pos);
        }

        for (i = 0; i < size; i++) {
            uint8_t b = 0xff;
            if (!s->nand_blk_active) {
                if (s->nand_fifo_count == 0) {
                    v |= (uint32_t)b << (8 * i);
                    continue;
                }
                s->nand_blk_off = s->nand_fifo[s->nand_fifo_head];
                s->nand_fifo_head = (s->nand_fifo_head + 1) % 64;
                s->nand_fifo_count--;
                s->nand_blk_pos = 0;
                s->nand_meta_active = false;
                s->nand_meta_pos = 0;
                s->nand_blk_active = true;
            }
            if (s->nand_meta_active) {
                uint32_t p = s->nand_blk_off + 512 + s->nand_meta_pos;
                /* Out-of-image offsets keep b = 0xff (erased-flash
                 * semantics): our dump never captured the resource
                 * partition rows, and the zero-initialised backing RAM
                 * would otherwise leak 0x00 bytes into reads (which the
                 * RTOS per-sector spare check at 0x6405b32 rejects). */
                if (p < s->nand_flash_len) {
                    b = flash[p];
                }
                /* Real-controller modelling: the die gap after data
                 * blocks 1..3 ends with the block's BCH parity tail,
                 * which the real NAND controller does not expose in the
                 * 520-byte data stream -- on hardware the 8th served
                 * spare byte of those blocks reads 0xff.  The RTOS fn2
                 * page validator (0x6403bca, called via fn_B 0x6403e34
                 * from the probe's 0x6404688) requires exactly that
                 * (buffer[chunk + 519] == 0xff), and the real camera
                 * boots with the same die bytes we serve here, so the
                 * parity tail must be filtered.  Block 0's gap is the
                 * 8-byte user-spare area carrying the 0xC9/0xBB boot
                 * chain, which does pass through unfiltered. */
                if (s->nand_meta_pos == 7 &&
                    s->nand_blk_off % PVC03V_NAND_PAGE_SIZE != 0) {
                    b = 0xff;
                }
                s->nand_meta_pos++;
                if (s->nand_meta_pos >= 8) {
                    pvc03v_nand_end_block(s);
                }
            } else {
                if (s->nand_blk_off + s->nand_blk_pos < s->nand_flash_len) {
                    b = flash[s->nand_blk_off + s->nand_blk_pos];
                }
                s->nand_blk_pos++;
                if (s->nand_blk_pos >= 512) {
                    s->nand_meta_active = true;
                    s->nand_meta_pos = 0;
                }
            }
            v |= (uint32_t)b << (8 * i);
        }
        return v;
    }

    for (i = 0; i < size; i++) {
        hwaddr a = offset + i;
        uint8_t b;
        switch (a) {
        case 0x04: case 0x05:
            b = 0;              /* command/trigger: always complete */
            break;
        case 0x06:
            /* Ready (bit0, as before) plus the driver-armed status bits.
             * Real-controller modelling: the RTOS scan (0x6404d90 block
             * walk) arms [0x6] |= 0x10 before each quarter read and reads
             * it back afterwards as that quarter's data-valid flag
             * (0x6404f20 collects [0x6] & 0x10).  A hardcoded 1 discards
             * the arm and the scan judges every quarter invalid, so no
             * page ever enters the logical->physical offset table.  Bit0
             * stays set for the boot chain's "ready" probes. */
            b = s->nand_regs[0x06] | 1;
            break;
        case 0x07:
            b = 0;
            break;
        case 0x22:
            b = 0x0f;           /* R/B#: ready + all status bits */
            break;
        case 0x23:
            b = 0;
            break;
        case 0x40: case 0x41:
        case 0x42: case 0x43:
            b = 0;              /* ready, no error */
            break;
        case 0x6c:
            b = 1;              /* capability: channel 1 */
            break;
        case 0x6d:
            b = 0;
            break;
        default:
            b = s->nand_regs[a];
            break;
        }
        v |= (uint32_t)b << (8 * i);
    }
    if (pvc03v_nand_trace_enabled() && offset != 0x1c && offset != 0x1d) {
        pvc03v_nand_trace("R", offset, v, size);
    }
    return v;
}

static void pvc03v_nand_write(void *opaque, hwaddr offset,
                              uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    unsigned i;

    if (pvc03v_nand_trace_enabled() && offset != 0x1c && offset != 0x1d) {
        pvc03v_nand_trace("W", offset, value, size);
    }

    if (offset + size > 0x1000) {
        return;
    }

    if (offset == 0x04 || offset == 0x05) {
        uint32_t cmd = value & 0xffff;

        /* Bring-up shim (see pvc03v_reset): the RTOS driver's read-ID
         * trigger latches the fabricated chip ID at +0x08; 0x8002 is
         * READ STATUS (bit 0 = 0 pass, bit 6/7 ready + write-enabled). */
        if (cmd == 0x8006) {
            s->nand_regs[0x08] = s->nand_id & 0xff;
            s->nand_regs[0x09] = (s->nand_id >> 8) & 0xff;
        } else if (cmd == 0x8002) {
            s->nand_regs[0x08] = 0xc0;
            s->nand_regs[0x09] = 0x00;
        }

        /* 0x78e | variant (0x30 on channel 1) queues the quarter selected
         * by +0x12/+0x13 of the page row written to +0x14..+0x16.  0x700
         * queues the next 512-byte quarter inside the same page.
         *
         * All readers (loader1, single-page 0x6403a5c, boot scan 0x6404d90,
         * and media copy 0x640564e) flush the hardware FIFO explicitly via
         * [+0x40] |= 0x10 before starting a new stream; 0x78e itself never
         * flushes the FIFO (the boot scan prefetches 4 non-sequential block
         * heads 64 pages apart in the FIFO). */
        if ((cmd & 0x78e) == 0x78e) {
            /* The early boot loader ORs a spare-learned 0x40 "extra" into
             * +0x14 (plane/read-mode flag, not part of the page index).
             * Once the RTOS exception vector at PA 0x448 is live, +0x14..+0x16
             * holds plain 16-bit/24-bit page rows where bit 6 (0x40) is bit 0
             * of the physical block number and must NOT be stripped. */
            uint32_t vec = 0;
            uint32_t page;
            uint16_t col = s->nand_regs[0x12] |
                           ((uint16_t)s->nand_regs[0x13] << 8);

            address_space_read(&address_space_memory, 0x448,
                               MEMTXATTRS_UNSPECIFIED, &vec, 4);
            page = (s->boot_loader1 && vec != 0x06280000u)
                   ? (s->nand_addr & ~0x40u)
                   : s->nand_addr;
            s->nand_page = page;
            s->nand_block = pvc03v_nand_col_to_block(col);
            pvc03v_nand_fifo_push(s, page * PVC03V_NAND_PAGE_SIZE +
                                     pvc03v_nand_block_offset(s->nand_block));
        } else if (cmd == 0x700) {
            uint32_t off;
            if (s->nand_block < 3) {
                s->nand_block++;
            }
            off = s->nand_page * PVC03V_NAND_PAGE_SIZE +
                  pvc03v_nand_block_offset(s->nand_block);
            pvc03v_nand_fifo_push(s, off);
        }
        return;
    }

    /* Hardware FIFO flush: every reader (loader1 0x3b6, single-page 0x6403a74,
     * boot scan 0x6404d64, media copy 0x64056e6/0x6405720) writes bit 4 (0x10)
     * to +0x40 before starting a new prefetch stream. */
    if (offset <= 0x40 && offset + size > 0x40) {
        uint8_t b40 = (value >> ((0x40 - offset) * 8)) & 0xff;
        if (b40 & 0x10) {
            pvc03v_nand_fifo_clear(s);
        }
    }

    if (offset == 0x14 || offset == 0x15) {
        if (size == 1) {
            unsigned shift = (offset - 0x14) * 8;
            s->nand_addr = (s->nand_addr & ~(0xffu << shift)) |
                           ((value & 0xff) << shift);
        } else {
            s->nand_addr = (s->nand_addr & 0xffff0000u) |
                           (value & 0xffff);
        }
        return;
    }
    if (offset == 0x16) {
        s->nand_addr = (s->nand_addr & 0xffffu) |
                       ((value & 0xff) << 16);
        return;
    }

    for (i = 0; i < size; i++) {
        hwaddr a = offset + i;
        if (a == 0x04 || a == 0x05) {
            continue;           /* command register self-clears */
        }
        s->nand_regs[a] = (value >> (8 * i)) & 0xff;
    }
}

static const MemoryRegionOps pvc03v_nand_ops = {
    .read = pvc03v_nand_read,
    .write = pvc03v_nand_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Coprocessor IPC channel 0 at 0x7F000D00 (used by RTOS NAND sector DMA
 * 0x640c2ea -> 0x65b3bac -> 0x6576eac).
 *
 * For each 512-byte sector in the RTOS media-copy pipeline (0x6405b6a),
 * 0x640c2ea writes the target RAM address into the 64-byte shadow block
 * at [0x06F165EC] (+0x0e low16, +0x10 high16) and sends a 6-byte IPC
 * command (header 0x02a00600 at +0x08, shadow pointer at +0x0c, trigger
 * write at +0x04).  The hardware pops the oldest 512-byte chunk from the
 * NAND controller FIFO into that destination and leaves its 8-byte user
 * spare at the NAND data port (+0x1c) for 0x6405b12..26 to validate.
 */
static uint64_t pvc03v_nand_dma_ipc_read(void *opaque, hwaddr offset,
                                         unsigned size)
{
    PVC03VState *s = opaque;
    unsigned idx = offset >> 2;

    return idx < 4 ? s->nand_dma_ipc_regs[idx] : 0;
}

static void pvc03v_nand_dma_ipc_write(void *opaque, hwaddr offset,
                                      uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    unsigned idx = offset >> 2;

    if (idx < 4) {
        s->nand_dma_ipc_regs[idx] = value;
    }
    if (offset == 0x04 &&
        (s->nand_dma_ipc_regs[2] & 0xffff0000u) == 0x02a00000u) {
        uint32_t desc = s->nand_dma_ipc_regs[3];
        uint16_t dst_lo = 0, dst_hi = 0;
        uint32_t copy_dest;
        uint32_t off = PVC03V_NAND_FLASH_SIZE;
        uint8_t data[512];

        address_space_read(&address_space_memory,
                           (desc | 0x80000000u) + 14,
                           MEMTXATTRS_UNSPECIFIED, &dst_lo, 2);
        address_space_read(&address_space_memory,
                           (desc | 0x80000000u) + 16,
                           MEMTXATTRS_UNSPECIFIED, &dst_hi, 2);
        copy_dest = (uint32_t)dst_lo | ((uint32_t)dst_hi << 16);

        pvc03v_nand_end_block(s);
        if (s->nand_fifo_count > 0) {
            off = s->nand_fifo[s->nand_fifo_head];
            s->nand_fifo_head = (s->nand_fifo_head + 1) % 64;
            s->nand_fifo_count--;
        }
        memset(data, 0xff, sizeof(data));
        if (off + 512 <= s->nand_flash_len) {
            uint8_t *flash = memory_region_get_ram_ptr(&s->nand_flash);
            memcpy(data, flash + off, 512);
        }
        address_space_write(&address_space_memory,
                            copy_dest | 0x80000000u,
                            MEMTXATTRS_UNSPECIFIED, data, 512);
        s->nand_spare_off = off + 512;
        s->nand_spare_mask_b7 = (off % PVC03V_NAND_PAGE_SIZE) != 0;
        s->nand_spare_left = 8;
        if (pvc03v_nand_trace_enabled()) {
            fprintf(stderr,
                    "pvc03v.nand: DMA off=%#x (page=%u) -> dest=%#x cnt=%u\n",
                    off, off / PVC03V_NAND_PAGE_SIZE, copy_dest,
                    s->nand_fifo_count);
        }
    }
}

static const MemoryRegionOps pvc03v_nand_dma_ipc_ops = {
    .read = pvc03v_nand_dma_ipc_read,
    .write = pvc03v_nand_dma_ipc_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Power-lever GPIO input pad at 0x7F081000.
 *
 * image3's pinmux table writes 0x77010010 to 0x7F081000 (pad mux/pull
 * config), while the RTOS power-lever reader 0x65007a0 reads the low
 * halfword and computes `1 & ~(val >> 4)` (bit 4 == 0 means power lever
 * ON, bit 4 == 1 means OFF -> immediate shutdown into dram_sleep L=108
 * at 0x63c88a6).  On plain RAM backing, image3's write leaves bit 4 set
 * and causes an immediate power-down after staging.  Report bit 4 clear
 * (power ON) unless PVC03V_POWER_OFF=1 is set.
 */
static uint64_t pvc03v_pwr_gpio_read(void *opaque, hwaddr offset,
                                     unsigned size)
{
    PVC03VState *s = opaque;
    uint32_t v = s->pwr_gpio_reg;

    if (getenv("PVC03V_POWER_ON_GPIO") &&
        strcmp(getenv("PVC03V_POWER_ON_GPIO"), "0") != 0) {
        v &= ~0x10u;
    }
    return (v >> ((offset & 3) * 8)) & ((1ull << (size * 8)) - 1);
}

static void pvc03v_pwr_gpio_write(void *opaque, hwaddr offset,
                                  uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint32_t mask = (size == 4) ? 0xffffffffu : ((1u << (size * 8)) - 1);
    unsigned shift = (offset & 3) * 8;

    s->pwr_gpio_reg = (s->pwr_gpio_reg & ~(mask << shift)) |
                      (((uint32_t)value & mask) << shift);
}

static const MemoryRegionOps pvc03v_pwr_gpio_ops = {
    .read = pvc03v_pwr_gpio_read,
    .write = pvc03v_pwr_gpio_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Media DSP boot handshake at 0x7B004000..0x7B004014.
 *
 * After Stage 0 (postboot1), 0x65493c0 loads the auxiliary media DSP's
 * data/code into 0x7B000000..0x7B030000, writes 0x156013ff to
 * 0x7C14074C to release the DSP from reset, and then 0x65491ee spins on
 * [0x7B004000] != 0 before checking shared-RAM magic words (0x1234,
 * 0x5678, 0x9012, 0x3456, 0x7890) at p0/p1 and [0x7B004008] != 0.
 * Since the proprietary media DSP core is not modelled, populate its
 * handshake header and canary words in unused media_ram (0x7B030000+)
 * once 0x7C14074C holds 0x156013ff.  PVC03V_DSP_HS_STUB=0 disables.
 */
static uint64_t pvc03v_media_dsp_hs_read(void *opaque, hwaddr offset,
                                         unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *mr = memory_region_get_ram_ptr(&s->media_ram);
    uint8_t *sc = memory_region_get_ram_ptr(&s->sysctl);
    uint32_t boot_magic = 0, ready = 0, v = 0;

    memcpy(&boot_magic, sc + 0x14074c, 4);
    memcpy(&ready, mr + 0x4000, 4);
    if (boot_magic == 0x156013ffu && ready == 0) {
        uint32_t one = 1;
        uint32_t off0 = 0x40000u; /* -> 0x7B080000 */
        uint32_t off1 = 0x40800u; /* -> 0x7B081000 */
        uint16_t m1234_16 = 0x1234u;
        uint32_t m1234 = 0x1234u, m5678 = 0x5678u;
        uint32_t m9012 = 0x9012u, m3456 = 0x3456u, m7890 = 0x7890u;

        memcpy(mr + 0x80000 + 0x0068, &m1234_16, 2);
        memcpy(mr + 0x81000 + 0x0160, &m1234, 4);
        memcpy(mr + 0x81000 + 0x3208, &m5678, 4);
        memcpy(mr + 0x81000 + 0x40e8, &m9012, 4);
        memcpy(mr + 0x81000 + 0x4370, &m3456, 4);
        memcpy(mr + 0x81000 + 0x4524, &m7890, 4);
        memcpy(mr + 0x81000 + 0x79f0, &m5678, 4);

        memcpy(mr + 0x4000, &one, 4);
        memcpy(mr + 0x4008, &one, 4);
        memcpy(mr + 0x400c, &off0, 4);
        memcpy(mr + 0x4010, &off1, 4);
    }
    memcpy(&v, mr + 0x4000 + offset, size);
    return v;
}

static void pvc03v_media_dsp_hs_write(void *opaque, hwaddr offset,
                                      uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *mr = memory_region_get_ram_ptr(&s->media_ram);

    memcpy(mr + 0x4000 + offset, &value, size);
}

static const MemoryRegionOps pvc03v_media_dsp_hs_ops = {
    .read = pvc03v_media_dsp_hs_read,
    .write = pvc03v_media_dsp_hs_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/*
 * Media DSP #1 boot handshake at 0x7B044200..0x7B044208 (0x64ab574).
 *
 * After DSP #0 completes, 0x64ab56e loads DSP #1 into 0x7B040000..0x7B070000
 * and polls [0x7B044200] != 0 for the shared-block halfword offset relative
 * to 0x7B040000.  Point it to unused scratch at 0x7B090000 (off = 0x28000).
 */
static uint64_t pvc03v_media_dsp1_hs_read(void *opaque, hwaddr offset,
                                          unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *mr = memory_region_get_ram_ptr(&s->media_ram);
    uint32_t ready = 0, v = 0;

    memcpy(&ready, mr + 0x44200, 4);
    if (ready == 0) {
        uint32_t off = 0x28000u; /* -> 0x7B040000 + (0x28000 << 1) = 0x7B090000 */
        memcpy(mr + 0x44200, &off, 4);
    }
    memcpy(&v, mr + 0x44200 + offset, size);
    return v;
}

static void pvc03v_media_dsp1_hs_write(void *opaque, hwaddr offset,
                                       uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint8_t *mr = memory_region_get_ram_ptr(&s->media_ram);

    memcpy(mr + 0x44200 + offset, &value, size);
}

static const MemoryRegionOps pvc03v_media_dsp1_hs_ops = {
    .read = pvc03v_media_dsp1_hs_read,
    .write = pvc03v_media_dsp1_hs_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* Boot window selector: loader1 writes 0x102 to map the low VA window onto
 * SRAM+0x28000 (loader2 header), loader2 writes 0x104 to map it back to the
 * low RAM buffer that receives image3. */
static uint64_t pvc03v_bootwin_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC03VState *s = opaque;
    return s->bootwin_code;
}

static void pvc03v_bootwin_write(void *opaque, hwaddr offset,
                                 uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    uint32_t code = value & 0xfff;

    if (code == 0x102) {
        memory_region_set_enabled(&s->sram_window, true);
        memory_region_set_enabled(&s->low_ram, false);
        s->bootwin_code = 0x102;
    } else if (code == 0x104) {
        memory_region_set_enabled(&s->sram_window, false);
        memory_region_set_enabled(&s->low_ram, true);
        s->bootwin_code = 0x104;
    }
}

static const MemoryRegionOps pvc03v_bootwin_ops = {
    .read = pvc03v_bootwin_read,
    .write = pvc03v_bootwin_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* DDR init handshake at 0x7c015210: loader2 writes 0x101100ef to
 * 0x7c015010, then spins until the low byte reads back 0xef and later
 * waits for bit 7.  The register is read-only from the firmware's point
 * of view, so report success unconditionally. */
static uint64_t pvc03v_ddr_read(void *opaque, hwaddr offset, unsigned size)
{
    return 0xef;
}

static void pvc03v_ddr_write(void *opaque, hwaddr offset,
                             uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    if ((value & 0xffff) == 0x00ef || (value & 0xff) == 0xef) {
        s->ddr_handshake = 0xef;
    } else {
        s->ddr_handshake = value & 0xffffffffu;
    }
}

static const MemoryRegionOps pvc03v_ddr_ops = {
    .read = pvc03v_ddr_read,
    .write = pvc03v_ddr_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* DDR PHY window used by the loader2 body.  The body writes PHY
 * configuration words and then polls bit 3 of offset 0x170 until the
 * PHY reports ready.  A small register file with a permanently-ready
 * status bit is enough for bring-up. */
static void pvc03v_ddr_phy_write(void *opaque, hwaddr offset,
                                 uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;

    if (offset + size <= PVC03V_DDR_PHY_SIZE) {
        s->ddr_phy_regs[offset >> 2] = value;
    }
}

static uint64_t pvc03v_ddr_phy_read_status(void *opaque, hwaddr offset,
                                           unsigned size)
{
    PVC03VState *s = opaque;

    if (offset == 0x170) {
        return s->ddr_phy_regs[offset >> 2] | 8u;
    }
    if (offset >= PVC03V_DDR_PHY_SIZE) {
        return 0;
    }
    return s->ddr_phy_regs[offset >> 2];
}

static const MemoryRegionOps pvc03v_ddr_phy_ops = {
    .read = pvc03v_ddr_phy_read_status,
    .write = pvc03v_ddr_phy_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

/* ------------------------------------------------------------------ */
/* System controller at 0x7F038000                                     */
/* ------------------------------------------------------------------ */

/* Debug aid (PVC03V_SYSCON_TRACE=1): log every register access with the
 * PC of the accessing instruction.  Brings-up only, off by default. */
static bool pvc03v_syscon_trace_enabled(void)
{
    static int cached = -1;

    if (cached < 0) {
        cached = getenv("PVC03V_SYSCON_TRACE") != NULL;
    }
    return cached;
}

static void pvc03v_syscon_trace(const char *dir, hwaddr offset,
                                uint64_t value, unsigned size)
{
    CPUState *cs = current_cpu;

    if (!cs) {
        fprintf(stderr, "pvc03v.syscon: %s off=%#x size=%u val=%#x (no cpu)\n",
                dir, (int)offset, size, (uint32_t)value);
        return;
    }
    fprintf(stderr, "pvc03v.syscon: cpu%d pc=%#x %s%#x size=%u val=%#x\n",
            cs->cpu_index, (uint32_t)ARM_CPU(cs)->env.regs[15],
            dir, (int)offset, size, (uint32_t)value);
}

static uint64_t pvc03v_syscon_read(void *opaque, hwaddr offset,
                                   unsigned size)
{
    PVC03VState *s = opaque;
    uint32_t v;

    switch (offset) {
    case 0x78:      /* version/config, per Linux pvc_init_early */
        v = 0xf;
        break;
    case 0x7c:
        v = 3;
        break;
    case 0x32c:     /* PLL/clock status: bit 9 = ready */
        v = s->syscon_regs[offset / 4] | 0x200;
        break;
    default:
        v = s->syscon_regs[offset / 4];
        break;
    }
    if (pvc03v_syscon_trace_enabled()) {
        pvc03v_syscon_trace("r", offset, v, size);
    }
    return v;
}

static void pvc03v_syscon_write(void *opaque, hwaddr offset,
                                uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;
    int idx = offset / 4;

    if (pvc03v_syscon_trace_enabled()) {
        pvc03v_syscon_trace("w", offset, value, size);
    }
    if (idx >= ARRAY_SIZE(s->syscon_regs)) {
        return;
    }
    if (size == 4) {
        s->syscon_regs[idx] = value;
    } else {
        uint32_t mask = (1ull << (size * 8)) - 1;
        int shift = (offset & 3) * 8;
        s->syscon_regs[idx] = (s->syscon_regs[idx] & ~(mask << shift)) |
                              (((uint32_t)value & mask) << shift);
    }
}

static const MemoryRegionOps pvc03v_syscon_ops = {
    .read = pvc03v_syscon_read,
    .write = pvc03v_syscon_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 1, .max_access_size = 4 },
};

/* ------------------------------------------------------------------ */
/* OSD scanout and virtual key controller                              */
/* ------------------------------------------------------------------ */

static uint32_t pvc03v_key_bit(QKeyCode q)
{
    switch (q) {
    case Q_KEY_CODE_UP:      return 0x00000008; /* KEY_UP */
    case Q_KEY_CODE_DOWN:    return 0x00000001; /* DOWN */
    case Q_KEY_CODE_LEFT:    return 0x00000002; /* LEFT */
    case Q_KEY_CODE_RIGHT:   return 0x00000010; /* RIGHT */
    case Q_KEY_CODE_RET:     return 0x00000020; /* CENTER */
    case Q_KEY_CODE_ESC:     return 0x00004000; /* Q_MENU */
    case Q_KEY_CODE_SPC:     return 0x00000800; /* SHUTTER_FULL */
    case Q_KEY_CODE_TAB:     return 0x00000400; /* MOVIE */
    case Q_KEY_CODE_A:       return 0x00000200; /* SHUTTER_HALF */
    case Q_KEY_CODE_D:       return 0x00000080; /* DISPLAY */
    case Q_KEY_CODE_P:       return 0x00000040; /* PLAY */
    case Q_KEY_CODE_F:       return 0x00002000; /* AF_AE_LOCK */
    default:                 return 0;
    }
}

static void pvc03v_key_update_irq(PVC03VState *s)
{
    if (!s->key_irq) {
        return;
    }
    if (s->key_latch & s->key_irq_enable) {
        qemu_irq_raise(s->key_irq);
    } else {
        qemu_irq_lower(s->key_irq);
    }
}

static void pvc03v_key_event(DeviceState *dev, QemuConsole *src,
                             InputEvent *evt)
{
    PVC03VState *s = PVC03V_MACHINE(qdev_get_machine());
    InputKeyEvent *ke;
    uint32_t bit;

    if (evt->type != INPUT_EVENT_KIND_KEY || !evt->u.key.data) {
        return;
    }
    ke = evt->u.key.data;
    if (!ke->key || ke->key->type != KEY_VALUE_KIND_QCODE) {
        return;
    }
    bit = pvc03v_key_bit(ke->key->u.qcode.data);
    if (!bit) {
        return;
    }
    if (ke->down) {
        s->key_state |= bit;
        s->key_latch |= bit;
    } else {
        s->key_state &= ~bit;
    }
    pvc03v_key_update_irq(s);
}

static const QemuInputHandler pvc03v_key_handler = {
    .name = "pvc03v-key",
    .mask = INPUT_EVENT_MASK_KEY,
    .event = pvc03v_key_event,
};

static uint64_t pvc03v_key_read(void *opaque, hwaddr offset, unsigned size)
{
    PVC03VState *s = opaque;

    switch (offset) {
    case 0x00:
        return s->key_state;
    case 0x04:
        return s->key_latch;
    case 0x08:
        return s->key_irq_enable;
    case 0x0c:
        return s->key_latch & s->key_irq_enable;
    default:
        return 0;
    }
}

static void pvc03v_key_write(void *opaque, hwaddr offset,
                             uint64_t value, unsigned size)
{
    PVC03VState *s = opaque;

    switch (offset) {
    case 0x04:
        s->key_latch &= ~(uint32_t)value;
        break;
    case 0x08:
        s->key_irq_enable = value;
        break;
    case 0x0c:
        s->key_latch &= ~(uint32_t)value;
        break;
    default:
        return;
    }
    pvc03v_key_update_irq(s);
}

static const MemoryRegionOps pvc03v_key_ops = {
    .read = pvc03v_key_read,
    .write = pvc03v_key_write,
    .endianness = DEVICE_NATIVE_ENDIAN,
    .valid = { .min_access_size = 4, .max_access_size = 4 },
};

static void pvc03v_osd_refresh(PVC03VState *s)
{
    DisplaySurface *surface;
    uint8_t *dst;
    int stride, w, h, x, y;

    if (!s->osd_con) {
        return;
    }
    surface = qemu_console_surface(s->osd_con);
    if (!surface) {
        return;
    }
    dst = surface_data(surface);
    stride = surface_stride(surface);
    w = MIN(surface_width(surface), PVC03V_OSD_WIDTH);
    h = MIN(surface_height(surface), 720);

    for (y = 0; y < h; y++) {
        const uint8_t *src = s->osd_ptr + y * PVC03V_OSD_STRIDE;
        uint32_t *line = (uint32_t *)(dst + y * stride);

        for (x = 0; x < w; x++) {
            uint8_t a = src[0];
            uint8_t b = src[1];
            uint8_t g = src[2];
            uint8_t r = src[3];
            uint8_t bg = ((x >> 5) ^ (y >> 5)) & 1 ? 24 : 28;

            if (a == 0) {
                r = g = b = bg;
            } else if (a != 255) {
                r = (r * a + bg * (255 - a)) / 255;
                g = (g * a + (bg + 2) * (255 - a)) / 255;
                b = (b * a + (bg + 4) * (255 - a)) / 255;
            }
            line[x] = (uint32_t)r << 16 | (uint32_t)g << 8 | b;
            src += 4;
        }
    }
    dpy_gfx_update(s->osd_con, 0, 0, w, h);
}

static void pvc03v_osd_timer(void *opaque)
{
    PVC03VState *s = opaque;

    pvc03v_osd_refresh(s);
    timer_mod(s->osd_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 100);
}

/*
 * Bring-up shim (PVC03V_RTOS_TICKLE, default enabled, =0 to disable).
 *
 * The RTOS defers cross-core reschedules when the waking core holds the
 * scheduler lock: it arms the target core's should-run cell and sends SGI-0
 * to every core except itself, expecting the target to consume the
 * handoff at its next interrupt.  On real hardware device interrupts keep
 * flowing at this stage, so the deferred handoff is always consumed.  In
 * this emulator the pre-tick world has no interrupt sources yet (the tick
 * itself is what the handoff would enable), so a core that already idles
 * in WFI never wakes and the handoff starves: the resource-staging thread
 * uiTSK001 stays READY+QUEUED forever.  This timer periodically writes
 * GICD_SGIR (SGI 0, target list = all cores), which is exactly the
 * firmware's own reschedule IPI -- the scheduler's IRQ entry/exit then
 * preempts to the picker and dispatches whatever handoff is pending.
 */
static void pvc03v_sched_tickle(void *opaque)
{
    PVC03VState *s = opaque;
    uint32_t vec = 0;
    uint32_t currents[4] = { 0, 0, 0, 0 };
    uint32_t shouldrun[4] = { 0, 0, 0, 0 };
    uint32_t queues[512];
    int p;
    bool force11c = false;

    /* Gate on the RTOS's own vector install: the IRQ vector at PA 0x18
     * loads its target from PA 0x448, and program.bin's low-RAM vector
     * table stores 0x06280000 there once the RTOS exception entry is
     * live.  A blind heartbeat before that point leaves SGI-0 pending
     * on cores that have not yet installed handlers, and the deferred
     * delivery derails the boot. */
    address_space_read(&address_space_memory, 0x448,
                        MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec != 0x06280000u) {
        goto out;
    }

    address_space_read(&address_space_memory, 0x20040,
                        MEMTXATTRS_UNSPECIFIED, currents, 16);
    address_space_read(&address_space_memory, 0x2004c,
                        MEMTXATTRS_UNSPECIFIED, shouldrun, 16);
    address_space_read(&address_space_memory, 0x200d8,
                        MEMTXATTRS_UNSPECIFIED, queues, sizeof(queues));

    /* Bring-up (PVC03V_TICKLE_11C=1): before worker 0x11c has published
     * 0x090EDB04, restrict early tickles to worker 0x11c so early NAND
     * staging is not disturbed; once 0x090EDB04 is live, scan all 512
     * RTOS priority queues normally across cores 0..2. */
    if (getenv("PVC03V_TICKLE_11C") != NULL &&
        strcmp(getenv("PVC03V_TICKLE_11C"), "0") != 0) {
        uint32_t slot = 0, rpc_base = 0;

        address_space_read(&address_space_memory, 0x090EDB04,
                           MEMTXATTRS_UNSPECIFIED, &rpc_base, 4);
        if (rpc_base != 0x090EDB04u) {
            address_space_read(&address_space_memory, 0x8E15C04,
                               MEMTXATTRS_UNSPECIFIED, &slot, 4);
            memset(queues, 0, sizeof(queues));
            if (slot >= 0x08000000u && slot < 0x0a000000u && (slot & 3) == 0) {
                uint32_t id = 0, entry = 0;

                address_space_read(&address_space_memory, slot + 0xc0,
                                   MEMTXATTRS_UNSPECIFIED, &id, 4);
                address_space_read(&address_space_memory, slot + 0xd8,
                                   MEMTXATTRS_UNSPECIFIED, &entry, 4);
                if ((id & 0xffff) == 0x11cu &&
                    entry >= 0x06280000u && entry < 0x07000000u) {
                    queues[7] = slot;
                    force11c = true;
                }
            }
        }
    }
    for (p = 0; p < 512; p++) {
        uint32_t tcb = queues[p];
        uint32_t word = 0, mark_word = 0, prio = 0xffffffffu, worst = 0;
        bool cell_has_it = false, cur_has_it = false;
        int core = -1, d;

        if (tcb == 0) {
            continue;
        }
        /* Plausibility: a TCB from the firmware's thread heap. */
        if (tcb < 0x08000000u || tcb >= 0x0a000000u || (tcb & 3)) {
            continue;
        }
        /* Only READY threads with a scheduler-saved context (the
         * 0x8000 park mark) can be adopted by the picker. */
        address_space_read(&address_space_memory, tcb + 0x98,
                            MEMTXATTRS_UNSPECIFIED, &mark_word, 4);
        if (pvc03v_nand_trace_enabled() && (mark_word & 0x8000u)) {
            fprintf(stderr, "pvc03v.tickle: p=%d tcb=%#x mark=%#x\n",
                    p, tcb, mark_word);
        }
        if (!(mark_word & 0x8000u)) {
            continue;
        }
        address_space_read(&address_space_memory, tcb + 0xec,
                            MEMTXATTRS_UNSPECIFIED, &word, 4);
        for (d = 0; d < 3; d++) {
            if (shouldrun[d] == tcb) {
                cell_has_it = true;
            }
            if (currents[d] == tcb) {
                cur_has_it = true;
            }
        }
        if (pvc03v_nand_trace_enabled() && (word & 0xff) == 2) {
            fprintf(stderr,
                    "pvc03v.tickle: p=%d tcb=%#x ec=%#x cell=%d cur=%d\n",
                    p, tcb, word, cell_has_it, cur_has_it);
        }
        if ((word & 0xff) != 2 || cur_has_it) {
            continue;
        }

        if (force11c) {
            core = 0;
        } else {
            /* The RTOS runs on cores 0..2 only (core 3 stays in loader3).
             * Low 3 bits of tcb+0x98 are an inverted core-affinity mask:
             * bit d == 0 means core d is eligible to run tcb (0x64780be). */
            for (d = 0; d < 3; d++) {
                uint32_t cprio = 0xffffffffu;
                uint32_t st = 0;

                if (mark_word & (1u << d)) {
                    continue;
                }
                if (currents[d] != 0) {
                    address_space_read(&address_space_memory,
                                       currents[d] + 0xec,
                                       MEMTXATTRS_UNSPECIFIED, &st, 4);
                    if ((st & 0xff) == 0x10u) {
                        core = d;
                        worst = 0xffffffffu;
                        break;
                    }
                    address_space_read(&address_space_memory,
                                       currents[d] + 0x3c,
                                       MEMTXATTRS_UNSPECIFIED,
                                       &cprio, 4);
                    cprio &= 0xff;
                }
                if (cprio >= worst) {
                    worst = cprio;
                    core = d;
                }
            }
        }
        if (core < 0) {
            continue;
        }
        /* Priority sanity: never preempt a better-prio current. */
        address_space_read(&address_space_memory, tcb + 0x3c,
                           MEMTXATTRS_UNSPECIFIED, &prio, 4);
        prio &= 0xff;
        if (pvc03v_nand_trace_enabled()) {
            fprintf(stderr,
                    "pvc03v.tickle: p=%d tcb=%#x core=%d prio=%#x "
                    "worst=%#x -> %s\n",
                    p, tcb, core, prio, worst,
                    (force11c || prio < worst) ? "FIRE" : "skip(prio)");
        }
        if (!force11c && prio >= worst) {
            continue;
        }

        /* The assigner's handoff writes (0x6478148-style bookkeeping
         * plus the 0x6478214 cell copy), then its per-core IPI. */
        word = core;
        address_space_write(&address_space_memory, tcb + 0x94,
                             MEMTXATTRS_UNSPECIFIED, &word, 4);
        address_space_write(&address_space_memory, 0x20900 + core * 4,
                             MEMTXATTRS_UNSPECIFIED, &tcb, 4);
        address_space_write(&address_space_memory, 0x2004c + core * 4,
                             MEMTXATTRS_UNSPECIFIED, &tcb, 4);

        if (currents[core] != 0) {
            uint32_t st = 0, mark = 0;

            address_space_read(&address_space_memory,
                               currents[core] + 0xec,
                               MEMTXATTRS_UNSPECIFIED, &st, 4);
            if ((st & 0xff) == 0x10u) {
                address_space_read(&address_space_memory,
                                   currents[core] + 0x98,
                                   MEMTXATTRS_UNSPECIFIED, &mark, 4);
                mark |= 0x8000u;
                address_space_write(&address_space_memory,
                                    currents[core] + 0x98,
                                    MEMTXATTRS_UNSPECIFIED, &mark, 4);
                mark = 0;
                address_space_write(&address_space_memory,
                                    0x20040 + core * 4,
                                    MEMTXATTRS_UNSPECIFIED, &mark, 4);
            }
        }

        {
            /* Target-list SGI 0 (filter 0, CPUTargetList = 1 << core)
             * delivers the reschedule IPI directly to the chosen core. */
            uint32_t sgir = 1u << (16 + core);
            CPUState *saved = current_cpu;

            current_cpu = first_cpu;
            address_space_write(&address_space_memory,
                                PVC03V_GIC_DIST + 0xf00,
                                MEMTXATTRS_UNSPECIFIED, &sgir, 4);
            current_cpu = saved;
        }
        break;
    }
out:
    timer_mod(s->sched_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 50);
}

/*
 * Bring-up: resource-service completion stub.
 *
 * The phase-3 UI initialisation asks the resource service to load the
 * 0x1800-byte helper blob at 0x8C98940 (L=108).  That blob lives in
 * the real resource partition, which is absent from the synthetic
 * flash image; the SRAM helper stub above replaces its entry point,
 * but the request object at 0x8C988C0 still waits for the service to
 * signal completion at 0x8C988C8.  Once the media phase has queued
 * its first channel request (channel 2 buffer non-zero), report the
 * request as completed so the loader returns and the phase-3 body can
 * continue.  The stub stands in only for the missing resource service;
 * the helper's own entry point is still the two-case stub.  Gate:
 * RTOS exception vectors live and a request is pending.
 * PVC03V_RES_SVC_STUB=0 disables.
 */
static void pvc03v_res_service_stub(void *opaque)
{
    PVC03VState *s = opaque;
    uint32_t vec = 0, buf = 0, waiter = 0;
    uint8_t done = 0;
    int ch;

    address_space_read(&address_space_memory, 0x448,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec == 0x06280000u) {
        address_space_read(&address_space_memory,
                           0x9112738 + 2 * 0x48 + 4,
                           MEMTXATTRS_UNSPECIFIED, &buf, 4);
        address_space_read(&address_space_memory, 0x8C988C4,
                           MEMTXATTRS_UNSPECIFIED, &waiter, 4);
        address_space_read(&address_space_memory, 0x8C988C8,
                           MEMTXATTRS_UNSPECIFIED, &done, 1);
        if (buf != 0 && waiter != 0 && done == 0) {
            done = 1;
            address_space_write(&address_space_memory, 0x8C988C8,
                                MEMTXATTRS_UNSPECIFIED, &done, 1);
        }
        /* The media channel driver queues a transfer into the software
         * channel block at 0x9112738 (0x48 bytes per channel) and waits
         * for the TX pump worker to clear the busy byte.  The pump is
         * itself gated on an unmodelled external device, so instead
         * retire each in-flight transfer as if the hardware had
         * completed it: clear busy and raise the shared completion
         * flag 0x8AB1212.  This lets the sender take its success path
         * instead of the timeout/abort path, which self-deadlocks on
         * the channel mutex (stop/restart re-acquires the lock the
         * caller still holds). */
        for (ch = 0; ch < 5; ch++) {
            uint8_t busy = 0, one = 1;

            address_space_read(&address_space_memory,
                               0x9112738 + ch * 0x48,
                               MEMTXATTRS_UNSPECIFIED, &busy, 1);
            if (busy == 1) {
                busy = 0;
                address_space_write(&address_space_memory,
                                    0x9112738 + ch * 0x48,
                                    MEMTXATTRS_UNSPECIFIED, &busy, 1);
                address_space_write(&address_space_memory, 0x8AB1212,
                                    MEMTXATTRS_UNSPECIFIED, &one, 1);
            }
        }
        /* Bring-up experiment (PVC03V_SKIP_MEDIA_INIT=1, default off):
         * elide the two media-channel init calls in the phase-3 body.
         * The TX path needs an external device that is not modelled and
         * self-deadlocks on the channel mutex during its abort/restart
         * sequence; this one-shot rewrites the calls at VA 0x63C8A72
         * and 0x63C8A76 (PA 0x863C8A72/0x863C8A76) to
         * "movs r0,#0 ; nop" so the boot can proceed to the worker and
         * tick-init stages.  RAM-only; the official image file is not
         * modified.  This is an experiment: default off. */
        if (!s->media_patch_done) {
            const char *skip = getenv("PVC03V_SKIP_MEDIA_INIT");

            if (skip && strcmp(skip, "0") != 0) {
                uint32_t insn = 0xBF002000u;  /* movs r0,#0 ; nop */

                address_space_write(&address_space_memory, 0x863C8A72,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 4);
                address_space_write(&address_space_memory, 0x863C8A76,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 4);
                s->media_patch_done = true;
            }
        }

        /* Bring-up experiment (PVC03V_SKIP_RES_SVC=1, default off):
         * elide the resource-service call at VA 0x63C8A7A
         * (PA 0x863C8A7A).  Its worker waits forever on a service
         * semaphore whose poster lives in the resource-service worker
         * ecosystem that is not modelled yet.  Rewriting the call to
         * "movs r0,#0 ; nop" tests whether the rest of the boot
         * (worker 0x11C start chain and tick-init) is independent of
         * that service.  RAM-only; the official image file is not
         * modified. */
        if (!s->res_patch_done) {
            const char *skip = getenv("PVC03V_SKIP_RES_SVC");

            if (skip && strcmp(skip, "0") != 0) {
                uint32_t insn = 0xBF002000u;  /* movs r0,#0 ; nop */

                address_space_write(&address_space_memory, 0x863C8A7A,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 4);
                s->res_patch_done = true;
            }
        }
        /* Bring-up experiment (PVC03V_SKIP_PARK=1, default off):
         * the RTOS parks CPU0 (GICC CTLR=0, online bit cleared, WFI
         * loop at 0x64A85BC) via command 15, while all SPIs 32..63
         * (including SP804 IRQ 36) are explicitly targeted to CPU0.
         * The parked core can never take the timer that would expire
         * the phase-3 sleep.  Patch the park handler entry to "bx lr"
         * so the command becomes a no-op and CPU0 stays online.
         * RAM-only; the official image file is not modified. */
        if (!s->park_patch_done) {
            const char *skip = getenv("PVC03V_SKIP_PARK");

            if (skip && strcmp(skip, "0") != 0) {
                uint16_t insn = 0x4770;  /* bx lr */

                address_space_write(&address_space_memory, 0x864A8580,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 2);
                s->park_patch_done = true;
            }
        }
        /* Bring-up experiment (PVC03V_SKIP_CONSOLE=1, default off):
         * the RTOS console/log path (VA 0x66CE2C2) enqueues a record
         * to software channel 4 and then waits forever on event group
         * 19 for the channel pump to complete the transfer.  The pump
         * is part of the media/service worker ecosystem that is not
         * modelled, so the phase-3 body parks here just before the
         * worker-0x11C start chain.  Rewrite the function entry to
         * "movs r0,#0 ; bx lr" so logging becomes a no-op that
         * reports success; the boot can then reach worker 0x11C and
         * tick-init.  RAM-only; the official image file is not
         * modified. */
        if (!s->console_patch_done) {
            const char *skip = getenv("PVC03V_SKIP_CONSOLE");

            if (skip && strcmp(skip, "0") != 0) {
                uint32_t insn = 0x47702000u;  /* movs r0,#0 ; bx lr */

                address_space_write(&address_space_memory, 0x866CE2C2,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 4);
                s->console_patch_done = true;
            }
        }
        /* Bring-up experiment (PVC03V_SKIP_SVC_WAIT=1, default off):
         * command 0x810c is a local service-domain call whose handler
         * queues the work to the log/trace worker ecosystem.  That
         * worker is READY but never dispatched in this pre-UI world,
         * so the synchronous completion wait at 0x6786fca would park
         * the phase-3 thread forever.  Skip just that wait (the
         * surrounding code is otherwise unchanged), letting the boot
         * continue to the worker-0x11c/tick-init chain.  RAM-only. */
        if (!s->svc_wait_patch_done) {
            const char *skip = getenv("PVC03V_SKIP_SVC_WAIT");

            if (skip && strcmp(skip, "0") != 0) {
                /* movs r0,#0 ; str r0,[sp,#24] -- the skipped wait
                 * normally stores the service result in [sp+24] and
                 * the caller returns that word; leaving it
                 * uninitialised made the caller dereference stack
                 * garbage (DFAR 0x17f81460). */
                uint32_t insn = 0x90062000u;

                address_space_write(&address_space_memory, 0x86786FCA,
                                    MEMTXATTRS_UNSPECIFIED, &insn, 4);
                s->svc_wait_patch_done = true;
            }
        }
    }
    timer_mod(s->res_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
}

/*
 * Bring-up tick source (PVC03V_TICK_SGI14=1, default off).
 *
 * tick-init publishes the per-core tick descriptor at 0x090EDB04:
 * [base] = base, [base + 4] = base and [base + 0x474] = 14, the SGI
 * number used for the per-core tick.  The real generator is the custom
 * timer engine at 0x80121000/0x80122000, which this machine model does
 * not implement yet, so no SGI 14 is ever sent and the RTOS tick never
 * fires (descriptor + GIC enable are present, but no tick interrupts).
 * Emit the firmware's own per-core tick IPI for as long as the
 * descriptor is live: filter 1 reaches cores 1..3 and filter 2 reaches
 * the borrowed cpu0.  The SGIR write is the same GIC path the
 * firmware's own IPI uses; only the missing hardware's side effect is
 * modelled.
 */
static void pvc03v_tick_sgi14(void *opaque)
{
    PVC03VState *s = opaque;
    uint32_t base = 0, irq = 0, sgir;
    CPUState *saved;

    address_space_read(&address_space_memory, 0x090EDB04,
                       MEMTXATTRS_UNSPECIFIED, &base, 4);
    if (base == 0x090EDB04u) {
        address_space_read(&address_space_memory, 0x090EDB04 + 0x474,
                           MEMTXATTRS_UNSPECIFIED, &irq, 4);
        if (irq == 14u) {
            saved = current_cpu;
            current_cpu = first_cpu;
            sgir = 0x0100000Eu; /* filter 1: SGI 14 to cores 1..3 */
            address_space_write(&address_space_memory,
                                PVC03V_GIC_DIST + 0xf00,
                                MEMTXATTRS_UNSPECIFIED, &sgir, 4);
            sgir = 0x0200000Eu; /* filter 2: SGI 14 to cpu0 */
            address_space_write(&address_space_memory,
                                PVC03V_GIC_DIST + 0xf00,
                                MEMTXATTRS_UNSPECIFIED, &sgir, 4);
            current_cpu = saved;
        }
    }
    timer_mod(s->tick_sgi_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1);
}

static void pvc03v_gfx_update(void *opaque)
{
    pvc03v_osd_refresh(opaque);
}

static const GraphicHwOps pvc03v_gfx_ops = {
    .gfx_update = pvc03v_gfx_update,
};

/*
 * Bring-up shim (PVC03V_LCD_VD_SHIM, default enabled, =0 to disable).
 *
 * The UI pipeline parks because the LCD power-sequence state machine is
 * advanced by the display controller's VD (vertical drive) interrupt
 * layer, which this machine model does not implement.  Static and
 * runtime analysis (see notes/QEMU.md) shows the layer is wired at
 * runtime: no code literal or RAM word anywhere references the layer's
 * entry points (VD handler 0x0648FDD8, VD advance callback 0x0648FE52),
 * so on this model nothing ever invokes them.  The layer's whole
 * guest-visible effect is a three-step state walk:
 *
 *   start   (0x06481598): [0x08AB4860+0x2C] 1 -> 2   (requires the
 *                         armed state machine; a struct-field copy at
 *                         0x06486948 and a mode query at 0x06480B9E
 *                         are RAM-only and skipped here)
 *   advance (0x064815C8): [0x08AB4860+0x2C] 2 -> 3 and event 8
 *                         (the registered event handler 0x0647DCF6
 *                         answers id 8 by storing 1 at
 *                         [0x08A9C7E8+0x10])
 *   advance again:        [0x08AB4860+0x2C] 3 -> 4 and event 9
 *                         (the handler stores 2 -- the value the LCD
 *                         sequence thread 0x0647DD0C polls for), then
 *                         clears the one-shot handler slot
 *                         [0x08AB4860+0x30], copies the mode record
 *                         ([+0x0C] -> [+0x10]) and bumps the frame
 *                         counter at 0x09119710.
 *
 * Everything downstream runs as genuine guest code: the LCD sequence
 * thread (uiTSK island timer case) wakes from its step-6 poll, walks
 * the remaining panel steps, and the AVIO engine completes
 * AVIO_ChangeVFmt.  This timer reproduces the three state writes in the
 * handler's own order and pacing, plus the one group flag the real
 * advance layer raises at its last step (see the flag poke below).
 */
static void pvc03v_lcd_vd_shim(void *opaque)
{
    PVC03VState *s = opaque;
    uint32_t vec = 0, handler = 0, state = 0, seq = 0, word = 0, cur = 0;

    /* Gate on the RTOS vector install exactly like the sched tickle. */
    address_space_read(&address_space_memory, 0x448,
                        MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec == 0x06280000u) {
        address_space_read(&address_space_memory, 0x08AB4860 + 0x30,
                           MEMTXATTRS_UNSPECIFIED, &handler, 4);
        address_space_read(&address_space_memory, 0x08AB4860 + 0x2c,
                           MEMTXATTRS_UNSPECIFIED, &state, 4);
        address_space_read(&address_space_memory, 0x08A9C7E8 + 0x10,
                           MEMTXATTRS_UNSPECIFIED, &seq, 4);

        /*
         * Bring-up: raise the display-transition completion flag.
         *
         * The real advance routine (0x064815C8) raises mask 0x80 in
         * event group A when it moves the display state from 3 to 4.
         * The AVIO parameter-apply path (0x064813DA) waits for that flag
         * with mode-1 semantics on the same group; since this shim feeds
         * the state walk directly, the flag would otherwise never be
         * raised and that thread would block.
         *
         * Group A is selected by the handle stored at 0x06F49724.  The
         * RTOS maps a handle to its object through the static table at
         * 0x08E18D80 (object = table[handle - 1], flag word at +8).
         * Validate the handle, the object pointer and its alignment
         * before touching memory.  Re-arming the bit every tick is
         * harmless: the poll loop only waits on 0x0001000F, and a
         * successful mode-1 wait consumes the bit through the guest's
         * own wait/clear sequence.
         */
        {
            uint32_t handle = 0, obj = 0, flags = 0;

            address_space_read(&address_space_memory, 0x06F49724,
                               MEMTXATTRS_UNSPECIFIED, &handle, 4);
            if (handle >= 1u && handle <= 0x7FFEu) {
                address_space_read(&address_space_memory,
                                   0x08E18D80u + 4u * handle - 4u,
                                   MEMTXATTRS_UNSPECIFIED, &obj, 4);
                if (obj >= 0x08000000u && obj < 0x09000000u &&
                    (obj & 3u) == 0) {
                    address_space_read(&address_space_memory, obj + 8u,
                                       MEMTXATTRS_UNSPECIFIED, &flags, 4);
                    if ((flags & 0x80u) == 0) {
                        flags |= 0x80u;
                        address_space_write(&address_space_memory, obj + 8u,
                                            MEMTXATTRS_UNSPECIFIED,
                                            &flags, 4);
                    }
                }
            }
        }

        if (state >= 4u) {
            /* Completed (by us or by the guest): idle until the guest
             * re-arms the state machine at 1. */
            s->lcd_vd_phase = 0;
        } else if (handler != 0x0647DCF7u) {
            /* One-shot handler not armed: nothing to feed. */
            s->lcd_vd_phase = 0;
        } else if (s->lcd_vd_phase == 0) {
            if (state == 1u && seq == 0u) {
                /* VD start: state machine 1 -> 2. */
                word = 2;
                address_space_write(&address_space_memory,
                                   0x08AB4860 + 0x2c,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                s->lcd_vd_phase = 1;
            }
        } else if (s->lcd_vd_phase == 1) {
            if (state == 2u) {
                /* First advance: 2 -> 3 plus event 8. */
                word = 3;
                address_space_write(&address_space_memory,
                                   0x08AB4860 + 0x2c,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                word = 1;
                address_space_write(&address_space_memory,
                                   0x08A9C7E8 + 0x10,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                s->lcd_vd_phase = 2;
            }
        } else if (s->lcd_vd_phase == 2) {
            if (state == 3u) {
                /* Second advance: 3 -> 4 plus event 9, one-shot clear,
                 * mode-record copy and frame counter bump. */
                word = 4;
                address_space_write(&address_space_memory,
                                   0x08AB4860 + 0x2c,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                word = 2;
                address_space_write(&address_space_memory,
                                   0x08A9C7E8 + 0x10,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                word = 0;
                address_space_write(&address_space_memory,
                                   0x08AB4860 + 0x30,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                address_space_read(&address_space_memory,
                                   0x08AB4860 + 0x0c,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                address_space_read(&address_space_memory,
                                   0x08AB4860 + 0x10,
                                   MEMTXATTRS_UNSPECIFIED, &cur, 4);
                if (word != cur) {
                    address_space_write(&address_space_memory,
                                       0x08AB4860 + 0x10,
                                       MEMTXATTRS_UNSPECIFIED, &word, 4);
                }
                address_space_read(&address_space_memory, 0x09119710,
                                   MEMTXATTRS_UNSPECIFIED, &word, 4);
                word++;
                address_space_write(&address_space_memory, 0x09119710,
                                    MEMTXATTRS_UNSPECIFIED, &word, 4);
                s->lcd_vd_phase = 0;
            }
        }
    }
    timer_mod(s->lcd_vd_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 20);
}

/*
 * Bring-up experiment (PVC03V_OSD_SELFTEST=1, default off):
 * run the official factory OSD self-test through the guest CPU.
 *
 * Resource file L=4 (physical blocks 220/221, loaded at 0x0633E700)
 * contains the factory display test at flat 0x06372000.  Guest code at
 * that address fills the two OSD planes 0x8DC00000 / 0x8DF00000 with the
 * official display-test pattern and raises the D1/D2/D3 handshake word
 * at 0x8F7F1000.  In the normal boot nothing calls it (it belongs to the
 * factory/service command path), so the planes stay untouched.
 *
 * This shim redirects the first loop iteration of the AVIO poll thread
 * (0x06483060, reached once per boot) through a small trampoline that
 * calls the test and then replays the two displaced instructions.  The
 * trampoline lives in a 0xff-filled gap inside the loaded L=4 image
 * (0x06350400).  As soon as the test raises its D1 handshake, the
 * original instructions are restored, so the redirection happens once.
 * Guest code and data are otherwise unchanged; this follows the same
 * clearly-marked RAM-patch approach as the SKIP_* bring-up experiments.
 */
static void pvc03v_osd_selftest(void *opaque)
{
    PVC03VState *s = opaque;
    uint32_t vec = 0, code = 0, magic = 0;

    address_space_read(&address_space_memory, 0x448,
                       MEMTXATTRS_UNSPECIFIED, &vec, 4);
    if (vec != 0x06280000u) {
        goto rearm;
    }

    if (s->osd_selftest_phase == 0) {
        /* Wait until the resource module that holds the test is loaded. */
        address_space_read(&address_space_memory, 0x86372000,
                           MEMTXATTRS_UNSPECIFIED, &code, 4);
        if (code != 0x4826b5ffu) {
            goto rearm;
        }
        {
            static const uint8_t tramp[12] = {
                0x21, 0xf0, 0xfe, 0xfd,     /* bl 0x06372000   */
                0x20, 0x68,                 /* ldr r0,[r4]     */
                0x01, 0x22,                 /* movs r2,#1      */
                0x32, 0xf1, 0x39, 0xbe,     /* b.w 0x0648307e  */
            };
            static const uint8_t patch[4] = {
                0xcd, 0xf6, 0xc1, 0xf9,     /* bl 0x06350400   */
            };

            address_space_write(&address_space_memory, 0x86350400,
                                MEMTXATTRS_UNSPECIFIED, tramp, sizeof(tramp));
            address_space_write(&address_space_memory, 0x8648307a,
                                MEMTXATTRS_UNSPECIFIED, patch, sizeof(patch));
        }
        s->osd_selftest_phase = 1;
    } else if (s->osd_selftest_phase == 1) {
        address_space_read(&address_space_memory, 0x8F7F1000,
                           MEMTXATTRS_UNSPECIFIED, &magic, 4);
        if (magic == 0xd1d1d1d1u || magic == 0xd2d2d2d2u ||
            magic == 0xd3d3d3d3u) {
            static const uint8_t orig[4] = {
                0x20, 0x68, 0x01, 0x22,     /* ldr r0,[r4]; movs r2,#1 */
            };

            address_space_write(&address_space_memory, 0x8648307a,
                                MEMTXATTRS_UNSPECIFIED, orig, sizeof(orig));
            s->osd_selftest_phase = 2;
            return;
        }
    } else {
        return;
    }

rearm:
    timer_mod(s->osd_selftest_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 50);
}

static void pvc03v_reset(void *opaque)
{
    PVC03VState *s = opaque;
    int i;

    s->key_state = 0;
    s->key_latch = 0;
    s->key_irq_enable = 0;
    pvc03v_key_update_irq(s);

    if (s->demo_mode) {
        for (i = 0; i < s->num_cpus; i++) {
            ARMCPU *cpu = &s->cpus[i];
            CPUClass *cc = CPU_GET_CLASS(cpu);

            cpu->env.cp15.cpacr_el1 = 0x00F00000;
            cpu->env.vfp.xregs[ARM_VFP_FPEXC] = 0x40000000;
            cc->set_pc(CPU(cpu), PVC03V_DEMO_BASE);
        }
        return;
    }

    /* All four cores enter the boot image at its link address.  loader3
     * dispatches cores from there; loader1 does the same via MPIDR. */
    if (s->kernel_loaded) {
        static const uint32_t nand_probe_ok = 0x47702000; /* movs r0,#0; bx lr */
        /*
         * Direct loader3 boot shortcut: loader1/loader2 normally leave the
         * per-core "present" bits and the delay-engine table in low RAM.
         * Seed both so loader3 can run without the full NAND chain.  The
         * full chain (PVC03V_BOOT=loader1) leaves low RAM untouched.
         */
        uint8_t *low = memory_region_get_ram_ptr(&s->low_ram);
        uint8_t *sram = memory_region_get_ram_ptr(&s->sram);

        memset(s->nand_regs, 0, sizeof(s->nand_regs));
        memset(s->nand_dma_ipc_regs, 0, sizeof(s->nand_dma_ipc_regs));
        s->pwr_gpio_reg = 0;
        s->nand_regs[0x1c] = 0xff;
        s->nand_regs[0x1d] = 0xff;
        /* Bring-up shim: the official RTOS NAND driver probes the chip by
         * issuing the 0x8006 "read ID" trigger and reading the ID halfword
         * at +0x08.  The real camera's chip ID is not otherwise modeled;
         * fabricate a Toshiba 0x98:0xD3 pair (the driver accepts makers
         * {0xad,0x01,0x2c,0x98,0xec,0xef} and this device family) so the
         * probe succeeds.  Override with PVC03V_NAND_ID=0xXXXX. */
        s->nand_id = 0xd398;
        {
            const char *idenv = getenv("PVC03V_NAND_ID");

            if (idenv && idenv[0]) {
                s->nand_id = (uint32_t)strtoul(idenv, NULL, 0) & 0xffff;
            }
        }
        s->nand_addr = 0;
        s->nand_page = 0;
        s->nand_block = 0;
        s->nand_pos = 0;
        pvc03v_nand_fifo_clear(s);
        s->nand_fifo_head = 0;
        s->nand_fifo_tail = 0;
        s->nand_fifo_count = 0;
        s->nand_blk_off = 0;
        s->nand_blk_pos = 0;
        s->nand_blk_active = false;
        s->nand_meta_active = false;
        s->nand_meta_pos = 0;
        s->bootwin_code = 0;
        s->ddr_handshake = 0;
        memset(s->ddr_phy_regs, 0, sizeof(s->ddr_phy_regs));
        memory_region_set_enabled(&s->sram_window, false);
        memory_region_set_enabled(&s->low_ram, true);

        if (!s->boot_loader1) {
        *(uint32_t *)(low + 0x6FF8) = (uint32_t)(PVC03V_TICK_BASE - 4);
        *(uint32_t *)(low + 0x6FFC) = (uint32_t)(PVC03V_TICK_BASE - 4);
        *(uint32_t *)(sram + 0x29CF0) = 0x08080808;
        /* Pre-publish the secondary-core entry so they do not race ahead of
         * core0's mailbox writes, fall into WFI, and sleep forever. */
        *(uint32_t *)(sram + 0x29CE0) = 0x00004770;  /* Thumb bx lr shim */
        *(uint32_t *)(sram + 0x29CE4) = 0x00000330;
        *(uint32_t *)(sram + 0x29CE8) = 0x00000330;
        *(uint32_t *)(sram + 0x29CEC) = 0x00000330;

        /* loader3's serial-channel pointer table (normally staged by the
         * earlier boot stages from image3). */
        for (i = 0; i < PVC03V_FWUART_COUNT; i++) {
            *(uint32_t *)(low + 0x97F8 + i * 4) =
                (uint32_t)(PVC03V_FWUART_BASE + i * PVC03V_FWUART_STRIDE);
        }

        /* Bring-up shim: loader3 probes the NAND part before dispatching the
         * RTOS, and our NAND controller is not modeled yet.  Return "probe
         * succeeded" so the rest of the boot chain can be exercised.  Set
         * PVC03V_NAND_BYPASS=0 to disable once the NAND model lands. */
        if (!getenv("PVC03V_NAND_BYPASS") ||
            strcmp(getenv("PVC03V_NAND_BYPASS"), "0") != 0) {
            address_space_write(&address_space_memory, 0x80005DC8,
                                MEMTXATTRS_UNSPECIFIED,
                                &nand_probe_ok, sizeof(nand_probe_ok));
        }

        /* The RTOS uses the SP804 second timer as a free-running 32-bit
         * timebase (board table [0x06FF2A50][1] = 0x7F020020).  The full
         * boot chain primes it; when booting program directly, start both
         * counters of every SP804 block in free-running mode. */
        for (i = 0; i < PVC03V_SP804_COUNT; i++) {
            uint64_t base = PVC03V_SP804_BASE + i * PVC03V_SP804_STRIDE;
            uint32_t ctrl = 0x82; /* ENABLE | 32BIT, free-running */

            address_space_write(&address_space_memory, base + 0x0C,
                                MEMTXATTRS_UNSPECIFIED, &ctrl, sizeof(ctrl));
            address_space_write(&address_space_memory, base + 0x2C,
                                MEMTXATTRS_UNSPECIFIED, &ctrl, sizeof(ctrl));
        }
        }

        for (i = 0; i < s->num_cpus; i++) {
            ARMCPU *cpu = &s->cpus[i];
            CPUClass *cc = CPU_GET_CLASS(cpu);

            /* The normal boot chain enables CP10/CP11 and FPEXC before the
             * RTOS starts; when booting program directly, do it for it. */
            cpu->env.cp15.cpacr_el1 = 0x00F00000;
            cpu->env.vfp.xregs[ARM_VFP_FPEXC] = 0x40000000;

            cc->set_pc(CPU(cpu), s->boot_loader1 ? 0 : PVC03V_RAM_BASE);
        }
    }
}

static void pvc03v_unimp(MachineState *machine, const char *name,
                         hwaddr base, hwaddr size)
{
    DeviceState *dev = qdev_new(TYPE_UNIMPLEMENTED_DEVICE);
    SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

    qdev_prop_set_string(dev, "name", name);
    qdev_prop_set_uint64(dev, "size", size);
    sysbus_realize_and_unref(sbd, &error_fatal);
    sysbus_mmio_map(sbd, 0, base);
}

static void pvc03v_init(MachineState *machine)
{
    PVC03VState *s = PVC03V_MACHINE(machine);
    MemoryRegion *sysmem = get_system_memory();
    int i;

    if (machine->ram_size != PVC03V_RAM_SIZE) {
        error_report("pvc03v: RAM size must be %" PRIu64 " MiB",
                     PVC03V_RAM_SIZE / MiB);
        exit(1);
    }

    if (machine->smp.cpus < 1 || machine->smp.cpus > PVC03V_NUM_CPUS) {
        error_report("pvc03v: unsupported CPU count %d", machine->smp.cpus);
        exit(1);
    }
    s->num_cpus = machine->smp.cpus;
    s->boot_loader1 = getenv("PVC03V_BOOT") &&
                      !strcmp(getenv("PVC03V_BOOT"), "loader1");
    s->demo_mode = getenv("PVC03V_DEMO") &&
                   strcmp(getenv("PVC03V_DEMO"), "0");

    /* ---- CPU complex ------------------------------------------------ */
    for (i = 0; i < s->num_cpus; i++) {
        object_initialize_child(OBJECT(machine), "cpu[*]", &s->cpus[i],
                                ARM_CPU_TYPE_NAME("cortex-a7"));
        qdev_realize(DEVICE(&s->cpus[i]), NULL, &error_fatal);
    }

    /* ---- RAM -------------------------------------------------------- */
    memory_region_add_subregion(sysmem, PVC03V_RAM_BASE, machine->ram);

    /* The SoC exposes the first 256 MiB of DDR through a low alias at
     * 0x00000000 (the firmware's page tables identity-map 0x06000000 and
     * jumps to program at 0x06280004, while the same bytes also live at
     * 0x86280000).  Add the alias first and let low_ram shadow the boot
     * SRAM window at 0x0..0xFFFFF below. */
    memory_region_init_alias(&s->low_alias, NULL, "pvc03v.low_alias",
                             machine->ram, 0, 0x10000000);
    memory_region_add_subregion(sysmem, 0, &s->low_alias);

    memory_region_init_ram(&s->low_ram, NULL, "pvc03v.lowram",
                           PVC03V_LOW_RAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_LOW_RAM_BASE, &s->low_ram);

    memory_region_init_ram(&s->sram, NULL, "pvc03v.sram",
                           PVC03V_SRAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_SRAM_BASE, &s->sram);

    /* Bring-up shim: see pvc03v_sram_helper_ops. */
    if (getenv("PVC03V_SRAM_HELPER_STUB") == NULL ||
        strcmp(getenv("PVC03V_SRAM_HELPER_STUB"), "0") != 0) {
        memory_region_init_io(&s->sram_helper, NULL,
                              &pvc03v_sram_helper_ops, s,
                              "pvc03v.sram_helper", 20);
        memory_region_add_subregion_overlap(sysmem, 0x70028000,
                                            &s->sram_helper, 2);
    }

    /* Boot window alias: loader1 remaps the low VA window onto
     * SRAM+0x28000 so it can execute the loader2 header.  It is disabled
     * until the firmware writes 0x102 to 0x7c148000. */
    memory_region_init_alias(&s->sram_window, NULL, "pvc03v.sram_window",
                             &s->sram, 0x28000, 0x18000);
    memory_region_add_subregion_overlap(sysmem, 0, &s->sram_window, 1);
    memory_region_set_enabled(&s->sram_window, false);

    /* NAND backing store (physical page layout, 2112 bytes/page). */
    memory_region_init_ram(&s->nand_flash, NULL, "pvc03v.nand_flash",
                           PVC03V_NAND_FLASH_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_NAND_FLASH_BASE,
                                &s->nand_flash);
    if (getenv("PVC03V_FLASH")) {
        ssize_t n = load_image_targphys(getenv("PVC03V_FLASH"),
                                        PVC03V_NAND_FLASH_BASE,
                                        PVC03V_NAND_FLASH_SIZE);
        if (n < 0) {
            error_report("pvc03v: could not load NAND image '%s'",
                         getenv("PVC03V_FLASH"));
            exit(1);
        }
        s->nand_flash_len = n;
    } else {
        /* No image file: trust the whole backing window (e.g. filled
         * through other loader devices). */
        s->nand_flash_len = PVC03V_NAND_FLASH_SIZE;
    }

    /* Media/DSP microcode window (see PVC03V_MEDIA_RAM_BASE).  The
     * stage-job builder copies two blobs from program data into
     * 0x7B000000..0x7B030000; this RAM sits immediately below the
     * loader2 DDR alias at 0x7B100000. */
    memory_region_init_ram(&s->media_ram, NULL, "pvc03v.media_ram",
                           PVC03V_MEDIA_RAM_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_MEDIA_RAM_BASE,
                                &s->media_ram);
    if (!getenv("PVC03V_DSP_HS_STUB") ||
        strcmp(getenv("PVC03V_DSP_HS_STUB"), "0") != 0) {
        memory_region_init_io(&s->media_dsp_hs, NULL,
                              &pvc03v_media_dsp_hs_ops, s,
                              "pvc03v.media_dsp_hs", 0x20);
        memory_region_add_subregion_overlap(sysmem, 0x7B004000ULL,
                                            &s->media_dsp_hs, 1);
        memory_region_init_io(&s->media_dsp1_hs, NULL,
                              &pvc03v_media_dsp1_hs_ops, s,
                              "pvc03v.media_dsp1_hs", 0x10);
        memory_region_add_subregion_overlap(sysmem, 0x7B044200ULL,
                                            &s->media_dsp1_hs, 1);
    }

    /* loader2 body executes at 0x7b100000, which is DDR+0x0b000000. */
    memory_region_init_alias(&s->dram_low, NULL, "pvc03v.dram_low",
                             machine->ram, PVC03V_DRAM_LOW_OFFSET,
                             PVC03V_DRAM_LOW_SIZE);
    memory_region_add_subregion(sysmem, PVC03V_DRAM_LOW_BASE, &s->dram_low);

    memory_region_init_io(&s->sysctl_ddr, NULL, &pvc03v_ddr_ops, s,
                          "pvc03v.ddr_handshake", 4);
    memory_region_add_subregion_overlap(sysmem, PVC03V_DDR_HANDSHAKE,
                                        &s->sysctl_ddr, 1);

    memory_region_init_io(&s->bootwin, NULL, &pvc03v_bootwin_ops, s,
                          "pvc03v.bootwin", 4);
    memory_region_add_subregion_overlap(sysmem, PVC03V_BOOTWIN_BASE,
                                        &s->bootwin, 1);

    memory_region_init_io(&s->ddr_phy, NULL, &pvc03v_ddr_phy_ops, s,
                          "pvc03v.ddr_phy", PVC03V_DDR_PHY_SIZE);
    memory_region_add_subregion_overlap(sysmem, PVC03V_DDR_PHY_BASE,
                                        &s->ddr_phy, 1);

    memory_region_init_ram(&s->sysctl, NULL, "pvc03v.sysctl",
                           PVC03V_SYSCTL_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_SYSCTL_BASE, &s->sysctl);

    /* Bring-up: stage-completion bits (see pvc03v_stage_status_read). */
    if (getenv("PVC03V_STAGE_STATUS_STUB") == NULL ||
        strcmp(getenv("PVC03V_STAGE_STATUS_STUB"), "0") != 0) {
        memory_region_init_io(&s->stage_status, NULL,
                              &pvc03v_stage_status_ops, s,
                              "pvc03v.stage_status", 0x140);
        memory_region_add_subregion_overlap(sysmem, PVC03V_STAGE_STATUS_ADDR,
                                            &s->stage_status, 2);
    }

    /* Bring-up: channel abort shim (see pvc03v_chan_ctl_write). */
    if (getenv("PVC03V_CHAN_STUB") == NULL ||
        strcmp(getenv("PVC03V_CHAN_STUB"), "0") != 0) {
        int ch;

        for (ch = 0; ch < PVC03V_CHAN_COUNT; ch++) {
            s->chan_ctl_ctx[ch].s = s;
            s->chan_ctl_ctx[ch].ch = ch;
            memory_region_init_io(&s->chan_ctl[ch], NULL,
                                  &pvc03v_chan_ctl_ops,
                                  &s->chan_ctl_ctx[ch],
                                  "pvc03v.chan_ctl", 0x10);
            memory_region_add_subregion_overlap(sysmem,
                PVC03V_UART_BASE + ch * PVC03V_UART_STRIDE + 0x30,
                &s->chan_ctl[ch], 2);
        }
    }

    memory_region_init_ram(&s->periph, NULL, "pvc03v.periph",
                           PVC03V_PERIPH_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_PERIPH_BASE, &s->periph);

    memory_region_init_io(&s->nand_dma_ipc, NULL, &pvc03v_nand_dma_ipc_ops, s,
                          "pvc03v.nand_dma_ipc", 0x10);
    memory_region_add_subregion_overlap(sysmem, 0x7F000D00ULL,
                                        &s->nand_dma_ipc, 1);

    memory_region_init_io(&s->pwr_gpio, NULL, &pvc03v_pwr_gpio_ops, s,
                          "pvc03v.pwr_gpio", 4);
    memory_region_add_subregion_overlap(sysmem, 0x7F081000ULL,
                                        &s->pwr_gpio, 1);

    memory_region_init_io(&s->tick, NULL, &pvc03v_tick_ops, s,
                          "pvc03v.tick", 0x1000);
    memory_region_add_subregion(sysmem, PVC03V_TICK_BASE, &s->tick);

    memory_region_init_io(&s->fwuart, NULL, &pvc03v_fwuart_ops, s,
                          "pvc03v.fwuart",
                          PVC03V_FWUART_COUNT * PVC03V_FWUART_STRIDE);
    memory_region_add_subregion(sysmem, PVC03V_FWUART_BASE, &s->fwuart);

    /* ---- GIC -------------------------------------------------------- */
    s->gic = qdev_new(TYPE_ARM_GIC);
    qdev_prop_set_uint32(s->gic, "num-cpu", s->num_cpus);
    qdev_prop_set_uint32(s->gic, "num-irq", PVC03V_GIC_NUM_IRQ);
    qdev_prop_set_uint32(s->gic, "revision", 2);
    qdev_prop_set_bit(s->gic, "has-security-extensions", false);
    qdev_prop_set_bit(s->gic, "has-virtualization-extensions", true);
    sysbus_realize_and_unref(SYS_BUS_DEVICE(s->gic), &error_fatal);
    sysbus_mmio_map(SYS_BUS_DEVICE(s->gic), 0, PVC03V_GIC_DIST);

    /*
     * Per-core GICC windows.  Window 0 is the real banked region (its
     * accesses come from core 0).  Windows 1..3 are proxies that borrow
     * the matching vCPU identity so cross-core writes (the firmware uses
     * fixed bases, e.g. 0x7001A000 for core 3) always reach that core's
     * bank instead of the caller's.
     */
    {
        MemoryRegion *cpuif = sysbus_mmio_get_region(SYS_BUS_DEVICE(s->gic), 1);
        hwaddr cpuif_size = memory_region_size(cpuif);

        memory_region_init_alias(&s->gic_cpu_win[0], NULL, "gic_cpu_alias0",
                                 cpuif, 0, cpuif_size);
        memory_region_add_subregion(sysmem, PVC03V_GIC_CPUIF,
                                    &s->gic_cpu_win[0]);

        for (i = 1; i < s->num_cpus; i++) {
            s->gic_cpu_win_ctx[i].s = s;
            s->gic_cpu_win_ctx[i].cpu = i;
            memory_region_init_io(&s->gic_cpu_win[i], NULL,
                                  &pvc03v_gic_cpu_win_ops,
                                  &s->gic_cpu_win_ctx[i],
                                  "gic_cpu_window", cpuif_size);
            memory_region_add_subregion(sysmem,
                    PVC03V_GIC_CPUIF + i * PVC03V_GIC_CPU_STRIDE,
                    &s->gic_cpu_win[i]);
        }
    }

    /*
     * The firmware addresses the distributor's SGI registers per core:
     * SGIR at 0x70001F00 + MPIDR*0x8000 and SPENDSGIR at
     * 0x70001F10 + MPIDR*0x8000 (see program.bin 0x68e7f0c and the
     * low-RAM secondary-core idle loop at 0x2d8).  This SoC therefore
     * aliases the whole 4 KiB distributor block once per core, in the
     * same 0x8000 stride as the CPU interfaces.  Without the aliases,
     * IPIs and SGI acknowledgements issued by cores 1..3 land in SRAM
     * and the cross-core scheduler never sees them.
     */
    {
        MemoryRegion *dist = sysbus_mmio_get_region(SYS_BUS_DEVICE(s->gic), 0);
        static MemoryRegion dist_alias[PVC03V_NUM_CPUS];

        for (i = 1; i < s->num_cpus; i++) {
            memory_region_init_alias(&dist_alias[i], NULL, "gic_dist_alias",
                                     dist, 0, memory_region_size(dist));
            memory_region_add_subregion(sysmem,
                    PVC03V_GIC_DIST + i * PVC03V_GIC_CPU_STRIDE,
                    &dist_alias[i]);
        }
    }

    for (i = 0; i < s->num_cpus; i++) {
        int ppibase = (PVC03V_GIC_NUM_IRQ - 32) + i * 32 + 16;

        sysbus_connect_irq(SYS_BUS_DEVICE(s->gic), i,
                           qdev_get_gpio_in(DEVICE(&s->cpus[i]), ARM_CPU_IRQ));
        sysbus_connect_irq(SYS_BUS_DEVICE(s->gic), i + s->num_cpus,
                           qdev_get_gpio_in(DEVICE(&s->cpus[i]), ARM_CPU_FIQ));
        sysbus_connect_irq(SYS_BUS_DEVICE(s->gic), i + 2 * s->num_cpus,
                           qdev_get_gpio_in(DEVICE(&s->cpus[i]), ARM_CPU_VIRQ));
        sysbus_connect_irq(SYS_BUS_DEVICE(s->gic), i + 3 * s->num_cpus,
                           qdev_get_gpio_in(DEVICE(&s->cpus[i]), ARM_CPU_VFIQ));

        /* CPU generic timer PPIs: physical 30, virtual 27, hyp 26, sec 29. */
        qdev_connect_gpio_out(DEVICE(&s->cpus[i]), GTIMER_PHYS,
                              qdev_get_gpio_in(s->gic, ppibase + 14));
        qdev_connect_gpio_out(DEVICE(&s->cpus[i]), GTIMER_VIRT,
                              qdev_get_gpio_in(s->gic, ppibase + 11));
        qdev_connect_gpio_out(DEVICE(&s->cpus[i]), GTIMER_HYP,
                              qdev_get_gpio_in(s->gic, ppibase + 10));
        qdev_connect_gpio_out(DEVICE(&s->cpus[i]), GTIMER_SEC,
                              qdev_get_gpio_in(s->gic, ppibase + 13));
    }

    /* ---- OSD scanout ------------------------------------------------ */
    s->osd_ptr = memory_region_get_ram_ptr(machine->ram) +
                 PVC03V_OSD_RAM_OFFSET;
    /*
     * Bring-up diagnostic (PVC03V_OSD_SENTINEL=1, default off): pre-fill
     * the OSD plane with a sentinel so a run can tell "guest never
     * touched the plane" (pattern intact) from "guest cleared/drew it"
     * (pattern changed).  Purely a host-side observation aid; the guest
     * sees the same RAM it would otherwise see.
     */
    if (getenv("PVC03V_OSD_SENTINEL") != NULL &&
        strcmp(getenv("PVC03V_OSD_SENTINEL"), "0") != 0) {
        memset(s->osd_ptr, 0xa5, (size_t)PVC03V_OSD_STRIDE * 720);
        memset(s->osd_ptr + 0x300000, 0x5a, (size_t)PVC03V_OSD_STRIDE * 720);
    }
    s->osd_con = graphic_console_init(NULL, 0, &pvc03v_gfx_ops, s);
    {
        DisplaySurface *surface =
            qemu_create_displaysurface(PVC03V_OSD_WIDTH, 720);
        dpy_gfx_replace_surface(s->osd_con, surface);
    }
    s->osd_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                pvc03v_osd_timer, s);
    timer_mod(s->osd_timer,
              qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 100);

    /* Bring-up shim (see pvc03v_sched_tickle): periodic SGI-0 heartbeat.
     * The first arm is deliberately LATE: during boot and the RTOS's
     * per-core bring-up a spurious SGI is poison (cores vector before
     * their stacks/GICC/scheduler cells are ready, and a pended SGI
     * fires the moment a GICC enables).  By +30 s of virtual time the
     * four-core scheduler is fully live and the firmware itself is
     * issuing SGI-0 reschedule IPIs, so a duplicate is always handled
     * benignly by the IRQ exit path. */
    if (getenv("PVC03V_RTOS_TICKLE") == NULL ||
        strcmp(getenv("PVC03V_RTOS_TICKLE"), "0") != 0) {
        s->sched_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                      pvc03v_sched_tickle, s);
        timer_mod(s->sched_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) +
                  ((getenv("PVC03V_TICKLE_11C") != NULL &&
                    strcmp(getenv("PVC03V_TICKLE_11C"), "0") != 0)
                   ? 1000 : 30000));
    }

    /* Bring-up: resource-service completion (see pvc03v_res_service_stub). */
    if (getenv("PVC03V_RES_SVC_STUB") == NULL ||
        strcmp(getenv("PVC03V_RES_SVC_STUB"), "0") != 0) {
        s->res_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                    pvc03v_res_service_stub, s);
        timer_mod(s->res_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1000);
    }

    /* Bring-up: LCD VD event-state shim (see pvc03v_lcd_vd_shim).
     * Default enabled; PVC03V_LCD_VD_SHIM=0 disables it. */
    if (getenv("PVC03V_LCD_VD_SHIM") == NULL ||
        strcmp(getenv("PVC03V_LCD_VD_SHIM"), "0") != 0) {
        s->lcd_vd_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                       pvc03v_lcd_vd_shim, s);
        timer_mod(s->lcd_vd_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 2000);
    }

    /* Bring-up experiment: official factory OSD self-test
     * (see pvc03v_osd_selftest).  Default off. */
    if (getenv("PVC03V_OSD_SELFTEST") != NULL &&
        strcmp(getenv("PVC03V_OSD_SELFTEST"), "0") != 0) {
        s->osd_selftest_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                             pvc03v_osd_selftest, s);
        timer_mod(s->osd_selftest_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 2000);
    }

    /* Bring-up: periodic SGI-14 tick source (see pvc03v_tick_sgi14). */
    if (getenv("PVC03V_TICK_SGI14") != NULL &&
        strcmp(getenv("PVC03V_TICK_SGI14"), "0") != 0) {
        s->tick_sgi_timer = timer_new_ms(QEMU_CLOCK_VIRTUAL,
                                         pvc03v_tick_sgi14, s);
        timer_mod(s->tick_sgi_timer,
                  qemu_clock_get_ms(QEMU_CLOCK_VIRTUAL) + 1000);
    }

    /* ---- virtual key controller ------------------------------------- */
    memory_region_init_io(&s->key, NULL, &pvc03v_key_ops, s,
                          "pvc03v.key", 0x1000);
    memory_region_add_subregion_overlap(sysmem, PVC03V_KEY_BASE,
                                        &s->key, 1);
    s->key_irq = qdev_get_gpio_in(s->gic, PVC03V_IRQ_KEY);
    s->key_handler = qemu_input_handler_register(NULL,
                                                 &pvc03v_key_handler);
    qemu_input_handler_activate(s->key_handler);

    /* ---- SP804 timers (DTB: 13 blocks at 0x7f020000) ---------------- */
    for (i = 0; i < PVC03V_SP804_COUNT; i++) {
        DeviceState *dev = qdev_new(TYPE_SP804);
        SysBusDevice *sbd = SYS_BUS_DEVICE(dev);

        qdev_prop_set_uint32(dev, "freq0", 1000000);
        qdev_prop_set_uint32(dev, "freq1", 1000000);
        sysbus_realize_and_unref(sbd, &error_fatal);
        sysbus_mmio_map(sbd, 0, PVC03V_SP804_BASE + i * PVC03V_SP804_STRIDE);
        /* Each of the 13 blocks has its own SPI starting at INTID 36,
         * and the RTOS enables INTID 36 (timer 0) as its system tick.
         * The GIC's external input line N maps to INTID N + 32, so the
         * connection must subtract GIC_INTERNAL; wiring the INTID
         * directly lands the timer on INTID 68, which the guest never
         * enables (observed as gic_set_irq irq 68 with no delivery).
         * The SoC routes the PrimeCell level output through a pulse
         * shaper (see PVC03VTimerPulse); the RTOS tick ISR does not
         * clear SP804 TimerXIntClr, so a plain level connection yields
         * exactly one interrupt.  PVC03V_TIMER_PULSE=0 restores the
         * direct (unshaped) wiring for comparison. */
        s->sp804_pulse[i].out =
            qdev_get_gpio_in(s->gic, PVC03V_IRQ_SP804 + i - 32);
        s->sp804_pulse[i].lower =
            timer_new_ns(QEMU_CLOCK_VIRTUAL, pvc03v_sp804_pulse_lower,
                         &s->sp804_pulse[i]);
        if (getenv("PVC03V_TIMER_PULSE") == NULL ||
            strcmp(getenv("PVC03V_TIMER_PULSE"), "0") != 0) {
            sysbus_connect_irq(sbd, 0,
                               qemu_allocate_irq(pvc03v_sp804_pulse,
                                                 &s->sp804_pulse[i], 0));
        } else {
            sysbus_connect_irq(sbd, 0, s->sp804_pulse[i].out);
        }
        s->timer[i] = dev;
    }

    /* ---- PL011 UARTs ------------------------------------------------ */
    serial_mm_init(sysmem, PVC03V_UART_BASE + 0 * PVC03V_UART_STRIDE, 2,
                   qdev_get_gpio_in(s->gic, PVC03V_IRQ_UART0),
                   115200, serial_hd(0), DEVICE_NATIVE_ENDIAN);
    serial_mm_init(sysmem, PVC03V_UART_BASE + 1 * PVC03V_UART_STRIDE, 2,
                   qdev_get_gpio_in(s->gic, PVC03V_IRQ_UART1),
                   115200, serial_hd(1), DEVICE_NATIVE_ENDIAN);
    serial_mm_init(sysmem, PVC03V_UART_BASE + 2 * PVC03V_UART_STRIDE, 2,
                   qdev_get_gpio_in(s->gic, PVC03V_IRQ_UART2),
                   115200, serial_hd(2), DEVICE_NATIVE_ENDIAN);
    serial_mm_init(sysmem, PVC03V_UART_BASE + 3 * PVC03V_UART_STRIDE, 2,
                   qdev_get_gpio_in(s->gic, PVC03V_IRQ_UART3),
                   115200, serial_hd(3), DEVICE_NATIVE_ENDIAN);
    serial_mm_init(sysmem, PVC03V_UART_BASE + 4 * PVC03V_UART_STRIDE, 2,
                   qdev_get_gpio_in(s->gic, PVC03V_IRQ_UART4),
                   115200, serial_hd(4), DEVICE_NATIVE_ENDIAN);

    /* ---- NAND controller ------------------------------------------- */
    /* Placeholder until the loader1 NAND protocol is modeled.  The range
     * is kept writable so probe code sees stable values. */
    memory_region_init_io(&s->nand, NULL, &pvc03v_nand_ops, s,
                          "pvc03v.nand", 0x1000);
    memory_region_add_subregion(sysmem, 0x70021000, &s->nand);

    /* ---- Unmodeled platform blocks --------------------------------- */
    pvc03v_unimp(machine, "pvc03v.gpio", 0x7F039000, 0x1000);

    /* ---- System controller at 0x7F038000 ---------------------------- */
    /* Minimal bring-up model: stores writes for read-back, reports the
     * version/config fields Linux pvc_init_early expects (+0x78=0xf,
     * +0x7c=3) and PLL-ready at +0x32c bit 9. */
    memory_region_init_io(&s->syscon, NULL, &pvc03v_syscon_ops, s,
                          "pvc03v.syscon", 0x1000);
    memory_region_add_subregion(sysmem, 0x7F038000, &s->syscon);

    /* ---- Kernel / boot image --------------------------------------- */
    if (machine->kernel_filename) {
        hwaddr entry = s->boot_loader1 ? 0 : PVC03V_RAM_BASE;
        hwaddr limit = s->boot_loader1 ? PVC03V_LOW_RAM_SIZE
                                       : machine->ram_size;
        ssize_t size;

        size = load_image_targphys(machine->kernel_filename, entry, limit);
        if (size < 0) {
            error_report("pvc03v: could not load kernel '%s'",
                         machine->kernel_filename);
            exit(1);
        }
        s->kernel_loaded = true;
    }
    if (s->kernel_loaded || s->demo_mode) {
        qemu_register_reset(pvc03v_reset, s);
        /* set_pc for the initial (pre-reset) boot too */
        pvc03v_reset(s);
    }

    if (machine->ram_size < 512 * MiB) {
        error_report("pvc03v: insufficient RAM");
        exit(1);
    }
}

static void pvc03v_machine_class_init(ObjectClass *oc, void *data)
{
    MachineClass *mc = MACHINE_CLASS(oc);

    mc->desc = "Panasonic LUMIX DC-S5 (pvc03v)";
    mc->init = pvc03v_init;
    mc->default_cpus = PVC03V_NUM_CPUS;
    mc->min_cpus = 1;
    mc->max_cpus = PVC03V_NUM_CPUS;
    mc->default_ram_size = PVC03V_RAM_SIZE;
    mc->default_ram_id = "pvc03v.ram";
    mc->no_parallel = 1;
    mc->no_floppy = 1;
    mc->no_cdrom = 1;
}

static const TypeInfo pvc03v_machine_info = {
    .name = TYPE_PVC03V_MACHINE,
    .parent = TYPE_MACHINE,
    .instance_size = sizeof(PVC03VState),
    .class_init = pvc03v_machine_class_init,
};

static void pvc03v_machine_register_types(void)
{
    type_register_static(&pvc03v_machine_info);
}

type_init(pvc03v_machine_register_types)
