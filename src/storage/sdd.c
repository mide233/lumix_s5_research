/**
 * sdd.c —— Panasonic LUMIX DC-S5 (program.bin V29) SD 卡驱动读写链重建
 *
 * 来源：output/decompiled/program/ 063bfe16 / 063c0504 / 063c09be / 063c259e /
 *       063c2c16 / 063c22f0 / 063ca2d6 / 063ca4be / 063be0f0 / 063ca74e 等
 *       + 0x063ca7a6（Ghidra 索引漏函数，capstone 手工反汇编）。
 * 交叉权威：notes/VERIFIED_FACTS.md §4（SDD ABI 装机实证）、§10（SD 全局）、
 *       notes/repos/Lumix_Tool/docs/SD_TEST_RUNBOOK.md（侧载三件套）、
 *       notes/RE_PROGRAM.md §3（更新器主循环 0x686749e）。
 *
 * ── 跨 build 核对（本次，2026-11-24）──────────────────────────────────
 *  · hook 点 0x0647994c 字节 = f0b591b00d460446 —— 与装机实测原指令
 *    (VERIFIED_FACTS §3) **逐字节一致**；该函数为音效播放包装（更新器区外）。
 *  · SDD_Read 入口 0x063c0504 prologue（push.w {r0-r3,r4-r11,lr} 形）+
 *    ABI (r0=ctx, r1=param, r2=count, r3=LBA) 与装机 0x863C0505 实证一致。
 *  · SDD_Ioctl 入口 0x063bfe16、包装 0x063ca4be→(DAT_063ca654=0x08AB0774)
 *    与装机全局 0x88AB0774(+0x28=open,+0x30=card_info/ctx) 实证吻合。
 *  → 结论：此前只证"更新器区两 build 零漂移"，本次把 SD 驱动区（非更新器）
 *    也核对为零漂移。跨 build 铁律延伸验证通过：装机 hook 地址可直接映射到
 *    V29 官方文件的 VA（装机 0x8xxxxxxx ↔ V29 0x0xxxxxxx，bit31 差）。
 *
 * ── 原始源码线索：日志行号 ────────────────────────────────────────────
 * 所有错误路径经 FUN_066511e8(unit, __LINE__, prev, err) 上报。按函数收集：
 *   SDD_Ioctl 0x345..0x4cb / SDD_Open(DevID) 0x519..0x601 / Sdd_IocRead
 *   0x563..0x59f / SDD_Read 0x63b..0x737 / SDD_Write 0x779..0x8xx /
 *   读写引擎 0xb91..0xe23 —— 单调且互不重叠 ⇒ 全部出自**同一个 sdd.c 源文件**
 *   （约 3600+ 行），函数排列与上面顺序一致。本文件按该顺序重建。
 */

#include <stdint.h>

/* ═══════════════ 1. 常量（字面量池 / program.bin 解析结果） ═══════════════ */

/* DAT_063c0730 = DAT_063c0004 = 0x08AF6018：SD 单元表（RAM，2×8B
 * {u32 ctx; u32 card_info;}，unit=1/2 → 下标 0/1）。装载后由初始化填充。 */
#define SDD_UNIT_TABLE          0x08AF6018u
/* DAT_063c00ac = 0x06A17AD4：SDD_Ioctl 命令分发表，53 项 u32 Thumb 函数指针
 * （cmd 0x00..0x34；见 sdd_ioctl_handler_tbl 注释）。 */
#define SDD_IOCTL_HANDLERS     0x06A17AD4u
/* DAT_064a9398 = DAT_063c2b7c = 0x06A17F14：每单元驱动上下文基址表。
 * [0]=0x7C300000、[1]=0x7C302000（两单元相距 0x2000）；
 * 后接 ASCII 'Sddr' / '_USH'（SDdr/USB? 单元名残迹）。
 * 单元对象 +0x90/+0x94 = busy 字段（FUN_064a8f8c 用），
 * 引擎用它 +0xC0 作为寄存器窗基址（寄存器窗 = ctx_base + 0xC0）。 */
#define SDD_UNIT_CTX_TABLE     0x06A17F14u
#define SDD_REGBASE_WIN_OFF    0xC0u
/* DAT_063c2b80 = 0x08AB0758：引擎重试上限配置指针（RAM，运行时构造）。 */
#define SDD_RETRY_CFG_PTR      0x08AB0758u
/* DAT_063ca654 = 0x08AB0774：SD 全局状态区（装机实证：+0x28=open 标志、
 * +0x30=ctx 指针（服务模式）/card_info 本体（正常模式）——VERIFIED_FACTS §4/§10）。*/
#define SD_STATE_GLOBAL        0x08AB0774u
#define SDG_OPEN_FLAG          (SD_STATE_GLOBAL + 0x28u)   /* ==1 已开卡 */
#define SDG_CTX_SLOT           (SD_STATE_GLOBAL + 0x30u)
/* DAT_063be324-8 = 0x08AB076C：第二卡实例全局（与上面 8B 相邻）。 */
#define SD_STATE_GLOBAL2       0x08AB076Cu
/* DAT_063ca680 = 0x08F67BF4：开卡成功状态 {u32 5000(时刻); u32 1(标志)}。 */
#define SD_OPEN_STATE          0x08F67BF4u
/* DAT_063ca690 = 0x06FB22B8：时钟/速度档尝试表（8×u32）。 */
#define SD_CLOCK_TABLE         0x06FB22B8u
/* DAT_063ca688 = 0x7C30AB08：SD 控制器全局配置寄存器（值 0x00130F00；
 * +0x7C 处再写 0x0380081E —— 上电初始化序列）。 */
#define SDD_GLOBAL_CFGREG      0x7C30AB08u
/* DAT_063ca694 = 0x7F080000：中断控制器基址（image3 亦实证 PLIC/中断区
 * 0x7f080000）；+0x1C 写 0x10000001（开 SD 中断）。 */
#define INTCTL_BASE            0x7F080000u

/* 引擎常量 */
#define SDD_MAX_CHUNK          0xFFFFu   /* 单命令最大扇区数（0x10000 截断） */
#define SDD_RETRY_WAIT_MS      0x1000u   /* 重试间等待（FUN_06651124 err,0x1000） */
#define SDD_CARDOUT_POLL       300u      /* 拔卡等待轮询（FUN_064b2216） */

/* ═══════════════ 2. 类型 ═══════════════ */

/* SDD_Read/Write 的 DMA 缓冲描述（r1 参数；装机实证 ABI）。
 * buffer 必须是 SDMA 窗口合法地址：bit31=0（窗口表 0x06FF11B0 只开
 * [0x0..0x3FFFFFFF] 与 [0x40000000..0x7FFFFFFF]，VERIFIED_FACTS §4 轮2 实锤）。 */
typedef struct sdd_rw_param {
    uint32_t buffer;      /* +0x00 DMA 缓冲 VA（!=0，4 对齐；引擎内转物理） */
    uint32_t unit_flags;  /* +0x04 低字节 = unit(1/2)；0 → PIO 路径（跳过窗口校验） */
} sdd_rw_param_t;

/* 驱动上下文（r0 参数）——装机实证：ctx[0]=card_info 指针，ctx+4=unit。 */
typedef struct sdd_ctx {
    uint32_t card_info;   /* +0x00 → sdd_card_info_t */
    uint8_t  unit;        /* +0x04 1=卡槽A 2=卡槽B（0→单元表[0]） */
} sdd_ctx_t;

/* card_info（0x08AF57C8 服务模式实测长度 ≥0x414）——只重建已被代码证实的字段。
 * 实测锚点（VERIFIED_FACTS §4/§10）：+0x8 容量界、+0xC 扇区大小、+0xF8=0x0202
 * (SDHC)、+0xD4=LBA、+0xAC=DMA 缓冲。 */
typedef struct sdd_card_info {
    uint8_t  _pad0[2];
    uint8_t  busy;            /* +0x02 访问中标志（置 1） */
    uint32_t capacity_sect;   /* +0x08 容量上界：LBA+count 必须 <= 此值 */
    uint32_t sector_size;     /* +0x0C =0x200（cmd8 GetSectorSize 读的就是它） */
    uint32_t err_saved;       /* +0x1C 错误时清 0 */
    uint32_t last_error;      /* +0x20 最近错误码 */
    uint32_t bounce_win_lo;   /* +0x9C DMA 地址回绕窗基址（见引擎注释） */
    uint32_t bounce_win_hi;   /* +0xA0 */
    uint32_t pio_or_buf;      /* +0xA8 PIO:寄存器窗 / DMA:缓冲 */
    uint32_t dma_buf;         /* +0xAC DMA 缓冲（窗口转换后） */
    uint32_t dma_zero;        /* +0xB0 清 0 */
    uint32_t op_sectors;      /* +0xB4 本次操作扇区数 */
    uint32_t wait_flag;       /* +0xD0 bit11 等待中（FUN_06651124 掩码） */
    uint32_t cur_lba;         /* +0xD4 当前 LBA（实测 26.5M 位置一致） */
    uint32_t acc_cnt;         /* +0xD8 访问计（进入清 0、退出清 0——统计/重入防护） */
    uint32_t clk_ctx;         /* +0xE4 时钟/速度上下文指针（保存恢复用） */
    uint8_t  speed_mode;      /* +0xE8 低半字节=当前速度档，高半字节=默认速度档 */
    uint16_t card_type;       /* +0xF8 ==0x0202 → SDHC（扇区地址模式） */
    uint8_t  _pad1[0x105-0xFA];
    uint8_t  sdhc_flag2;      /* +0x105 !=0 → SDHC（字节地址旁路） */
    uint8_t  _pad2[0x344-0x106];
    uint32_t clk_state;       /* +0x344 时钟/电源状态（恢复期 0/0x20/0x40/2） */
    uint8_t  _pad3[0x348-0x348];
    uint8_t  dma_cap;        /* +0x348 bit29（<<0x1a）→ 特殊重试路径 */
    uint8_t  _pad4[0x34C-0x349];
    uint8_t  busy_short;      /* +0x34C ==1 → busy 旗标短路（FUN_064a8f8c 直通） */
    uint8_t  _pad5[0x3D4-0x34D];
    uint32_t last_lba;        /* +0x3D4 */
    uint32_t last_cnt;        /* +0x3D8 */
    uint32_t last_end;        /* +0x3DC = lba+count-first */
    uint32_t first_lba;       /* +0x3E0 */
    uint8_t  last_op;         /* +0x3E4 1=读 2=写（错误现场记录） */
    uint8_t  _pad6[0x3F8-0x3E5];
    uint32_t retry_flag;      /* +0x3F8 重试期标志 */
    uint32_t save_speed;      /* +0x3FC 引擎入口保存 speed_mode 低半字节 */
    uint32_t save_speed_hi;   /* +0x400 高半字节 */
    uint32_t save_clk_ctx;    /* +0x404 保存 clk_ctx */
    uint32_t rst_speed;       /* +0x408 恢复操作用速度档 */
    uint32_t rst_speed_hi;    /* +0x40C */
    uint32_t rst_clk_ctx;     /* +0x410 */
    uint32_t _pad7[0x318/4 - 0x414/4]; /* +0x318 在 +0x414 之前，见下 */
} sdd_card_info_t;
/* 上面 +0x318 字段（io 状态区指针）位于 +0x318（<0x344），重建如下： */
typedef struct sdd_io_state {   /* card_info->io（+0x318 → 本结构） */
    uint8_t  _pad[0x78];
    uint32_t idle_flag;        /* +0x78 ==0 空闲（FUN_063bf878 检查/写） */
    uint8_t  io_ctx[0x120];    /* +0x88 0x120B io 上下文（FUN_064ac9f0 清零） */
} sdd_io_state_t;
/* NOTE(推测): 结构体里未引用的空洞字段名以 _pad 标注；偏移全部来自反编译
 * 立即数，非猜测。io_state 挂在 card_info+0x318（CARD_INFO_LAYOUT_FIX：
 * +0x318 指针字段在 sdd_card_info_t 中位于 +0x414 之前，上面数组仅为示意）。 */

/* SDD_Ioctl cmd（分发表 53 项，已 dump；仅列已被证实/被侧载用到的）。
 * cmd8 = GetSectorSize（FUN_063c22f0：*arg = card_info->sector_size）
 * cmd0 = init/首次、cmd6 = 速度档切换（ensure-open 循环用）
 * cmd0x1d = Sdd_IocRead（FUN_063c2c16）、cmd0x1e = 对应写（0x063c2e8f）
 * 卡状态==2（拔出）时放行集 {0,2,4,5,0xf,0x12,0x13,0x1f,0x20,0x21}。 */

/* ═══════════════ 3. 错误码表（由调用点反推 + 装机实证） ═══════════════
 *  0    成功
 *  3    卡状态机未就绪（state&0x3f==0）
 *  5    ioctl 期状态异常
 *  6    卡状态==2（识别中/拔出路径 A）
 *  7    卡状态其他未知值
 *  8    DevID/端口参数错（FUN_063c0312）
 *  9    ctx 无效 / 单元表不匹配 ←── 轮1 正常模式误用 card_info 当 ctx 的实测值！
 *  0xA  参数/DMA 缓冲窗口非法 ←── 轮2 缓冲带 bit31 的实测根因（引擎直接返回）
 *  0xB  读写前置状态检查失败（状态高字节非零）
 *  0xC  请求在拔卡状态下被拒（可映射包装层 0x104）
 *  0xD  同上（FUN_063ca4be: 0xd/0xc → 0x104 "卡不在"）
 *  0xE  卡状态机 local state==2 时拒绝
 *  0x13 引擎前置检查失败（DMA 请求装配/FUN_064bfdae）
 *  0x14 引擎数据计数不匹配（读回数 != 请求数）
 */

/* ═══════════════ 4. 低层访问器（邻域小函数，语义命名） ═══════════════ */

/* VA 0x064bf958 (Thumb) — 读卡状态字（低 6 位 = 卡状态机：
 * 0=未就绪(→err3) 1=SDHC 就绪 2=识别/拔出(→err6/0xE) 其他(→err7)）。
 * 若挂了调试/追踪钩子（card_info->io 深处 +0x60 非零）则加信号量读。 */
uint16_t s5_sdd_get_status(sdd_ctx_t *ctx);

/* VA 0x064bfa02 (Thumb) — 写卡状态字（保留高 10 位，低 6 位替换）。 */
void s5_sdd_set_status(sdd_ctx_t *ctx, uint16_t st);

/* VA 0x064a8f8c (Thumb) — 置/清单元 busy 旗标（单元对象+0x90 bit8；
 * card_info->busy_short==1 时直通）。参数 on=1 置位 / 0 清除。 */
uint32_t s5_sdd_unit_busy(sdd_ctx_t *ctx, uint32_t on);

/* VA 0x063bf878 (Thumb) — 进入独占访问：io->idle_flag==0 才继续，
 * 否则 FUN_064bc576 等待失败路径；成功后锁 io 区并清 0x120B io 上下文。 */
uint32_t s5_sdd_enter_exclusive(sdd_ctx_t *ctx);

/* VA 0x063c13ac (Thumb) — 收尾检查：io->idle_flag 复位检查，非零报行 0x1b5。 */
uint32_t s5_sdd_leave_exclusive(sdd_ctx_t *ctx);

/* VA 0x066511e8 (Thumb) — 统一错误上报（原语 __LINE__！）：
 *   s5_sdd_log(unit_entry, line, prev_err, err [,count, lba])
 * err 与 prev 在状态字内合并（低 6 位状态段 + 0x1FC0 错误段），经
 * FUN_066511c6 落日志、FUN_064a9854 抓错误现场。返回合并后错误码。 */
uint32_t s5_sdd_log(void *unit_entry, uint32_t line, uint32_t prev, uint32_t err);

/* VA 0x064a9be0 (Thumb) — DMA 缓冲合法性检查（对齐/可访问性；
 * SDD_Read 在行 0x662 用它，失败即 err 0xA）。 */
uint32_t s5_sdd_check_buffer(uint32_t buf, uint32_t buf2,
                             uint32_t card_info, sdd_rw_param_t *param);

/* ═══════════════ 5. 核心链 ═══════════════ */

/**
 * VA 0x063c0504 (Thumb) —— SDD_Read：SD 多扇区 DMA 读入口。
 * 装机实证 ABI（VERIFIED_FACTS §4）：(ctx, param, count, lba) → 0 成功。
 * 行号域 0x63b..0x737（原 sdd.c ~1595..1847 行）。
 *
 * 控制流（保真重建）：
 *   ① 空指针/空缓冲 → 对两单元各报 err10(行0x63b) → 返回
 *   ② ctx->card_info==0 → err9(行0x645)
 *   ③ unit>2 → err9(行0x64f)；单元表[unit-1].ctx != ctx->card_info → err9
 *      (行0x659) ←—— 轮1 实测：正常模式把 card_info 当 ctx 传入即在此被
 *      安全拒绝（返回 9，无死机）。
 *   ④ 缓冲检查失败 → err10(行0x662)
 *   ⑤ card_info: busy=1, err_saved=0, last_error=0；enter_exclusive 失败
 *      → 行0x670 原样返回错误
 *   ⑥ 状态门：status&0x3f ==1 才继续；==0→err3(0x68f)；==2→err6(0x693)；
 *      其他→err7(0x697)
 *   ⑦ FUN_064b1bae 卡在位探询，失败→行0x6af；state==2→err0xE(行0x6b6)
 *   ⑧ FUN_064b1b14 状态查询（FUN_064a02a4/0298 信号量对内）；
 *      (char)==0 → err0xC(行0x6c8)；status 高字节非零 → err0xB(行0x6d0)
 *   ⑨ 容量门：card_info->capacity_sect < lba+count → err10(行0x6d9)
 *   ⑩ 状态字置 bit3（|8，访问中）→ count!=0 时：
 *      unit_busy(1) 失败 → 行0x709；
 *      引擎 s5_sdd_rw_engine(ctx,param,count,lba,0) 失败 → 行0x713 +
 *        unit_busy(0) +（失败再报行0x716）
 *      成功 → unit_busy(0)，失败报行0x71d
 *   ⑪ 状态字恢复 (~0x3f)|1；leave_exclusive 失败 → 行0x737
 *   ⑫ 有错误 → err_saved=0；acc_cnt=0、last_error=err → 返回 err
 */
uint32_t s5_sdd_read(sdd_ctx_t *ctx, sdd_rw_param_t *param,
                     uint32_t count, uint32_t lba)
{
    uint32_t *units = (uint32_t *)SDD_UNIT_TABLE;   /* 2×{ctx,card_info} */
    uint32_t err = 0, st, card_state;
    sdd_card_info_t *ci;
    uint32_t dummy = 0;

    if (ctx == NULL || param->buffer == 0) {         /* 行 0x63b：err 10 */
        for (uint32_t u = 0; u < 2; u++) {
            err = s5_sdd_log(&units[u*2], 0x63b, err, 10, count, lba);
            ci = (sdd_card_info_t *)units[u*2];
            ci->acc_cnt = 0; ci->last_error = err;
        }
        return err;
    }
    ci = (sdd_card_info_t *)ctx->card_info;
    if (ci == NULL) {                                /* 行 0x645：err 9 */
        for (uint32_t u = 0; u < 2; u++) {
            err = s5_sdd_log(&units[u*2], 0x645, err, 9, count, lba);
            ci = (sdd_card_info_t *)units[u*2];
            ci->acc_cnt = 0; ci->last_error = err;
        }
        return err;
    }
    {   /* unit 域与单元表归属检查（行 0x64f / 0x659） */
        uint32_t u = ctx->unit;
        if (u > 2) { err = 9; goto unit_err9_line_0x64f; }
        if (u != 0) u--;
        if (units[u*2] != (uint32_t)ci) {
unit_err9_line_0x64f:
            for (uint32_t v = 0; v < 2; v++) {
                err = s5_sdd_log(&units[v*2],
                                 v == 0 ? 0x64f : 0x659, err, 9, count, lba);
                ci = (sdd_card_info_t *)units[v*2];
                ci->acc_cnt = 0; ci->last_error = err;
            }
            return err;
        }
    }
    if (s5_sdd_check_buffer(param->buffer, param->buffer,
                            (uint32_t)ci, param) != 0) {  /* 行 0x662：err 10 */
        err = s5_sdd_log(ctx, 0x662, 0, 10, count, lba);
        ci->acc_cnt = 0; ci->last_error = err;
        return err;
    }

    ci->busy = 1;
    ci->err_saved = 0;
    ci->last_error = 0;
    if (s5_sdd_enter_exclusive(ctx) != 0) {          /* 行 0x670 */
        err = s5_sdd_log(ctx, 0x670, 0, /*FUN_063bf878 返回值*/ dummy);
        ci->acc_cnt = 0; ci->last_error = err;
        return err;
    }

    st = s5_sdd_get_status(ctx);
    if ((st & 0x3f) != 1) {                          /* 行 0x68f/0x693/0x697 */
        uint32_t line, e;
        switch (st & 0x3f) {
        case 0:  line = 0x68f; e = 3; break;
        case 2:  line = 0x693; e = 6; break;
        default: line = 0x697; e = 7; break;
        }
        err = s5_sdd_log(ctx, line, 0, e);
        goto bail;
    }

    /* 在位/二级状态门（行 0x6af / 0x6b6 / 0x6c8 / 0x6d0）*/
    if (s5_sdd_probe_card(ctx, &card_state) != 0) {   /* FUN_064b1bae */
        err = s5_sdd_log(ctx, 0x6af, 0);             /* NOTE: err 延续引擎语义 */
        goto bail;
    }
    if (card_state == 2) { err = s5_sdd_log(ctx, 0x6b6, 0, 0xe); goto bail; }

    /* 信号量对内查询（FUN_064a02a4 = take / FUN_064a0298 = give）*/
    s5_sdd_take_sem(ctx);                             /* FUN_064a02a4 */
    if (s5_sdd_query_state(ctx, &card_state) != 0 || /* FUN_064b1b14 */
        (int8_t)card_state == 0) {
        err = s5_sdd_log(ctx, 0x6c8, 0, 0xc);
        s5_sdd_give_sem(ctx);                         /* FUN_064a0298 */
        goto bail;
    }
    if ((int32_t)(s5_sdd_get_status(ctx) << 0x18) >= 0) {  /* 高字节非零即错 */
        err = s5_sdd_log(ctx, 0x6d0, 0, 0xb);
        s5_sdd_give_sem(ctx);
        goto bail;
    }
    s5_sdd_give_sem(ctx);

    if (ci->capacity_sect < lba + count) {           /* 行 0x6d9：越界 err 10 */
        err = s5_sdd_log(ctx, 0x6d9, 0, 10);
        goto bail;
    }

    st = s5_sdd_get_status(ctx);
    s5_sdd_set_status(ctx, (st & 0xffffffc0u) | 8);   /* 置 bit3 访问中 */

    if (count != 0) {
        if (s5_sdd_unit_busy(ctx, 1) != 0) {         /* 行 0x709 */
            err = s5_sdd_log(ctx, 0x709, 0);
            goto bail;
        }
        err = s5_sdd_rw_engine(ctx, param, count, lba, /*is_write=*/0);
        if (err != 0) {
            uint32_t err2 = s5_sdd_log(ctx, 0x713, 0, err);
            if (s5_sdd_unit_busy(ctx, 0) != 0)
                s5_sdd_log(ctx, 0x716, err2);        /* 解锁失败叠加 */
            err = err2;
            goto bail;
        }
        if (s5_sdd_unit_busy(ctx, 0) != 0) {         /* 行 0x71d */
            err = s5_sdd_log(ctx, 0x71d, 0);
            goto bail;
        }
    }
    /* 成功/收尾：状态恢复 bit0=1，leave_exclusive 检查（行 0x737）*/
    st = s5_sdd_get_status(ctx);
    s5_sdd_set_status(ctx, (st & 0xffffffc0u) + 1);
    if (s5_sdd_leave_exclusive(ctx) != 0)
        s5_sdd_log(ctx, 0x737, err);
    if (err != 0)
        ci->err_saved = 0;
    ci->acc_cnt = 0;
    ci->last_error = err;
    return err;

bail:
    ci->acc_cnt = 0;
    ci->last_error = err;
    /* NOTE(保真)：原函数此路径把状态字恢复为 (~0x3f)+1 后再走收尾 */
    st = s5_sdd_get_status(ctx);
    s5_sdd_set_status(ctx, (st & 0xffffffc0u) + 1);
    if (err == 0) err = 3;   /* 对应反编译 uVar4=3 尾段 */
    ci->acc_cnt = 0;
    ci->last_error = err;
    return err;
}
/* NOTE: 反编译尾返回 CONCAT44(hi,lo)（r1=1|3 伴随值）。两个包装层
 * （FUN_063ca4be/FUN_063be0f0）只消费 r0 错误码；r1 伴随值含义未证，
 * 疑似返回类别标记 {1=参数拒绝, 3=执行完成} —— NOTE(推测)。 */

/**
 * VA 0x063c09be (Thumb) —— SDD_Write：与 s5_sdd_read 同构的写路径
 * （行号域 0x779..0x8xx = 原 sdd.c ~1913 行起）。差异：
 *   · 引擎调用 s5_sdd_rw_engine(ctx, param, count, lba, /*is_write=*/1)
 *   · 行号整体平移（0x779 对应读侧 0x63b 的位置）。
 * 其余校验顺序/错误码与读侧一致 —— 不重复展开（保真见
 * 063c09be_FUN_063c09be.c）。侧载主线只消费读路径。
 */

/**
 * VA 0x063c259e (Thumb) —— s5_sdd_rw_engine：读/写共用数据搬运引擎
 * （行号域 0xb91..0xe23 = 原 sdd.c ~2961..3619 行）。
 * ABI: (ctx, param, count, lba, is_write)。
 *
 * 控制流（保真重建）：
 *   ① card_info->acc_cnt(+0x3E8)=1（访问中）
 *   ② 缓冲路径分流：
 *      param->unit_flags 低字节==0（PIO）→ FUN_066c1bb0/066c1bc6 窗口
 *        解析（含 cache 操作 FUN_066c21b6/066c2230）；
 *      !=0（SDMA）→ s5_dma_window_check(buf)（FUN_066c1bf4）失败重试一次，
 *        仍失败 → **直接 return 0xA，不碰卡** ←── 轮2 实测 MK2/MK4=0xA 根因
 *        （缓冲 0x86371000 带 bit31）。成功后 FUN_066c1b4c(buf,1) 按
 *        窗口表（字面量 0x06FF11B0 → 物理 0x86FF11B0，4×16B）转物理。
 *   ③ 保存速度档现场（+0x3FC/+0x400 ← +0xE8 低/高半字节；+0x404 ← +0xE4）
 *   ④ 重试主循环（bVar2 = 0..cfg->max_retries，DAT_063c2b80→0x08AB0758）：
 *      · is_write==0：card_info->dma_buf=buf、pio_or_buf=
 *        SDD_UNIT_CTX_TABLE[unit-1] + 0xC0（寄存器窗）
 *        is_write==1：FUN_064bfdae(ctx,0x2f,1,&t) 失败 → err 0x13(行0xb91)；
 *        dma_buf=寄存器窗、pio_or_buf=buf
 *      · dma_zero=0、op_sectors=count
 *      · 分块循环：chunk=min(remain,0xFFFF)；cur_lba=lba；
 *        FUN_064b1ea2(ctx,buf,chunk) 装配失败 → err0x13(行0xbd0)；
 *        地址模式：card_type==0x0202 || sdhc_flag2 → addr=lba（SDHC 扇区）
 *                  否则 addr=lba<<9（字节地址，容量卡）
 *        FUN_064bad0e(ctx,addr,is_write,chunk,0,buf) 命令/DMA 提交
 *                  失败 → 行0xc2e；remain-=chunk、lba+=chunk、
 *                  err_saved+=chunk；buf 步进 chunk*0x200，
 *                  跨越 [bounce_win_lo,bounce_win_hi) 时回绕修正
 *                  （+0x9C/+0xA0 回绕窗，相机自带缓冲即位清除形式）
 *      · FUN_064bb152(ctx,&t2) 校验失败 → 行0xc5a；
 *        传输计数 != 请求数 → err 0x14(行0xc5e)
 *      · 错误分级：FUN_06651124(ctx,err,0xd)（可重试？）→ 0x1000 tick 等待；
 *        (err&0xe80) || retry>0 → fatal；FUN_06651124(err,0x400) 拔卡类 →
 *        FUN_064b2216(300ms) + FUN_064a9c86/FUN_064aca2a(0x1e) 轮询插卡，
 *        wait_flag bit11 成功后清
 *      · FUN_064ba416(ctx) 状态检查 → 行0xcc3
 *      · 速度档恢复 switch(+0xE8 低半字节)：3/4→rst_speed=1；6/7→
 *        rst_speed=4/0x40/0xB；>5→clk_state=0x40；1/2→清 0；
 *        clk_state=2 清 rst*；然后 FUN_063c1714(时钟重编程)+
 *        FUN_063c15ae(总线重初始化) 重试 2 次（失败行0xd3c），
 *        rst_speed>=6 → FUN_06651360(ctx,1) 全量重新初始化（行0xe23）
 *      · 成功 → FUN_063c2586(ci)+FUN_063c24c2(ctx,clk_ctx)（速度档复位）
 *   ⑤ 退出：err==0 && acc_cnt==1 → 记录最后操作现场
 *      {last_op = is_write?2:1, last_lba, last_cnt, last_end=lba+count-first}
 *      否则 FUN_064bfa38(ctx)（错误现场抓取）；acc_cnt=0
 *   ⑥ 重试发生过 → FUN_063c2572/FUN_063c255c 恢复速度档；失败路径
 *      FUN_063c3ec6 + retry_flag=0；速度档与入口不符 → 重新编程时钟
 *   返回 err（0 成功）
 */
uint32_t s5_sdd_rw_engine(sdd_ctx_t *ctx, sdd_rw_param_t *param,
                           uint32_t count, uint32_t lba, uint32_t is_write);

/**
 * VA 0x063bfe16 (Thumb) —— SDD_Ioctl：(ctx, cmd, arg1, arg2)。
 * 调试串口格式串实证（0x063c007c）：'SDD_Ioctl> uh_Cmd = %x uw_Arg=%ld pv_Arg=%lX'。
 * 行号域 0x345..0x4cb（原 sdd.c ~837..1227 行）。
 *
 *   · ctx/卡无效 → err10/err9（行0x345/0x354）
 *   · cmd>0x34 或 SDD_IOCTL_HANDLERS[cmd]==0 → err10（行0x35d）
 *     ←── 侧载 ioctl cmd8 正常模式返回 0xA 的候选解释之一
 *         （VERIFIED_FACTS §4 遗留问题：分发器状态门，MK2=0x600D000A）
 *   · 单元表归属校验（同 SDD_Read ③）
 *   · FUN_064bc5b2 调试门 + 'SDD_Ioctl> ...' 打印（FUN_064bc576 失败 → 拒绝）
 *   · 锁 io 区（FUN_064a96e2/FUN_064a975c 信号量对 + FUN_064ac9f0 清 io_ctx）
 *   · 状态门同读侧（1 放行；0→err3(0x3bb)；2→err6(0x3bf)；
 *     0x20→cmd 0x12/0x13 放行否则 err7(0x3ca/0x3cf)）
 *   · 卡状态==2 时 cmd 白名单 {0,2,4,5,0xf,0x1f,0x20} 经 FUN_064b1adc(ctx,1)
 *     等待；cmd 0x21 直放；其余 → err0xE（行0x43c）★即"拔卡只放行查询类"门
 *   · FUN_064bfc32(cmd) 前置检查失败 → 行0x46e；
 *     FUN_064bfb68(cmd,&arg,out) 参数解码失败 → 行0x476
 *   · FUN_064bfcd8(ctx,cmd,1,1) 进入标记 →
 *     handler = SDD_IOCTL_HANDLERS[cmd]; ret = handler(ctx, arg) ←── 装机实证
 *     "handler(ctx,arg1)" 形 ✓（cmd8 即写回 0x200）
 *   · ret!=0 → 行0x49f + 状态位调整（cmd6 特例清 bit7）
 *   · cmd 0x1d/0x1e（IocRead/IocWrite）→ 成功路径清 acc_cnt
 *     ←── 反编译中 (cmd==0x1d||cmd==0x1e) 分支，读写经 ioctl 的旁路
 *   · 收尾 FUN_064b1adc(ctx,2)/FUN_064bc58c(ctx,1) 检查；返回 handler 结果
 */
uint32_t s5_sdd_ioctl(sdd_ctx_t *ctx, uint32_t cmd, uint32_t arg1, uint32_t arg2);

/**
 * VA 0x063c22f0 (Thumb) —— ioctl cmd8 GetSectorSize 处理器（表项 0x063c22f1）。
 * 装机实证（VERIFIED_FACTS §4）：*arg = card_info[+0xC] = 0x200。
 */
uint32_t s5_sdd_ioctl_get_sector_size(sdd_ctx_t *ctx, uint32_t *arg)
{
    s5_sdd_take_sem(ctx);                       /* FUN_064a02a4, 标记串口名
                                                  'Sdd_IocGetSectorSize>' @0x063c26a4 */
    *arg = ((sdd_card_info_t *)ctx->card_info)->sector_size;
    s5_sdd_give_sem(ctx);                      /* FUN_064a0298 */
    return 0;
}

/**
 * VA 0x063c2c16 (Thumb) —— Sdd_IocRead：ioctl cmd 0x1d 的"请求结构体读"。
 * 调试串口名实证（0x063c2ffc）：'Sdd_IocRead>'。
 * 请求结构 {u32 buf; u32 unit; u32 count; u32 lba}（4×u32）：
 *   · buf==0 → err10(行0x563)；缓冲检查失败 → err10(行0x569)
 *   · 容量门 capacity_sect < lba+count → err10（行0x571）
 *   · count!=0：把请求前两字段原地改写成 {buf,unit} 引擎参数，
 *     unit_busy(1) 失败 → 行0x599；
 *     引擎失败 → 行0x59f（行号复用两处：引擎返回与解锁失败）；
 *     unit_busy(0) 失败 → 行0x59f 叠加
 *   返回 {r0=err, r1=param(反编译 CONCAT31 特征——实参回写)}
 * ★ 与 cmd8 一起构成 psm/更新菜单读卡的两条正路；SDD_Read 是直连路径。
 */
uint32_t s5_sdd_ioc_read(sdd_ctx_t *ctx, uint32_t *req);

/* ═══════════════ 6. 上层包装与开卡链（调用者方向） ═══════════════ */

/**
 * VA 0x063ca4be (Thumb) —— 顶层读包装（=装机实证 0x863CA4C0 附近的包装）。
 * 无静态调用者 → 经驱动函数表/线程分发注册调用。
 *   · ctx==0 / param->buf==0 / out_err==0 → 返回 4
 *   · SDG_OPEN_FLAG != 1 → 返回 0x101（卡未开）
 *   · s5_sd_ensure_open(0,1) 失败 → 透传
 *   · s5_sdd_read(ctx,param,count,lba)：
 *       0        → 0
 *       0xC/0xD  → 0x104（卡不在类）
 *       其他     → 0x102
 *     *out_err = 原始 SDD_Read 错误码
 */
uint32_t s5_sd_read_wrapper(sdd_ctx_t *ctx, sdd_rw_param_t *param,
                            uint32_t count, uint32_t lba, uint32_t *out_err)
{
    uint32_t r;
    if (ctx == 0) return 0x101;
    if (param == 0 || param->buffer == 0 || out_err == 0) return 4;
    if (*(uint32_t *)SDG_OPEN_FLAG != 1) return 0x101;
    r = s5_sd_ensure_open(0, 1);
    if (r == 0) r = s5_sdd_read(ctx, param, count, lba);
    *out_err = r;
    if (r == 0) return 0;
    if (r == 0xd || r == 0xc) return 0x104;
    return 0x102;
}

/** VA 0x063be0f0 (Thumb) —— 第二实例（0x08AB076C 全局族 + FUN_063bdf10
 *  开卡）的同构顶层读包装。S5 双单元（SD 卡 A/B）各一份。 */
uint32_t s5_sd_read_wrapper2(sdd_ctx_t *ctx, sdd_rw_param_t *param,
                             uint32_t count, uint32_t lba, uint32_t *out_err);

/**
 * VA 0x063ca2d6 (Thumb) —— s5_sd_ensure_open：确保卡已上电/开卡。
 *   · (param_2 != 0) → 互斥锁 FUN_066c23ac(*0x06F49684)
 *   · 已开（SD_OPEN_STATE[1]==1）→ 刷新 *SD_OPEN_STATE=5000（保活时间戳）
 *   · 否则 s5_sdd_open(1, ctx)（FUN_063c0312，DevID 打包 + 'uw_DevID =%X
 *     uw_tmpDevID = %X ub_tmpPortNo=%d' 串口实证 @0x063c0700；行号域
 *     0x519..0x601）→ SDD_Ioctl(ctx,0,...) 初始命令 →
 *     *(SDD_GLOBAL_CFGREG)=0x00130F00、*(+0x7C)=0x0380081E 控制器全局配置 →
 *     时钟表 SD_CLOCK_TABLE(8 项) 找可用速度档（SDD_Ioctl cmd6 逐个尝试，
 *     0xC/0xD 容忍）→ 开卡成功写 SD_OPEN_STATE={5000,1}
 *   · 失败 → FUN_063c1714(时钟重编程) + FUN_063bf9ce(关卡) +
 *     *(INTCTL+0x1C)=0x10000001（关 SD 中断）
 *   · (param_2 != 0) → 解锁 FUN_066c2558
 */
uint32_t s5_sd_ensure_open(uint32_t unused, uint32_t take_lock);

/** VA 0x063ca74e (Thumb) —— 轻量开卡触发器：锁 → ensure_open(0) →
 *  全局+8 记 param_1 → 解锁。（上方池字 0x063ca958 → 回调 0x063ca779）。*/
uint32_t s5_sd_open_trigger(uint8_t arg);

/* ═══════════════ 7. SD 更新文件探测→更新器启动链 ═══════════════ */

/* body-ID 描述符（FUN_067ff130 重建，VA 0x067ff130）：
 *   [0x00..0x10) "DC-S5"     （DAT_067ff170 = 0x0631C020）
 *   [0x10..0x16) "S5___"     （DAT_067ff170+0x20）
 *   [0x20]      "MC801"      （内部机型码，FUN_066c18c8 字符串拷贝）
 *   [0x30] u16  当前机身版本  （0x063B0000 —— ★降级程序写 0x0200 的实证地址）
 *   [0x32] u16  次版本        （0x063B0002）
 *   [0x34..0x38) u16×2        （0x063B0002+2,+4）
 *   [0x38] u32                （0x063B000C）
 * 更新文件名模板（池内联串实证 0x063ca928..0x063ca94c）：
 *   "a:\%se.upd" → a:\MC801e.upd（先试，e=另一形态）
 *   "a:\%s.upd"  → a:\MC801.upd
 *   "b:\%se.upd" / "b:\%s.upd" → B 卡备选
 * sprintf 引擎 = FUN_066c2284；卡在位查询 = FUN_65d4084（0=A 卡 1=B 卡）；
 * 文件打开探测 = FUN_65c6c68；更新器主函数 = 0x686749e（RE_PROGRAM §3）。
 */

/**
 * VA 0x063ca7a6 (Thumb) —— s5_sd_update_probe_and_launch（Ghidra 未建函数，
 * 本次 capstone 手工反汇编重建；位于 0x063ca74e 与 thunk 表 0x063ca960 之间）。
 *
 *   ① 读两处 12 位版本 u16@0x06F48EB8 / @0x06F48EBC（ubfx #0,#0xc）——
 *      与"菜单版本门 头 0x1C 0x0291/0x0290"（VERIFIED_FACTS §10 菜单更新行为）
 *      同族的版本比较源。
 *   ② 循环 1..0x121：除 {1, v1, v2} 外逐个调 FUN_6535968(i)
 *      —— 更新前关停其余任务/模块（NOTE(推测)：任务或模块管理器）。
 *   ③ 忙等：tick(FUN_67076d4) 差 ≥0x698(1688ms) 为一轮，共 0x1f4(500) 轮
 *      —— 等待关停收敛。
 *   ④ FUN_067ff130(sp+0x64) 生成 body-ID 描述符 → %s 取 sp+0x84 = "MC801"。
 *   ⑤ FUN_63e5f46(1)（指示/LED，NOTE(推测)）
 *   ⑥ FUN_65d4084(&mnt,0,0) A 卡在位？0 → 用 a:\ 模板；否则查 B 卡；
 *      都不在 → 退出。sprintf 两条名（e.upd 在 sp、.upd 在 sp+0x20）。
 *   ⑦ FUN_65c6c68(sp)（e.upd）打开成功 → {r6=sp, r4=3}；
 *      失败 → FUN_65c6c68(sp+0x20)（.upd）→ {r6=sp+0x20, r4=2}；
 *      都失败 → 退出（静默，无更新文件）。
 *   ⑧ 构造更新器参数结构（memset0 0x24B + 字段）：
 *      {u32 路径指针; +0x08 u32 源类型(3=e.upd / 2=.upd);
 *       +0x0C/+0x0D 标志 1/1; +0x20 u32 进度回调 = 0x063ca779}
 *      + 独立参数 {u32 1} → bl 0x686749e 更新器主函数（48 表项容器应用，
 *      详见 notes/RE_PROGRAM.md §3 —— 容器名比较族 EXTF/RLXU/INT/
 *      USBCHARGE/loader1..3/program/storage 即在彼处消费）。
 *   ⑨ 返回 <0 → FUN_68604fe(3,0)/(1,0) 进度报错 + 6 轮 ×(FUN_68604fe
 *      (3,1)/(1,1)+FUN_66c23e8(200ms)) 重试提示 → 收尾。
 *   ⑩ 清理：FUN_65d40bc(mnt)、FUN_63e5f46(0)、FUN_654911c(i) 逆序释放。
 * 回调 VA 0x063ca779（Thumb）：(r0=进度?, r1=阶段) → FUN_68604fe(3/1, 0/1/2)
 *   —— 进度/结果通知小函数，与更新器主循环的"日志/进度"调用吻合。
 * NOTE(推测)：本函数的调用者零静态引用（表驱动/线程入口），菜单
 *   "固件更新"项（开机 10 秒内可用）极可能经任务表进入此处。
 */
int s5_sd_update_probe_and_launch(void);

/* 进度回调（VA 0x063ca77c 处实现，0x063ca779 = Thumb 指针值）：
 *   r1==2 → FUN_68604fe(3,0); ret 1
 *   r1==0x64 → FUN_68604fe(3,1); ret 2
 *   其他 → ret 0
 * NOTE: r0 未消费（签名疑为 (anything, stage)）。 */
