/*
 * flash_program.c —— 更新器三步 flash 编程 + NAND 写驱动族。
 *
 * 来源：program.bin Thumb 反汇编（0x06860940..0x06860a90、0x068096da..0x068099b6、
 *       0x0640758c..0x064077e2）+ output/decompiled/program/ 对应 .c。
 *
 * flash 寻址双约定（实证）：
 *   A) 0x40000000 + NAND 偏移 —— 六模板/usbcharge 用的"存储分区相对"地址层
 *      （068099b6/06809992/068098b2；窗口 [0x40000000, 0x46AC0000)，
 *       由 DAT_06809b10=0x06AC0000 / DAT_06809b14=0x46AC0000 界定）。
 *      例：history 表 flash_off 0x020A0000 − storage 基址 0x1240000 = 0xE60000
 *          → 0x40E60000，与容器表完全自洽。
 *   B) 分区单位 + 扇区号 —— 阶段④三步用的层：
 *      loader 块（06860a52→06407758，扇区 8/0x10/0x18/0x20 特殊步进对应
 *      loader1 冗余拷贝区）、program/其余条目（0680970a 选数据分区 +
 *      0680972e/06809758 扇区写，目标 = (flash_off − storage基址)>>9）。
 *
 * NAND 底层（VERIFIED_FACTS §0 权威）：读原语 0x86407618（(页,页数,缓冲)，
 * 每页 2112 步进）；驱动状态 @0x08aaa7c0（init 标志）；就绪门 u16@0x08AB4766==1
 * （06860a52/06860a1e/068609d0 全部先查，非 1 → 返回 5=本家族"未就绪"码）。
 */

#include <stdint.h>
typedef uint8_t  u8;  typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;

typedef struct {
    u32 mode, pad04, src, pad0c, first_len, pad14, src_end, src_end_hi,
        rest_len, rest_hi, part_unit, pad2c;
} s5_upd_loader_cmd_t;

#define S5_FLASH_READY      0x08AB4766  /* u16 就绪门（==1 才允许写）*/
#define S5_FLASH_NAND_INIT   0x08AAA7C0  /* 驱动 init 标志（064074a8 自初始化）*/
#define S5_FLASH_NAND_CTX    0x08CDEC24  /* 06407xxx 族命令上下文 */
#define S5_FLASH_WINDOW_SZ   0x06AC0000  /* DAT_06809b10：0x40xxxxxx 层窗口大小 */
#define S5_FLASH_WINDOW_END  0x46AC0000  /* DAT_06809b14 */
#define S5_FLASH_STAGING     0x08E9ACD8  /* DAT_06809b18：512B 读改写暂存页 */
#define S5_FLASH_REGIONTBL   0x06FAE67C  /* DAT_06809b20：3×{start,len} 保护区表 */
#define S5_FLASH_DRVSTATE    0x08AAA7C4  /* DAT_06809b24 */
#define S5_DRV_RET_READY5   5           /* "未就绪/成功"双语义返回值（家族约定）*/

extern void *s5_memcpy(void *dst, const void *src, u32 n);
extern void  s5_delay_ms(int ms);                    /* 066c23e8 */
extern u32   s5_take_sem(int n);                     /* 0668076c */
extern u32   s5_give_sem(int n, u32 old);            /* 066807e4 */
extern void  s5_mutex_take(u32 id);                 /* 066c23ac */
extern void  s5_mutex_give(u32 id);                 /* 066c2558 */

/* ---- 本文件内部函数前向声明（定义顺序与 VA 序一致）---- */
u32 s5_flash_cmd3(u32 a, u32 b, u32 c);             /* VA 0x06860a1e */
u32 s5_flash_cmd4(u32 a, u32 b, u32 c, u32 d);      /* VA 0x068609d0 */
u32 s5_flash_engine_core(u32 a, u32 b, u32 c);      /* VA 0x0686078a */
u32 s5_upd_lock(int on);                            /* VA 0x06448eda */
void s5_upd_lock_enter(void);                       /* VA 0x06448a32 */
void s5_upd_lock_exit(void);                        /* VA 0x06448f42 */

/* ---- NAND 底层命令层（0x06407xxx 族；详见文件尾注释）---- */
extern u32 s5_nand_cmd3(u32 a, u32 b, u32 c);                 /* 0x064076d6 */
extern u32 s5_nand_write_sectors(u32 a, u32 b, u32 c, u32 d); /* 0x0640758c */
extern u32 s5_nand_write_loader(u32 m, u32 l1, u32 l2, u32 src, u32 end, u32 part); /* 0x06407758 */
extern u32 s5_flash_rw_at_ex(u32 flash_addr, u32 buf, u32 len, u32 flag);  /* VA 0x068098b2 */

/* =====================================================================
 * 06860964  flash 临界区进入（参数须为 1）：事件 0x11C + 信号量 8 +
 * 计数器 u32@0x08AB4766 + 1（0x0867… 计数由 06860990 对称递减）。
 * ===================================================================== */
u32 s5_flash_begin(void)                            /* VA 0x06860964 */
{
    u32 old;
    if (*(u16 *)(void *)S5_FLASH_READY != 1) return 3;   /* 参数非 1 或未就绪 */
    s5_mutex_take(0x11c);
    old = s5_take_sem(8);
    *(u32 *)(void *)S5_FLASH_READY += 1;             /* DAT_06860a8c：写深度计数 */
    s5_give_sem(8, old);
    return 0;
}

u32 s5_flash_end(void)                               /* VA 0x06860990 */
{
    u32 old = s5_take_sem(8);
    if (*(u32 *)(void *)S5_FLASH_READY != 0)
        *(u32 *)(void *)S5_FLASH_READY -= 1;
    s5_give_sem(8, old);
    s5_mutex_give(0x11c);
    return 0;
}

/* =====================================================================
 * 068096da  bit17（加密 loader 块）前置：在 loader 写前对 loader 区做
 * 两次擦除/校验（06860a1e(0, 0x8E, 0) + 06860a1e(0, 0x33C, 1)），
 * 任一非 0 → −1（主函数据此报 0x8000000C）。
 * NOTE(推测)：0x8E = storage 单位−4 的 loader 副本区；0x33C = 尾部校验段。
 * ===================================================================== */
u32 s5_flash_loader_erase_check(void)               /* VA 0x068096da */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_cmd3(0, 0x8e, 0);                  /* 06860a1e → 064076d6 */
    if (r == 0)
        r = s5_flash_cmd3(0, 0x33c, 1);
    s5_flash_end();
    return r == 0 ? 0 : (u32)-1;
}

/* =====================================================================
 * 06860a1e / 068609d0  命令包装（就绪门 + 尾转 NAND 命令层）
 *   06860a1e(a,b,c) → 064076d6(a,b,c)         （擦除/选择类）
 *   068609d0(a,b,c,d) → 0640758c(a,b,c,d)     （扇区写引擎）
 * ===================================================================== */
u32 s5_flash_cmd3(u32 a, u32 b, u32 c)              /* VA 0x06860a1e */
{
    if (*(u16 *)(void *)S5_FLASH_READY != 1) return S5_DRV_RET_READY5;
    return s5_nand_cmd3(a, b, c);                   /* 0x064076d6 */
}

u32 s5_flash_cmd4(u32 a, u32 b, u32 c, u32 d)       /* VA 0x068609d0 */
{
    if (*(u16 *)(void *)S5_FLASH_READY != 1) return S5_DRV_RET_READY5;
    return s5_nand_write_sectors(a, b, c, d);       /* 0x0640758c */
}

/* =====================================================================
 * 06860a52  阶段④第一片：loader1+2+3 连写（0x30B 命令块）
 * 语义：mode 取命令低字节（0=常规）；调 06407758(mode, first_len=0x1000,
 * rest_len=块总长−0x1000, src=loader1 RAM 地址, [栈]=src+0x1000,
 * [栈+4]=part_unit(u16))。06407758 内部按扇区迭代，并在扇区 8/0x10/0x18
 * （偏移 0x1000/0x2000/0x3000）把写指针切回 src、在 0x20（0x4000）切到
 * src_end —— 对应 loader1 四冗余拷贝 + stub 页布局（VERIFIED_FACTS §0）。
 * 成功 → 1，失败/未就绪 → 5。
 * ===================================================================== */
u32 s5_flash_loader_block(s5_upd_loader_cmd_t *cmd) /* VA 0x06860a52 */
{
    u32 mode = cmd->mode & 0xff;
    u32 st[2];
    if (*(u16 *)(void *)S5_FLASH_READY != 1) return S5_DRV_RET_READY5;
    if (mode == 1) mode = 1; else mode = 0;
    st[0] = cmd->src_end;                            /* [sp]   = src+0x1000 */
    st[1] = cmd->part_unit & 0xffff;                /* [sp+4] = 分区单位(u16) */
    return s5_nand_write_loader(mode, cmd->first_len, cmd->rest_len,
                                cmd->src, st[0], st[1]);   /* 0x06407758 */
}

/* =====================================================================
 * 0680970a  阶段④第二片前置：选数据分区/擦除窗口
 * 调用形态（主函数）：s5_flash_select_data_part(0, storage_unit − 4)。
 * ===================================================================== */
u32 s5_flash_select_data_part(u32 a, u32 unit_m4)   /* VA 0x0680970a */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_cmd3(a, unit_m4, 0);               /* 06860a1e → 064076d6 */
    s5_flash_end();
    return r == 0 ? 0 : (u32)-1;
}

/* =====================================================================
 * 0680972e  阶段④第二片：program 整段写
 * 调用形态：s5_flash_write_program(size, data)；
 * 实参展开 → 068609d0(0, (data+0x1FF)>>9, size, 0)。
 * NOTE(推测)：data 为 RAM 暂存地址，(data+0x1FF)>>9 是驱动侧目的扇区换算
 * （program 的 flash_off=0x80000 → 0x400 扇区；驱动按分区窗口解释）。
 * ===================================================================== */
u32 s5_flash_write_program(u32 size, u32 data)      /* VA 0x0680972e */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_cmd4(0, (data + 0x1ff) >> 9, size, 0);   /* 068609d0 */
    s5_flash_end();
    return r == 0 ? 0 : (u32)-1;
}

/* =====================================================================
 * 06809758  阶段④第三片：逐条目扇区连写（512B 粒度）
 * 调用形态：s5_flash_write_sectors((flash_off−storage基址)>>9, size>>9, data)
 * → 068609d0(sec, nsec, data, 1)。
 * ===================================================================== */
u32 s5_flash_write_sectors(u32 sec, u32 nsec, u32 data)   /* VA 0x06809758 */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_cmd4(sec, nsec, data, 1);          /* 标志 1 = 写路径 */
    s5_flash_end();
    return r == 0 ? 0 : (u32)-1;
}

/* =====================================================================
 * 068608d0  异步写引擎（usbcharge 路径：参数 = {size, flash_off} 指针）
 * 独占锁 06448eda(1) 下调 0686078a(pair, 0, 0) 直到不再返回 1（进行中）；
 * 无锁环境置 ctx+1/ctx+0x24=1 后轮询 10ms。返回 [ctx+0x24]（0=完成）。
 * ===================================================================== */
u32 s5_flash_engine(u32 pair_ptr, u32 b, u32 c)     /* VA 0x068608d0 */
{
    u32 r;
    if (s5_upd_lock(1) == 1) {                      /* 06448eda */
        s5_upd_lock_enter();                        /* 06448a32 */
        r = s5_flash_engine_core(pair_ptr, 0, 0);   /* 0686078a */
        s5_upd_lock_exit();                         /* 06448f42 */
        while (r == 1)
            r = s5_flash_engine_core(0, 0, 0);
        s5_upd_lock(0);
        return r;
    }
    /* 无锁分支：置忙后 10ms 轮询 */
    *(u8  *)(S5_FLASH_NAND_CTX + 1) = 1;
    *(u32 *)(S5_FLASH_NAND_CTX + 0x24) = 1;
    s5_flash_engine_core(pair_ptr, b, c);
    while (*(u32 *)(S5_FLASH_NAND_CTX + 0x24) == 1)
        s5_delay_ms(10);
    return *(u32 *)(S5_FLASH_NAND_CTX + 0x24);
}

/* =====================================================================
 * 0640758c  NAND 扇区写引擎（0x68609d0 的底层；Ghidra 全量反编译在手）
 * 首次进入自初始化（u8@0x08AAA7C0）；命令寄存器 @0x08CDEC24：
 *   +0x00 目的扇区号 | +0x04 步进阶段 | +0x08 当前源地址 | +0x0C 命令码
 *   +0x03 = 0x30（页写命令）| +0x0E 分区单位
 * 逐扇区推进（+0x08 += 0x200），经 064061fa/06406456 与 NAND 状态机交互；
 * 错误码经 thunk 06772f5a 上报。返回 0 成功 / 0xFFFFFFFF 失败。
 * ===================================================================== */

/* ===================== 0x40xxxxxx 地址层（模板/usbcharge 用） ===================== */

/* 068099b6  带保护区检查的 flash 写：addr 落在 0x06fae67c 三段保护区
 *（0x0D131000..0x0D180800 等，bit31 掩蔽比较）→ 只做合并写（uVar5=0 路径）；
 * 否则常规写。窗口界检查在 068098b2。返回 0 成功 / 0x80000001 系错误。*/
u32 s5_flash_write_at(u32 flash_addr, u32 src, u32 len)   /* VA 0x068099b6 */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_rw_at_ex(flash_addr, src, len, 1);  /* 068098b2 内核 */
    s5_flash_end();
    return r == 0 ? 1 : 0;                           /* 成功回 1（原约定）*/
}

/* 06809992  无保护区检查的 flash 读写（usbcharge 读当前区用）*/
u32 s5_flash_rw_at(u32 flash_addr, u32 buf, u32 len)      /* VA 0x06809992 */
{
    u32 r;
    s5_flash_begin();
    r = s5_flash_rw_at_ex(flash_addr, buf, len, 0);
    s5_flash_end();
    return r;
}

/* 068098b2  扇区读改写内核：
 *   (flash_addr − 0x40000000) 必须落在窗口 [0, 0x06AC0000) 且
 *   flash_addr+len ≤ 0x46AC0000；
 *   非扇区对齐头/尾用 0x08E9ACD8 暂存页读-改-写（068609b6 单页原语，
 *   就绪门 u16@0x08AB4766==1 否则 5）；整扇区直写。
 *   NOTE(推测)：部分拷贝方向显示该层同时承担"读回"用途（usbcharge
 *   先用它取当前区），完整方向语义由调用方参数决定。*/
extern u32 s5_flash_rw_at_ex(u32 flash_addr, u32 buf, u32 len, u32 flag);  /* VA 0x068098b2 */

/* 068609b6  单页原语门：u16@0x08AB4766==1 → 064074b2；否则 5。*/
extern u32 s5_flash_page_op(void);                  /* VA 0x068609b6 */
