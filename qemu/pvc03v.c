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
#define PVC03V_SRAM_SIZE       (256 * KiB)
#define PVC03V_SYSCTL_BASE     0x7C000000ULL
#define PVC03V_SYSCTL_SIZE     (2 * MiB)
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
 * Bring-up: 64 MiB so the synthetic resource region (physical rows
 * 9344..16255, ~34.3 MB of 2112-byte pages) fits inside the window. */
#define PVC03V_NAND_FLASH_BASE 0x30000000ULL
#define PVC03V_NAND_FLASH_SIZE (64 * MiB)
#define PVC03V_NAND_PAGE_SIZE  2112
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
/* SP804 is private to hw/timer/arm_timer.c (no public header). */
#define TYPE_SP804 "sp804"

/* GIC SPI numbers (INTID = 32 + SPI).  From the official DTB. */
#define PVC03V_IRQ_SP804       24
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
    MemoryRegion sysctl;
    MemoryRegion sysctl_ddr;
    MemoryRegion bootwin;
    MemoryRegion dram_low;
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
    uint8_t *osd_ptr;
    bool kernel_loaded;
    bool boot_loader1;
    bool demo_mode;
} PVC03VState;

#define TYPE_PVC03V_MACHINE "pvc03v-machine"
OBJECT_DECLARE_SIMPLE_TYPE(PVC03VState, PVC03V_MACHINE)

static uint64_t pvc03v_tick_read(void *opaque, hwaddr offset, unsigned size)
{
    /* 1 MHz free-running counter: the loaders compare two samples. */
    return qemu_clock_get_ns(QEMU_CLOCK_VIRTUAL) / 1000;
}

static void pvc03v_tick_write(void *opaque, hwaddr offset,
                              uint64_t value, unsigned size)
{
    /* read-only */
}

static const MemoryRegionOps pvc03v_tick_ops = {
    .read = pvc03v_tick_read,
    .write = pvc03v_tick_write,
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

        /* RTOS media-copy spare window: the copy's DMA path (see the
         * 0x78e handler) positioned the port at the page's 8-byte user
         * spare; serve it without touching the block ring. */
        if (s->nand_spare_left) {
            unsigned i;
            for (i = 0; i < size; i++) {
                uint32_t p = s->nand_spare_off + (8 - s->nand_spare_left);
                uint8_t b = 0xff;
                if (p < s->nand_flash_len) {
                    b = flash[p];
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
         * trigger latches the fabricated chip ID at +0x08. */
        if (cmd == 0x8006) {
            s->nand_regs[0x08] = s->nand_id & 0xff;
            s->nand_regs[0x09] = (s->nand_id >> 8) & 0xff;
        }

        /* 0x78e | variant (0x30 on channel 1) loads the page whose address
         * was written to +0x14/+0x16.  0x700 advances to the next 512-byte
         * block inside the same page. */
        if ((cmd & 0x78e) == 0x78e) {
            /* The boot loader ORs a spare-learned 0x40 "extra" into +0x14
             * (plane/read-mode flag, not part of the page index).  The RTOS
             * driver (0x6403794) writes plain page rows, so only the boot
             * path may drop that bit. */
            uint32_t page = s->boot_loader1 ? (s->nand_addr & ~0x40u)
                                            : s->nand_addr;
            uint32_t prev_page = s->nand_page;
            bool sequential = page == prev_page + 1;
            pvc03v_nand_end_block(s);
            if (!sequential) {
                pvc03v_nand_fifo_clear(s);
            } else if (s->nand_adv_pushed &&
                       s->nand_fifo_count <= s->nand_adv_pushed) {
                /* Real-controller modelling, consumer-typed: the boot
                 * readers push several pages ahead and drain them in
                 * command order (the ring still holds an unconsumed
                 * block-0 entry, so no prune here).  The RTOS media copy
                 * (0x6405xxx) consumes each page's block 0 immediately
                 * and never drains the three 0x700 block-advance hints;
                 * when its next page command arrives the ring holds
                 * ONLY those stale advances -- on real hardware they
                 * expose no data, so drop them (they sit at the tail)
                 * before queueing the new block 0. */
                uint32_t n = s->nand_adv_pushed;
                if (n > s->nand_fifo_count) {
                    n = s->nand_fifo_count;
                }
                while (n--) {
                    s->nand_fifo_tail =
                        (s->nand_fifo_tail + 64 - 1) % 64;
                    s->nand_fifo_count--;
                }
            }
            s->nand_adv_pushed = 0;
            s->nand_page = page;
            s->nand_block = 0;
            /* Real-controller modelling: the RTOS media copy's per-sector
             * path (0x6405b6a, region flag == 1) never reads the 512 data
             * bytes through the port -- it writes the destination into a
             * controller DMA window (fn 0x640c2ea, shadow registers at
             * [0x06F165EC]) and the controller DMAs the data itself; the
             * port is then positioned at the page's 8-byte user spare,
             * which the driver reads at 0x6405b12..26.  When the guest's
             * per-sector destination (state struct +8, fixed guest
             * address 0x88CDEC2C) points into the resource staging
             * window, emulate that DMA directly and arm the spare
             * window.  Gated to 0x07000000..0x08000000 so the boot, the
             * probe and the scan (whose buffers live elsewhere) keep
             * the ring-based port model. */
            {
                uint32_t copy_dest = 0;
                address_space_read(&address_space_memory, 0x88CDEC2C,
                                   MEMTXATTRS_UNSPECIFIED,
                                   &copy_dest, 4);
                if (copy_dest >= 0x07000000u && copy_dest < 0x08000000u &&
                    (copy_dest & 7) == 0) {
                    uint8_t *flash =
                        memory_region_get_ram_ptr(&s->nand_flash);
                    uint8_t data[512];
                    uint32_t src = page * PVC03V_NAND_PAGE_SIZE;

                    memset(data, 0xff, sizeof(data));
                    if (src + 512 <= s->nand_flash_len) {
                        memcpy(data, flash + src, 512);
                    }
                    address_space_write(&address_space_memory,
                                        copy_dest | 0x80000000u,
                                        MEMTXATTRS_UNSPECIFIED,
                                        data, 512);
                    s->nand_spare_off = src + 512;
                    s->nand_spare_left = 8;
                    if (pvc03v_nand_trace_enabled()) {
                        fprintf(stderr,
                                "pvc03v.nand: cpu%d DMA page=%u dest=%#x\n",
                                current_cpu ?
                                    current_cpu->cpu_index : -1,
                                page, copy_dest);
                    }
                    return;
                }
            }
            pvc03v_nand_fifo_push(s, page * PVC03V_NAND_PAGE_SIZE +
                                     pvc03v_nand_block_offset(0));
        } else if (cmd == 0x700) {
            uint32_t off;
            pvc03v_nand_end_block(s);
            if (s->nand_block < 3) {
                s->nand_block++;
            }
            off = s->nand_page * PVC03V_NAND_PAGE_SIZE +
                  pvc03v_nand_block_offset(s->nand_block);
            pvc03v_nand_fifo_push(s, off);
            s->nand_adv_pushed++;
        }
        return;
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

static void pvc03v_gfx_update(void *opaque)
{
    pvc03v_osd_refresh(opaque);
}

static const GraphicHwOps pvc03v_gfx_ops = {
    .gfx_update = pvc03v_gfx_update,
};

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

    memory_region_init_ram(&s->periph, NULL, "pvc03v.periph",
                           PVC03V_PERIPH_SIZE, &error_fatal);
    memory_region_add_subregion(sysmem, PVC03V_PERIPH_BASE, &s->periph);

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
     * The GIC main CPU interface region uses the current CPU to select the
     * banked state, so map it once per core at the architectural offset
     * (0x70002000 + core * 0x8000) through aliases.
     */
    {
        MemoryRegion *cpuif = sysbus_mmio_get_region(SYS_BUS_DEVICE(s->gic), 1);
        static MemoryRegion cpuif_alias[PVC03V_NUM_CPUS];

        for (i = 0; i < s->num_cpus; i++) {
            memory_region_init_alias(&cpuif_alias[i], NULL, "gic_cpu_alias",
                                     cpuif, 0, memory_region_size(cpuif));
            memory_region_add_subregion(sysmem,
                    PVC03V_GIC_CPUIF + i * PVC03V_GIC_CPU_STRIDE,
                    &cpuif_alias[i]);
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
        if (i == 0) {
            sysbus_connect_irq(sbd, 0,
                               qdev_get_gpio_in(s->gic, PVC03V_IRQ_SP804));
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
