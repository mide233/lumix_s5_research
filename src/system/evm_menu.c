/*
 * ============================================================================
 *  LUMIX DC-S5  ThreadX 主固件 — EVM 工程菜单模块重建
 *  module: evm_menu.c
 *
 *  EVM = Engineering Menu（工程菜单）。DEV_ASSIST_FINDINGS §2.1 断言泄漏源文件
 *  evm_menu_info / evm_aspect / evm_sysconf（本文件分别重建三者）。
 *
 *  核心发现：
 *   • evm_menu_info.c 的菜单参数读取器是一族"TBB 29 项分发"函数
 *     （0x06455398 / 0x06455512 / 0x06455356 尾跳族 0x064551b0・0x064552b8），
 *     其中前两个是 Ghidra 未索引成函数的代码块（本文件首次完整解码）。
 *   • 参数表 @0x062AF000：15 个 u32 字 × 6 个有符号 5 位槽（bit0-4/5-9/
 *     10-14/15-19/20-24/25-29）＝90 个打包参数；文件镜像全零 → BSS 运行时填充
 *     （与 DEV_ASSIST §2.6 更新控制结构同款模式，值只在 RAM 出现）。
 *   • evm_sysconf.c FUN_06829cbe = 按机型(model id)的出厂默认值初始化器，
 *     写 ~0x1B18 字节设置结构（本文件全文重建）。
 *   • 隐藏功能名（COLOR_BAR/TEST_TONE/FORMAT_SD_CARD/SET_OSD*…）只存在于
 *     按键事件名表 0x06F10040（129 项），该表零静态引用 → 菜单构造/分发
 *     函数在静态镜像中【不可达】（负结果，详见文件尾）。
 * ============================================================================
 */

#include <stdint.h>

/* ==========================================================================
 * 1. RAM 全局（BSS，运行时填充）
 * ========================================================================== */

/* EVM 菜单参数表（90 个有符号 5 位参数；文件镜像全零） */
#define S5_EVM_PARAM_TBL       ((volatile uint32_t *)0x062AF000u)
/* EVM 当前值/状态结构（getter 的 RAM 默认来源） */
#define S5_EVM_STATE           ((volatile uint8_t *)0x08CB0EF0u)   /* +0x40 word、+0x42/+0x43 字节 */
#define S5_EVM_STATE2          ((volatile uint8_t *)0x08CC0DA0u)  /* +0xA80 字节（FUN_066b6baa 参数） */
/* 强制覆盖标志：非 0 且 item==5 时 getter 返回 0 */
#define S5_EVM_FORCE0_FLAG     (*(volatile uint8_t *)0x08CA9888u)
/* FUN_06455356 分流开关：==1 走备用分发器 0x064552b8 */
#define S5_EVM_ALT_SEL         (*(volatile uint8_t *)0x08CC58E6u)

/* 参数提取：word_off 相对表基址，lsb∈{0,5,10,15,20,25}，宽 5 位有符号 */
static int32_t s5_evm_par(uint32_t word_off, uint32_t lsb)
{
    uint32_t v = S5_EVM_PARAM_TBL[word_off >> 2];
    uint32_t r = (v >> lsb) & 0x1Fu;
    return (int32_t)(r | (r & 0x10u ? 0xFFFFFFE0u : 0u));
}

/* ==========================================================================
 * 2. 门控函数
 * ========================================================================== */

/* FUN_06452d4e — VA 0x06452d4e (Thumb) */
/* EVM 模式选择（RAM 全局 2 位字段，DAT_06452dd8=0x08CB0F5C，-0x66=0x08CB0EF6）：
 * 0=基本表(B 分发)，非 0=扩展表(A 分发) */
static uint32_t s5_sys_evm_mode_sel(void)
{
    return (uint32_t)((*(volatile uint8_t *)0x08CB0EF6u) & 3u) >> 1;
}

/* FUN_06455378 — VA 0x06455378 (Thumb)（与 FUN_06455190 同体逻辑） */
/* evm_menu_shading_cor_movie_enable：动态影像阴影补偿修正是否启用 */
static int s5_sys_evm_shading_cor_movie_enable(void)
{
    extern int s5_movie_mode_check(uint8_t mode);        /* FUN_066b6baa */
    if (s5_movie_mode_check(S5_EVM_STATE2[0xA80]) != 0)
        return 0;
    return (*(volatile uint16_t *)(S5_EVM_STATE + 0x40) & 1u) != 0;
}

/* ==========================================================================
 * 3. 菜单参数读取器（3 个 getter，每个 29 项 TBB 分发）
 *    item 0..0x1C；case 落在 default(4,6,7,17..25,27) 返回默认值。
 * ========================================================================== */

/*
 * VA 0x06455398 (Thumb) —— Ghidra 未索引（TBB 分发未被识别成函数）
 * getval_a：槽组 {0,2,4}（bit0-4 / bit10-14 / bit20-24），字偏移 +8..+0x30。
 * 门控：!shading_cor_movie_enable → RAM 默认 *(0x08CB0EF0+0x42)；
 *       mode_sel()==0 → 分发 B（基本表），非 0 → 分发 A（扩展表）。
 */
static int32_t s5_sys_evm_get_s024_a(uint32_t item)
{
    /* 默认值：0x062AF008 字节低 5 位（原码 ldrb [r5,#8]; sbfx #0,#5） */
    int32_t v = (int32_t)(*(volatile uint8_t *)((uint8_t *)S5_EVM_PARAM_TBL + 8) & 0x1Fu);
    if (v & 0x10) v |= ~(int32_t)0x1F;

    if (!s5_sys_evm_shading_cor_movie_enable())
        return S5_EVM_STATE[0x42];

    if (item >= 0x1D)
        goto done;

    if (s5_sys_evm_mode_sel() != 0) {
        /* 分发 A（TBB @0x064553b8，29 项）—— 扩展表 */
        switch (item) {
        case 0:  v = s5_evm_par(0x14, 20); break;
        case 1:  v = s5_evm_par(0x18,  0); break;
        case 2:  v = s5_evm_par(0x18, 10); break;
        case 3:  v = s5_evm_par(0x18, 20); break;
        case 5:  v = s5_evm_par(0x1C,  0); break;
        case 8:  v = s5_evm_par(0x1C, 10); break;
        case 9:  v = s5_evm_par(0x1C, 20); break;
        case 10: v = s5_evm_par(0x20,  0); break;
        case 11: v = s5_evm_par(0x20, 10); break;
        case 12: v = s5_evm_par(0x20, 20); break;
        case 13: v = s5_evm_par(0x24,  0); break;
        case 14: v = s5_evm_par(0x24, 10); break;
        case 15: v = s5_evm_par(0x24, 20); break;
        case 16: v = s5_evm_par(0x28,  0); break;
        case 26: v = s5_evm_par(0x2C, 20); break;
        case 28: v = s5_evm_par(0x30, 10); break;
        default: break;             /* 4,6,7,17..25,27 → 保持默认值 */
        }
    } else {
        /* 分发 B（TBB @0x06455496，29 项）—— 基本表 */
        switch (item) {
        case 0:  v = s5_evm_par(0x08,  0); break;
        case 1:  v = s5_evm_par(0x08, 10); break;
        case 2:  v = s5_evm_par(0x08, 20); break;
        case 3:  v = s5_evm_par(0x0C,  0); break;
        case 5:  v = s5_evm_par(0x0C, 10); break;
        case 8:  v = s5_evm_par(0x0C, 20); break;
        case 9:  v = s5_evm_par(0x10,  0); break;
        case 10: v = s5_evm_par(0x10, 10); break;
        case 11: v = s5_evm_par(0x10, 20); break;
        case 12: v = s5_evm_par(0x14,  0); break;
        case 13: v = s5_evm_par(0x14, 10); break;
        case 14: v = s5_evm_par(0x28, 10); break;
        case 15: v = s5_evm_par(0x28, 20); break;
        case 16: v = s5_evm_par(0x2C,  0); break;
        case 26: v = s5_evm_par(0x2C, 10); break;
        case 28: v = s5_evm_par(0x30,  0); break;
        default: break;
        }
    }
done:
    if (S5_EVM_FORCE0_FLAG != 0 && item == 5)
        v = 0;
    return v;
}

/*
 * VA 0x06455512 (Thumb) —— Ghidra 未索引
 * getval_b：槽组 {0,2,4}，字偏移 +0x30..+0x44（分发 C，TBB @0x0645552c）。
 * 默认值 = 字 +0x30 的 bit20-24。
 */
static int32_t s5_sys_evm_get_s024_b(uint32_t item)
{
    int32_t v = s5_evm_par(0x30, 20);

    if (!s5_sys_evm_shading_cor_movie_enable())
        return S5_EVM_STATE[0x42];

    if (item < 0x1D) {
        switch (item) {
        case 0:  v = s5_evm_par(0x30, 20); break;
        case 1:  v = s5_evm_par(0x34, 20); break;
        case 2:  v = s5_evm_par(0x38,  0); break;
        case 3:  v = s5_evm_par(0x38, 20); break;
        case 5:  v = s5_evm_par(0x3C,  0); break;
        case 8:  v = s5_evm_par(0x38,  0); break;
        case 9:  v = s5_evm_par(0x38, 20); break;
        case 10: v = s5_evm_par(0x3C,  0); break;
        case 11: v = s5_evm_par(0x3C, 20); break;
        case 12: v = s5_evm_par(0x38, 10); break;
        case 13: v = s5_evm_par(0x40, 20); break;
        case 14: v = s5_evm_par(0x44,  0); break;
        case 15: v = s5_evm_par(0x44, 10); break;
        case 16: v = s5_evm_par(0x44, 20); break;
        case 26: v = s5_evm_par(0x34,  0); break;
        case 28: v = s5_evm_par(0x34, 10); break;
        default: break;
        }
    }
    if (S5_EVM_FORCE0_FLAG != 0 && item == 5)
        v = 0;
    return v;
}

/*
 * FUN_06455356 — VA 0x06455356 (Thumb)
 * getval_s135：槽组 {1,3,5}（bit5-9 / bit15-19 / bit25-29）。
 * 原函数体是 6 字节蹦床：FUN_06452596(item,item,item) 判定合法性后
 * 尾跳 0x064551b0（常规）或 0x064552b8（S5_EVM_ALT_SEL==1 时备用），
 * Ghidra 把尾跳目标反编译进了本函数体。两分发器 case 表保真如下。
 */
static int32_t s5_sys_evm_get_s135(uint32_t item)
{
    extern uint32_t s5_evm_item_check(uint32_t a, uint32_t b, uint32_t c); /* FUN_06452596 */
    int32_t v;

    if (s5_evm_item_check(item, item, item) != 0 && S5_EVM_ALT_SEL == 1) {
        /* 备用分发器 0x064552b8：字偏移 +0x30..+0x44，槽 5/15/25 */
        v = s5_evm_par(0x30, 25);
        if (!s5_sys_evm_shading_cor_movie_enable())
            return S5_EVM_STATE[0x43];
        switch (item) {
        case 0:  v = s5_evm_par(0x30, 25); break;
        case 1:  v = s5_evm_par(0x34, 25); break;
        case 2:  v = s5_evm_par(0x38,  5); break;
        case 3:  v = s5_evm_par(0x38, 25); break;
        case 5:  v = s5_evm_par(0x3C,  5); break;
        case 8:  v = s5_evm_par(0x3C, 15); break;
        case 9:  v = s5_evm_par(0x3C, 25); break;
        case 10: v = s5_evm_par(0x40,  5); break;
        case 11: v = s5_evm_par(0x40, 15); break;
        case 12: v = s5_evm_par(0x38, 15); break;
        case 13: v = s5_evm_par(0x40, 25); break;
        case 14: v = s5_evm_par(0x44,  5); break;
        case 15: v = s5_evm_par(0x44, 15); break;
        case 16: v = s5_evm_par(0x44, 25); break;
        case 26: v = s5_evm_par(0x34,  5); break;
        case 28: v = s5_evm_par(0x30, 15); break;   /* 0x1c */
        default: break;
        }
    } else {
        /* 常规分发器 0x064551b0：字偏移 +0x08..+0x30，槽 5/15/25 */
        v = s5_evm_par(0x08, 5);
        if (!s5_sys_evm_shading_cor_movie_enable())
            return S5_EVM_STATE[0x43];
        if (s5_sys_evm_mode_sel() != 0) {
            switch (item) {
            case 0:  v = s5_evm_par(0x14, 25); break;
            case 1:  v = s5_evm_par(0x18,  5); break;
            case 2:  v = s5_evm_par(0x18, 15); break;
            case 3:  v = s5_evm_par(0x18, 25); break;
            case 5:  v = s5_evm_par(0x1C,  5); break;
            case 8:  v = s5_evm_par(0x1C, 15); break;
            case 9:  v = s5_evm_par(0x1C, 25); break;
            case 10: v = s5_evm_par(0x20,  5); break;
            case 11: v = s5_evm_par(0x20, 15); break;
            case 12: v = s5_evm_par(0x20, 25); break;
            case 13: v = s5_evm_par(0x24,  5); break;
            case 14: v = s5_evm_par(0x24, 15); break;
            case 15: v = s5_evm_par(0x24, 25); break;
            case 16: v = s5_evm_par(0x28,  5); break;
            case 26: v = s5_evm_par(0x2C, 25); break;
            case 28: v = s5_evm_par(0x30,  5); break;
            default: break;
            }
        } else {
            switch (item) {
            case 0:  v = s5_evm_par(0x08,  5); break;
            case 1:  v = s5_evm_par(0x08, 15); break;
            case 2:  v = s5_evm_par(0x08, 25); break;
            case 3:  v = s5_evm_par(0x0C,  5); break;
            case 5:  v = s5_evm_par(0x0C, 15); break;
            case 8:  v = s5_evm_par(0x0C, 25); break;
            case 9:  v = s5_evm_par(0x10,  5); break;
            case 11: v = s5_evm_par(0x10, 25); break;
            case 12: v = s5_evm_par(0x14,  5); break;
            case 13: v = s5_evm_par(0x14, 15); break;
            case 14: v = s5_evm_par(0x28, 15); break;
            case 15: v = s5_evm_par(0x28, 25); break;
            case 16: v = s5_evm_par(0x2C,  5); break;
            case 26: v = s5_evm_par(0x2C, 25); break;
            case 28: v = s5_evm_par(0x30,  5); break;
            default: break;
            }
        }
    }
    if (S5_EVM_FORCE0_FLAG != 0 && item == 5)
        v = 0;
    return v;
}

/* ==========================================================================
 * 4. EVM 消息层（T-Kernel 风格命名：tget_mpf＝取内存池块）
 * ========================================================================== */

/*
 * FUN_067f0dda — VA 0x067f0dda (Thumb)
 * EVM 命令消息装配+发送：
 *   从内存池 *DAT_067f0f3c 取一块（FUN_0677581c = tget_mpf；失败打印断言
 *   "EVM tget_mpf=%08X, tid=%02X" 并返回 -1），拷贝 param_6 的 ≤0x60 字节
 *   载荷，经 FUN_067ea590 定时发送。
 */
int s5_sys_evm_msg_send(uint32_t p1, uint32_t p2, uint32_t p3, uint32_t p4,
                        uint32_t cb, const void *payload, uint32_t len, int tid)
{
    extern int  s5_mpf_get(uint32_t pool, void **blk, int tmo);   /* FUN_0677581c */
    extern void s5_memcpy_fwd(void *d, const void *s, uint32_t n);/* FUN_066c22b4 */
    extern uint32_t s5_msg_timed_send(uint32_t, uint32_t, uint32_t, uint32_t,
                                       uint32_t, uint32_t, uint32_t, int); /* FUN_067ea590 */
    extern int  s5_mpf_rel_blk(void *blk);                    /* FUN_067f0dd0(单参：块归还) */
    extern void s5_dbg_print(void *buf, const char *fmt, ...);    /* FUN_066c2284 */

    void  *blk;
    int    r;
    uint32_t n = (len > 0x60) ? 0x60 : len;

    r = s5_mpf_get(*(uint32_t *)0x06F49ED8u /*DAT_067f0f3c 池对象*/, &blk, tid);
    if (r == -0x32 && tid == 0)
        return -2;
    if (r != 0) {
        char eb[0x20];
        s5_dbg_print(eb, "EVM tget_mpf=%08X, tid=%02X", r, tid);
        return -1;
    }

    s5_memcpy_fwd(blk, payload, n);
    r = (int)s5_msg_timed_send(p1, p2, p3, p4, cb, (uint32_t)(uintptr_t)blk, 0, tid);
    if (r != 0)
        s5_mpf_rel_blk(blk);
    return r;
}

/*
 * FUN_067ea590 — VA 0x067ea590 (Thumb)
 * 定时消息发送：超时参数按 *10+1 量化（-1 = 永久等待），
 * 从 6 号内存池取块，填 {p2,p3,p4,p5,p6}，经 FUN_066f2716 定时投递，
 * 失败归还池块。返回 0 成功 / 0xFFFFFFFF 超时 / 0xFFFFFFFE 池错误。
 */
uint32_t s5_msg_timed_send(uint32_t p1, uint32_t p2, uint32_t p3, uint32_t p4,
                           uint32_t p5, uint32_t p6, uint32_t p7, int tmo)
{
    extern int  s5_mpf_get(uint32_t pool, void **blk, int tmo);   /* FUN_0677581c */
    extern int  s5_mbf_timed_put(uint32_t d, void *m, int t);     /* FUN_066f2716 */
    extern int  s5_mpf_release(uint32_t pool, void *blk);         /* FUN_065a2be8 */

    int q = (tmo == 0) ? 0 : (tmo == -1) ? -1 : tmo / 10 + 1;
    int t = (q == -1) ? -1 : q * 10;
    uint32_t *m;

    if (s5_mpf_get(6, (void **)&m, t) == -0x32)
        return 0xFFFFFFFEu;

    m[0] = p2; m[1] = p3; m[2] = p5; m[3] = p6; m[4] = p4;
    if (s5_mbf_timed_put(p1, m, (q == -1) ? -1 : q * 10) == -0x32) {
        s5_mpf_release(6, m);
        return 0xFFFFFFFEu;
    }
    s5_mpf_release(6, m);
    return 0;
}

/* ==========================================================================
 * 5. evm_aspect.c —— 画幅模式校验
 * ========================================================================== */

/*
 * FUN_067e6962 — VA 0x067e6962 (Thumb)
 * 画幅值合法性：param_2 低 12 位取 (val&0xF00)>>8 ∈ {1,2,3,4,7,8,9,10}
 * 合法；否则返回断言串指针 s_evm_aspect_c_067e6c90（"evm_aspect.c"）。
 * （原函数返回 {结果, 指针} 8 字节对，此处按指针语义重建。）
 */
const char *s5_sys_evm_aspect_check(uint32_t param_1, uint32_t param_2)
{
    static const char s_evm_aspect_c[] = "evm_aspect.c";   /* VA 0x067e6c90 */

    switch ((param_2 & 0xF00u) >> 8) {
    case 1: case 2: case 3: case 4: case 7: case 8: case 9: case 10:
        return (const char *)(uintptr_t)param_1;
    default:
        return s_evm_aspect_c;
    }
}

/* ==========================================================================
 * 6. evm_sysconf.c —— 机型出厂默认值初始化器（FUN_06829cbe 全文重建）
 *    sc = 系统设置结构（~0x1B18 字节）；param_1/param_3 为装载阶段参数；
 *    model = FUN_066c1c72() 机型码（0x104..0x131，另有 0x109..0x113 的
 *    嵌套 TBB @0x06829d78：→0x06829dcc/0x06829e00/0x06829e1c/0x06829e28/
 *    0x06829ee8 五块，同语义折叠）。
 * ========================================================================== */

#define SC8(o)    sc[(o)]
#define SC16(o)   (*(volatile uint16_t *)(sc + (o)))
#define SC32(o)   (*(volatile uint32_t *)(sc + (o)))

/* FUN_06829cbe — VA 0x06829cbe (Thumb) */
void s5_sys_evm_sysconf_defaults(int param_1, uint8_t *sc, int param_3)
{
    extern uint32_t s5_model_id(void);            /* FUN_066c1c72 */
    extern void     s5_sc_post1(uint8_t *sc);      /* FUN_06829c1e */
    extern void     s5_sc_post2(uint8_t *sc);      /* FUN_06829bfe */
    extern void     s5_sc_post3(uint8_t *sc);      /* FUN_06829b80 */
    extern void     s5_sc_post4(uint8_t *sc);      /* FUN_06829a68 */
    extern void     s5_sc_post5(uint8_t *sc);      /* FUN_068299d0 */
    extern void     s5_sc_post6(uint8_t *sc);      /* FUN_06829892 */
    extern uint32_t s5_hdr_type(void);            /* FUN_0682867e */
    extern uint8_t  s5_lcd_kind(void);             /* FUN_067c3360(2) */
    extern int      s5_ex_tele_conv_check(void);   /* FUN_06450246 */
    extern int      s5_global_flag(void);          /* FUN_066c1c46 */

    uint32_t model = s5_model_id();
    int      i;

    if (sc == (uint8_t *)0)
        return;   /* 原码 undefined8 返回值：sc==NULL 时高位携 "evm_sysconf.c"
                   串指针（池 DAT_0682af30 = 0x06829B3C），否则携 0x1B14 */

    /* ---- 阶段 1：机型相关头部字段（六元组 SC8(0x140D)/SC8(0x138C)/SC32(0x1478)/
       SC32(0x147C)/SC8(0x1401)/SC8(0x146B)；原函数用共享代码块拼装） ---- */
    switch (model) {
    case 0x117: case 0x118: case 0x119: case 0x121:      /* S5 家族 */
        SC8(0x140D) = 2;  SC8(0x138C) = 1;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 0;
        break;
    case 0x108: case 0x12C:
        SC8(0x140D) = 2;  SC8(0x138C) = 1;
        SC32(0x1478) |= 0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 1;
        break;
    case 0x104:
        SC8(0x140D) = 0;  SC8(0x138C) = 0xD;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 0;
        break;
    case 0x103:
        SC8(0x140D) = 1;  SC8(0x138C) = 4;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) |= 2u;                    /* 唯二置位组之一 */
        SC8(0x1401) = 1;  SC8(0x146B) = 0;
        break;
    case 0x105: case 0x11B: case 0x128: case 0x129: case 0x130:
        SC8(0x140D) = 2;  SC8(0x138C) = 1;
        SC32(0x1478) |= 0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 1;  SC8(0x146B) = 1;
        break;
    case 0x120:
        SC8(0x140D) = 0;  SC8(0x138C) = 1;
        SC32(0x1478) |= 0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 1;
        break;
    case 0x122: case 1: case 0xC:
        SC8(0x140D) = 1;  SC8(0x138C) = 1;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) |= 2u;                    /* 唯二置位组之一 */
        SC8(0x1401) = 0;  SC8(0x146B) = 0;
        break;
    case 0x124: case 0x12A: case 299: case 0x12D: case 0x12E: case 0x131:
        SC8(0x140D) = 2;  SC8(0x138C) = 1;
        SC32(0x1478) |= 0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 1;
        break;
    case 0x107:
        SC8(0x140D) = 0;  SC8(0x138C) = 6;
        SC32(0x1478) |= 0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 1;  SC8(0x146B) = 1;
        break;
    case 0x106:
        SC8(0x140D) = 0;  SC8(0x138C) = 7;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 1;  SC8(0x146B) = 0;
        break;
    case 0x109: case 0x10A: case 0x10B: case 0x10C: case 0x10D:
    case 0x10E: case 0x10F: case 0x110: case 0x111: case 0x112: case 0x113:
        /* 嵌套 TBB @0x06829d78（11 项）→ 五个同语义块：
           0x109/0x10B/0x111/0x113→0x06829dcc；0x10F/0x112→0x06829e00；
           0x10C/0x10D/0x110→0x06829e1c；0x10E→0x06829e28；0x10A→0x06829ee8 */
        SC8(0x140D) = 0;  SC8(0x138C) = 0;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 0;
        break;
    default:   /* 0x11A,0x11C..0x11F,0x123,0x125..0x127,0x12F 及 0x114..0x116
                  （Ghidra switch-lowering 后 bVar28=true 并入本块） */
        SC8(0x140D) = 0;  SC8(0x138C) = 0;
        SC32(0x1478) &= ~0x40000000u;
        SC32(0x147C) &= ~2u;
        SC8(0x1401) = 0;  SC8(0x146B) = 0;
        break;
    }

    /* ---- 阶段 2：公共默认值（字段按字面偏移保真转写） ---- */
    *(volatile uint16_t *)0x062B2664 = 0;   /* DAT_0682a0ac 模块级标量清零 */
    SC32(0x0A10) &= ~0x10u;
    SC8(0x0E61) = (s5_model_id() == 1 || s5_model_id() == 0x122 ||
                   s5_model_id() == 0x123) ? 3 : 2;
    s5_sc_post1(sc);                                    /* FUN_068272c4 族前处理 */
    if (s5_global_flag() == 0) { SC8(0x146B) = 0; }
    if (param_3 != 0) {
        SC8(0x02) = 0xB;  SC8(0x03) = 1;
        SC32(0x0A08) &= ~4u;
    }
    SC8(0x0A43) = 3;   SC8(0x0A68) = 0;
    SC8(0x0D04) = 0xFE; SC8(0x0D05) = 0xFE;
    SC8(0x13FD) = 2;   SC8(0x13FE) = 9;
    SC8(0x14CC) = 1;   SC8(0x14CD) = 0; SC8(0x14CE) = 0;
    SC8(0x13F3) = 1;   SC8(0x13F4) = 1; SC8(0x13FB) = 1;
    SC8(0x13FF) = (s5_global_flag() == 1) ? 0 : 1;
    SC8(0x1570) = 1;   SC8(0x156F) = 1;
    SC32(0x0A04) &= ~0x10800000u;
    SC32(0x148C) &= ~0xC00u;
    SC8(0x0D4F) = 0x4E; SC8(0x0A27) = 0;
    SC8(0x0EC7) = 1;   SC8(0x0EC8) = 4; SC8(0x0EC9) = 9; SC8(0x0ECA) = 4;
    SC8(0x0D66) = 0;   SC8(0x0D67) = 0;
    SC8(0x0A41) = 1;   SC8(0x0A42) = 1;
    SC16(0x0A48) = 0x24; SC16(0x0A4A) = 0x24;
    SC8(0x0A66) = 1;   SC8(0x0A24) = 1;
    SC16(0x13B0) = 2;  SC8(0x13B2) = 1; SC8(0x13B3) = 10;
    SC32(0x1478) &= ~0x80000000u;
    SC8(0x1902) = 1;   SC8(0x1AE4) = 1; SC8(0x1AFC) = 0;
    SC32(0x1488) &= ~0x200000u;
    SC8(0x1411) = (uint8_t)s5_hdr_type();
    SC8(0x1412) = 0;
    SC8(0x0E6)  = 1;   SC8(0x0E70) = 0;
    SC16(0x0E5A) = 3;  SC16(0x0E5C) = 3; SC16(0x0E5E) = 3;
    for (i = 0; i < 8; i++) { SC32(0x0A8 + 4 * i) = 0xFFFFFFFFu; }
    for (i = 0; i < 3; i++) {
        SC32(0x48  + 4 * i) = 0; SC32(0x54 + 4 * i) = 0;
        SC32(0x60  + 4 * i) = 0; SC32(0x6C + 4 * i) = 0;
        SC32(0x78  + 4 * i) = 0; SC32(0x84 + 4 * i) = 0;
        SC32(0x90  + 4 * i) = 0; SC32(0x9C + 4 * i) = 0;
        SC32(0xDA4 + 4 * i) = 0; SC32(0xDB0 + 4 * i) = 0;
        SC32(0xDBC + 4 * i) = 0; SC32(0xDC8 + 4 * i) = 0;
        SC32(0xDD4 + 4 * i) = 0; SC32(0xDE0 + 4 * i) = 0;
        SC32(0xDEC + 4 * i) = 0; SC32(0xDF8 + 4 * i) = 0;
    }
    SC8(0x1468) = 1;
    SC32(0x1484) = (SC32(0x1484) & ~0x02000000u) | 0x04000002u;
    SC8(0x0A69) = 0;
    SC32(0x0A08) = (SC32(0x0A08) & ~0x4000FF00u);
    SC8(0x0ADC) = 1;
    SC32(0x0A0C) &= ~0x18000u;
    SC16(0x0A44) = 0xA0; SC16(0x0A46) = 0x78;
    SC16(0x0A50) = 0x24;
    SC16(0x0A4C) = 0;  SC16(0x0A4E) = 0; SC16(0x0A52) = 0;
    SC16(0x0A54) = 0;  SC16(0x0A56) = 300;
    SC32(0x0A14) &= ~0x180000u;
    SC16(0x0CF2) = 0;  SC16(0x0CF4) = 0; SC16(0x0CF6) = 0;
    SC16(0x0CF8) = 0;  SC16(0x0CFA) = 0; SC16(0x0CFC) = 0;
    SC16(0x0D06) = 0x24; SC16(0x0D08) = 0x24; SC16(0x0D0A) = 0x24;
    SC16(0x0D0C) = 0x24; SC16(0x0D0E) = 0x24; SC16(0x0D10) = 0x24;
    SC16(0x0D62) = 300;
    SC8(0x0D64) = 1;   SC8(0x0D61) = 1;
    SC32(0x0A18) &= ~3u;
    SC8(0x0D6C) = 0;   SC8(0x0D6A) = 1; SC8(0x1572) = 0; SC8(0x0D6B) = 1;
    SC8(0x0CEB) = 0;   SC8(0x0CEC) = 0;
    SC8(0x0D94) = 0;   SC8(0x0D95) = 0; SC8(0x0CEA) = 0; SC8(0x0F80) = 0;
    for (i = 0; i < 9; i++) {
        SC16(0x1520 + 2 * i) = 0; SC16(0x1532 + 2 * i) = 0;
        SC16(0x1544 + 2 * i) = 0; SC16(0x1556 + 2 * i) = 0;
    }
    SC8(0x1515) = 0;
    SC8(0x1669) = 0; SC8(0x166A) = 0; SC8(0x166B) = 0; SC8(0x166C) = 0;
    SC8(0x166D) = 0; SC8(0x166E) = 0; SC8(0x166F) = 0; SC8(0x1670) = 0;
    SC16(0x1568) = 0x170; SC16(0x0E72) = 0x170;
    SC8(0x0E6F) = 0;  SC8(0x0F89) = 0;
    SC16(0x156A) = 0xA0; SC16(0x156C) = 0x78;
    SC16(0x0EBC) = 0x70; SC16(0x0EBE) = 0x70; SC16(0x0EC0) = 0x70;
    SC16(0x0E54) = 0x70; SC16(0x0E56) = 0x70; SC16(0x0E58) = 0x70;
    SC16(0x0A58) = 0;   SC16(0x0A5A) = 0; SC16(0x0A5C) = 300;
    SC32(0x1488) &= ~0xFu;
    SC32(0x0A0C) |= 0x20000u;
    SC8(0x0D00) = 1;   SC8(0x0D01) = 0; SC8(0x0D5F) = 0; SC8(0x0D60) = 2;
    SC8(0x1425) = 1;   SC8(0x0A29) = 0;
    SC32(0x0A10) &= ~0x60002000u;
    SC16(0x0A5E) = 0xA0; SC16(0x0A60) = 0x78;
    SC16(0x0A62) = 0x8E; SC16(0x0A64) = 0x39;
    SC32(0x0A14) &= ~0x0C004000u;
    SC8(0x0D4C) = 3;   SC8(0x0D4D) = 3;
    SC8(0x1407) = 6; SC8(0x1408) = 6; SC8(0x1409) = 6; SC8(0x140A) = 6;
    SC8(0x140B) = 6; SC8(0x140C) = 6;
    SC8(0x1403) = 10; SC8(0x1404) = 10; SC8(0x1405) = 10; SC8(0x1406) = 10;
    SC8(0x13F5) = 0;  SC8(0x13FC) = 0; SC8(0x0A67) = 0;
    SC32(0x0A04) = (SC32(0x0A04) & ~0x42000000u) | 0x500000u;
    SC8(0x13F6) = 1;
    SC32(0x14C0) &= ~0x40000u;
    SC8(0x13A8) = 0;
    SC32(0x0A08) &= ~0x48000000u;
    SC8(0x13F7) = 3;   SC8(0x142C) = 3;
    SC8(0x13F8) = 0;   SC8(0x13F9) = 0; SC8(0x13FA) = 1;
    SC8(0x1475) = 0;   SC8(0x1476) = 0; SC8(0x1400) = 1;
    SC32(0x147C) &= ~0x100u;
    SC8(0x138D) = 0;   SC8(0x138E) = 0;
    SC16(0x1390) = 9999; SC8(0x1392) = 99; SC8(0x1393) = 99;
    SC16(0x1394) = 9999; SC8(0x1396) = 99; SC8(0x1397) = 99;
    SC8(0x1410) = 1;
    SC8(0x1413) = (uint8_t)s5_hdr_type(); SC8(0x1414) = 0;
    SC8(0x1575) = 0;
    SC32(0x0A14) &= ~0x02000000u;
    SC8(0x0B9C) = 0;   SC8(0x0B9D) = 0x50; SC8(0x0B9E) = 100;
    SC16(0x0F4E) = 0x50; SC16(0x0F50) = 5;  SC16(0x0F52) = 100;
    SC16(0x0F54) = 5;  SC16(0x0F56) = 0;   SC16(0x0F58) = 2;
    SC16(0x0F5A) = 0;  SC16(0x0F5C) = 2;
    SC8(0x1398) = 1;   SC8(0x0B12) = 0; SC8(0x139E) = 1;
    SC8(0x139F) = 7; SC8(0x13A0) = 7; SC8(0x13A1) = 7; SC8(0x13A2) = 7;
    SC8(0x1671) = 0;   SC8(0x1672) = 0; SC8(0x1673) = 0;
    SC8(0x13A3) = 1;   SC8(0x13A4) = 0; SC8(0x13A5) = 0; SC8(0x13A6) = 1;
    SC8(0x13A7) = 7;   SC16(0x13AA) = 2;
    SC8(0x13AC) = 0;   SC8(0x13AD) = 1; SC8(0x13AE) = 0;
    SC8(0x147A) = 1;   SC8(0x13B4) = 0; SC8(0x13B5) = 1; SC8(0x13B6) = 0;
    SC16(0x13BA) = 0;  SC8(0x13B8) = 0;
    SC16(0x13C0) = 0;  SC16(0x13C2) = 0; SC16(0x13C4) = 0; SC16(0x13C6) = 0;
    SC16(0x13C8) = 0;  SC16(0x13CA) = 0; SC16(0x13CC) = 0; SC16(0x13CE) = 0;
    SC16(0x13D6) = 0;  SC16(0x13D8) = 0; SC16(0x13DA) = 0;
    SC16(0x13DC) = 0;  SC16(0x13D0) = 0;
    SC8(0x13D4) = 0xFF;
    SC8(0x13F1) = 1;   SC8(0x13F2) = 0;
    SC32(0x1478) = (SC32(0x1478) & ~0x3C000000u) | 0x03000000u;
    SC8(0x1399) = 0;   SC8(0x139A) = 0;
    SC32(0x0A10) |= 0x60000u;
    SC8(0x0F8C) = 2;   SC8(0x0F8D) = 2; SC8(0x0ECD) = 0;
    SC8(0x1AFE) = 2;   SC8(0x1AFF) = 0;
    SC8(0x1573) = 0;   SC8(0x1574) = 2; SC8(0x1589) = 0;
    SC8(0x0D9A) = 1;   SC8(0x0EB2) = 0; SC8(0x0EB3) = 1; SC8(0x0EB4) = 0;
    SC8(0x0E6A) = 0;   SC8(0x0EC6) = 0; SC8(0x0A6A) = 1; SC8(0x0E75) = 1;
    SC32(0x0A04) |= 0x20000000u;
    SC32(0x1480) = (SC32(0x1480) & ~0x100u) | 1u;
    SC8(0x1478) = 2;   /* *puVar24 字节视角 */
    SC8(0x0A25) = 4;
    SC32(0x147C) &= ~0x04000401u;
    /* 33×u16 静态表拷贝（DAT_0682aa2c=0x06F162CC）→ sc+0xA6C，
       +0x42..+0x84 → sc+0xB4E；实测值 0x23,0x20,0x37,0x29,0xC7,0x100,0x100,
       0x4F×9,0x2A,0x22,0x00,0x50,0x36,0x4F,0x2B,0xC8,0x4F,0x34,0x4F×4,0x36,0x4F,0xC8 */
    for (i = 0; i < 0x21; i++) {
        SC16(0x0A6C + 2 * i) = ((volatile uint16_t *)0x06F162CCu)[i];
        SC16(0x0B4E + 2 * i) = ((volatile uint16_t *)0x06F162CCu)[0x21 + i];
    }
    SC8(0x0EB6) = 1; SC8(0x0EB8) = 1; SC8(0x0EB9) = 1; SC8(0x0EBA) = 1;
    SC8(0x0ABC) = 1;
    SC32(0x0A10) &= ~0x08000000u;
    SC32(0x0A08) = (SC32(0x0A08) & ~0x800000FFu) | 0x2000000u;
    SC32(0x0A0C) = (SC32(0x0A0C) & ~0x330u) | 0xCu;
    SC8(0x1654) = 0;   SC8(0x1655) = 2;
    SC32(0x1658) = 0;  SC32(0x165C) = 0; SC32(0x1660) = 0; SC32(0x1664) = 0;
    SC8(0x1668) = 1;   SC8(0x1AFD) = 1;
    SC32(0x0A04) = (SC32(0x0A04) & ~0x03000000u) | 0x08000000u;
    SC8(0x138A) = 0;   SC8(0x138B) = 0;
    SC32(0x147C) &= ~0x18u;
    if (param_1 == 0 || param_1 == 1) {
        SC32(0x147C) &= ~0x4u;
        SC8(0x140E) = 0;
    }
    *(volatile uint8_t *)0x062B2CBA = 0;    /* DAT_0682aa30 模块级字节清零 */
    SC32(0x0A0C) |= 0x40000u;
    SC32(0x0A18) |= 0x400000u;
    SC8(0x0ADA) = 1;   SC8(0x0ADB) = 1;
    SC8(0x0BA0) = 0;   SC8(0x0BAA) = 0;
    SC32(0x0A14) &= ~0x00020001u;
    SC32(0x0A08) = (SC32(0x0A08) & ~0x080030u) | 0x40u;
    SC16(0x0D12) = 0xC9;
    SC8(0x1571) = 1;   SC8(0x1418) = 0; SC8(0x1419) = 1; SC8(0x1424) = 0;
    SC8(0x0B13) = 0;
    SC32(0x0A10) &= ~0x400020u;
    SC8(0x0B0E) = 1;
    s5_sc_post1(sc);
    SC16(0x13D2) = 0x32;
    if (SC8(0x141A) != 0) SC8(0x141A) = 1;
    SC16(0x141C) = 0x7FFF; SC16(0x141E) = 0;
    SC8(0x1426) = 0;   SC8(0x142B) = 1; SC8(0x0EC5) = 0;
    SC32(0x0A18) &= ~4u;
    SC8(0x0B35) = 0;   SC8(0x0B38) = 0; SC8(0x0B39) = 0;
    SC32(0x0A10) &= ~0xC000u;
    SC8(0x0BB9) = 0x2A; SC8(0x0BBA) = 0x22; SC8(0x0D98) = 0;
    SC32(0x0A08) &= ~0x218000u;
    SC8(0x14C3) = 1;
    SC8(0x1456) = 0;   SC8(0x1459) = 0; SC8(0x1469) = 0; SC8(0x1479) = 0;
    SC8(0x146C) = 0;   SC8(0x1473) = 0; SC8(0x1474) = 10;
    SC32(0x1484) = (SC32(0x1484) & ~0x01000000u) | 0x0C00000u;
    SC32(0x147C) = (SC32(0x147C) & ~0x10000000u) | 0x08000000u;
    SC32(0x1480) = (SC32(0x1480) & ~0x04000000u) | 0x3F00000u;
    s5_sc_post2(sc);                                    /* FUN_06829bfe */
    SC32(0x1484) = (SC32(0x1484) & ~0x2800FFE0u) | 0x10000010u;
    SC32(0x1488) &= ~0x10u;
    SC8(0x14CB) = 0;
    SC32(0x0A10) |= 0x200u;
    SC8(0x0BA1) = 0;
    SC32(0x1480) &= ~0x200u;
    SC8(0x0CED) = 1;   SC8(0x0D99) = 1;
    SC32(0x0A18) = (SC32(0x0A18) & ~0x740u) | 0x38B8u;
    SC8(0x0E6B) = 1;   SC8(0x0E6C) = 1; SC8(0x0E6D) = 0;
    SC32(0x0A14) |= 0x40E00000u;
    SC32(0x147C) = (SC32(0x147C) & ~0x1FFFu) | 0x40000000u;
    if (s5_ex_tele_conv_check() == 1) {
        SC8(0x1454) = 9; SC8(0x1455) = 9; SC8(0x1457) = 9; SC8(0x1458) = 9;
    } else {
        SC8(0x1454) = 8; SC8(0x1455) = 0; SC8(0x1457) = 8; SC8(0x1458) = 0;
    }
    SC8(0x1517) = 0;   SC8(0x1518) = 2;
    SC8(0x1519) = (uint8_t)s5_lcd_kind();
    SC8(0x151A) = 0;   SC8(0x151B) = 0; SC8(0x151C) = 0;
    SC8(0x151D) = 1;   SC8(0x151E) = 0; SC8(0x1516) = 0;
    SC8(0x14D0) = 0;
    /* "PANASONA" 8 字符（u16 数组视角 0x5F/0x50/0x41/0x4E/0x41/0x41/0x4E/0x41） */
    SC16(0x14D2) = 0x5F; SC16(0x14D4) = 0x50; SC16(0x14D6) = 0x41;
    SC16(0x14D8) = 0x4E; SC16(0x14DA) = 0x41; SC16(0x14DE) = 0x41;
    SC16(0x14E0) = 0x4E; SC16(0x14E2) = 0x41;
    for (i = 0; i < 0x17; i++) SC16(0x14E6 + 2 * i) = 0xFFFF;
    SC8(0x1514) = 0;
    SC32(0x0A10) &= ~0x10000u;
    SC32(0x0A0C) &= ~0x1000000u;
    SC32(0x0A08) |= 0x1000u;
    SC32(0x148C) &= ~0x10u;
    SC32(0x1490) = 0x12; SC32(0x1494) = 0x15;
    SC8(0x0D4A) = 0;
    SC32(0x0A14) = (SC32(0x0A14) & ~0x1000100u) | 0x20000000u;
    SC16(0x0D54) = 0xA0; SC16(0x0D56) = 0x78;
    SC16(0x0D58) = 0;    SC16(0x0D5A) = 0;
    SC8(0x0D9B) = 0;     SC8(0x0D9D) = 6; SC8(0x0D9E) = 6;
    SC8(0x0D9F) = 6;     SC8(0x0DA0) = 6;
    SC8(0x0E07) = 0;     SC8(0x0E08) = 0;
    SC16(0x0E0A) = 0xA0; SC16(0x0E0C) = 0x78; SC16(0x0E0E) = 0x24;
    SC16(0x0E10) = 0xA0; SC16(0x0E12) = 0x78; SC16(0x0E14) = 0x24;
    SC16(0x0E16) = 0xA0; SC16(0x0E18) = 0x78; SC16(0x0E1A) = 0x24;
    SC8(0x0E1C) = 0;     SC8(0x0E1D) = 0;
    SC16(0x0E1E) = 0x170; SC16(0x0E20) = 0x170; SC16(0x0E22) = 0x170;
    SC16(0x0E24) = 1; SC16(0x0E26) = 1; SC16(0x0E28) = 1;
    SC8(0x0E9B) = 0;   SC8(0x0E9C) = 0;
    SC16(0x0E9E) = 0x170; SC16(0x0EA0) = 0x170; SC16(0x0EA2) = 0x170;
    SC16(0x0EA4) = 7;   SC16(0x0EA6) = 7;  SC16(0x0EA8) = 7;
    SC8(0x0E2A) = 0;   SC8(0x0E2B) = 0;
    SC16(0x0E2C) = 0x70; SC16(0x0E2E) = 0x70; SC16(0x0E30) = 0x70;
    SC16(0x0E32) = 3;  SC16(0x0E34) = 3; SC16(0x0E36) = 3;
    SC8(0x0E38) = 0;   SC8(0x0E39) = 0;
    SC16(0x0E3A) = 0x70; SC16(0x0E3C) = 0x70; SC16(0x0E3E) = 0x70;
    SC16(0x0E40) = 3;  SC16(0x0E42) = 3; SC16(0x0E44) = 3;
    SC8(0x0E46) = 0;   SC8(0x0E47) = 0;
    SC16(0x0E48) = 0x70; SC16(0x0E4A) = 0x70; SC16(0x0E4C) = 0x70;
    SC16(0x0E4E) = 3;  SC16(0x0E50) = 3; SC16(0x0E52) = 3;
    SC8(0x0E60) = 0;
    SC8(0x1588) = 1;   SC8(0x0E63) = 2; SC8(0x0E96) = 0;
    SC16(0x0E98) = 0x96;
    SC8(0x0EB1) = 0;   SC8(0x0F8E) = 1; SC8(0x0F71) = 2;
    s5_sc_post3(sc);                                    /* FUN_06829b80 */
    SC8(0x1674) = 2;
    SC32(0x148C) = (SC32(0x148C) & ~0x6000u) | 0x19000u;
    s5_sc_post4(sc);                                    /* FUN_06829a68 */
    SC8(0x0E9A) = 0;   SC8(0x0EAA) = 0xB; SC8(0x0EAB) = 1; SC8(0x0EAC) = 0;
    extern void s5_memcpy_fwd(void *d, const void *s, uint32_t n);   /* FUN_066c22b4 */
    s5_memcpy_fwd(sc + 0xEAD, (const void *)0x062B25C0, 4);   /* DAT_0682af24（静态 4B=0）*/
    /* 4×u16 双表拷贝：0x06300000+900(=0x06300384) → sc+0xE86；
       0x06300000+0x386(=0x06300386) → sc+0xE8E（实测值 {0x863,0x840,0x8D0,0x880}
       与 {0x935,0x8A6,0,0}，疑 EVF/LCD 亮度类默认） */
    for (i = 0; i < 4; i++) {
        SC16(0x0E86 + 2 * i) = *(volatile uint16_t *)(0x06300384u + 2 * i);
        SC16(0x0E8E + 2 * i) = *(volatile uint16_t *)(0x06300386u + 2 * i);
    }
    s5_sc_post5(sc);                                    /* FUN_068299d0 */
    SC8(0x0F2)  = 1;   SC8(0x0D39) = 6; SC8(0x0F5F) = 0;
    SC16(0x0F60) = 0;  SC16(0x0F62) = 0;
    extern void s5_avio_ctx_init(void);                 /* FUN_068483e8 */
    s5_avio_ctx_init();
    SC8(0x1AE5) = 0; SC8(0x1AE6) = 0; SC8(0x1AE7) = 0; SC8(0x1AE8) = 0;
    SC8(0x1AE9) = 0; SC8(0x1AEA) = 0; SC8(0x1AEB) = 0; SC8(0x1AEC) = 0;
    s5_sc_post6(sc);                                    /* FUN_06829892 */
    SC8(0x1AF4) = 1;
    SC32(0x0A18) |= 0x800000u;
    SC8(0x0F81) = 0;   SC8(0x0F82) = 0;
    SC8(0x0A26) = 0;
    SC32(0x1B0C) = 0;  SC16(0x1B10) = 0; SC16(0x1B12) = 0; SC32(0x1B14) = 0;
}

/* ==========================================================================
 * 7. 隐藏工程功能名 —— 按键事件表 0x06F10040 解析（Python 实测）
 *    表项 {char* 名, u32 事件码}，129 项；名称串在 0x0708xxxx 簇（file 0xe04xxx）。
 *    【负结果·排查面】在 program.bin 内寻找 COLOR_BAR/TEST_TONE/FORMAT_SD_CARD/
 *    SET_OSD* 等名字的菜单构造/分发函数：
 *      ① 字面量池反查（u32==串VA 全扫）→ 全部命中仅在 0x06F100xx 即按键表自身的
 *        名字指针列 —— 无任何代码池引用这些串；
 *      ② movw/movt 直接量 → 反编译树 grep 0x7f05/0x70d5/0x6f10 类立即数零命中；
 *      ③ EVM/ENGINEERING/factory/koutei 关键词 → 命中 evm_menu_info/aspect/
 *        sysconf 模块（本文件重建）、avio_audio_factory_*（0x0647b2xx 串簇）、
 *        AVIO_LCD_Driver_Fact_WB_*（0x064845xx 串簇）、BISNR GAIN ADJUST
 *        （0x064c58e0）、DSC_FACT_TEST_%d（0x0647a2b4，无池引用）；
 *      ④ 表基址/表内指针全文件扫描 → 仅 misaligned 高熵流偶现（RE_PROGRAM §5
 *        终判一致：keyevent_tbl 零静态引用）。
 *    【结论】隐藏功能名的消费链在静态镜像不可达：按键表以寄存器/参数传递的
 *    基址在运行时被装配（或作为 psm/遥控协议的名字字典按名匹配——psm 侧
 *    NET_EVT_SERVICE_MENU_* 17 个事件与之呼应，见 DEV_ASSIST §3.4）。
 *    复活这些功能的可行入口：hook 键事件注入（名字→事件码见下表）或
 *    psm NET_EVT_SERVICE_MENU_* 通道；直接从 ThreadX 静态代码改菜单不可行。
 *
 *    隐藏/功能命令名段实测（事件码=表第二列，Python 逐项解析）：
 *      CAPTURE_SCREEN        =0x00000000   SET_OSDPC            =0x00000002
 *      NEXT_LANGUAGE         =0x00000000   SET_OSDMD            =0x00000000
 *      PREV_LANGUAGE         =0x00000000   SET_OSDMSG           =0x00000004
 *      COLOR_BAR             =0x00000000   SET_OSDDSPMODE       =0x00000001
 *      TEST_TONE             =0x00000000   SET_OSDMSG_ONE_SHOT  =0x00000003
 *      FORMAT_SD_CARD        =0x00000000   CLEAR_OSDMSG         =0x00000005
 *      SYSTEM_FREQUENCY      =0x00000000   TRIGGER              =0x00000001
 *      ASPECT                =0x00000000   REPEAT               =0x00000003
 *      PICTURE_SIZE          =0x00000000   ONE_SHOT             =0x00000100
 *      PICTURE_QUALITY       =0x00000000   OPEN                 =0x00000000
 *      MOVIE_FORMAT          =0x00000000   FUNCTION_SW          =0x00000002
 *      FRONT_FN_LEVER        =0x00000000   NOTIFY_OVERHEAT      =0x00000007
 *      KEY_VIEW_MODE         =0x00000000   LED_POWER            =0x00000001
 *      KEY_RESET             =0x00200000   LED_SELF             =0x00000002
 *      KEY_SET               =0x00400000   LED_WIFI             =0x00000003
 *      STATUS_LCD_BACKLIGHT_SWITCH =0x400  LED_SD_CARD1          =0x00000004
 *                                        （LED_SD_CARD2 表内为 0）
 *    FACTORY_WIFI_TEST 名称在第二字符串簇 0x070B5502（不在 0x06F10040 表
 *    扫描窗内——表名指针列未覆盖该簇；DEV_ASSIST §2.5 判定其属按键/事件名族）。
 *    物理键位段（RE_PROGRAM §5 权威）：SHUTTER_HALF=0x200 SHUTTER_FULL=0x800
 *    MOVIE=0x400 Q_MENU=0x4000 POWER_OFF=4 KEY_DOWN=1 LEFT=2 UP=8 RIGHT=0x10 …
 * ============================================================================
 */
