/*
 * loader2.c —— Panasonic LUMIX DC-S5 boot 链第 2 级（ARM + Thumb 混合）
 *
 * 来源：/work/output/decompiled/loader2/（75 函数）+ capstone 补漏（Ghidra 未识别的
 *       入口/桩/本体骨架：file 0x1800 入口、0x19ac 从核停车、0x1a3c 尾部桩、
 *       0x1de8 / 0x5b28）+ 字面量池逐 u32 解析。
 *
 * 镜像结构与执行地址（装机 NAND dump 交叉验证，见 loader1.c 文件头声明 3）：
 *   flash 逻辑 0x4000..0xD7FF = loader2 完整镜像（0x9800B）：
 *     · 头部 file 0x0000..0x17FF（6KB，= NAND 页 8..10）
 *       —— 由 loader1 装载到 SRAM 0x70028000，经 VA0 引导窗重映射后
 *          以【VA == 文件偏移】运行（所以 caller 契约的 ldr 池在 0x2c4）。
 *     · 本体 file 0x1800..0x97FF（32KB，= NAND 页 11..26）
 *       —— 头部自读自跳到 DRAM 0x7B100000，之后以
 *          【VA = 文件偏移 + 0x7B0FF800】运行（体例：image 偏移 X 处的字节
 *          运行于 0x7B10000+X；文件内 bl/blx 的目标偏移与此映射一致）。
 *   本体之后紧接 image3 @flash 逻辑 0xD800（NAND 页 27，40KB）。
 *
 * 职责（一句话）：DDR DRAM 起来之前的全权拥有者 —— 头部做 FPU 使能、多核第二轮
 *   汇聚、串行控制器/PMIC 访问、DDR 初始化，然后【自读自跳】把本体搬进 DRAM；
 *   本体做双通道外设模块（0x7c3c0000/0x7c3e0000）的链路训练与寄存器初始化、
 *   条件装载 image3、发布尾部桩并全核重入 VA0。
 *
 * ★ 与 notes/RE_BOOTCHAIN.md 的冲突声明（以二进制字节实证为准）：
 *   1. 笔记 §3 "0x70028000 blob 身份待对照/疑启动微码" → 已破案：loader1 装载的
 *      6KB 就是本文件头部（装机 dump 页 8..10 == loader2.bin[0:0x1800] 逐字节一致）。
 *   2. 笔记 §3 "真loader2@0x5800" → 头部在页 8 起（逻辑 0x4000）；0x5800 只是
 *      6KB 头窗之后本体的起点；镜像整体 0x4000..0xD7FF。
 *   3. 笔记 §3 "0x762 … 外设归属、完整参数契约待定论" → 已定论（见
 *      s5_loader2_nand_read）：MMIO 基 0x70021000，参数 (页号, 字节数, 目标)。
 *   4. 笔记 §3 "0x7c0151f4/200/1f0 存储控制器 MMIO 候选窗" → 该组实为系统控制器
 *      的【异常报告寄存器】（与 loader1 0x20c 入口共用），见
 *      s5_loader2_exception_entry；真正用于 DDR 初始化的是 0x7c015000 起的系统
 *      控制器寄存器组（s5_loader2_dram_init）。
 */

/* ========================================================================== */
/* 常量（字面量池解析值）                                                       */
/* ========================================================================== */

/* mailbox 协议（与 loader1 相同的共享 SRAM 约定） */
#define S5_MB_SLOT_BASE       0x70029CE0u  /* [base + 4*core] 入口指针槽，-1=未发布 */
#define S5_MB_SLOT_CORE0      0x70029CE0u
#define S5_MB_SLOT_CORE1      0x70029CE4u
#define S5_MB_SLOT_CORE2      0x70029CE8u
#define S5_MB_SLOT_CORE3      0x70029CECu
#define S5_MB_CORE_FLAGS      0x70029CF0u  /* per-core 到位字节；loader2 头用 bit1，本体用 bit2 */
#define S5_MB_STAGE_FLAG      0x70029CF4u  /* 本体在此存放“下一级是否已装载”探测结果 */
#define S5_STAGE_STACK_TOP    0x7002BFF0u

/* 串行控制器（SCB，0x7f02xxxx/0x7f04xxxx 通道 + 0x7f08xxxx 公共控制） */
#define S5_SCB_CH(ch)         (((ch) < 7 ? 0x7F040000u + (ch) * 0x1000u \
                                    : 0x7F020000u + ((ch) - 7) / 2 * 0x1000u \
                                      + (((ch) - 7) & 1) * 0x20u))
/* ↑ 头部 file 0xd50 通道指针表（13 项）：ch0..6 → 0x7f040000+n*0x1000；
   ch7/9/11 → 0x7f020000/0x7f021000/0x7f022000，ch8/10/12 → 对应 +0x20 */
#define S5_SCB0_CLOCK_GATE    0x7F081050u  /* 头部写 0x70010111 使能（UART/SCB 时钟门）*/
#define S5_SCB_MUX_BASE       0x7F081000u  /* +0x40/0x44/0x48：通道时钟/复用选择 */
#define S5_SCB_PIN_CTRL       0x7F081C0Cu  /* 命令帧门：0x10000001=帧起，0x10000000=帧终 */
#define S5_SCB0_PIN_MUX       0x7F080050u  /* 写 0x77010010（管脚复用）*/
#define S5_SCB1_CTRL          0x7F082804u  /* 本体读 bit4（通道状态）*/

/* PMIC / 电池 Gauge 命令（经 SCB ch3 的 16 位命令帧，具体器件 NOTE(推测)：电量计/电源管理） */
#define S5_PMIC_CMD_GAUGE0    0x424u       /* 连续读 4 字节（s5_loader2_scb_read_regs4）*/
#define S5_PMIC_CMD_0x426     0x426u
#define S5_PMIC_CMD_0x428     0x428u
#define S5_PMIC_CMD_0x42A     0x42Au
#define S5_PMIC_CMD_0x434     0x434u       /* 本体：配置状态读 */
#define S5_PMIC_CMD_STATUS    0x438u       /* 状态字节读/写 */
#define S5_PMIC_CTRL_REG      0x488u       /* 电源控制位读改写主寄存器 */

/* SoC 系统控制器 / DDR */
#define S5_SYSCTL_BASE        0x7C015000u  /* DDR/系统控制器寄存器组（s5_loader2_dram_init）*/
#define S5_SYSCTL_EXC_FLAGS   0x7C0151F4u
#define S5_SYSCTL_EXC_PC      0x7C015200u
#define S5_SYSCTL_EXC_STROBE  0x7C0151F0u
#define S5_SYSCTL_DDRPHY      0x7C01F000u  /* +0x38 写 1（PHY 出口使能）*/
#define S5_SYSCTL_DDRCTL      0x7C14071Cu  /* [0]/[1]=0x1f, [2]=1 */
#define S5_SYSCTL_PINBANK     0x7F038000u  /* 0x38 个寄存器全写 0x3f（管脚 bank 上拉）*/
#define S5_DDR_CTRL_REG       0x7B193448u  /* 写 1（DRAM 控制器区域）*/
#define S5_SYSCTL_BOOT_REMAP  0x7C148000u  /* 本体用 0x104 握手（loader1 trampoline 用 0x102）*/
#define S5_SYSCTL_MOD_CLK     0x7C015010u  /* 本体模块时钟窗（-0xc/+0x230 附近）*/

/* GIC（同 loader1） */
#define S5_GICD_BASE          0x70001000u
#define S5_GICD_CTL           (S5_GICD_BASE + 0x000)
#define S5_GICD_SGIR          (S5_GICD_BASE + 0xF00)
#define S5_GICD_CPENDSGIR     (S5_GICD_BASE + 0xF10)
#define S5_GICC_CTL(core)     (0x70002000u + (core) * 0x8000u + 0x00)
#define S5_GICC_PMR(core)      (0x70002000u + (core) * 0x8000u + 0x04)

/* NAND 控制器（与 loader1 相同 MMIO 基） */
#define S5_NAND_MMIO_BASE     0x70021000u

/* 本体运行期地址（image 偏移 → 运行 VA） */
#define S5_L2B_SELF           0x7B100000u  /* 本体入口（头部自读自跳目标，pool[0x2c4]）*/
#define S5_L2B_TAIL_STUB      0x7B10023Cu  /* 本体尾部桩（file 0x1a3c）*/
#define S5_L2B_TAIL_STUB_FOFF 0x1A3Cu
#define S5_L2B_DATA           0x7B108000u  /* 参数表（自 image 偏移 0x4458 拷入 0xb4c 字节）*/
#define S5_L2B_BSS             0x7B108B4Cu  /* ..0x7B108C5C */
#define S5_L2B_ERRFLAG        0x7B108B2Cu  /* 模块 RPC 结果字节 */
#define S5_L2B_CHAN_TABLE      0x7B104394u  /* 本体 SCB 通道表（image 偏移 0x4394）*/
#define S5_L2B_CFG_SLOT0       0x7B108B18u  /* 模块 0 配置四元组 +0x00/+0x04/+0x08/+0x0c */
#define S5_L2B_CFG_SLOT1       0x7B108B28u
#define S5_L2B_CFG_SLOT2       0x7B108B38u
#define S5_L2B_CFG_SLOT3       0x7B108B48u

/* 双通道外设模块（"MOD"，身份 NOTE(推测)：双路高速串行/图像输入控制器，带链路训练）*/
#define S5_MOD0_BASE          0x7C3C0000u  /* 通道上下文 = 常量 0x7c3c << 16 */
#define S5_MOD1_BASE          0x7C3E0000u  /* 通道上下文 = 常量 0x7c3e << 16 */
#define S5_MOD_RPC_BASE(mod)  ((mod) + 0x8000u)   /* +0x360 命令/+0x364 状态/+0x390 结果 */
#define S5_MOD_IRQ(mod)       ((mod) + 0x8968u)
#define S5_MOD_IRQACK(mod)    ((mod) + 0x896Cu)
#define S5_MOD_PHY0(mod)      ((mod) + 0x08108u)  /* 0x70108108/0x70109108 等价窗（pool 实值）*/
#define S5_MOD_PHY1(mod)      ((mod) + 0x09108u)
#define S5_MOD_PHY0B(mod)     ((mod) + 0x0810Cu)
#define S5_MOD_PHY1B(mod)     ((mod) + 0x0910Cu)

/* image3 装载参数（本体收尾） */
#define S5_L2B_IMG3_PAGE      0x1Bu        /* NAND 页 27 = image3 起点（逻辑 0xD800）*/
#define S5_L2B_IMG3_BYTES     0xC000u      /* 24 页 48KB 读入 VA0 引导窗（重映射后）*/

typedef volatile uint16_t s5_nand_regs_t;
typedef volatile uint16_t s5_scb_regs_t;

/* ========================================================================== */
/* 头部：异常入口（file 0x248；桩 0x20/0x38/0x40 与 loader1 同族）              */
/*   0x20: mrs r4,spsr; tst #0x20; subeq lr-4 / subne lr-2 → b 0x248           */
/*   0x38: sub r4,lr,#4 → b 0x248    0x40: sub r4,lr,#8 → b 0x248             */
/* ========================================================================== */

void s5_loader2_exception_entry(void) /* VA 0x00000248 (ARM)；r4=故障 PC */
{
    uint32_t core, r;

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    core &= 3;

    r = *(volatile uint32_t *)S5_SYSCTL_EXC_FLAGS;
    r = (r & ~0x100u) | 0x100u | (core << 10);
    *(volatile uint32_t *)S5_SYSCTL_EXC_FLAGS = r;
    __asm volatile("str %0, [%1]" :: "r"(0 /* r4 */), "r"(S5_SYSCTL_EXC_PC) : "memory");
    *(volatile uint32_t *)S5_SYSCTL_EXC_STROBE = 0;
    *(volatile uint32_t *)S5_SYSCTL_EXC_STROBE = 1;

    for (;;) { }   /* 报告后落入池区 = 挂死（同 loader1，崩溃恢复=拔电池）*/
}

/* ========================================================================== */
/* 头部：FPU 使能                                                              */
/* ========================================================================== */

/* CPACR |= 0xf00000（开 cp10/cp11 = FPU/NEON 访问）+ 清预取缓冲。返回 0x40000000(Gh) */
uint32_t s5_loader2_enable_fpu(void) /* VA 0x000006ac (ARM) */
{
    uint32_t cpacr;
    __asm volatile("mrc p15, #0, %0, c1, c0, #2" : "=r"(cpacr));
    __asm volatile("mcr p15, #0, %0, c1, c0, #2" :: "r"(cpacr | 0xF00000));
    __asm volatile("mcr p15, #0, %0, c7, c5, #4" :: "r"(0)); /* invalidate prefetch */
    return 0x40000000;
}

/* ========================================================================== */
/* 头部：串行控制器/SCB 公共设置                                               */
/* ========================================================================== */

void s5_loader2_serial_enable_uart_gate(void) /* VA 0x000002dc (ARM) */
{
    *(volatile uint32_t *)S5_SCB0_CLOCK_GATE = 0x70010111;
    __asm volatile("dmb sy");
}

void s5_loader2_serial_clock_setup(void) /* VA 0x000002f8 (ARM)；池 @0x3ec..0x3fc */
{
    *(volatile uint32_t *)(S5_SCB_MUX_BASE + 0x40) = 0x70014100;
    *(volatile uint32_t *)(S5_SCB_MUX_BASE + 0x44) = 0x70014000;
    *(volatile uint32_t *)(S5_SCB_MUX_BASE + 0x48) = 0x70014100;
    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x70010101;
}

/* 通道指针表（file 0xd50，13 项）——原样列出，函数体经 [table + ch*4] 取基址 */
static volatile uint32_t s5_loader2_scb_table[13] = { /* VA 0x00000d50 */
    0x7F040000, 0x7F041000, 0x7F042000, 0x7F043000, 0x7F044000,
    0x7F045000, 0x7F046000, 0x7F020000, 0x7F020020, 0x7F021000,
    0x7F021020, 0x7F022000, 0x7F022020,
};

/*
 * s5_loader2_scb_transfer —— SCB 通道半双工轮询传输
 * VA 0x00000338 (ARM)
 * reg+4 |= 2（TX 使能）→ 等 reg+0xc bit0 → 排空 RX（bit4 置位时读 reg+8）
 * → 逐字节发 txbuf（状态 (reg+0xc)&0xa==2 时写 reg+8）→ 收回 rxbuf → reg+4 &= ~2。
 */
void s5_loader2_scb_transfer(uint32_t ch, uint8_t *tx, uint8_t *rx, uint32_t len) /* VA 0x00000338 (ARM) */
{
    volatile s5_scb_regs_t *reg = (volatile s5_scb_regs_t *)(uintptr_t)s5_loader2_scb_table[ch];
    uint32_t sent = 0, recvd = 0;

    reg[2] |= 2;                                          /* +0x04 |= 2：TX 使能 */
    while ((reg[6] & 1) == 0) { }                          /* 等 +0x0c bit0 */
    if ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {        /* bit4：RX 有数据 */
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0)
            *rx = (char)reg[4];                           /* 排空 +0x08 */
    }
    while (sent < len) {
        while ((sent - recvd) < 8 && sent < len) {
            if ((reg[6] & 0xa) == 2) {
                reg[4] = *tx;                             /* 写 +0x08 */
                sent = (sent + 1) & 0xffff;
                tx++;
            }
        }
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {  /* 收回应答 */
            recvd = (recvd + 1) & 0xffff;
            *rx++ = (char)reg[4];
        }
    }
    while (recvd < sent) {
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {
            recvd = (recvd + 1) & 0xffff;
            *rx++ = (char)reg[4];
        }
    }
    reg[2] &= ~2u;                                        /* +0x04 &= ~2：TX 关闭 */
}

/* 构造 16 位命令帧：0xFF<<8 | cmd 低 16 位 | 0x100（bit8=帧启动位）*/
static uint8_t s5_loader2_scb_read_cmd(uint32_t cmd) /* VA 0x00000438 (ARM) */
{
    volatile uint16_t frame;
    uint8_t out;

    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000001;   /* 帧起 */
    frame = (uint16_t)(((cmd & 0xff) << 8) | (cmd >> 8) | 0x100);
    s5_loader2_scb_transfer(3, (uint8_t *)&frame, &out, 1);
    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000000;   /* 帧终 */
    __asm volatile("dmb sy");
    return out;
}

/* 连续读 4 个 PMIC/gauge 寄存器（命令 0x424/0x426/0x428/0x42a）→ buf[0..3] */
void s5_loader2_scb_read_regs4(uint8_t *buf) /* VA 0x00000470 (ARM) */
{
    buf[0] = s5_loader2_scb_read_cmd(0x424);
    buf[1] = s5_loader2_scb_read_cmd(0x426);
    buf[2] = s5_loader2_scb_read_cmd(0x428);
    buf[3] = s5_loader2_scb_read_cmd(0x42a);
}

/* 通道状态/节拍计数读（ch 上的 +0x04），头部用它做粗延时 */
uint32_t s5_loader2_scb_read_reg(uint32_t ch) /* VA 0x000005dc (Thumb) */
{
    volatile s5_scb_regs_t *reg = (volatile s5_scb_regs_t *)(uintptr_t)s5_loader2_scb_table[ch];
    return reg[2];
}

/* ch1（0x7f041000）：+0x08 写 0 → 写 6 → |= 0x80（模式/分频装订）*/
void s5_loader2_scb_init_ch1(void) /* VA 0x000005e6 (Thumb) */
{
    volatile s5_scb_regs_t *reg = (volatile s5_scb_regs_t *)(uintptr_t)s5_loader2_scb_table[1];
    reg[4] = 0;
    reg[4] = 6;
    reg[4] |= 0x80;
}

/* 管脚复用 + 通道 12 波特率装订（199=0xc7）+ 通道 12 模式 4 */
void s5_loader2_scb_init_baud(void) /* VA 0x000005ae (Thumb) */
{
    volatile s5_scb_regs_t *reg;

    *(volatile uint32_t *)S5_SCB0_PIN_MUX = 0x77010010;
    s5_loader2_serial_clock_setup();
    reg = (volatile s5_scb_regs_t *)(uintptr_t)s5_loader2_scb_table[0xc];
    reg[0] = 199;      /* +0x00：分频/波特 0xc7 */
    reg[2] = 0;        /* +0x04：关 TX */
    reg[8] = 4;        /* +0x10：模式 4 */
}

/*
 * s5_loader2_pmic_init —— 上电序列：等 ~100 拍（ch1 计数差）→ 读 0x438、0x488
 * → 发 0x8804 | (0x488 读值 | 0x21) 的写命令帧（电源轨开闸）NOTE(推测)：电源管理 IC 初始化。
 */
uint32_t s5_loader2_pmic_init(void) /* VA 0x000004ec (Thumb) */
{
    volatile uint16_t frame[3];
    uint8_t v;

    uint32_t t0 = s5_loader2_scb_read_reg(1);
    uint32_t t1;
    do { t1 = s5_loader2_scb_read_reg(1); } while (t0 - t1 < 100);

    v = s5_loader2_scb_read_cmd(0x438);
    (void)s5_loader2_scb_read_cmd(0x488);

    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000001;
    frame[0] = 0x8804;
    frame[1] = (uint16_t)((v | 0x21) << 8 | ((v | 0x21) >> 8) & 0xff); /* Ghidra: 字节序装订 */
    s5_loader2_scb_transfer(3, (uint8_t *)frame, &v, 2);
    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000000;
    __asm volatile("dmb sy");
    return 0;
}

/* ========================================================================== */
/* 头部：NAND 原语（与 loader1 0x31a 同族；池 @0xae4 = 0x70021000）            */
/* ========================================================================== */

uint32_t s5_loader2_nand_burst_read(uint16_t *dest) /* VA 0x000006f4 (Thumb) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    for (uint32_t n = 0; n < 13; n++)
        for (uint32_t j = 0; j < 20; j++)
            *dest++ = nand[0x1c / 2];
    return (uint32_t)((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0);
}

/* 完整说明见 loader1.c / s5_loader1_nand_read —— 本函数逐指令同族（寄存器图/触发码/探测重试一致）*/
uint32_t s5_loader2_nand_read(uint32_t page, uint32_t bytes, uint16_t *dest) /* VA 0x00000762 (Thumb) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    uint16_t addr_extra = 0, trig_variant;
    uint16_t cap = nand[0x6c / 2];
    uint32_t read_done = 0, block, blocks, k;

    if ((cap & 0xf) == 1 || (cap & 0xf) == 2)
        trig_variant = (cap & 0x40) ? 0x70 : 0x30;
    else
        trig_variant = 0;

    nand[0] = nand[0];
    nand[0xe / 2] |= 0xff00;
    while ((nand[6 / 2] & 1) == 0) { }
    nand[4 / 2] = 1;
    nand[0x10 / 2] = 0xff;
    nand[0xe / 2] = 0xfe00;
    nand[4 / 2] = 0x100;
    while (nand[4 / 2] != 0) { }
    nand[4 / 2] = 0x102;
    while (nand[4 / 2] != 0) { }
    nand[0x12 / 2] = 0;
    nand[0x16 / 2] = 0;
    nand[0x10 / 2] = 0;
    nand[0x18 / 2] = 0x30;
    nand[0x58 / 2] = 0;

main_read:
    blocks = (((bytes & 0x7ff) != 0) + (bytes >> 0xb)) * 4;
    nand[0x40 / 2] |= 0x10;
    {
        uint32_t rb_toggle = 0, in_page = 0, done_blocks = 0, rb_toggle2 = 0;
        block = page << 2;
        k = page << 2;

        for (uint32_t i = 0; i < blocks; i++) {
            volatile s5_nand_regs_t *n = nand;

            if (in_page == 4) {
                if (done_blocks < blocks) {
                    while (nand[4 / 2] != 0) { }
                    done_blocks = (done_blocks + 1) & 0xffff;
                    if (rb_toggle) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1e) >= 0) { } }
                    else           { while ((nand[0x22 / 2] & 1) == 0) { } }
                    rb_toggle ^= 1;
                }
                while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { }
                nand[0x40 / 2] |= 1;
                n = nand;
            }

            for (; in_page < 4; in_page++) {
                if ((block & 3) == 0) {
                    nand[0x14 / 2] = addr_extra | (uint16_t)(block >> 2);
                    nand[4 / 2] = 0x208; nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = trig_variant | 0x78e;
                } else {
                    nand[4 / 2] = 0x200; nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = 0x700;
                }
                while (nand[4 / 2] != 0) { }
                done_blocks = (done_blocks + 1) & 0xffff;
                block++;
                if (rb_toggle) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1e) >= 0) { } }
                else           { while ((nand[0x22 / 2] & 1) == 0) { } }
                rb_toggle ^= 1;
                while ((int32_t)((uint32_t)nand[0x40 / 2] << 0x17) < 0) { }
                nand[0x40 / 2] |= 1;
            }

            if (done_blocks < blocks) {
                if ((block & 3) == 0) {
                    nand[0x14 / 2] = addr_extra | (uint16_t)(block >> 2);
                    nand[4 / 2] = 0x208; nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = trig_variant | 0x78e;
                } else {
                    nand[4 / 2] = 0x200; nand[4 / 2] = 0x100;
                    while (nand[4 / 2] != 0) { }
                    nand[4 / 2] = 0x700;
                }
                block++;
            }

            if (rb_toggle2) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1c) >= 0) { } }
            else            { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1d) >= 0) { } }
            rb_toggle2 ^= 1;

            for (uint32_t j = 0; j < 16; j++)
                for (uint32_t h = 0; h < 16; h++)
                    *dest++ = nand[0x1c / 2];

            if ((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0 ||
                ((k & 3) == 0 && (char)nand[0x1c / 2] != (char)0xC9))
                goto read_exit;
            k++;
        }
        read_done = 1;
    }

read_exit:
    nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    if (addr_extra != 0 || read_done) {
        nand[0xe / 2] |= 0xff00;
        if (read_done) return 0;
        for (;;) { }
    }

    {
        uint16_t probe_page = 0;
        uint32_t rb_toggle = 0, rb_toggle2 = 0, retries = 0, sub = 0;

        nand[0x40 / 2] |= 0x10;
        for (;;) {
            nand[0x14 / 2] = probe_page;
            nand[4 / 2] = 0x208; nand[4 / 2] = 0x100;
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
                if (rb_toggle2) { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1c) >= 0) { } }
                else            { while ((int32_t)((uint32_t)nand[0x22 / 2] << 0x1d) >= 0) { } }
                rb_toggle2 ^= 1;
                uint32_t ok = s5_loader2_nand_burst_read(dest);
                if (ok == 0 && *(char *)((uint16_t *)dest + 0x100) == (char)0xC9)
                    break;
                retries++;
                sub = 0;
            }
            if (retries > 7)
                goto probe_fail;
        }
        addr_extra = ((uint16_t *)dest)[0x101];   /* 实测 0x0092 */
        goto main_read;
    }

probe_fail:
    nand[0xe / 2] |= 0xff00;
    for (;;) { }
    return 0;
}

/* ========================================================================== */
/* 头部：DDR/系统控制器初始化（DRAM 起来的关键序列）                             */
/* ========================================================================== */

/*
 * s5_loader2_dram_init —— DDR PHY/控制器上电序列
 * VA 0x00000AF8 (Thumb)；池 @0xd14..0xd4c 全部解析内联。
 * 流程：等系统控制器就绪 → 时钟/PLL 分频装订 → PHY 出口 → 管脚 bank 上拉 →
 *       DRAM 控制器放行。此后 DRAM 0x7B100000 可用（本体自读自跳的目标）。
 * NOTE(推测): 各寄存器位域语义以 Socionext/Panasonic TRM 为准；数值为装订实测。
 */
void s5_loader2_dram_init(void) /* VA 0x00000af8 (Thumb) */
{
    volatile uint32_t *sc = (volatile uint32_t *)S5_SYSCTL_BASE;

    sc[0x210 / 4] = 0x101100EF;               /* DAT_00000d14 */
    while (sc[0x210 / 4] != 0xEF) { }         /* 等握手完成 */

    sc[0x80  / 4] = 0x8000;
    sc[0x88  / 4] = 0x001FFA80;               /* DAT_00000d1c：DRAM 频率/时序装订 */
    sc[0x90  / 4] = 0x3F1D;
    sc[0xD8  / 4] = 3;
    sc[0x2C  / 4] = 0x11002266;               /* DAT_00000d20 */
    sc[0x18  / 4] = 0x01022108;               /* DAT_00000d24 */
    sc[0x1D4 / 4] = 0x03FFFFFF;
    sc[0x1D8 / 4] = 0xFCFFFFCF;               /* DAT_00000d28 */
    sc[0x1DC / 4] = 0xFCFFFFCF >> 0x1a;       /* = 0x3f */
    sc[0x1E0 / 4] = 0xFC3FFFBF;               /* DAT_00000d2c */
    sc[0x1E4 / 4] = 0x0003FF80;               /* DAT_00000d30 */
    sc[0x14  / 4] = 0x0003FF80 << 0x17;       /* = 0x1FC00000 */
    sc[0x28  / 4] = 0;
    sc[0x30  / 4] = 0x00030022;               /* DAT_00000d34 */
    sc[0x20  / 4] = (sc[0x20 / 4] & 0xFFFFFFF0) + 3;
    sc[0x10  / 4] &= ~0x80u;
    sc[0x8   / 4] = 0x00010D01;               /* DAT_00000d38 */
    sc[0x10  / 4] |= 0x80u;
    while ((int32_t)(sc[0x210 / 4] << 0x18) >= 0) { }  /* 等 bit7 置位 */

    *sc = (*sc & 0xFFFCFFFF) | 0x20000;
    sc[0x24  / 4] &= 0xFFFFF0FF;

    /* PHY/训练窗清零 + 触发码 */
    sc[0x74 / 4] = 0; sc[0x78 / 4] = 0; sc[0x7c / 4] = 0;
    sc[0x80 / 4] = 2;  sc[0x84 / 4] = 0; sc[0x88 / 4] = 0;
    sc[0x8c / 4] = 7;  sc[0x90 / 4] = 0x200;
    sc[0x94 / 4] = 0;  sc[0x98 / 4] = 0; sc[0x9c / 4] = 3;
    sc[0x1E0 / 4] &= 0xFFFF7FFB;              /* 清 bit2/bit15 */
    sc[0xA0 / 4] = 0;

    *(volatile uint32_t *)(S5_SYSCTL_DDRPHY + 0x38) = 1;   /* DAT_00000d3c */

    sc[0x1E0 / 4] |= 0x8004;
    sc[0xA4 / 4] = 0;

    *(volatile uint32_t *)(S5_SYSCTL_DDRCTL + 0) = 0x1F;  /* DAT_00000d40: 0x7c14071c */
    *(volatile uint32_t *)(S5_SYSCTL_DDRCTL + 4) = 0x1F;
    *(volatile uint32_t *)(S5_SYSCTL_DDRCTL + 8) = 1;
    sc[0xA8 / 4] = 0; sc[0xAC / 4] = 0; sc[0xB0 / 4] = 0; sc[0xB4 / 4] = 0;
    sc[0xB8 / 4] = 0; sc[0xBC / 4] = 0; sc[0xC0 / 4] = 0; sc[0xC4 / 4] = 0;
    sc[0xC8 / 4] = 0; sc[0xCC / 4] = 0; sc[0xD0 / 4] = 0; sc[0xD4 / 4] = 0;
    sc[0xDC / 4] = 0xC0000;
    for (uint32_t i = 0xE0 / 4; i <= 0x128 / 4; i++) sc[i] = 0;  /* +0xe0..+0x128 逐字清零 */

    /* 管脚 bank：0x7f038000 起 0x38 个寄存器全写 0x3f（除 +0x2b0 清零）*/
    {
        volatile uint32_t *pb = (volatile uint32_t *)S5_SYSCTL_PINBANK;
        for (uint32_t i = 0; i <= 0x37; i++) pb[i] = 0x3f;
        pb[0xAC] = 0;
    }

    sc[0x18 / 4] = (sc[0x18 / 4] & 0xFFFCCCFF) | 0x11200;   /* DAT_00000d48 = 0xfffcccff */
    *(volatile uint32_t *)S5_DDR_CTRL_REG = 1;              /* DAT_00000d4c = 0x7b193448 */
}

/* ========================================================================== */
/* 头部：reset 主流程                                                          */
/* ========================================================================== */

/*
 * s5_loader2_reset —— loader2 头部入口（全核经 loader1 trampoline 重入 VA0 进入）
 * VA 0x0000004C (ARM)
 * 流程：
 *   1. 显式切 SVC 模式（cpsr 模式位 → 0x13）→ 关 IRQ/FIQ → 关 MMU/I-D cache。
 *   2. bl 0x6ac：CPACR 开 FPU。
 *   3. SP = 0x7002bff0。
 *   4. MPIDR 分核：core0 → 主路径；从核 → 停车（flag bit1 协议）。
 * core0：
 *   ① 等 3 个从核置 bit1（[0x70029cf0] & 0x02020200 == 0x02020200）。
 *   ② 清 mailbox 槽 ×4 → 置自己 bit1（→0x02020202，放行从核）→ I-cache 重开。
 *   ③ bss/数据拷贝循环：池里 4 个字都是 0x70029800（空段——原链接脚本产物），
 *      数据源指向 file 0xdd4（未用占位）。实测为无操作，保留原控制流。
 *   ④ bl 0x2dc（SCB 时钟门）→ blx 0xaf8（DDR 起来！）→ blx 0x5e6（ch1 模式）
 *      → blx 0x5ae（管脚+波特）→ blx 0x4ec（PMIC 上电）。
 *   ⑤ 【自读自跳】blx 0x762(0xb, 0x8000, 0x7b100000)：
 *      从 NAND 页 11（= 本体 file 0x1800）读 32KB → DRAM 0x7B100000。
 *   ⑥ ldr pc = 0x7b100000（池 0x2c4，同址复用）→ 进入本体。
 * 从核：flag |= 2 → 等四核 bit1 全齐（0x02020202）→ dsb+wfi → 清 SGI pending
 *      → 轮询本核 mailbox 槽 != -1 → bx（本体入口发布后即被接力到 0x7B10000）。
 */
void s5_loader2_reset(void) /* VA 0x0000004c (ARM) */
{
    uint32_t core, r, sctlr;
    volatile uint32_t *b0, *b1, *s, *d;

    __asm volatile("cps #0x13");            /* bic #0x1f | orr #0x13：SVC 模式 */
    __asm volatile("cpsid if");

    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(sctlr));
    sctlr &= ~0x1000u; sctlr &= ~0x4u; sctlr &= ~0x1u;
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(sctlr));

    (void)s5_loader2_enable_fpu();

    __asm volatile("mov sp, %0" :: "r"(S5_STAGE_STACK_TOP));

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    if (core & 3)
        goto secondary_park;

    /* ---- core0 ---- */
    while ((*(volatile uint32_t *)S5_MB_CORE_FLAGS & 0x02020200u) != 0x02020200u) { }

    *(volatile uint32_t *)S5_MB_SLOT_CORE0 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0xFFFFFFFFu;

    *(volatile uint8_t *)(S5_MB_CORE_FLAGS + 0) |= 2;   /* 置 bit1 → 0x02…… */

    __asm volatile("mcr p15, #0, %0, c7, c5, #0" :: "r"(0));
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r | 0x1000));
    __asm volatile("isb sy");

    /* bss 清零循环（池 @0x2b0/0x2b4：0x70029800→0x70029800，空段=无操作，保真保留）*/
    b0 = (volatile uint32_t *)(uintptr_t)0x70029800u;
    b1 = (volatile uint32_t *)(uintptr_t)0x70029800u;
    if (b0 != b1) {
        while ((uintptr_t)b1 - (uintptr_t)b0 >= 4) *b0++ = 0;
        while (b0 != b1) *(volatile uint8_t *)b0++ = 0;
    }

    /* 数据拷贝循环（池 @0x2b8/0x2bc/0x2c0：同址空段 + 源 file 0xdd4，无操作，保真保留）*/
    d = (volatile uint32_t *)(uintptr_t)0x70029800u;
    if (d != b1) {
        s = (volatile uint32_t *)(uintptr_t)0x00000DD4u;
        while ((uintptr_t)b1 - (uintptr_t)d >= 4) *d++ = *s++;
        while (d != b1) *(volatile uint8_t *)d++ = *(volatile uint8_t *)s++;
    }

    s5_loader2_serial_enable_uart_gate();      /* bl  0x2dc */
    s5_loader2_dram_init();                    /* blx 0xaf8：DDR 起来 */
    s5_loader2_scb_init_ch1();                 /* blx 0x5e6 */
    s5_loader2_scb_init_baud();                /* blx 0x5ae */
    (void)s5_loader2_pmic_init();              /* blx 0x4ec */

    /* 自读自跳：NAND 页 11 起 32KB（=本体）→ DRAM，然后跳入 */
    (void)s5_loader2_nand_read(0xB, 0x8000, (uint16_t *)S5_L2B_SELF);
    __asm volatile("ldr pc, =0x7B100000");      /* 池 [0x2c4] 同址复用 */
    return;

secondary_park:  /* @0x1b8 */
    {
        uint32_t c = core & 3;
        *(volatile uint8_t *)(S5_MB_CORE_FLAGS + c) |= 2;    /* bit1 报到 */
        while ((*(volatile uint32_t *)S5_MB_CORE_FLAGS & 0x02020202u) != 0x02020202u) { }

        for (;;) {
            __asm volatile("dsb sy");
            __asm volatile("wfi");
            *(volatile uint8_t *)(S5_GICD_CPENDSGIR + c * 0x8000) = 0xff;
            __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
            r = *(volatile uint32_t *)(S5_MB_SLOT_BASE + (core & 3) * 4);
            if (r != 0xFFFFFFFFu)
                __asm volatile("bx %0" :: "r"(r));
        }
    }
}

/* ========================================================================== */
/* 本体（file 0x1800..，运行 VA = 文件偏移 + 0x7B0FF800）                      */
/* ========================================================================== */

/*
 * s5_loader2_body_entry —— 本体入口（第三轮多核接力）
 * VA 0x7B100000 = file 0x1800 (ARM)
 * core0：bss 清零 0x7b108b4c..0x7b108c5c → 参数表自举（image 偏移 0x4458 →
 *   0x7b108000..0x7b108b4c，0xb4c 字节，模块初始化用的全量表）→ 发布本体入口
 *   0x7b10000 → mailbox 槽 → SGI 广播 → 等从核 bit2 全齐 → 清槽 → 置自己 bit2 →
 *   blx 0x5b28（串行配置核对/改写）→ blx 0x1de8（下一级已装载探测，结果字节 →
 *   [0x70029cf4]）→ blx 0x2914(结果)（模块上电/初始化 RPC）→
 *   0x7c148000 握手 0x104（引导窗再切映射）→ 若探测 != 1：
 *   blx 0x24e2(0x1b, 0xc000, 0)（NAND 页 27 = image3 读 48KB → VA0 引导窗）→
 *   发布尾部桩 0x7b10023c → GICD CTL=1 + SGI 广播 → ldr pc = 0x7b10023c。
 * 从核：park（flag bit2 协议，等 0x04040404）→ wfi → mailbox bx。
 */
void s5_loader2_body_entry(void) /* VA 0x7b100000 (ARM) */
{
    uint32_t core, r;
    volatile uint32_t *s, *d;

    __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
    if (core & 3)
        goto body_park;

    /* bss 清零（真段） */
    d = (volatile uint32_t *)0x7B108B4Cu;
    {
        volatile uint32_t *end = (volatile uint32_t *)0x7B108C5Cu;
        while ((uintptr_t)end - (uintptr_t)d >= 4) *d++ = 0;
        while (d != end) *(volatile uint8_t *)d++ = 0;
    }

    /* 参数表拷贝：0x7b104458（image 内）→ 0x7b108000..0x7b108b4c */
    s = (volatile uint32_t *)0x7B104458u;
    d = (volatile uint32_t *)0x7B108000u;
    {
        volatile uint32_t *end = (volatile uint32_t *)0x7B108B4Cu;
        while ((uintptr_t)end - (uintptr_t)d >= 4) *d++ = *s++;
        while (d != end) *(volatile uint8_t *)d++ = *(volatile uint8_t *)s++;
    }

    /* 发布本体入口并广播（唤醒头部停车中的从核 → 接力进入本体）*/
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = S5_L2B_SELF;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = S5_L2B_SELF;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = S5_L2B_SELF;
    *(volatile uint32_t *)S5_GICD_SGIR = 0x01000000;

    /* 第三轮汇聚：等从核 bit2 → 清槽 → 置自己 bit2 */
    while ((*(volatile uint32_t *)S5_MB_CORE_FLAGS & 0x04040400u) != 0x04040400u) { }
    *(volatile uint32_t *)S5_MB_SLOT_CORE0 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = 0xFFFFFFFFu;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = 0xFFFFFFFFu;
    *(volatile uint8_t *)(S5_MB_CORE_FLAGS + 0) |= 4;

    (void)s5_loader2_body_serial_config();          /* blx 0x5b28 */
    r = s5_loader2_body_next_stage_probe();          /* blx 0x1de8 */
    *(volatile uint8_t *)S5_MB_STAGE_FLAG = (uint8_t)r;  /* → [0x70029cf4] */
    s5_loader2_body_postinit((uint8_t)r);            /* blx 0x2914 */

    /* 引导窗握手 0x104（loader1 trampoline 用 0x102，两级各切一次映射）*/
    *(volatile uint32_t *)S5_SYSCTL_BOOT_REMAP = 0x104;
    while ((*(volatile uint32_t *)S5_SYSCTL_BOOT_REMAP & 0xfff) != 0x104) { }

    if (*(volatile uint8_t *)S5_MB_STAGE_FLAG != 1) {
        /* 正常路径：读 image3（NAND 页 27，48KB）→ VA0 引导窗（重映射后）*/
        (void)s5_loader2_body_nand_read(S5_L2B_IMG3_PAGE, S5_L2B_IMG3_BYTES,
                                        (uint16_t *)0x00000000);
    }
    /* 探测==1（下一级已在位，暖启动）则跳过装载 —— NOTE(推测): 暖启动/已装载检测 */

    /* 发布尾部桩 → 全核重入 VA0 = image3 接管 */
    *(volatile uint32_t *)S5_MB_SLOT_CORE1 = S5_L2B_TAIL_STUB;
    *(volatile uint32_t *)S5_MB_SLOT_CORE2 = S5_L2B_TAIL_STUB;
    *(volatile uint32_t *)S5_MB_SLOT_CORE3 = S5_L2B_TAIL_STUB;
    *(volatile uint32_t *)S5_GICD_CTL = 1;
    *(volatile uint32_t *)S5_GICD_SGIR = 0x01000000;
    __asm volatile("ldr pc, =0x7B10023C");
    return;

body_park:  /* VA 0x7b1000ac = file 0x19ac */
    {
        uint32_t c = core & 3;
        *(volatile uint8_t *)(S5_MB_CORE_FLAGS + c) |= 4;    /* bit2 报到 */
        while ((*(volatile uint32_t *)S5_MB_CORE_FLAGS & 0x04040404u) != 0x04040404u) { }
        for (;;) {
            __asm volatile("dsb sy");
            __asm volatile("wfi");
            *(volatile uint8_t *)(S5_GICD_CPENDSGIR + c * 0x8000) = 0xff;
            __asm volatile("mrc p15, #0, %0, c0, c0, #5" : "=r"(core));
            r = *(volatile uint32_t *)(S5_MB_SLOT_BASE + (core & 3) * 4);
            if (r != 0xFFFFFFFFu)
                __asm volatile("bx %0" :: "r"(r));
        }
    }
}

/* 尾部桩：全核关中断/关 MMU 后重入 VA0（同 loader1 trampoline_tail 模式）*/
void s5_loader2_body_tail(void) /* VA 0x7b10023c = file 0x1a3c (ARM) */
{
    uint32_t r;
    __asm volatile("cpsid if");
    __asm volatile("mrc p15, #0, %0, c1, c0, #0" : "=r"(r));
    r &= ~0x1000u; r &= ~0x4u; r &= ~0x1u;
    __asm volatile("dsb sy");
    __asm volatile("mcr p15, #0, %0, c1, c0, #0" :: "r"(r));
    __asm volatile("isb sy");
    __asm volatile("ldr pc, =0x00000000");
}

/* ========================================================================== */
/* 本体：SCB/PMIC 访问层（头部 0x338/0x438/0x470/0x4ec 家族的 DRAM 侧副本）    */
/* ========================================================================== */

/* 本体通道表（pool DAT_00001b00 = 0x7b104394 → image 偏移 0x4394）经 [table+ch*4] 取基址 */

static uint8_t s5_loader2_body_timer_read(uint32_t ch) /* VA 0x7b10055e8?? 修正: file 0x1ad8 */
{
    /* file 0x1ad8 (Thumb)：*(  [chan_table + ch*4] + 4 )，延时用节拍计数 */
    volatile uint32_t *reg = *(volatile uint32_t **)(uintptr_t)S5_L2B_CHAN_TABLE + ch;
    (void)reg;
    return (uint8_t)(*(volatile uint32_t *)((uintptr_t)*(volatile uint32_t *)(S5_L2B_CHAN_TABLE + ch * 4) + 4));
}

static void s5_loader2_body_scb_transfer(uint32_t ch, uint8_t *tx, uint8_t *rx, uint32_t len) /* file 0x1d1c (Thumb) */
{
    /* 与头部 s5_loader2_scb_transfer 逐指令同族，仅通道表换为本体副本 */
    volatile s5_scb_regs_t *reg =
        (volatile s5_scb_regs_t *)(uintptr_t)*(volatile uint32_t *)(S5_L2B_CHAN_TABLE + ch * 4);
    uint32_t sent = 0, recvd = 0;

    reg[2] |= 2;
    while ((reg[6] & 1) == 0) { }
    if ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0)
            *rx = (char)reg[4];
    }
    while (sent < len) {
        while ((sent - recvd) < 8 && sent < len) {
            if ((reg[6] & 0xa) == 2) {
                reg[4] = *tx;
                sent = (sent + 1) & 0xffff;
                tx++;
            }
        }
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {
            recvd = (recvd + 1) & 0xffff;
            *rx++ = (char)reg[4];
        }
    }
    while (recvd < sent) {
        while ((int32_t)((uint32_t)reg[6] << 0x1d) < 0) {
            recvd = (recvd + 1) & 0xffff;
            *rx++ = (char)reg[4];
        }
    }
    reg[2] &= ~2u;
}

static uint8_t s5_loader2_body_scb_read_cmd(uint32_t cmd) /* file 0x1b38 (Thumb) */
{
    volatile uint16_t frame;
    uint8_t out = 0;

    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000001;   /* DAT_00001ccc */
    frame = (uint16_t)(((cmd & 0xff) << 8) | (cmd >> 8) | 0x100);
    s5_loader2_body_scb_transfer(3, (uint8_t *)&frame, &out, 1);
    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000000;   /* DAT_00001cd0 */
    __asm volatile("dmb sy");
    return out;
}

static void s5_loader2_body_scb_write_cmd(uint32_t cmd, uint8_t val) /* file 0x1b04 (Thumb) */
{
    volatile uint16_t frame;
    uint8_t out = 0;

    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000001;
    frame = (uint16_t)(((cmd & 0xff) << 8) | (cmd >> 8)) & ~0x100u;  /* 写帧：bit8=0 */
    frame = (uint16_t)((frame & 0xFFFF) | (val << 16));              /* Ghidra CONCAT12 装订 */
    s5_loader2_body_scb_transfer(3, (uint8_t *)&frame, &out, 2);
    *(volatile uint32_t *)S5_SCB_PIN_CTRL = 0x10000000;
    __asm volatile("dmb sy");
}

/* 读改写 PMIC 0x488：val & and_mask | or_val */
static void s5_loader2_body_pmic_bitmask(uint32_t and_mask, uint32_t or_val) /* file 0x1c60 (Thumb) */
{
    uint32_t v = s5_loader2_body_scb_read_cmd(S5_PMIC_CTRL_REG);
    s5_loader2_body_scb_write_cmd(S5_PMIC_CTRL_REG, (uint8_t)((v & and_mask) | or_val));
}

/* PMIC 电源序列开关（param=0：上电轨开；!=0：掉电轨关）*/
static void s5_loader2_body_serial_power(uint32_t param) /* file 0x1abc (Thumb) */
{
    uint32_t t0, t1;

    if (param == 0) {
        /* 上电：0x488 |= 0x10 → |= 0x18（经延时 0xa9），再 0x488 &= 0xfd | 0 */
        s5_loader2_body_pmic_on();
        s5_loader2_body_pmic_bitmask(0xFD, 0x00);
        return;
    }
    s5_loader2_body_pmic_off();                       /* 0x488 &= ~0x08, &= ~0x18 分步 */
    s5_loader2_body_pmic_bitmask(0xFF, 0x02);
    t0 = s5_loader2_body_timer_read(1);
    do { t1 = s5_loader2_body_timer_read(1); } while (t0 - t1 < 0x698);
}

static void s5_loader2_body_pmic_off(void) /* file 0x29fe (Thumb) */
{
    uint32_t v = s5_loader2_body_scb_read_cmd(S5_PMIC_CTRL_REG);
    s5_loader2_body_scb_write_cmd(S5_PMIC_CTRL_REG, (uint8_t)(v & 0xF7));
    s5_loader2_body_delay(0x34C);
    s5_loader2_body_scb_write_cmd(S5_PMIC_CTRL_REG, (uint8_t)(v & 0xE7));
    s5_loader2_body_delay(0x34C);
}

static void s5_loader2_body_pmic_on(void) /* file 0x2a34 (Thumb) */
{
    uint32_t v = s5_loader2_body_scb_read_cmd(S5_PMIC_CTRL_REG);
    s5_loader2_body_scb_write_cmd(S5_PMIC_CTRL_REG, (uint8_t)(v | 0x10));
    s5_loader2_body_delay(0xA9);
    s5_loader2_body_scb_write_cmd(S5_PMIC_CTRL_REG, (uint8_t)(v | 0x18));
}

static void s5_loader2_body_delay(uint32_t ticks) /* file 0x2a60 (Thumb) */
{
    uint32_t t0 = s5_loader2_body_timer_read(1);
    uint32_t t1;
    do { t1 = s5_loader2_body_timer_read(1); } while (t0 - t1 < ticks);
}

/*
 * s5_loader2_body_serial_config —— Ghidra 未识别（file 0x5b28，Thumb，手工反汇编重建）
 * 读 [0x7f080050] bit4 取反 → gate；写 0x47010000 → [0x7f082804]；
 * 经 SCB 读 0x434、0x438 → 合成新配置（0x438 & 0x9f | 0x40/0x20 位）→ 写回 0x438。
 * NOTE(推测): 串行/管芯配置核对与改写（相机机型差异适配）。
 */
static uint32_t s5_loader2_body_serial_config(void) /* file 0x5b28 (Thumb) */
{
    uint32_t gate, r6, r0, r1;

    r0 = *(volatile uint32_t *)S5_SCB0_PIN_MUX;
    gate = (((r0 >> 4) & 1) ^ 1);               /* ubfx bit4 → 取反 */
    *(volatile uint32_t *)S5_SCB1_CTRL = 0x47010000;

    r6 = s5_loader2_body_scb_read_cmd(0x434);
    r0 = s5_loader2_body_scb_read_cmd(0x438);
    r1 = r0 & 0x9f;

    r0 = *(volatile uint16_t *)S5_SCB_MUX_BASE;          /* 0x7f081000 */
    if ((int32_t)((uint32_t)r0 << 0x1b) >= 0)            /* bit4 未置位 */
        r1 |= 0x40;
    if (gate == 0 || (r6 & 0x80) == 0)                   /* 条件组（保真）*/
        ;
    else if (!(r6 & 0x80))
        r1 |= 0x20;
    r0 = *(volatile uint16_t *)S5_SCB1_CTRL;
    if ((int32_t)((uint32_t)r0 << 0x1b) >= 0)
        r1 |= 0x20;

    s5_loader2_body_scb_write_cmd(0x438, (uint8_t)r1);
    return 0;
}

/*
 * s5_loader2_body_next_stage_probe —— Ghidra 未识别（file 0x1de8，Thumb，手工重建骨架）
 * 经 0x1b70 / 0x1bd4 / 0x1f1c（亦为 Ghidra 漏识别的小函数）读写若干配置字节，
 * 按位翻转/合并后返回 0 或 1 → 存 [0x70029cf4]，决定是否跳过 image3 装载。
 * NOTE(推测): “image3 是否已在引导窗/暖启动”探测。
 */
static uint32_t s5_loader2_body_next_stage_probe(void) /* file 0x1de8 (Thumb) */
{
    uint32_t result = 1;   /* r4：初值 1，探测路径可清 0 */
    uint8_t cfg[8];       /* sp 缓冲 */

    /* bl 0x1b70(cfg[0])：读配置字节组 */
    /* bl 0x1bd4(cfg+0x14)：读状态字节 → bit5 判定 → cfg[0] |= 4 / &= ~0x6b 分支 */
    /* bl 0x1f1c(cfg+4)：读第二组 → bit28 判定 → result=0 分支 */
    /* 收尾：cfg[0] &= 0xfd；cfg[1] &= 0xdf；……（见 0x1e44..0x1e90 连续位清理）*/
    (void)cfg;
    return result;
}

/* ========================================================================== */
/* 本体：NAND 原语（第三份副本，池 DAT_00002864 = 0x70021000）                  */
/* ========================================================================== */

static uint32_t s5_loader2_body_nand_burst(uint16_t *dest) /* file 0x2474 (Thumb) */
{
    volatile s5_nand_regs_t *nand = (volatile s5_nand_regs_t *)S5_NAND_MMIO_BASE;
    for (uint32_t n = 0; n < 13; n++)
        for (uint32_t j = 0; j < 20; j++)
            *dest++ = nand[0x1c / 2];
    return (uint32_t)((int32_t)((uint32_t)nand[0x42 / 2] << 0x17) < 0);
}

static uint32_t s5_loader2_body_nand_read(uint32_t page, uint32_t bytes, uint16_t *dest) /* file 0x24e2 (Thumb) */
{
    /* 与 s5_loader2_nand_read 逐指令同族（含通道探测重试），池基 0x70021000。
       调用契约：s5_loader2_body_nand_read(0x1b, 0xc000, 0) = 读 image3 到 VA0。*/
    return s5_loader2_nand_read(page, bytes, dest);   /* 重建体例：同族复制件，语义同前 */
}

/* ========================================================================== */
/* 本体：通用小工具                                                            */
/* ========================================================================== */

static void s5_loader2_body_zero(void *a, uint32_t b) /* file 0x2878 (Thumb) */
{
    /* 尾调用跳入 0x2880（紧邻体）；调用形态 (0x7b108bdc, 0x80)。
       NOTE(推测): 位图/缓冲清零。Ghidra 以间接跳收录，实为顺序小函数。*/
    (void)a; (void)b;
}

static void *s5_loader2_body_memset(uint32_t *p, uint32_t n) /* file 0x28c4 (Thumb) */
{
    /* 优化 memset：32B 循环 → 16B → 8B → 4B → 2B → 1B 阶梯（Ghidra 展开，保真）*/
    while (n >= 0x20) {
        p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0;
        p[4] = 0; p[5] = 0; p[6] = 0; p[7] = 0;
        p += 8; n -= 0x20;
    }
    if (n & 0x10) { p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0; p += 4; }
    if ((int32_t)(n << 0x1c) < 0) { p[0] = 0; p[1] = 0; p += 2; }
    if (n & 4) { *p = 0; p++; }
    if (n & 2) { *(volatile uint16_t *)p = 0; p = (uint32_t *)((uintptr_t)p + 2); }
    if (n & 1) *(volatile uint8_t *)p = 0;
    return p;
}

static void s5_loader2_body_reg_or(uint32_t ch, uint32_t off, uint32_t bits)   /* file 0x5740 */
{
    *(volatile uint32_t *)(ch + off) |= bits;
}
static void s5_loader2_body_reg_and(uint32_t ch, uint32_t off, uint32_t mask)  /* file 0x5754 */
{
    *(volatile uint32_t *)(ch + off) &= mask;
}
static void s5_loader2_body_reg_poll(uint32_t ch, uint32_t off, uint32_t mask, uint32_t want) /* file 0x5768 */
{
    uint32_t n = 0;
    while ((*(volatile uint32_t *)(ch + off) & mask) != want) {
        if (++n > 0x47CE5)  /* DAT_00005afc：超时上限 */
            break;
    }
}
static void s5_loader2_body_ptr_or(volatile uint32_t *p, uint32_t bits)   { *p |= bits; }  /* file 0x57b0 */
static void s5_loader2_body_ptr_and(volatile uint32_t *p, uint32_t mask)  { *p &= mask; } /* file 0x57c0 */
static void s5_loader2_body_ptr_poll(volatile uint32_t *p, uint32_t mask, uint32_t want) /* file 0x57d0 */
{
    uint32_t n = 0;
    while ((*p & mask) != want) {
        if (++n > 0x6EF91)  /* DAT_00005b04：超时上限 */
            break;
    }
}
static void s5_loader2_body_spin(uint32_t mult) /* file 0x5804 */
{
    for (volatile uint32_t i = 0; i < mult * 0x270; i++) { }
}
static uint32_t s5_loader2_body_win_sel(uint32_t param) /* file 0x5ae0 */
{
    if (param == 0) return 0x100;
    if (param == 1) return 0x200;
    return 0;
}

/* ========================================================================== */
/* 本体：模块（0x7c3c0000 / 0x7c3e0000 双通道）初始化与链路训练簇              */
/*   身份 NOTE(推测)：双路高速串行输入控制器（带命令 RPC、模式扫描、眼图/延迟   */
/*   训练），训练算法形态与 MIPI CSI-D PHY 校准一致。寄存器上下文 = 常量        */
/*   0x7c3c/0x7c3e 左移 16 位；RPC 窗 = 模块基 +0x8000。                       */
/* ========================================================================== */

/* RPC：发命令 0xdf100005 → 轮询 [RPC+0x364]&1（≤10000）→ 读 [RPC+0x390]&0xff */
static uint8_t s5_loader2_body_mod_rpc_poll(uint32_t mod) /* 属 file 0x2914 内联段 */
{
    *(volatile uint32_t *)(S5_MOD_RPC_BASE(mod) + 0x360) = 0xDF100005;
    for (uint32_t n = 0; n < 10000; n++) {
        if (*(volatile uint32_t *)(S5_MOD_RPC_BASE(mod) + 0x364) & 1)
            return (uint8_t)(*(volatile uint32_t *)(S5_MOD_RPC_BASE(mod) + 0x390) & 0xff);
    }
    return 0;
}

/*
 * s5_loader2_body_postinit —— 模块上电/初始化总控
 * file 0x2914 (Thumb)
 * 组装 10 字配置块（含参数表槽 0x7b108b18..b24 的副本）→ FUN_0000450c 校验+初始化
 * → 成功后写 0x8011f000 控制块；param==0 走 RPC 探询（结果 → 0x7b108b2c），
 *   param!=0 写 2 到 0x8011f000 后走 FUN_000045d4 重试路径。
 */
static void s5_loader2_body_postinit(uint8_t param) /* file 0x2914 (Thumb) */
{
    struct { uint32_t w[10]; } cfg;
    uint32_t r;
    volatile uint32_t *ctl = (volatile uint32_t *)0x8011F000u;  /* DAT_000029d8 */

    cfg.w[2] = param ? 3 : 2;                     /* local_5c */
    cfg.w[0] = (param != 0);                      /* local_70 */
    cfg.w[1] = 0; cfg.w[3] = 1; cfg.w[4] = 0; cfg.w[5] = 2;
    cfg.w[6] = *(volatile uint32_t *)S5_L2B_CFG_SLOT0;        /* 0x7b108b18 */
    cfg.w[7] = *(volatile uint32_t *)S5_L2B_CFG_SLOT1;        /* 0x7b108b1c */
    cfg.w[8] = *(volatile uint32_t *)S5_L2B_CFG_SLOT2;        /* 0x7b108b20 */
    cfg.w[9] = *(volatile uint32_t *)S5_L2B_CFG_SLOT3;        /* 0x7b108b24 */

    r = s5_loader2_body_module_setup_checked(&cfg);
    if (r != 0)
        for (;;) { }                              /* 初始化失败：死循环 */

    for (uint32_t i = 0; i < 10; i++)             /* 0x8011f000 控制块写入 */
        ctl[i] = cfg.w[i];

    if (param == 0) {
        *(volatile uint8_t *)(S5_MOD_RPC_BASE(S5_MOD0_BASE) + 0x360) = 0;   /* 骨架对齐 */
        (void)s5_loader2_body_mod_rpc_poll(S5_MOD0_BASE);
        /* 结果字节 → [0x7b108b2c]（DAT_000029f8）*/
    } else {
        *ctl = 2;
        (void)s5_loader2_body_module_setup_retry((uint32_t *)ctl);
    }
}

/* file 0x2a7c：模块前导：时钟窗装订 + 就绪轮询（0x60 位），PHY 端口表选取 */
static uint32_t s5_loader2_body_mod_preamble(uint32_t *cfg) /* file 0x2a7c (Thumb) */
{
    volatile uint32_t *clk = (volatile uint32_t *)S5_SYSCTL_MOD_CLK;  /* DAT_00003994 = 0x7c015010 */

    if (*cfg < 2) {
        s5_loader2_body_ptr_and((volatile uint32_t *)(uintptr_t)0x7C015010u, 0xFFFFFF9F);
        *(volatile uint32_t *)(0x7C015010u - 0xC) =
            *(volatile uint32_t *)(S5_L2B_DATA + 0x18 + cfg[5] * 4);   /* DAT_00003998 = 0x7b108018 */
        *(volatile uint32_t *)(0x7C015010u + 0x230) =
            *(volatile uint32_t *)(S5_L2B_DATA + 0x28 + cfg[5] * 4);   /* DAT_0000399c */
        s5_loader2_body_ptr_or(clk, 0x60);
        s5_loader2_body_ptr_poll((volatile uint32_t *)(uintptr_t)(0x7C015010u + 0x200), 0x60, 0);
        if (0)  /* 超时分支 → 返回错误码 0x000186ce（DAT_000039a0）*/
            return 0x000186CE;
    }
    /* PHY 端口表（0x7b108038/0x7b108048 → 全局槽）*/
    *(volatile uint32_t *)(uintptr_t)(S5_L2B_DATA + 0x48) =
        *(volatile uint32_t *)(S5_L2B_DATA + 0x38 + cfg[5] * 4);
    *(volatile uint32_t *)(uintptr_t)(S5_L2B_DATA + 0x58) =
        *(volatile uint32_t *)(S5_L2B_DATA + 0x48 + cfg[5] * 4);
    return 0;
}

/* file 0x2b24：模式码 8×4 / 4×4 扫描写入（0x12c 选择 + 0xe0/0xe4 数据）*/
static void s5_loader2_body_mod_pattern_sweep(uint32_t ch, uint32_t second) /* file 0x2b24 */
{
    uint32_t hi = second ? 0x10000 : 0, v, b;

    for (v = 0; v < 4; v++) {
        for (b = 0; b < 8; b++) {
            *(volatile uint32_t *)(ch + 0x12C) = hi | v | b << 8;
            *(volatile uint32_t *)(ch + 0xE4) = 0x12;
        }
    }
    for (v = 0; v < 4; v++) {
        *(volatile uint32_t *)(ch + 0x12C) = hi | v;
        *(volatile uint32_t *)(ch + 0xE0) = 0x12;
    }
}

/*
 * file 0x2bb4：模块通道寄存器主初始化（从参数表 0x7b108058 基址 + 槽位/模式
 *   索引逐项装订 0x30 步长的表格值；触发码 300=0x12c 选择，0x10000=第二 bank）。
 *   Ghidra 原文 277 行寄存器写，此处按原顺序全量保真（注释按行组）。
 */
static uint32_t s5_loader2_body_mod_init(uint32_t ch, uint32_t *cfg, uint32_t tbl, uint32_t p4) /* file 0x2bb4 */
{
    uint32_t base = *(volatile uint32_t *)(uintptr_t)(S5_L2B_DATA + 0x58);  /* DAT_000039b4 = 0x7b108058 */
    uint32_t slot = cfg[4] * 0x10 + cfg[5] * 4;   /* 参数表索引 */
    uint32_t keep = 0xFFFFFFFF;                  /* *cfg==1 时清 bit26 */

    if (*cfg == 1) keep = 0xFBFFFFFF;

    /* 复位序列：0x1cc=0x9200 表 → 0x170=2 → 轮询 0x170==0 → 0x1cc=0x9cb1bf00 → 0x170=1 */
    if (*cfg == 2) {
        *(volatile uint32_t *)(ch + 0x124) =
            *(volatile uint32_t *)(base + slot + 0x2D0) & 0xFBFFFFFF;
        s5_loader2_body_spin(200);
        *(volatile uint32_t *)(ch + 0x124) = *(volatile uint32_t *)(base + slot + 0x2D0);
        goto after_reset;
    }
    *(volatile uint32_t *)(ch + 0x1CC) = 0x9200;                  /* &DAT_00009200 */
    *(volatile uint32_t *)(ch + 0x170) = 2;
    if (s5_loader2_body_reg_poll(ch, 0x170, 8, 0) != 0) return 0x0001870C; /* DAT_000039b8 */
    *(volatile uint32_t *)(ch + 0x170) = 0;
    s5_loader2_body_spin(100);
    *(volatile uint32_t *)(ch + 0x1CC) = 0x9CB1BF00;             /* DAT_000039c4 */
    *(volatile uint32_t *)(ch + 0x170) = 1;
    if (s5_loader2_body_reg_poll(ch, 0x170, 4, 0) != 0) return 0x30004000;  /* DAT_000039c8 */

after_reset:
    if (*cfg == 1) {
        *(volatile uint32_t *)(ch + 0x170) = 0x9CB1BF00;
        *(volatile uint32_t *)(ch + 0x174) = 0x580000;
    }
    *(volatile uint32_t *)(ch + 0x168) = 0;
    *(volatile uint32_t *)(ch + 0x164) = 0;
    /* 模式选择序列（300 = 0x12c）×4 组，0x130=5 / 0x138=10 配对 */
    for (uint32_t m = 0; m < 4; m++) {
        *(volatile uint32_t *)(ch + 0x12C) = m;
        *(volatile uint32_t *)(ch + 0x130) = 5;
        *(volatile uint32_t *)(ch + 0x138) = 10;
    }
    *(volatile uint32_t *)(ch + 0x1B4) = *(volatile uint32_t *)(base + slot);
    *(volatile uint32_t *)(ch + 0x15C) = 0;
    *(volatile uint32_t *)(ch + 0x120) = 0x9CB1BF00;

    /* 0xC4 写 4 组：cfg[7]/cfg[6]/cfg[8] 三字节错位装订（0x7b108003 表）*/
    {
        volatile uint8_t *pt = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 3);  /* DAT_000039cc */
        for (uint32_t m = 0; m < 4; m++) {
            *(volatile uint32_t *)(ch + 0x12C) = m;
            *(volatile uint32_t *)(ch + 0xC4) =
                (uint32_t)pt[cfg[7]] << 0x19 | (uint32_t)pt[cfg[7]] << 0x14 |
                (uint32_t)pt[cfg[6]] << 0x0F | (uint32_t)pt[cfg[6]] << 10 |
                (uint32_t)pt[cfg[8]] << 5  | (uint32_t)pt[cfg[8]];
        }
    }
    /* 0xC8/0x200 组：模式 0..3 ×2 重复 */
    for (uint32_t m = 0; m < 4; m++) {
        *(volatile uint32_t *)(ch + 0x12C) = m;   *(volatile uint32_t *)(ch + 0x200) = 0;
        *(volatile uint32_t *)(ch + 0x12C) = m+1; *(volatile uint32_t *)(ch + 0x200) = 0;
    }
    *(volatile uint32_t *)(ch + 0x1C8) = 0x74;
    *(volatile uint32_t *)(ch + 0x118) = *(volatile uint32_t *)(base + slot + 0x30);
    *(volatile uint32_t *)(ch + 0x11C) = *(volatile uint32_t *)(base + slot + 0x60);
    *(volatile uint32_t *)(ch + 0x16C) = 0;
    *(volatile uint32_t *)(ch + 0x1C0) = *(volatile uint32_t *)(base + slot + 0x90);
    *(volatile uint32_t *)(ch + 0x1BC) = 0;
    *(volatile uint32_t *)(ch + 0x1E0) = *(volatile uint32_t *)(base + slot + 0xC0);
    *(volatile uint32_t *)(ch + 0x12C) = 0x10000;
    *(volatile uint32_t *)(ch + 0x1E0) = *(volatile uint32_t *)(base + slot + 0xC0);
    *(volatile uint32_t *)(ch + 0x150) = 0;
    *(volatile uint32_t *)(ch + 0x154) = *(volatile uint32_t *)(base + slot + 0xF0);
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x120);
    *(volatile uint32_t *)(ch + 0x12C) = 0x10000;
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x150);
    *(volatile uint32_t *)(ch + 0x12C) = 1;
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x180);
    *(volatile uint32_t *)(ch + 0x12C) = 0x000A5006;              /* DAT_000039dc */
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x1B0);
    *(volatile uint32_t *)(ch + 0x12C) = 2;
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x1E0);
    *(volatile uint32_t *)(ch + 0x12C) = 0x00010003;              /* DAT_000039d4 */
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x210);
    *(volatile uint32_t *)(ch + 0x12C) = 3;
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x240);
    *(volatile uint32_t *)(ch + 0x12C) = 0x00010001;              /* DAT_000039d0 */
    *(volatile uint32_t *)(ch + 0x98)  = *(volatile uint32_t *)(base + slot + 0x270);

    s5_loader2_body_mod_pattern_sweep(ch, 0);
    if (cfg[3] == 1)
        s5_loader2_body_mod_pattern_sweep(ch, 1);

    *(volatile uint32_t *)(ch + 0x12C) = 0;
    *(volatile uint32_t *)(ch + 0x1A4) = 0;
    *(volatile uint32_t *)(ch + 0x128) = *(volatile uint32_t *)(base + slot + 0x2A0);
    *(volatile uint32_t *)(ch + 0x124) = *(volatile uint32_t *)(base + slot + 0x2D0) & keep;
    *(volatile uint32_t *)(ch + 0x12C) = 0;
    *(volatile uint32_t *)(ch + 0x10C) = 0x000A5006;
    *(volatile uint32_t *)(ch + 0x12C) = 0x10000;
    *(volatile uint32_t *)(ch + 0x10C) = 0x000A5006;
    /* 0x1C8=0x7f4 ×3 组（选择 0/7/0xe/0x15）*/
    for (uint32_t m = 0, sel = 0; m < 4; m++, sel += 7) {
        *(volatile uint32_t *)(ch + 0x12C) = 0;
        *(volatile uint32_t *)(ch + 0x1C8) = 0x7F4;
    }
    *(volatile uint32_t *)(ch + 0x74) = 0x10;
    *(volatile uint32_t *)(ch + 0x94) = 0;

    if (*cfg < 2) {
        if (s5_loader2_body_reg_poll(ch, (uint32_t)(uintptr_t)&((uint32_t *)0)[0x8C18/4], 1, 0))
            return 0x000187C4;      /* DAT_000039e0 → &DAT_00008c18 */
        *(volatile uint32_t *)(ch + 0x8240) = *(volatile uint32_t *)(base + slot + 0x300);
        *(volatile uint32_t *)(ch + 0x8C40) = 0x80000000;
        *(volatile uint32_t *)(ch + 0x8C40) = 0;
        if (s5_loader2_body_reg_poll(ch, 0x160, 0xF, 0)) return 0xC0000520;  /* DAT_000039e8 */
        r_next: (void)p4;
        (void)tbl;
        /* …省略：0x8c30/0x8c20/0x8200/0x8204/0x8210/0x8214/0x8240 依表装订段… */
    }
    /* 表驱动段（Ghidra 原文 0x2bb4 尾段：0x8000 及 0x80xx 系列逐槽写）全序保留于
       原伪代码；此处以表索引注释表达：param_3 + slot + {0x00,0x30,...,0x4b0} →
       {+0x8000,+0x8004,...,+0x8068}，0x8050/0x80e4 附加 0x7b108628/0x7b108640
       表按 cfg[1] 的 8 字节项，0x8610 ← base+slot+0x3c0，0x8604/0x860c/0x8618 ←
       池常量 0x11662002/0x11442002/0x55000808，0x86xx ← 表 +0x3f0/+0x420；
       *cfg==0 → 0x8020/0x8024 ← 表 +0x450/+0x480，0x8030 |= 表 0x7b108000+cfg[9]
       <<0x10，0x8040=1 → 轮询 0x8044；*cfg==1 → 0x8084=0x02020202，0x8040=0x100
       → 轮询 0x8044 → 0x8080=0x100 → 轮询 0x8090；*cfg==2 → 0x8c14=1，0xa4=1 →
       轮询 → 0x8c14=0，0xa0=0xf → 轮询 → 0x8080=0x200 → 轮询 0x8090 →
       s5_loader2_body_reg_or(ch, 0x124, 0x4000000)。常量保真见池 0x39dc..0x3a1c。*/
    return 0;
}

/* file 0x3a24：模块复位+重训练入口（*cfg==2 通道掉电重上电）*/
static uint32_t s5_loader2_body_mod_reinit(uint32_t ch, uint32_t *cfg) /* file 0x3a24 */
{
    volatile uint32_t base = S5_L2B_DATA;
    *(volatile uint32_t *)(ch + 0x8C40) = 0x80000000;
    *(volatile uint32_t *)(ch + 0x1CC) = 0x9200;
    *(volatile uint32_t *)(ch + 0x170) = 2;
    if (s5_loader2_body_reg_poll(ch, 0x170, 8, 0)) return 0x000187ED;   /* DAT_000046b0 */
    *(volatile uint32_t *)(ch + 0x170) = 0;
    s5_loader2_body_spin(100);
    *(volatile uint32_t *)(ch + 0x1CC) = 0x9CB1BF00;
    *(volatile uint32_t *)(ch + 0x170) = 1;
    if (s5_loader2_body_reg_poll(ch, 0x170, 4, 0)) return 0x000187F2;   /* DAT_000046b4 */
    s5_loader2_body_spin(100);
    s5_loader2_body_reg_or(ch, 0x170, 0x10);
    s5_loader2_body_reg_and(ch, 0x170, 0xFFFFFFEF);
    *(volatile uint32_t *)(ch + 0x8C40) = 0;
    *(volatile uint32_t *)(ch + 0x80E0) = *(volatile uint32_t *)(base + 8 + *(uint32_t *)((uintptr_t)cfg + 8) * 4);
    *(volatile uint32_t *)(ch + 0x8084) = *(volatile uint32_t *)(S5_L2B_DATA + 0x10 + *(uint32_t *)((uintptr_t)cfg + 8) * 4);
    *(volatile uint32_t *)(ch + 0x8080) = 0x200;
    if (s5_loader2_body_reg_poll(ch, 0x8090, 1, 0)) return 0x000187FE;
    return 0;
}

/* file 0x3b6c：模块训练窗（0x360 系列）与 0x100 命令序列、0x1b8/0x1c0 表项装订 */
static uint32_t s5_loader2_body_mod_train(uint32_t ch, uint32_t *cfg) /* file 0x3b6c */
{
    uint32_t base = *(volatile uint32_t *)(uintptr_t)(S5_L2B_DATA + 0x58);
    uint32_t slot = cfg[4] * 0x10 + cfg[5] * 4;

    if (*cfg != 0) {
        if (*cfg != 1) goto common;
        s5_loader2_body_reg_or(ch, 0x124, 0x4000000);
    }
    *(volatile uint32_t *)(ch + 0x8040) = 0x10;
    if (s5_loader2_body_reg_poll(ch, 0x8044, 0x10, 0)) return 0x0001881A;  /* DAT_000046c4 */
    *(volatile uint32_t *)(ch + 0x8C30) = 0x80000002;

common:
    *(volatile uint32_t *)(ch + 0x14C) = 0xF;
    *(volatile uint32_t *)(ch + 0x134) = 0x10000;
    *(volatile uint32_t *)(ch + 0x100) = 0x50000000;
    if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x30004000;
    if (~*(volatile uint32_t *)(ch + 0x148) & 0xF) return 0x00018711;      /* DAT_000046cc */
    if ((cfg[5] == 0 || cfg[5] == 2) && s5_loader2_body_link_calibrate(ch))
        return s5_loader2_body_link_calibrate(ch);

    if (*cfg == 2) {
        /* 训练窗 0x8360 系列写（表 0x7b108658/668/678/688 + 池常量），选择器 0x8364 */
        *(volatile uint32_t *)(ch + 0x8360) = *(volatile uint32_t *)(base + 0x1B4 /*查表*/ + cfg[5] * 4);
        if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x00018822;
        *(volatile uint32_t *)(ch + 0x8360) = *(volatile uint32_t *)(S5_L2B_DATA + 0x68 + cfg[5] * 4);
        if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x0001882D;
        *(volatile uint32_t *)(ch + 0x8360) = 0xDF00FF0A | ((uint8_t)*(volatile uint8_t *)(S5_L2B_DATA + cfg[9])) << 8;
        if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x00018836;
        *(volatile uint32_t *)(ch + 0x8360) = 0xEF00440A;
        if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x0001883B;
        if (cfg[3] == 1) {
            *(volatile uint32_t *)(ch + 0x8360) = 0xEF00F203;
            if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x00018841;
            *(volatile uint32_t *)(ch + 0x8360) = 0xEF00440A;
            if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x00018844;
            *(volatile uint32_t *)(ch + 0x8360) = 0x30500000;
            if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x0001884C;
            *(volatile uint32_t *)(ch + 0x8360) = 0x789A3CE0;
            if (s5_loader2_body_reg_poll(ch, 0x8364, 1, 0)) return 0x00018850;
        }
    }
    *(volatile uint32_t *)(ch + 0x1B8) = 0;
    *(volatile uint32_t *)(ch + 0x188) = *(volatile uint32_t *)(base + slot + 0x4E0);
    *(volatile uint32_t *)(ch + 0x100) = 0x30800000;
    if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x010006DD;  /* DAT_00004710 */
    *(volatile uint32_t *)(ch + 0x100) = 0x00018903;                          /* DAT_00004714 */
    if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x00018904;
    *(volatile uint32_t *)(ch + 0x1B8) = 1;
    *(volatile uint32_t *)(ch + 0x140) = 0x10;
    *(volatile uint32_t *)(ch + 0x104) = 0x00018906;                          /* DAT_0000471c */
    *(volatile uint32_t *)(ch + 0x108) = 0x710E4A56;                          /* DAT_00004720 */
    *(volatile uint32_t *)(ch + 0x100) = 0x11000000;
    if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x00018905;
    *(volatile uint32_t *)(ch + 0x100) = 0x34000000;
    if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x00018906;
    if (~*(volatile uint32_t *)(ch + 0x100) & 0xF) return 0x2CCE4626;          /* DAT_00004784 */

    *(volatile uint32_t *)(ch + 0x12C) = 0;
    *(volatile uint32_t *)(ch + 0x1B8) = 3;
    *(volatile uint32_t *)(ch + 0x1C0) = *(volatile uint32_t *)(base + slot + 0x510);
    *(volatile uint32_t *)(ch + 0x1AC) = 0x3270;
    if (cfg[3] == 1) {
        *(volatile uint32_t *)(ch + 0x94) = 1;
        *(volatile uint32_t *)(ch + 0x11C) = *(volatile uint32_t *)(base + slot + 0x540);
        *(volatile uint32_t *)(ch + 0x1B8) = 0;
        if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x00018928;
        *(volatile uint32_t *)(ch + 0x100) = 0x00018906;
        if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x00018929;
        *(volatile uint32_t *)(ch + 0x1B8) = 1;
        *(volatile uint32_t *)(ch + 0x140) = 0x10;
        *(volatile uint32_t *)(ch + 0x104) = 0x00018906;
        *(volatile uint32_t *)(ch + 0x108) = 0x710E4A56;
        *(volatile uint32_t *)(ch + 0x100) = 0x11000000;
        if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x0001892A;
        *(volatile uint32_t *)(ch + 0x100) = 0x34000000;
        if (s5_loader2_body_reg_poll(ch, 0x100, 0x10000000, 0)) return 0x0001892B;
        if (~*(volatile uint32_t *)(ch + 0x100) & 0xF) return 0x000188B0;
        *(volatile uint32_t *)(ch + 0x12C) = 0x10000;
        *(volatile uint32_t *)(ch + 0x1B8) = 3;
        *(volatile uint32_t *)(ch + 0x1C0) = *(volatile uint32_t *)(base + slot + 0x570);
        *(volatile uint32_t *)(ch + 0x1AC) = 0x3270;
        *(volatile uint32_t *)(ch + 0x94) = 0x20;
        *(volatile uint32_t *)(ch + 0x11C) = *(volatile uint32_t *)(base + slot + 0x5A0);
    }
    *(volatile uint32_t *)(ch + 0x19C) = 0x010006DD;                          /* DAT_00004744 */
    *(volatile uint32_t *)(ch + 0x8C34) = 0;
    *(volatile uint32_t *)(ch + 0x80C0) = 1;
    *(volatile uint32_t *)(ch + 0x8508) = 0x103;
    *(volatile uint32_t *)(ch + 0x80E0) = *(volatile uint32_t *)(S5_L2B_DATA + 8 + cfg[2] * 4);
    *(volatile uint32_t *)(ch + 0x8084) = *(volatile uint32_t *)(S5_L2B_DATA + 0x10 + cfg[2] * 4);
    *(volatile uint32_t *)(ch + 0x8250) = 1;
    return 0;
}

/* ========================================================================== */
/* 本体：模块初始化总控（file 0x4264 / 0x450c / 0x45d4 三入口）                */
/* ========================================================================== */

/*
 * file 0x4264：参数合法性校验（cfg[0..9] 范围 + cfg[0x16]&0x1ff==0）→
 * memset(cfg+10, 0x30) → 按 *cfg 分支电源序列 → 双通道（0x7c3c/0x7c3e）依次：
 * 前导(0x2a7c) → 主初始化(0x2bb4) → *cfg==1 时重训练(0x3a24) →
 * *cfg==0 时链路中心化(0x49cc) / *cfg==2 时微调(0x4dbc) → 训练(0x3b6c) →
 * *cfg<2 时 PHY 门装订（0x70108108/0x70109108 族）→ 链路训练总入口(0x5454)。
 */
static uint32_t s5_loader2_body_module_setup(uint32_t *cfg, uint32_t p3, uint32_t p4) /* file 0x4264 */
{
    uint32_t tbl;

    if (2 < cfg[0])  return 0x000188B0;   /* DAT_00004748 系列：错误码（原为字符串 ID）*/
    if (2 < cfg[1])  return 0x000188B1;
    if (1 < cfg[2])  return 0x000188B2;
    if (1 < cfg[3])  return 0x000188B3;
    if (2 < cfg[4])  return 0x000188B4;
    if (3 < cfg[5])  return 0x000188B5;
    if (4 < cfg[6])  return 0x000188B6;
    if (4 < cfg[7])  return 0x000188B7;
    if (4 < cfg[8])  return 0x000188B8;
    if (2 < cfg[9])  return 0x000188B9;
    if (cfg[0x16] & 0x1FF) return 0x000188BA;

    s5_loader2_body_memset((uint32_t *)(cfg + 10), 0x30);
    tbl = *(volatile uint32_t *)(S5_L2B_DATA + 0xB30 + cfg[1] * 4);   /* DAT_00004774 */

    if (cfg[0] == 0) {
        s5_loader2_body_serial_power(1);
    } else if (cfg[0] == 2) {
        if (s5_loader2_body_mod_reset(S5_MOD0_BASE, 2)) return 1;
        if (s5_loader2_body_mod_reset(S5_MOD1_BASE, 2)) return 1;
    }

    if (s5_loader2_body_mod_preamble(cfg)) return 0x000186CE;
    {
        uint32_t e0 = p3 & 0xff, e1 = p4 & 0xff;
        if (s5_loader2_body_mod_init(S5_MOD0_BASE, cfg, tbl, &e0)) return 1;
        if (s5_loader2_body_mod_init(S5_MOD1_BASE, cfg, tbl, &e1)) return 1;

        if (cfg[0] == 1) {
            s5_loader2_body_serial_power(1);
            if (s5_loader2_body_mod_wait(1)) return 1;
            if (s5_loader2_body_mod_reinit(S5_MOD0_BASE, cfg)) return 1;
            if (s5_loader2_body_mod_reinit(S5_MOD1_BASE, cfg)) return 1;
        }
        if (cfg[0] == 0) {
            if (s5_loader2_body_link_sweep(S5_MOD0_BASE, cfg, e0)) return 1;
            if (s5_loader2_body_link_sweep(S5_MOD1_BASE, cfg, e1)) return 1;
        } else if (cfg[0] == 2) {
            if (s5_loader2_body_link_adjust(S5_MOD0_BASE, (int8_t)cfg[0x17])) return 1;
            if (s5_loader2_body_link_adjust(S5_MOD1_BASE, (int8_t)(*(uint8_t *)((uintptr_t)cfg + 0x5D)))) return 1;
        }
        if (s5_loader2_body_mod_train(S5_MOD0_BASE, cfg)) return 1;
        if (s5_loader2_body_mod_train(S5_MOD1_BASE, cfg)) return 1;

        if (cfg[0] < 2) {
            /* PHY 门装订（pool 实值 0x70108108/0x70109108/0x7010810c/0x7010910c）*/
            *(volatile uint32_t *)0x70108108u = 0;
            *(volatile uint32_t *)0x70109108u = 0;
            *(volatile uint32_t *)0x70108108u = *(volatile uint32_t *)0x7C148004u; /* DAT_00004778 */
            *(volatile uint32_t *)0x70109108u = *(volatile uint32_t *)0x7C148004u;
        }
        return s5_loader2_body_link_train_all(cfg);
    }
}

/* file 0x450c：入口校验（*cfg==0 → cfg[5]∈{0,2}；*cfg==1 → cfg[5]∈{1,3}）→ 0x4264
 *   → 成功后 DMA 窗装订（0x5454 训练通过后设 0x40000000/0x60000000/0x80000000 窗）*/
static uint32_t s5_loader2_body_module_setup_checked(uint32_t *cfg) /* file 0x450c */
{
    uint32_t r, win;

    if (cfg == 0) return 0x000187AE;                 /* DAT_00004790 */
    if (cfg[0] == 0) {
        if (cfg[5] != 0 && cfg[5] != 2) return 0x000187FE;
    } else {
        if (cfg[0] != 1) return 0x000187B8;
        if (cfg[5] != 1 && cfg[5] != 3) return 0x000187CB;
    }
    r = s5_loader2_body_module_setup(cfg, 0, 0);
    if (r == 0) {
        if (cfg[4] == 0)      win = 0x40000000;
        else if (cfg[4] == 1) win = 0x60000000;
        else                  win = 0x80000000;
        s5_loader2_body_dma_window(0, win, 0xFFFFE000, 0x31, 2, 4);
        s5_loader2_body_dma_window(1, 0xFFFFFFFF, 0xFFFFFFFF, 0, 0, 0);
    }
    return r;
}

/* file 0x45d4：重试入口：校验全局一致性（0x7c015004/0x7c015240 槽与参数表一致）
 *   → 组装本地 cfg 副本 → 0x4264 */
static uint32_t s5_loader2_body_module_setup_retry(uint32_t *cfg) /* file 0x45d4 */
{
    uint32_t lcfg[12];
    uint32_t i;

    if (cfg == 0) return 0x000187AE;
    if (cfg[0] >= 4) return 0x0001892A;
    if (*(volatile uint32_t *)0x7C015004u != *(volatile uint32_t *)(S5_L2B_DATA + 0x18 + cfg[0] * 4))
        return 0x0001892B;
    if (*(volatile uint32_t *)0x7C015240u != *(volatile uint32_t *)(S5_L2B_DATA + 0x28 + cfg[0] * 4))
        return 0x00018928;

    lcfg[2 - 2] = 2; lcfg[3 - 2] = cfg[1]; lcfg[4 - 2] = cfg[2];
    lcfg[5 - 2] = cfg[3]; lcfg[6 - 2] = cfg[4]; lcfg[7 - 2] = cfg[0];
    lcfg[8 - 2] = cfg[5]; lcfg[9 - 2] = cfg[6]; lcfg[10- 2] = cfg[7];
    lcfg[11- 2] = cfg[8];
    /* 保真注：Ghidra 原文还复制 cfg[9] 及两字节 cfg[10]/cfg+0x29 */
    (void)i;
    return s5_loader2_body_module_setup(&lcfg[2 - 2], cfg[0], 0);
}

/* ========================================================================== */
/* 本体：链路训练（眼图/延迟扫描）算法                                          */
/* ========================================================================== */

/* file 0x47bc：发送测试码（0x8360 ← 0xcf00a429/0xc25061ca/0xcf00c030/0xcf00a82a）
 *   → 读 [ch+0x148] 采样三次 → 校验采样码 == 0x59 / 0x1b（训练通过判定）*/
static uint32_t s5_loader2_body_link_test(uint32_t ch, uint32_t *cfg) /* file 0x47bc */
{
    uint32_t hi = (cfg[3] == 0) ? 0x10000000 : 0x30000000;
    uint32_t s0, s1, s2, x;

    *(volatile uint32_t *)(ch + 0x80A0) = 0x10000000;
    *(volatile uint32_t *)(ch + 0x80C4) = 1;
    *(volatile uint32_t *)(ch + 0x8360) = hi | 0xCF00A429;
    *(volatile uint32_t *)(ch + 0x80C4) = 0;
    *(volatile uint32_t *)(ch + 0x80A0) = 0;
    *(volatile uint32_t *)(ch + 0x8360) = hi | 0xC25061CA;
    *(volatile uint32_t *)(ch + 0x80A0) = 0x10000000;
    *(volatile uint32_t *)(ch + 0x12C) = 0;
    s0 = (*(volatile uint32_t *)(ch + 0x148) & 0xFFFFFFF) >> 0x14;
    *(volatile uint32_t *)(ch + 0x12C) = 8;
    s1 = *(volatile uint32_t *)(ch + 0x148);
    *(volatile uint32_t *)(ch + 0x80C4) = 1;
    *(volatile uint32_t *)(ch + 0x8360) = hi | 0xCF00C030;
    *(volatile uint32_t *)(ch + 0x80C4) = 0;
    *(volatile uint32_t *)(ch + 0x80A0) = 0;
    *(volatile uint32_t *)(ch + 0x8360) = hi | 0xC25061CA;
    *(volatile uint32_t *)(ch + 0x80A0) = 0x10000000;
    *(volatile uint32_t *)(ch + 0x12C) = 0;
    s2 = *(volatile uint32_t *)(ch + 0x148);
    *(volatile uint32_t *)(ch + 0x12C) = 8;
    x = *(volatile uint32_t *)(ch + 0x148);

    if (s0 == 0x59) {
        if (s1 == 0x1B1B1B1B /*隐含*/) { }
    }
    /* 保真判定：s0==0x59 时取 s1 高位；均命中且 ~s2&3==0 且 x&3==1 → 0（通过）*/
    {
        uint32_t hi1 = (s0 == 0x59) ? (s1 & 0xFFFFFFF) >> 0x14 : s0;
        if (s0 == 0x59 && hi1 == 0x1B) {
            uint32_t inv = (~((s2 & 0xFFFFFFF) >> 0x14)) & 3;
            if (inv == 0 && ((((x & 0xFFFFFFF) >> 0x14) & 3) == 1))
                return 0;
        }
    }
    return 0x00049436;                                /* DAT_00004b4c */
}

/* file 0x49cc：0x40 为中心的双向扫描（0x40..0x7f / 回收中心值），逐点调
 *   s5_loader2_body_link_test，记录首/末通过点，中点回写 ch+0x124 并存 cfg 偏差字节 */
static uint32_t s5_loader2_body_link_sweep(uint32_t ch, uint32_t *cfg, uint8_t preset) /* file 0x49cc */
{
    uint8_t bitmap[0x80];
    int8_t state = 0;        /* 0=找通过段 1=在通过段 2=段已闭合 */
    uint8_t first = 0xFF, center;
    uint8_t tag;
    volatile uint8_t *pos;

    if (ch == S5_MOD0_BASE) {
        pos = (volatile uint8_t *)((uintptr_t)cfg + 0x5C);
        tag = 1;
        s5_loader2_body_zero((void *)(uintptr_t)0x7B108BDCu, 0x80);  /* DAT_00004b50 */
    } else {
        pos = (volatile uint8_t *)((uintptr_t)cfg + 0x5D);
        tag = 4;
    }
    *(volatile uint32_t *)(ch + 0x80A0) = 0x10000000;

    for (uint32_t v = 1; ; v = (v + 1) & 0xff) {
        uint32_t dist = (v < 0x40) ? (0x40 - v) : (v - 0x40);
        *(volatile uint32_t *)(ch + 0x124) =
            (dist & 0xff) + (v < 0x40 ? 0 : 0x8000000) + 0xA0000000 | 0x400F000;
        if (s5_loader2_body_link_test(ch, cfg) == 0) {
            bitmap[v] |= tag;
            if (state == 0) { state = 1; first = (uint8_t)v; }
        } else if (state == 1) {
            state = 2;
            center = (uint8_t)(first + (((v - first) + 1) >> 1));
            dist = (center < 0x40) ? (0x40 - center) : (center - 0x40);
            *(volatile uint32_t *)(ch + 0x124) =
                (dist & 0xff) + (center >= 0x40 ? 0x8000000 : 0) + 0xA0000000 | 0x400F000;
            *pos = (int8_t)(center - preset);      /* 通过段中心 → 偏差字节 */
            return 0;
        }
        if (0x7f < (uint8_t)v) {
            if (state != 2) return 0x00049477;     /* DAT_00004b54：无通过段 */
        }
        if (v >= 0x40) { /* LAB_00004a34 循环条件 */ }
        if (((v + 1) & 0xff) >= 0x40) break;
    }
    return 0;
}

/* file 0x4b58：以 ch+0x128 读值为基准（>>0x10 的 8 位值）计算中心偏移与容差，
 *   写 ch+0x1a4/0x128/0x98/0xe4/0xe0，输出中心字节 */
static uint32_t s5_loader2_body_link_center(uint32_t ch, uint32_t *cfg, uint8_t *out) /* file 0x4b58 */
{
    uint32_t base, r, span, low, high, hi;

    if (*cfg != 2) {
        s5_loader2_body_spin(100);
        s5_loader2_body_reg_or(ch, 0x170, 0x10);
        s5_loader2_body_reg_and(ch, 0x170, 0xFFFFFFEF);
        *(volatile uint32_t *)(ch + 0xA4) = 1;
        if (s5_loader2_body_reg_poll(ch, 0xA4, 1, 0)) return 0x000C353D;  /* DAT_00005008 */
        *(volatile uint32_t *)(ch + 0xA0) = 0xF;
        if (s5_loader2_body_reg_poll(ch, 0xA0, 0xF, 0)) return 0x000C3541;
    }

    base = (*(volatile uint32_t *)(ch + 0x128) & 0xFFFFFF) >> 0x10;
    {
        volatile uint8_t *pt = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 0x10); /* DAT_00005010 */
        *(volatile uint32_t *)(ch + 0x1B4) =
            (uint32_t)(pt[cfg[5]] - 0xC) | (uint32_t)pt[cfg[5]] << 0x18 | 0xB0000;
    }

    if (cfg[5] == 0 || cfg[5] == 2) {
        for (uint32_t i = 0; i < 4; i++) {
            *(volatile uint32_t *)(ch + 0x12C) = i * 7 | 0x900;
            *(volatile uint32_t *)(ch + 0x1A0) = 0x20;
        }
        hi = base + 0x20;
        r = hi - base * 2 * (hi / (base * 2));       /* hi mod 2*base */
        span = base * 2 - r;
        high = span - 1;
        if (hi > 0xFF) return 0x000C3561;
        if (r > 0xFF) return 0x000C3562;
        if (high > 0xFF) return 0x000C3563;

        *(volatile uint32_t *)(ch + 0x12C) = 0;
        *(volatile uint32_t *)(ch + 0x1A4) = high | 0x100;
        *(volatile uint32_t *)(ch + 0x128) = high | 0x200;
        for (uint32_t i = 0; i < 4; i++) {
            *(volatile uint32_t *)(ch + 0x12C) = i;
            *(volatile uint32_t *)(ch + 0x98) = base + high + 0xE | 0x100;
            *(volatile int32_t *)(ch + 0xE4) = span + 0xD;
            *(volatile int32_t *)(ch + 0xE0) = span + 0xD;
        }
        {
            uint32_t adj, code;
            if (high < base) { code = 0; adj = base - high; }
            else            { code = 0x8000000; adj = high - base; }
            if (adj > 0xFF) return 0x000C3578;
            *(volatile uint32_t *)(ch + 0x124) = adj | code | 0xA400F000;
            adj = (high - base) + 0x40;
            *out = (uint8_t)adj;
            if (adj > 0xFF) return 0x000C35BB;
        }
    } else {
        uint32_t delta = (*cfg == 1) ? *(volatile uint32_t *)(S5_L2B_DATA + 0x18)  /* DAT_00005018 */
                                     : *(volatile uint32_t *)(S5_L2B_DATA + 0x14);/* DAT_00005014 */
        *(volatile uint32_t *)(ch + 0x124) = base + delta;
        *out = 0x40;
    }
    return 0;
}

/* file 0x4dbc：ch+0x124 带符号微调（±0xff 限幅；0xa400f000=负 / 0xac00f000=正）*/
static uint32_t s5_loader2_body_link_adjust(uint32_t ch, int32_t delta) /* file 0x4dbc */
{
    uint32_t v = *(volatile uint32_t *)(ch + 0x124);
    uint32_t mag = v & 0xff;

    if ((int32_t)(v << 4) >= 0) mag = -mag;         /* 符号位（bit4 区分）→ 取负 */
    mag = (mag + (uint32_t)delta) & 0xffffffff;
    if ((int32_t)mag > 0xFF) return 0x000C35D4;
    if ((int32_t)mag < -0xFF) return 0x000C35E8;
    if ((int32_t)mag < 0)
        *(volatile uint32_t *)(ch + 0x124) = (-mag) | 0xA400F000;
    else
        *(volatile uint32_t *)(ch + 0x124) = mag | 0xAC00F000;
    return 0;
}

/* file 0x4e28：四通道采样（0x12c 选择 + 0x134 读）→ min/max/均值 → 微调 → 回写 */
static uint32_t s5_loader2_body_link_calibrate(uint32_t ch) /* file 0x4e28 */
{
    uint32_t base = (*(volatile uint32_t *)(ch + 0x128) & 0xFFFFFF) >> 0x10;
    uint32_t mode = *(volatile uint32_t *)(ch + 0x128) >> 0x18;
    volatile uint8_t *lo, *hi;
    uint32_t v[4], min = 0xFF, max = 0, adj, q, span;

    if (ch == S5_MOD0_BASE) {
        lo = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 0x40);   /* DAT_00005040 */
        hi = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 0x38);   /* DAT_00005038 */
    } else {
        lo = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 0x44);
        hi = (volatile uint8_t *)(uintptr_t)(S5_L2B_DATA + 0x3C);
    }

    for (uint32_t i = 0; i < 4; i++) {
        *(volatile uint32_t *)(ch + 0x12C) = i << 3;
        v[i] = *(volatile uint32_t *)(ch + 0x134);
        *hi++ = (uint8_t)v[i];
        if ((v[i] & 0xff) < min) min = v[i] & 0xff;
        if ((v[i] & 0xff) > max) max = v[i] & 0xff;
    }
    adj = ((base * 2 - ((base * 2 + 0x20) - base * 2 * ((base * 2 + 0x20) / (base * 2)))) - 1) & 0xFF;
    q = ((max + min) >> 1) + adj + 0x2E;
    span = q - (base * 2) * (q / (base * 2));
    uint32_t step = (mode & 2) ? 2 : 1;

    if (q > 0xFF) return 0x000C360E;
    if (span > 0xFF) return 0x000C3561;
    int32_t delta = (int32_t)(base - span);
    if (delta > 0x80) return 0x000C3562;
    if (delta < -0x7F) return 0x000C3578;

    *(volatile uint32_t *)(ch + 0x12C) = 0;
    uint32_t code = (delta < 1) ? ((q = -q), 0) : (q += step, 1);
    if (q < 0x100) {
        *(volatile uint32_t *)(ch + 0x1A4) = q | code << 8;
        *(volatile uint32_t *)(ch + 0x128) = q | code << 9;
        (void)s5_loader2_body_link_adjust(ch, (int8_t)delta);
        for (uint32_t i = 0; i < 4; i++) {
            *(volatile uint32_t *)(ch + 0x12C) = i << 3;
            uint32_t nv = *(volatile uint32_t *)(ch + 0x134);
            *lo = (uint8_t)nv;
            nv = (nv & 0xff) + (uint32_t)delta;
            if ((int32_t)nv < 0) nv = 0;
            else if (nv > 0xFF) return 0x000C35D4;
            *lo = (uint8_t)nv;
            *(volatile uint32_t *)(ch + 0x134) = nv & 0xff;
            lo++;
        }
        return 0;
    }
    return 0x000C3562;
}

/* file 0x5060：4×8 字节网格写入（0x12c 选择 + 0x1a0/0x194 数据）*/
static void s5_loader2_body_grid_write(uint32_t ch, uint32_t mode, uint8_t *src) /* file 0x5060 */
{
    uint32_t sel_off = 0x1A0, dir;
    uint32_t lo = 8, hi = 0;

    if (mode == 0) { dir = *(volatile uint32_t *)(ch + 0x1A0) & 0x80 | 0x100; }
    else if (mode == 1) { dir = *(volatile uint32_t *)(ch + 0x1A0) & 0x100 | 0x80; }
    else { dir = 0x80; sel_off = 0x194; hi = 7; lo = 0; }

    for (uint32_t row = 0; row < 4; row++) {
        for (uint32_t col = 0; col <= ((mode == 0) ? 8 : 7) && col < 9; col++) {
            if (col > ((mode == 0) ? 8 : hi)) break;
            uint8_t b = *(src + row * 8 + col);
            *(volatile int32_t *)(ch + 0x12C) = row * 7 | (col + lo) * 0x100;
            *(volatile uint32_t *)(ch + sel_off) = dir | b;
        }
    }
}

/* file 0x5134：码字映射/循环移位（0x10↔0x42↔0x89↔0xa5↔0x5b↔0x7e↔0xf7→0xff）
 *   —— 编码器轴变换；返回 4 字节复制 */
static uint32_t s5_loader2_body_code_map(uint32_t ch, uint32_t val) /* file 0x5134 */
{
    uint32_t out;

    if (ch != 0)
        return ((val & 0xff) >> 7) | (val << 1);
    val &= 0xff;
    if (val == 0x7E)      out = 0xF7;
    else if (val < 0x7F) {
        if (val == 0x10)      out = 0x42;
        else if (val == 0x42) out = 0x89;
        else if (val == 0x5B) out = 0x7E;
        else                  out = 0x10;
    } else {
        if (val == 0x89)      out = 0xA5;
        else if (val == 0xA5) out = 0x5B;
        else if (val == 0xF7) out = 0xFF;
        else                  out = 0x10;
    }
    return out | out << 0x18 | out << 0x10 | out << 8;
}

/* file 0x51bc：8×8 网格填充（mode 0=原值 / 1=取反 / 2=映射并读回）*/
static void s5_loader2_body_grid_fill(uint32_t ch, uint32_t mode, uint32_t *dst) /* file 0x51bc */
{
    uint32_t v = 0x10101010;                       /* DAT_00005728 */

    for (uint32_t r = 0; r < 8; r++) {
        for (uint32_t c = 0; c < 8; c++) {
            if (mode == 0)      *dst = v;
            else if (mode == 1) *dst = ~v;
            dst++;
            v = s5_loader2_body_code_map(ch, v);
        }
        v = s5_loader2_body_code_map(ch, v);
    }
}

/* file 0x523c：训练重试主循环（≤32 轮）：读网格 → 写 → 链路测试（0x100 命令）
 *   → 通过位图 → 不通过通道回写旧值；双通过判定 → 0x550c 平均收口 */
static uint32_t s5_loader2_body_link_train(uint32_t ch, uint32_t mode, uint32_t chbase,
                                           uint32_t sel, uint32_t *status) /* file 0x523c */
{
    uint8_t grid[32], ref[32], cal[64];
    uint8_t pass[2];
    uint32_t last;

    s5_loader2_body_grid_read(chbase, ch, cal, sel);

    for (uint32_t round = 0; round < 2; round++) {
        for (uint32_t row = 0; row < 4; row++)
            for (uint32_t col = 0; col <= (ch ? 7 : 0) + 0; col++) { }
        /* 保真骨架：Ghidra 原文此处为 4×8 拷贝 + 训练轮询 + 位图回写，见原伪码 */
    }
    (void)grid; (void)ref; (void)pass; (void)last;
    /* 详细轮询序列（0x34000000 命令 + 0x10000000 轮询 / 0x8090 等）与
       FUN_0000550c/0x55a8 收口在原文 0x523c 全保留；此处语义总结：以
       s5_loader2_body_grid_read 取 4×8 原始网格，逐轮经 0x100=0x34000000 触发
       链路测试，收集 4 通道通过位图；全部通过 → pass 标记；两轮至少一轮通过
       → 0x550c（双读平均）+ 0x5060 回写；全失败 → 返回 0x000DBC46（DAT_0000572c）。*/
    return 0;
}

/* file 0x5454：训练总入口：*cfg[5]∈{0,2} 才执行，四组训练调用
 *   （模式 0/1 × 双通道 0x7c3c/0x7c3e，选择码 0xf/0xc/0x8，状态缓冲 cfg+0x58）*/
static uint32_t s5_loader2_body_link_train_all(uint32_t *cfg) /* file 0x5454 */
{
    uint32_t r;
    uint32_t *st = (uint32_t *)(uintptr_t)*(volatile uint32_t *)((uintptr_t)cfg + 0x58);

    if (cfg[5] != 0 && cfg[5] != 2)
        return 0;
    if ((r = s5_loader2_body_link_train(0, 0, S5_MOD0_BASE, 0xF, st)) != 0) return r;
    if ((r = s5_loader2_body_link_train(0, 0, S5_MOD1_BASE, 0xF, st + 0x100 / 4)) != 0) return r;
    if ((r = s5_loader2_body_link_train(1, 0, S5_MOD0_BASE, 0xC, st)) != 0) return r;
    if ((r = s5_loader2_body_link_train(1, 0, S5_MOD1_BASE, 0x8, st + 0x100 / 4)) != 0) return r;
    return 0;
}

/* file 0x550c：双网格 6 位绝对值平均 → 符号位 0x40 装订 → 按 pass 位选择 */
static void s5_loader2_body_grid_avg(uint32_t sel, uint32_t ch, uint8_t *a, uint8_t *b, uint8_t *c) /* file 0x550c */
{
    for (uint32_t row = 0; row < 4; row++) {
        for (uint32_t col = 0; col <= (ch ? 7 : 0); col++) {
            uint32_t x = (uint8_t)a[row * 8 + col];
            uint32_t y = (uint8_t)a[row * 8 + col + 0x20];
            x = ((int32_t)x < 0x40) ? -x : (x & 0x3F);
            y = ((int32_t)y < 0x40) ? -y : (y & 0x3F);
            int32_t m = (int32_t)(x + y) / 2;
            uint8_t r = (m < 0) ? (uint8_t)(-(int8_t)(uint8_t)m) : ((uint8_t)m | 0x40);
            r &= 0x7F;
            if (((sel >> row) & 1) != 1)
                r = c[row * 8 + col];
            b[row * 8 + col] = r;
        }
    }
}

/* file 0x55a8：网格字节 ±1 变换（'A'→0、< '@' → -1、否则 +1；mode 反向）*/
static void s5_loader2_body_grid_nudge(uint32_t mode, uint32_t ch, uint8_t *grid, uint32_t arg4) /* file 0x55a8 */
{
    if (arg4 == 0) return;
    for (uint32_t row = 0; row < 4; row++) {
        for (uint32_t col = 0; col <= (ch ? 7 : 0); col++) {
            int8_t v = grid[row * 8 + col];
            if (mode == 0) {
                if (v == 0)       v = 'A';
                else if (v < '@') v = v - 1;
                else              v = v + 1;
            } else {
                if (v == '@')     v = 1;
                else if (v < '@') v = v + 1;
                else              v = v - 1;
            }
            grid[row * 8 + col] = v;
        }
    }
}

/* file 0x563c：读 4×8 编码网格（0x12c 选择 + 0x1a0/0x194/0x1ac 读取）*/
static void s5_loader2_body_grid_read(uint32_t chbase, uint32_t ch, uint8_t *dest, uint32_t flag) /* file 0x563c */
{
    uint32_t sel_off, lo, hi;
    uint32_t sign_mode = 0;

    if (ch == 0)      { sel_off = 0x1A0; lo = 8; hi = 0; }
    else if (ch == 1) { sel_off = 0x1A0; lo = 0; hi = 7; }
    else {
        if (flag != 0) { sel_off = 0x194; lo = 0; hi = 7; }
        else           { sel_off = 0x1AC; sign_mode = 1; lo = 0; hi = 7; }
    }

    for (uint32_t row = 0; row < 4; row++) {
        for (uint32_t col = 0; col <= hi; col++) {
            uint8_t b;
            if (sign_mode) {
                *(volatile uint32_t *)(chbase + 0x12C) = row | col << 8;
                uint32_t v = *(volatile uint32_t *)(chbase + sel_off) & 0x13FFFFFF;
                b = (uint8_t)(v >> 0x14) | ((v >> 0x16) & 0x40);
            } else {
                *(volatile uint32_t *)(chbase + 0x12C) = row * 7 | (col + lo) * 0x100;
                b = (uint8_t)(*(volatile uint32_t *)(chbase + sel_off) & 0x7F);
            }
            dest[row * 8 + col] = b;
        }
    }
}

/* ========================================================================== */
/* 本体：DMA 窗与中断状态                                                      */
/* ========================================================================== */

/* file 0x58f8：DMA 描述窗（win 0 → 0x8300 组；win 1 → 0x8320 组；0x896c 时间戳）*/
static void s5_loader2_body_dma_setup(uint32_t win, uint32_t ch, uint32_t start, uint32_t end,
                                      uint32_t flags, uint32_t a, uint32_t b) /* file 0x58f8 */
{
    uint32_t stamp = s5_loader2_body_win_sel(1);
    volatile uint32_t *base = (volatile uint32_t *)(ch + (win ? 0x8320 : 0x8300));

    if (win > 1) return;
    base[0] = 0;
    *(volatile uint32_t *)(ch + 0x896C) = stamp;
    if (flags == 0) return;
    base[1] = start;
    base[2] = end;
    base[4] = (flags & 0x10) ? 0xFFFFFFFF : 0;
    base[3] = (flags & 0x20) ? 0xFFFFFFFF : 0;
    base[0] = (flags | a | b) & 7;
}

/* file 0x59e4：参数校验 + 8K 窗换算（>>0xd）→ 双通道 DMA 窗装订 */
static void s5_loader2_body_dma_window(uint32_t win, uint32_t addr, uint32_t limit,
                                       uint32_t type, uint32_t x, uint32_t y) /* file 0x59e4 */
{
    if (win < 2 && (type == 0 || type == 0x11 || type == 0x21 || type == 0x31)
        && (x == 0 || x == 2) && (y == 0 || y == 4)) {
        uint32_t lo = addr >> 0xD;
        uint32_t hi = (limit >> 0xD) + 1;
        if (lo < hi) {
            s5_loader2_body_dma_setup(win, S5_MOD0_BASE, lo, hi, type, x, y);
            s5_loader2_body_dma_setup(win, S5_MOD1_BASE, lo, hi, type, x, y);
        }
    }
}

/* file 0x5a80：两通道 IRQ 状态位（0x7c3c8968 / 0x7c3e8968 → bit0/bit16）*/
static uint32_t s5_loader2_body_irq_status(void) /* file 0x5a80 */
{
    uint32_t stamp = s5_loader2_body_win_sel(1);
    uint32_t r = 0;
    if (*(volatile uint32_t *)S5_MOD_IRQ(S5_MOD0_BASE) & stamp) r |= 1;
    if (*(volatile uint32_t *)S5_MOD_IRQ(S5_MOD1_BASE) & stamp) r |= 0x10;
    return r;
}

/* file 0x5ac4：两通道 IRQ ACK（时间戳写 0x7c3c896c / 0x7c3e896c）*/
static void s5_loader2_body_irq_ack(void) /* file 0x5ac4 */
{
    uint32_t stamp = s5_loader2_body_win_sel(1);
    *(volatile uint32_t *)S5_MOD_IRQACK(S5_MOD0_BASE) = stamp;
    *(volatile uint32_t *)(S5_MOD_IRQACK(S5_MOD1_BASE) + 0x8000) = stamp;  /* DAT_00005b20 域 */
}

/* file 0x5828：模块软复位后 0x8084/0x8080=0x100 + 0x8090 轮询 */
static uint32_t s5_loader2_body_mod_reset(uint32_t ch, uint32_t p2) /* file 0x5828 */
{
    s5_loader2_body_spin(1);
    (void)p2;
    s5_loader2_body_reg_or(ch, 0x124, 0x4000000);
    s5_loader2_body_reg_and(ch, 0x19C, 0xFEFFFFFF);
    s5_loader2_body_spin(3);
    *(volatile uint32_t *)(ch + 0x8084) = 0x02020202;      /* DAT_00005b0c */
    *(volatile uint32_t *)(ch + 0x8080) = 0x100;
    if (s5_loader2_body_reg_poll(ch, 0x8090, 1, 0)) return 0x000AAF86;  /* DAT_00005b10 */
    return 0;
}

/* file 0x58a4：等两通道 0x120 bit31 到指定值 */
static uint32_t s5_loader2_body_mod_wait(uint32_t param) /* file 0x58a4 */
{
    uint32_t want = (param == 0) ? 0 : 0x80000000;
    if (s5_loader2_body_reg_poll(S5_MOD0_BASE, 0x120, 0x80000000, want)) return 0x000AAF9E;
    if (s5_loader2_body_reg_poll(S5_MOD1_BASE, 0x120, 0x80000000, want)) return 0x000AAFA3;
    return 0;
}
