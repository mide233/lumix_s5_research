/*
 * ============================================================================
 *  LUMIX DC-S5  ThreadX 主固件 (program.bin V29) — 系统串行层重建
 *  module: uart_driver.c  （16 位寄存器 UART 驱动 + 辅助串行命令通道 + 定时器延时原语）
 *
 *  来源：output/decompiled/program/ 反编译树 + program.bin 字面量池 Python 解析。
 *  VA 基址 0x06280000（file offset = VA - 0x06280000）；RAM/BSS 区 0x08Axxxxx~0x091xxxxx
 *  运行时填充，静态镜像全零（与 DEV_ASSIST_FINDINGS §2.6 更新控制结构同一模式）。
 *
 *  ┌─ 串口结论（权威：notes/DEV_ASSIST_FINDINGS.md §1/§3.6）──────────────────┐
 *  │ • SoC=pvc03v，5 个 PL011 串口 0x7f050000~0x7f054000（各 +0x1000，dtb），  │
 *  │   仅 0x7f050000 status=okay = Linux 控制台 ttyAMA 115200-8N1。            │
 *  │ • 【串口免密 root】：inittab `AMA0::respawn:/sbin/getty -L ttyAMA`        │
 *  │   + shadow `root::`（空密码）+ pam nullok → UART0 接线即得 Linux 侧 root  │
 *  │   shell。这是 Linux 核侧；ThreadX 主固件同基址 UART 由本文件驱动族使用。 │
 *  │ • dtb 无任何 I2C/SPI 总线节点 → 传感器/PMIC 等由 ThreadX 裸驱动接管。    │
 *  └──────────────────────────────────────────────────────────────────────────┘
 *
 *  本文件三个子层：
 *   A. 定时器/延时原语   ：FUN_0644d958（定时器计数值读取）+ FUN_0644dc94（忙等延时）
 *   B. 辅助串行命令通道   ：FUN_0644db7c/0644dc42 —— RAM 指针表 @0x08AB4E00 的
 *                          帧式 [帧头][命令][数据...] 状态机（RE_PROGRAM §2 所述
 *                          "0x08AB4E00 UART 表"实际消费链，唯一静态池引用 0x644dcb4）
 *   C. 16 位寄存器串行（**【勘误】实为 7 路 PL022 SPI，非 UART**）：FUN_0642c0c8~0642c43c
 *                          —— RAM 指针表 @0x08AB472C 的通道化轮询 SPI
 *                          + 通道管理层 FUN_06423222/0642327e（0..6 共 7 通道）
 * ============================================================================
 */

#include <stdint.h>

/* ==========================================================================
 * 1. 静态数据表（Python 解析 program.bin 实测值）
 * ========================================================================== */

/*
 * 定时器 MMIO 基址表 @VA 0x06EE6734（file 0xC66734，16 项 u32）
 * —— 8 组 sp804 型双定时器（基址 +0x20 为同组第 2 个定时器）：
 *    [0]=0x7f020000 [1]=0x7f020020  [2]=0x7f021000 [3]=0x7f021020
 *    ... 每 +0x1000 一组 ...        [14]=0x7f027000 [15]=0x7f027020
 * 每项 +4 = TimerXValue（当前计数值，sp804 布局：+0x00 Load / +0x04 Value）。
 * 注意：dtb 只描述了 Linux 侧 sp804 @0x7f02a000（tim_clk=27MHz）；0x7f02xxxx
 * 这 8 组是 ThreadX 侧私用定时器，不入 dtb。
 */
#define S5_TIMER_VALUE_TBL   ((volatile uint32_t *)0x06EE6734u)
/* 延时用定时器编号 = 1 → 0x7f020020+4 = 0x7f020024 */
#define S5_DELAY_TIMER_ID    1u

/*
 * 平台外设基址表 @VA 0x070D5030（file 0xE55030，静态镜像存在，但零字面量引用
 * —— 与按键表 0x06F10040 同款"死数据/运行时搬运"模式）：
 *   +0x0C..+0x48  GPIO  0x7f039010..0x7f0390ac（16 个寄存器）
 *   +0x4C..+0xB0  13 组双定时器 0x7f020000..0x7f02c000（各 +0x20 一对）
 *   +0xB4..+0xCC  7 个外设块 0x7f040000..0x7f046000
 *   +0x100..+0x110  5 个 UART 基址 0x7f050000/0x7f051000/0x7f052000/
 *                   0x7f053000/0x7f054000   ← 与 dtb PL011 完全一致
 *   +0x114..+0x124  0x72/0x74/0x76/0x78/0x7a（每通道一个附加值）
 *   +0x128..+0x138  指向 0x06f492c0..0x06f492d0（递增表 {4,5,6,7,8}）
 * 另：0x070D57B8 = 0x7f058000..0x7f058400（**【勘误已实证】为 5 路 I²C 控制器基址，非 UART**，紧邻
 * ThreadX 版本串 0x070D57D0，属 RTOS 内核数据区）。
 */
#define S5_PLATFORM_PERI_TBL ((const uint32_t *)0x070D5030u)
#define S5_PLATFORM_PERI_UART_BASE(i) (S5_PLATFORM_PERI_TBL[0x100/4 + (i)])
/* 【勘误】0x7f058000..0x7f058400 已实证为 5 路 I²C（GIC INTID 282..286）；
 * 0x08AB472C 7 通道表已实证为 PL022 SPI 驱动；0x7f050000..0x7f054000 为 5 路 PL011 UART。 */

/*
 * UART 中断号表 @VA 0x06FF2A34（5 项 u32）：
 *   {0x116, 0x115, 0x114, 0x113, 0x112}  ← 通道 0..4
 * NOTE: 与 dtb 的 PL011 SPI 号（53/54/262/263/264）不一致——ThreadX 用自己的
 * 中断编号面（0x112..0x116 = 274..278）；两端 ID 映射不同，交叉开发时须注意。
 */
#define S5_UART_IRQ_TBL      ((const uint32_t *)0x06FF2A34u)

/*
 * 定时器周期/中断配置表 @VA 0x06FF2A00（紧邻 IRQ 表之前）：
 *   {0x1e0, 9, 0x2d0,  0x1e0, 0xa, 0x4b0,  0x258, 0xb, 0x2c0,
 *    0x240, 0xc, 0x2d0,  0x240}
 * 形如 (装载值, 定时器号, 周期) 的三元组——系统节拍配置。
 */
#define S5_TICK_CFG_TBL      ((const uint32_t *)0x06FF2A00u)

/* UART 输入时钟常量：DAT_0642c524 = 0x0337F980 = 53,910,912 (~54 MHz) */
#define S5_UART_CLK          0x0337F980u

/* ==========================================================================
 * 2. RAM 全局（BSS，运行时由 loader/postboot 装载，静态镜像不可见）
 * ========================================================================== */

/* 【2026-12-10 勘误】7 通道 PL022 SSP/SPI 基址表（0x7F040000..6000，非 UART；DAT_0642c520=0x08AB472C） */
#define S5_UART_MMIO_TBL     ((volatile uint16_t *const *)0x08AB472Cu)
/* 通道使能标志（每通道 1 字节；DAT_064232b0=0x08AB4768） */
#define S5_UART_CH_EN        ((volatile uint8_t *)0x08AB4768u)
/* 通道配置槽（7×0x14 字节；DAT_064232b4=0x09112628） */
#define S5_UART_CH_CFG       ((uint8_t *)0x09112628u)
#define S5_UART_CH_CFG_SZ    0x14u

/* 串行服务全局标志结构（DAT_0642c1d4=0x08AA7DD8；FUN_0642c0c8/0da/1b0/1c4 访问） */
#define S5_UARTSVC_FLAGS     ((volatile uint8_t *)0x08AA7DD8u)
/* 全局状态结构基址（DAT_0642c1d8=0x08C9A198，+0x3E0 有模式字段） */
#define S5_GLOBAL_STATE      ((uint8_t *)0x08C9A198u)

/* 【2026-12-10 勘误】5 通道轮询 I²C 基址表（ROM 0x070D57B8 = {0x7F058000..400}，用于 dram_sleep 关机，非 UART） */
#define S5_AUX_MMIO_TBL      ((volatile uint32_t *const *)0x08AB4E00u)
#define S5_AUX_CTX           ((volatile s5_auxserial_ctx_t *)0x08AB4DF4u)  /* 表前 0xC 字节 */

/* ==========================================================================
 * 3. 数据结构
 * ========================================================================== */

/* 辅助串行命令通道上下文（0x0C 字节，位于 0x08AB4E00 指针表正前方） */
typedef struct {
    uint8_t          state;   /* +0x00 状态机 0→1→4→8 */
    uint8_t          hdr;     /* +0x01 帧头字节（如 0xD0/0xD6） */
    uint8_t          cmd;     /* +0x02 命令字节（如 0x0C） */
    uint16_t         len;     /* +0x04 数据字节数 */
    uint16_t         idx;     /* +0x06 已发送索引 */
    const uint8_t   *buf;     /* +0x08 数据缓冲指针 */
} s5_auxserial_ctx_t;

/* 16 位寄存器 UART 通道配置（FUN_0642c214/0642c28a 消费） */
typedef struct {
    uint8_t  ch;             /* +0x00 通道号（MMIO 表索引） */
    uint8_t  _pad0;
    uint8_t  word_len;       /* +0x02 字长（写入 reg0 时按 -1 编码取低 4 位） */
    uint8_t  _pad1;
    int32_t  mode;           /* +0x04 校验/格式模式：0/1/2/其他 → 附加位不同 */
    uint8_t  irq_en;         /* +0x08 1 = 注册该通道接收中断 */
} s5_uart_cfg_t;

/*
 * 16 位寄存器 UART 寄存器布局（与 ARM PL011 不兼容，为 pvc03 原生 UART 核；
 * dtb 的 "arm,pl011" 兼容声明仅覆盖 Linux 侧访问）：
 *   +0x00 (u16) [15:8]=波特率高 8 位  [7]=0x80 校验位  [6]=0x40 校验位
 *                   [3:0]=字长-1
 *   +0x04 (u16) 控制：bit1=发送使能（收发循环内开关）bit2=中断允许
 *   +0x08 (u16) 数据寄存器（读=收 / 写=发）
 *   +0x0C (u16) 状态：bit0=握手位（发送前后等待置位）
 *                   bit1=TX 保持寄存器空（置位才可写数据）
 *                   bit2=RX 就绪（置位期间读数据寄存器）
 *                   bit3=与 bit1 组合判定（(st&0xA)==2 为可写窗）
 *   +0x10 (u16) 波特率低 16 位
 */
#define S5_UART_REG_DR_OFF       0x08u
#define S5_UART_ST_TXREADY       0x02u   /* bit1 */
#define S5_UART_ST_RXREADY       0x04u   /* bit2 */
#define S5_UART_ST_HANDSHAKE     0x01u   /* bit0 */

/* ==========================================================================
 * 4. 定时器/延时原语
 * ========================================================================== */

/* VA 0x0644d958 (Thumb) */
/* 读第 idx 个定时器当前计数值（表项为 MMIO 基址，+4 = TimerXValue） */
static uint32_t s5_sys_timer_value(uint32_t idx)
{
    volatile uint32_t *tmr = (volatile uint32_t *)S5_TIMER_VALUE_TBL[idx];
    return tmr[1];                       /* base+4 */
}

/* FUN_0644dc94 — VA 0x0644dc94 (Thumb) */
/*
 * 忙等延时：以定时器 1（0x7f020024）自由计数值为时基，等待 start-now ≥ ticks
 * 后返回 ret。驱动代码大量用作 "delay_then(值, 节拍)" 惯用法——
 * 编译器把"延时后写寄存器"折叠成 reg = s5_sys_delay_ticks(值, 节拍)。
 */
static uint32_t s5_sys_delay_ticks(uint32_t ret, uint32_t ticks)
{
    uint32_t start = s5_sys_timer_value(S5_DELAY_TIMER_ID);
    uint32_t now;
    do {
        now = s5_sys_timer_value(S5_DELAY_TIMER_ID);
    } while ((uint32_t)(start - now) < ticks);
    return ret;
}

/* ==========================================================================
 * 5. 辅助串行命令通道（RAM 指针表 @0x08AB4E00 + 状态机）
 *    唯一静态消费者 = 关机/挂起链 FUN_0644f9be（见文件尾示例）。
 *    NOTE(推测): 对端为电源管理/伴生 MCU —— 每帧 [帧头][命令][数据...]，
 *    寄存器 +0 控制(bit5 自推进握手) / +4 模式(0x10→0xF0→0xC0 三段) /
 *    +0xC 发送数据 / +0x10 结束触发(写 1)。
 * ========================================================================== */

/* FUN_0644db7c — VA 0x0644db7c (Thumb) */
/* 状态机推进一步：0(初始化+帧头) → 1(命令字节) → 4(逐数据字节) → 8(完成) */
static void s5_sys_auxserial_pump(uint32_t ch)
{
    volatile uint32_t *dev = (volatile uint32_t *)S5_AUX_MMIO_TBL[ch];
    volatile s5_auxserial_ctx_t *ctx = S5_AUX_CTX;

    switch (ctx->state) {
    case 0:                                   /* 初始化：起帧 + 送帧头 */
        dev[0] |= 0x20;                       /* 控制位置 0x20：事务激活 */
        dev[1] = s5_sys_delay_ticks(0x10, 2);  /* 模式寄存器 = 0x10（延时 2 拍后写） */
        dev[3] = s5_sys_delay_ticks(ctx->hdr, 2);   /* 数据寄存器 = 帧头字节 */
        ctx->state = 1;
        break;
    case 1:                                   /* 送命令字节，进入数据流 */
        dev[3] = ctx->cmd;
        dev[0] = s5_sys_delay_ticks((dev[0] & ~0x10u) | 0x100u, 2);
        ctx->idx = 0;
        ctx->state = 4;
        break;
    case 4:
        if (ctx->len <= ctx->idx) {           /* 数据发完 → 收尾 */
            dev[3] = 0;                       /* 空字节结束帧 */
            (void)s5_sys_delay_ticks(0, 9);
            dev[4] = 1;                       /* +0x10 写 1：触发提交 */
            dev[0] = s5_sys_delay_ticks((dev[0] & ~0x30u) | 0x100u, 2);
            dev[1] = s5_sys_delay_ticks(0xC0, 2);   /* 模式寄存器 = 0xC0 */
            ctx->state = 8;
            (void)s5_sys_delay_ticks(0, 9);
            return;
        }
        dev[3] = ctx->buf[ctx->idx];          /* 送下一数据字节 */
        ctx->idx++;
        dev[0] = s5_sys_delay_ticks((dev[0] & ~0x10u) | 0x100u, 2);
        break;
    default:
        break;                                /* 8 = 完成，其余状态不动 */
    }
}

/* FUN_0644dc42 — VA 0x0644dc42 (Thumb) */
/*
 * 辅助串行通道发送一帧：hdr(帧头) + cmd(命令) + buf[0..len)。
 * 轮询驱动：dev[0] bit5 是自推进握手位（pump 自己置位/清零），
 * 每轮检测到 bit5 置位即推进一步并重置超时；0x8F 轮 × 每轮 12 拍为总超时。
 * param_1(原 r0) 在原代码中未被使用（仅透传占位），保真保留。
 * 返回值恒为 1。
 */
uint32_t s5_sys_auxserial_send(uint32_t param_1, uint32_t ch,
                               uint8_t hdr, uint8_t cmd,
                               uint16_t len, const uint8_t *buf)
{
    volatile uint32_t *dev = (volatile uint32_t *)S5_AUX_MMIO_TBL[ch];
    volatile s5_auxserial_ctx_t *ctx = S5_AUX_CTX;
    (void)param_1;
    (void)dev;

    ctx->hdr = hdr;
    ctx->cmd = cmd;
    ctx->len = len;
    ctx->buf = buf;
    ctx->state = 0;

    s5_sys_auxserial_pump(ch);               /* 完成状态 0 → 1 */

    uint32_t retries;
    for (retries = 0; ctx->state != 8 && retries < 0x8F; retries++) {
        if (dev[0] & 0x20) {                 /* bit5 置位 → 继续推进 */
            s5_sys_auxserial_pump(ch);
            retries = 0;
        }
        (void)s5_sys_delay_ticks(0, 0xC);    /* 每轮 12 拍 */
    }
    ctx->state = 8;                           /* 超时也置完成，避免卡死后续帧 */
    return 1;
}

/* ==========================================================================
 * 6. 16 位寄存器 UART 驱动（RAM 指针表 @0x08AB472C，7 通道）
 * ========================================================================== */

/* FUN_0642c0c8 — VA 0x0642c0c8 (Thumb) — 串行服务标志 +1 置位 */
void s5_sys_uartsvc_set_flag1(uint8_t v) { S5_UARTSVC_FLAGS[1] = v; }

/* FUN_0642c0da — VA 0x0642c0da (Thumb) — 串行服务标志 +2 置位 */
void s5_sys_uartsvc_set_flag2(uint8_t v) { S5_UARTSVC_FLAGS[2] = v; }

/* FUN_0642c1b0 — VA 0x0642c1b0 (Thumb) — 串行服务使能（+0 = 1） */
void s5_sys_uartsvc_enable(void)            { S5_UARTSVC_FLAGS[0] = 1; }

/* FUN_0642c1c4 — VA 0x0642c1c4 (Thumb) — 串行服务标志 +3 置位 */
void s5_sys_uartsvc_set_flag3(uint8_t v) { S5_UARTSVC_FLAGS[3] = v; }

/* FUN_0642c0fa — VA 0x0642c0fa (Thumb) */
/* 读全局状态 +0x3E0 字节的 bit6..7（2 位模式选择） */
uint8_t s5_sys_uartsvc_get_mode(void)
{
    return (uint8_t)((S5_GLOBAL_STATE[0x3E0] & 0x7F) >> 6);
}

/* FUN_0642c1e0 — VA 0x0642c1e0 (Thumb) */
/*
 * GIC 中断使能：读 MPIDR 取 CPU 号，按 per-CPU 偏移 0x8000 在分发器
 * ISENABLER 窗 (+0x180 + (irq>>5)*4) 写 1<<(irq&31)。
 * 0x70001000 = GIC distributor 基址（与 dtb arm,cortex-a7-gic reg=0x70001000
 * + cpu-offset 0x8000 双窗一致，交叉验证通过）。
 * irq < 0x1C0（GIC 容量门）；成功返回 0，否则 -21(0xFFFFFFEF)。
 */
uint32_t s5_sys_gic_enable_irq(uint32_t irq)
{
    uint32_t cpu_id;
    __asm volatile ("mrc p15, 0, %0, c0, c0, 5" : "=r"(cpu_id));  /* MPIDR */
    if (irq < 0x1C0u) {
        volatile uint32_t *reg = (volatile uint32_t *)
            (0x70001000u + (cpu_id & 3u) * 0x8000u + (irq >> 5) * 4u + 0x180u);
        *reg = 1u << (irq & 0x1Fu);
        return 0;
    }
    return 0xFFFFFFEFu;   /* -21 */
}

/* FUN_0642c214 — VA 0x0642c214 (Thumb) */
/*
 * UART 通道初始化：
 *  - cfg->irq_en==1 时先注册接收中断：{中断号 = S5_UART_IRQ_TBL[ch], 0x31}
 *    经 FUN_065529e2（0x06576224 thunk）登记。
 *  - 行控寄存器(+0x00) = (word_len-1)&0xF | 校验位(mode: 0→无, 1→0x80,
 *    2→0x40, 其他→0xC0) | (div_hi << 8)。
 *  - 控制寄存器(+0x04) = (irq_en&1)<<2（bit2 = 中断允许）。
 *  - 波特率低 16 位写 +0x10。
 */
static void s5_sys_uart_setup(const s5_uart_cfg_t *cfg, uint8_t div_hi, uint16_t div_lo)
{
    if (cfg->irq_en == 1) {
        uint32_t irq_args[2] = { S5_UART_IRQ_TBL[cfg->ch], 0x31 };
        extern uint32_t s5_irq_register(uint32_t *args);   /* FUN_065529e2 */
        (void)s5_irq_register(irq_args);
    }

    uint16_t fmt = (uint16_t)((cfg->word_len - 1) & 0xFu);
    switch (cfg->mode) {
    case 0:                                   /* 无附加位 */
        break;
    case 1:
        fmt |= 0x80;
        break;
    case 2:
        fmt |= 0x40;
        break;
    default:
        fmt |= 0xC0;
        break;
    }

    volatile uint16_t *dev = (volatile uint16_t *)S5_UART_MMIO_TBL[cfg->ch];
    *(volatile uint16_t *)((uint8_t *)dev + 0x00) =
        (uint16_t)(fmt | ((uint16_t)div_hi << 8));
    *(volatile uint16_t *)((uint8_t *)dev + 0x04) =
        (uint16_t)((cfg->irq_en & 1u) << 2);
    *(volatile uint16_t *)((uint8_t *)dev + 0x10) = div_lo;
}

/* FUN_0642c28a — VA 0x0642c28a (Thumb) */
/*
 * 波特率设置：在 2,4,6,...,254 中找满足 clk/(div<<8) < baud 的最小偶数 div，
 * 然后 div_lo = (clk-1)/(div*baud)，调用 s5_sys_uart_setup。
 * 时钟：clk = 0x337F980 (~54MHz)；cfg->mode==1 或 baud==clk 时按 clk*2 计算
 * （原码 DAT_0642c524 << 1 分支，语义按反编译保真）。
 */
static void s5_sys_uart_set_baud(const s5_uart_cfg_t *cfg, uint32_t baud)
{
    uint32_t clk;

    if (baud == 0)
        return;
    clk = S5_UART_CLK;
    if (cfg->mode == 1 || baud == S5_UART_CLK)
        clk = S5_UART_CLK << 1;

    for (uint32_t div = 2; div < 0xFF; div += 2) {
        if (clk / (div << 8) < baud) {
            uint8_t div_lo = (uint8_t)((clk - 1) / (div * baud));
            s5_sys_uart_setup(cfg, (uint8_t)div, div_lo);
            return;
        }
    }
}

/* FUN_0642c2f8 — VA 0x0642c2f8 (Thumb) */
/*
 * 全双工阻塞收发：发 len 个 16 位字，同时回收接收数据；
 * 流控按 128 字(0x80)一批：先尽量填 TX（(st&0xA)==2 时可写），
 * 再把 RX 就绪期间的数据全部读回，直到收满 sent 个。
 */
void s5_sys_uart_transfer(uint32_t ch, const uint16_t *tx, uint16_t *rx, uint32_t len)
{
    volatile uint16_t *dev = (volatile uint16_t *)S5_UART_MMIO_TBL[ch];
    volatile uint16_t *dr  = (volatile uint16_t *)((uint8_t *)dev + S5_UART_REG_DR_OFF);
    volatile uint16_t *st  = (volatile uint16_t *)((uint8_t *)dev + 0x0C);
    volatile uint16_t *ctl = (volatile uint16_t *)((uint8_t *)dev + 0x04);

    *ctl |= 2;                                        /* 发送使能 */
    while ((*st & S5_UART_ST_HANDSHAKE) == 0) {}      /* 等握手位 */

    /* 预排空接收 FIFO（读到同一槽位即丢弃语义，原码不前移指针） */
    if ((int32_t)((uint32_t)*st << 29) < 0) {
        while ((int32_t)((uint32_t)*st << 29) < 0)
            *rx = *dr;
    }

    uint32_t sent = 0, recvd = 0;
    while (sent < len) {
        while (sent - recvd < 0x80 && sent < len) {   /* 一批最多 128 字在途 */
            if ((*st & 0xA) == 2) {                   /* TX 空 & bit3 清 */
                *dr = *tx++;
                sent++;
            }
        }
        while ((int32_t)((uint32_t)*st << 29) < 0) {  /* RX 就绪 → 读回 */
            recvd++;
            *rx++ = *dr;
        }
    }
    while (recvd < sent) {                            /* 收尾对齐 */
        while ((int32_t)((uint32_t)*st << 29) < 0) {
            recvd++;
            *rx++ = *dr;
        }
    }
    *ctl &= (uint16_t)~2u;                            /* 关发送使能 */
}

/* FUN_0642c43c — VA 0x0642c43c (Thumb) */
/*
 * 阻塞发送（rx==NULL 时纯 TX：原码把第 3 参数复用为从 0 起的字节计数，
 * 第 4 参数为长度——Ghidra 误判为指针比较，此处按汇编语义还原）；
 * rx!=NULL 时与 s5_sys_uart_transfer 同款全双工（128 字分批）。
 */
void s5_sys_uart_send(uint32_t ch, const uint8_t *tx, uint8_t *rx, uint32_t len)
{
    volatile uint16_t *dev = (volatile uint16_t *)S5_UART_MMIO_TBL[ch];
    volatile uint16_t *dr  = (volatile uint16_t *)((uint8_t *)dev + S5_UART_REG_DR_OFF);
    volatile uint16_t *st  = (volatile uint16_t *)((uint8_t *)dev + 0x0C);
    volatile uint16_t *ctl = (volatile uint16_t *)((uint8_t *)dev + 0x04);

    *ctl |= 2;
    while ((*st & S5_UART_ST_HANDSHAKE) == 0) {}

    if (rx == (uint8_t *)0) {
        /* 纯发送：索引只在成功写入时递增（FUN_0642c43c TX 循环保真） */
        uint32_t i = 0;
        while (i < len) {
            if ((int32_t)((uint32_t)*st << 30) < 0) { /* bit1: TX 保持寄存器空 */
                *dr = tx[i];
                i++;
            }
        }
        while ((*st & S5_UART_ST_HANDSHAKE) == 0) {}
        while ((int32_t)((uint32_t)*st << 29) < 0) {} /* 等待 bit2 清零（收发器静默）*/
    } else {
        /* 全双工（与 s5_sys_uart_transfer 相同的 128 字分批逻辑） */
        if ((int32_t)((uint32_t)*st << 29) < 0) {
            while ((int32_t)((uint32_t)*st << 29) < 0)
                *rx = *dr;
        }
        uint32_t sent = 0, recvd = 0;
        while (sent < len) {
            while (sent - recvd < 0x80 && sent < len) {
                if ((*st & 0xA) == 2) { *dr = *tx++; sent++; }
            }
            while ((int32_t)((uint32_t)*st << 29) < 0) { recvd++; *rx++ = *dr; }
        }
        while (recvd < sent) {
            while ((int32_t)((uint32_t)*st << 29) < 0) { recvd++; *rx++ = *dr; }
        }
    }
    *ctl &= (uint16_t)~2u;
}

/* ==========================================================================
 * 7. 通道管理层（上层消息 → 通道配置/收发）
 * ========================================================================== */

/*
 * FUN_06423222 — VA 0x06423222 (Thumb)
 * 通道配置消息处理：
 *   msg[0] : 0=开中断 / 1=关中断（非法值 → 错误 3）
 *   msg[1] : 字长等参数（进 cfg 槽）
 *   msg[2] : 必须 ==1（校验位）
 *   msg[3] : ≤0x10
 *   msg[4] : 波特率
 * 校验：ch>6 → 3；通道未使能（S5_UART_CH_EN[ch]==0）→ 5。
 * 通过后：把 0x14 字节消息体拷入配置槽 S5_UART_CH_CFG+ch*0x14，
 * 再按 msg[4] 调波特率设置。
 * NOTE(推测): 传给 s5_sys_uart_set_baud 的栈上 cfg 的字段排布按
 * FUN_0642c214/28a 消费端推定（ch、字长、模式 0/1、中断开关），
 * Ghidra 对该栈结构切片不可靠，此处保留语义。
 */
uint32_t s5_sys_uart_channel_configure(uint32_t ch, const uint32_t *msg)
{
    s5_uart_cfg_t cfg;

    if (ch > 6 || msg[2] != 1 || msg[3] > 0x10)
        return 3;
    if (S5_UART_CH_EN[ch] == 0)
        return 5;

    cfg.ch       = (uint8_t)ch;
    cfg.word_len = (uint8_t)msg[3];
    cfg.mode     = (msg[0] == 1) ? 1 : 0;    /* msg[0]: 0=开中断 1=关中断 */
    cfg.irq_en   = (msg[0] == 0) ? 1 : 0;

    /* 消息体整块保存进通道配置槽（原码 FUN_066c259c = memcpy） */
    extern void *s5_memcpy(void *dst, const void *src, uint32_t n);
    s5_memcpy(S5_UART_CH_CFG + ch * S5_UART_CH_CFG_SZ, msg, S5_UART_CH_CFG_SZ);

    s5_sys_uart_set_baud(&cfg, msg[4]);
    return 0;
}

/*
 * FUN_0642327e — VA 0x0642327e (Thumb)
 * 通道收发消息处理：读配置槽 +0xC 的模式值——
 *   <9  → 纯发送（参数经寄存器传递，Ghidra 未恢复，按 0x18 字节请求体推断）
 *   ≥9  → 全双工 s5_sys_uart_transfer(ch, req+0xC(tx), req+0x10(rx), req+0x14(len))
 * 请求体为 0x18 字节（上层包装 FUN_064e6a24 构造）。
 * NOTE(推测): 纯发送分支参数按 FUN_0642c43c(ch,tx,NULL,len) 推定。
 */
uint32_t s5_sys_uart_channel_xfer(uint32_t ch, const uint32_t *req)
{
    if (ch > 6)
        return 3;
    if (*(const uint32_t *)(S5_UART_CH_CFG + ch * S5_UART_CH_CFG_SZ + 0x0C) < 9) {
        s5_sys_uart_send(ch, (const uint8_t *)&req[3], (uint8_t *)0, req[5]);
    } else {
        s5_sys_uart_transfer(ch, (const uint16_t *)&req[3],
                             (uint16_t *)&req[4], req[5]);
    }
    return 0;
}

/* ==========================================================================
 * 8. 调用方示例（保真摘录，证明协议字节序）
 * ========================================================================== */

/*
 * FUN_0644f9be — VA 0x0644f9be (Thumb)（关机/挂起链，调用者 FUN_066bfe16）
 *   ... 播放提示音 FUN_06479f66(0,1)、取 0x11 号资源、FUN_068604fe(0xff,0) 记日志 ...
 *   uint8_t b[1];
 *   b[0] = 0xB0;  s5_sys_auxserial_send(1, 0, 0xD0, 0x0C, 1, b);   // 帧 [D0][0C][B0]
 *   b[0] = 0x00;  s5_sys_auxserial_send(1, 0, 0xD6, 0x0C, 1, b);   // 帧 [D6][0C][00]
 *   ...（汇编 0x0644fa0e..0x0644fa3a 逐字核对：第二帧数据字节确为 0x00）
 * 语义 NOTE(推测): 挂起前向电源管理 MCU 发两条命令（0xD0/0xD6 两个帧头）。
 */

/*
 * FUN_064e69f4 — VA 0x064e69f4 (Thumb)：构造 0x14 字节通道消息 →
 *   s5_sys_uart_channel_configure（发往通道 1/3/6 的调用例：
 *   FUN_064ac594→(1,...)、FUN_0647bf24→(3,...)、FUN_06483aee→(6,...)）。
 * FUN_064e6a24 — VA 0x064e6a24 (Thumb)：构造 0x18 字节收发请求 →
 *   s5_sys_uart_channel_xfer（FUN_06484dd4 等消费返回 u16）。
 * ============================================================================
 */
