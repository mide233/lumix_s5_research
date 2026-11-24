/*
 * container.c —— 更新容器表项：分类扫描原语 + USBCHARGE 判定/分发 + EEPROM 家族应用
 *              + flags=2 六数据模板应用。
 *
 * 来源：output/decompiled/program_seed/ 对应 .c + program.bin Thumb 反汇编复核。
 * 覆盖函数：
 *   068c72f6 表项总数 | 068c7306 取 24B 描述符 | 066bdd24 名字比较
 *   0686740e USBCHARGE 判定 | 06867b4e USBCHARGE 应用分发 | 06867da4 全表终检
 *   068c351c/068c3504 eep_ow_a/b 影子刷新 | 068c37ce eep_act_a/b | 06867e0a eep_fix 页恢复
 *   068c37dc/068c3802/068c3826/068c384a/068c386e/068c3892 六数据模板
 *   06449314 机身版本查询 | libc shim（066c22b4/066c261c/066c259c/068f905c）
 *
 * 核心发现（实证）：
 *   - 24B 描述符 {name[12], data_ptr, size, flash_off} 与源表 stride 无关；
 *     大容器（hdr+8 ≥ 0x200）条目 stride=0x5C（92B），小容器 stride=0x18（24B）。
 *   - EEPROM 家族在写 flash 前一律用相机"实时影子"覆盖容器镜像：
 *       eep_adj  ← 0x062E0000（0x20000B 全量）
 *       eep_act  ← 0x06320000（flags*0x80，仅 flags==4 时）
 *       eep_fix  ← 0x0631C020(+0x10) + 0x0631C040(+6) + 0x06300000+页*0x200（0xbf/0xff 页）
 *       eep_ow_a/b ← 0x062A0000+寄存器号*0x200（脚本化寄存器表，0x1FE/0x200 两种长度）
 *     → 伪造容器时这些分区的"内容"会被机身数据改写，明文 SHA 校验发生在改写【前】
 *       （068c6dfa 已完成），故改写不影响校验，只影响最终落盘字节。
 *   - 六模板目标 flash 地址 = 0x40000000 + (容器 flash_off − storage 基址 0x1240000)：
 *       history 0x40E60000 | lens_hist 0x40EA0000 | fileinfo 0x426E0000
 *       ninsho_db 0x427C0000 | wifi_info 0x42880000 | menu_save 0x428A0000
 *     与容器表 flash_off 完全自洽（例：history 0x020A0000−0x1240000=0xE60000）。
 */

#include <stdint.h>
#include <string.h>   /* memset/memcpy/strncmp shim 底座 */
typedef uint8_t  u8;  typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;

/* ---- 来自 updater_main.c 的共享类型 ---- */
typedef struct { u8 raw[0x164]; } s5_upd_ctx_t;
typedef struct { char name[12]; u32 data; u32 size; u32 flash_off; } s5_upd_desc_t;

/* ---- 更新控制块 / 全局 ---- */
#define S5_UPD_CTRL          0x06318000  /* 更新控制块（update_control.c）*/
#define S5_UPD_ERR1          0x80000005u /* DAT_068c7384-0x61 */
#define S5_UPD_ERR2          0x80000006u /* DAT_068c7384-0x60 */
#define S5_UPD_ERR3          0x80000003u /* DAT_068c6da8-(-1)→set-key 参数错 */
#define S5_UPD_USBCHG_ERRB   0x80000004u /* DAT_06867724：USBCHARGE 错误基 */
#define S5_UPD_ERR_BASE      0x80000064u
#define S5_UPD_KEYSHADOW     0x062A9000  /* DAT_06867744：USBCHARGE 修订号影子 +0x288 */
#define S5_UPD_FLASHWIN_BASE 0x40000000  /* flash 寻址基址（0x40000000+NAND 偏移）*/
#define S5_UPD_STORAGE_BASE  0x01240000  /* storage 分区基址（0x92<<0x11）*/

extern int  s5_upd_name_cmp(const char *a, const char *b);   /* 本文件 */
extern void s5_memcpy(void *dst, const void *src, u32 n);     /* 066c22b4 */
extern void s5_memset0(void *dst, u32 n);                     /* 066c261c */
extern u32  s5_flash_write_at(u32 flash_addr, u32 src, u32 len); /* 068099b6 flash_program.c */
extern u32  s5_flash_rw_at(u32 flash_addr, u32 buf, u32 len);   /* 06809992（读当前区）*/
extern u32  s5_flash_engine(u32 a, u32 b, u32 c);               /* 068608d0 {size,off} 写 */
extern void s5_notify(u32 code);                               /* 06772e6c 错误上报 */

/* =====================================================================
 * 068c72f6  表项总数
 * 门：ctx+0x10（验签完成）必须非 0；返回 *(ctx+0x5c) 即表头 count 字。
 * ===================================================================== */
u32 s5_upd_entry_count(s5_upd_ctx_t *upd)   /* VA 0x068c72f6 (Thumb) */
{
    u32 *tbl;
    if (upd->raw[0x10] == 0)
        return S5_UPD_ERR1;                 /* 0x80000005：容器未验签 */
    tbl = *(u32 **)(void *)&upd->raw[0x5c];
    return *tbl;                            /* N（其后 +4 为条目 0）*/
}

/* =====================================================================
 * 068c7306  取第 idx 个 24B 描述符 → *out
 * 条目基址 = tbl + 4 + idx*stride；stride 由 hdr+8（块大小）决定：
 *   < 0x200 → 0x18（24B 小容器）    ≥ 0x200 → 0x5C（92B 大容器）
 * 字段：name[12] 原样拷贝；out->data = ctx+0x2C + entry+0x0C（tag32 → 绝对 RAM 地址）；
 *       out->size = entry+0x10；out->flash_off = entry+0x14。
 * ===================================================================== */
u32 s5_upd_get_entry(s5_upd_ctx_t *upd, int idx, s5_upd_desc_t *out)  /* VA 0x068c7306 */
{
    u32 *tbl, *entry, hdr_blk;
    if (upd->raw[0x10] == 0) return S5_UPD_ERR1;      /* 未验签 */
    tbl = *(u32 **)(void *)&upd->raw[0x5c];
    if (idx < 0 || (s32)*tbl <= idx) return S5_UPD_ERR2;  /* 越界 0x80000006-99?? 0x80000066-0x63 */
    if (out == 0) return S5_UPD_ERR1 + 1;             /* 0x80000066-0x64 */
    hdr_blk = *(u32 *)(void *)&upd->raw[0x58] == 0 ? 0
            : *(u32 *)(*(u32 *)(void *)&upd->raw[0x58] + 8);   /* hdr+8 块大小 */
    entry = tbl + 1 + (hdr_blk < 0x200 ? idx * 0x18 / 4 : idx * 0x5c / 4);

    s5_memcpy(out->name, entry, 0x0c);                /* strncpy 12B（068f8fec）*/
    out->flash_off = entry[5 - 1];                   /* entry+0x14 */
    out->size      = entry[4 - 1];                   /* entry+0x10 */
    out->data      = *(u32 *)(void *)&upd->raw[0x2c] + entry[3 - 1]; /* payload+tag32 */
    return 0;
}

/* =====================================================================
 * 066bdd24  NUL 终止字符串比较（对齐优化版 strcmp，零==相等）
 * 逐 u32 扫描 + DAT_066bddc0(0x01010101) 零字节检测；返回 0 当且仅当
 * 两串在 NUL 前完全一致。反编译 74 行为同一语义的分字节尾路。
 * ===================================================================== */
int s5_upd_name_cmp(const char *a, const char *b)    /* VA 0x066bdd24 */
{
    /* 保真提示：原实现含 4 级展开的取指优化；此处保留语义等价的单循环。*/
    while (*a != '\0' && *a == *b) { a++; b++; }
    return (u8)*a - (u8)*b;
}

/* =====================================================================
 * 06449314  查询机身当前版本（u16）→ *out_ver；成功返回 5（本家族以 5 为成功）
 * 走 064497fe 服务通道（0x08ab1410-0x80 表 + DAT_06449698）；
 * 失败时重试 16×10ms 后仍回 5，但 *out_ver 读 [DAT_06449694+0x20c]。
 * ===================================================================== */
u32 s5_upd_query_body_version(u32 *out_ver);         /* VA 0x06449314（外部实现）*/

/* =====================================================================
 * 0686740e  USBCHARGE 条目判定（data=解密后条目镜像, out_apply）
 * 语义（反汇编实证）：
 *   data 非 "USBCHARGE" 头 → 0x8000000B
 *   u16@0x06318008：==1 → 强制应用；==2 → 不应用直接 0；
 *   其他值 → 查询机身版本：
 *     镜像版本 u16@data+0x10 与机身版本相等：
 *         u16@0x0631800A == u16@0x062A9288 → 不应用（已到位）
 *         不等 → 0x80000015
 *     镜像版本 ≠ 机身版本：
 *         u16@0x0631800A != u16@0x062A9288 → 0x80000015
 *         相等 → 应用（*out_apply=1）
 * NOTE(推测)：0x06318008 = USBCHARGE 更新状态字，0x0631800A/0x062A9288 =
 *   修订号（控制块侧 vs 影子侧），配对一致才允许状态迁移。
 * ===================================================================== */
u32 s5_upd_usbcharge_check(u32 data, u8 *out_apply)  /* VA 0x0686740e */
{
    u32 ver_q = 0;
    u16 img_ver, ctrl_rev, shadow_rev;

    *out_apply = 0;
    if (s5_strncmp((const char *)data, "USBCHARGE", 0xb) != 0)
        return S5_UPD_USBCHG_ERRB + 7;               /* 0x8000000B：非 USBCHARGE 镜像 */

    if (*(u16 *)(S5_UPD_CTRL + 8) == 1) {            /* 状态 1：强制应用 */
        *out_apply = 1;
        return 0;
    }
    if (*(u16 *)(S5_UPD_CTRL + 8) == 2)              /* 状态 2：已完成 */
        return 0;

    img_ver = *(u16 *)(data + 10);
    if (s5_upd_query_body_version(&ver_q) != 5)
        return S5_UPD_USBCHG_ERRB + 10;              /* 0x8000000E：版本查询失败 */

    ctrl_rev   = *(u16 *)(S5_UPD_CTRL + 0x0a);
    shadow_rev = *(u16 *)(S5_UPD_KEYSHADOW + 0x288);

    if ((ver_q & 0xffff) == img_ver) {
        if (ctrl_rev == shadow_rev) return 0;       /* 版本一致 → 不应用 */
        return S5_UPD_USBCHG_ERRB + 0x11;            /* 0x80000015 */
    }
    if (ctrl_rev != shadow_rev)
        return S5_UPD_USBCHG_ERRB + 0x11;
    *out_apply = 1;                                  /* 版本更新 → 应用 */
    return 0;
}

/* =====================================================================
 * 06867b4e  USBCHARGE 应用分发器（独立入口；全局工作区 0x08E5CD94）
 * 流程：把当前 flash 区 0x43860000 (=0x40000000+(0x4AA0000-0x1240000))
 *       0x20000 字节读入工作区 → 0686740e 判定 → 需要时把工作区
 *       {size@+0xC, flash_off@+0x10} 交给 068608d0 写 flash。
 * 尺寸门：镜像 size ≤ 0x20000。
 * ===================================================================== */
u32 s5_upd_usbcharge_apply(void)                     /* VA 0x06867b4e */
{
    static u8 *const work = (u8 *)0x08E5CD94;        /* DAT_06867c1c */
    u8  apply = 0;
    u32 r;

    r = s5_flash_rw_at(0x43860000, (u32)work, 0x20000);  /* 06809992：读当前区 */
    if (r != 0) { s5_notify(*(u32 *)0); return S5_UPD_ERR_BASE - 0x59; }

    r = s5_upd_usbcharge_check((u32)work, &apply);
    if (r != 0) { s5_notify(*(u32 *)0); return r; }
    if (apply == 0) return 0;

    if (*(u32 *)(work + 0xc) < 0x20001) {            /* size 门 */
        r = s5_flash_engine((u32)(work + 0x10), 0, 0); /* 068608d0({size,off}) */
        if (r == 5) return 0;                        /* 5 = 本家族成功值 */
        s5_notify(*(u32 *)0);
        return 0x8000000C;                          /* DAT_06867e1c */
    }
    return S5_UPD_ERR_BASE - 0x59;                   /* 0x8000000B */
}

/* =====================================================================
 * 06867da4  全表结果检查（阶段④前置）：扫描全部 N 条目找 "usbcharge"
 *   无该条目 / size==0 / 判定"不应用" → 1（继续）
 *   判定"应用"且 flash 写成功（068608d0 回 5）→ 1
 *   其余（判定错误 / flash 写失败）→ 0 → 主函数报 0x8000000C
 * NOTE(推测)：字符串池 0x6867eb0 处为小写 "usbcharge"。
 * ===================================================================== */
u32 s5_upd_result_check(s5_upd_ctx_t *upd, int n)    /* VA 0x06867da4 */
{
    int i;
    for (i = 0; i < n; i++) {
        s5_upd_desc_t d;
        u8 apply = 0;
        s5_memset0(&d, sizeof(d));
        if (s5_upd_get_entry(upd, i, &d) != 0) continue;
        if (s5_upd_name_cmp(d.name, "usbcharge") != 0) continue;  /* adr 池串 */
        if (d.size == 0) return 1;
        apply = 0;
        if (s5_upd_usbcharge_check(d.data, &apply) != 0) return 0;
        if (apply == 0) return 1;
        if (s5_flash_engine(d.data + 0x10, 0, 0) == 5) return 1;  /* {size,off} */
        return 0;
    }
    return 1;
}

/* =====================================================================
 * 068c3504  EEPROM 影子页拷贝：memcpy(data+reg*0x200, 0x062A0000+reg*0x200,
 *                              short? 0x1FE : 0x200)
 * 0x062A0000 = eep_ow 实时影子区（0x200/页）。short 标志决定是否保留页尾 2B。
 * ===================================================================== */
static void s5_eep_ow_copy_page(u32 data, u16 reg, int short_copy)  /* VA 0x068c3504 */
{
    u32 dst = data + ((u32)reg << 9);
    u32 src = 0x062A0000u + ((u32)reg << 9);
    s5_memcpy((void *)dst, (void *)src, short_copy ? 0x1FE : 0x200);
}

/* =====================================================================
 * 068c351c  eep_ow_a / eep_ow_b 应用：按 flags 低 nibble 选寄存器脚本，
 * 用实时影子覆盖镜像中指定"寄存器页"。三套脚本（反汇编逐条实证）：
 *   nib==4：0x3E(短) 0x3F(短) 0x78..0x91(长) 0x92..0x94(短) 0x95(长)
 *           0x96..0x97(短) 0x98..0x9D(长) 0x9E..0xAF(短) 0xB0(长) 0xB1(长) …
 *   nib==1：0x36..0x3D 0xF8..0xFB（长）0xBB..0xC2（多为长）…
 *   其他  ：0x36..0x3D(长) 0xF8..0xFB(长)…
 * NOTE(推测)：0x3E/0x3F 等寄存器页为充电参数，"长=整页 0x200、短=0x1FE"。
 * ===================================================================== */
u32 s5_eep_ow_apply(u32 data, u32 strict, u32 flags_nib)   /* VA 0x068c351c */
{
    u16 r;
    if (flags_nib == 4) {
        s5_eep_ow_copy_page(data, 0x3e, 1);
        s5_eep_ow_copy_page(data, 0x3f, 1);
        for (r = 0x78; r <= 0x91; r++) s5_eep_ow_copy_page(data, r, 0);
        s5_eep_ow_copy_page(data, 0x92, 1);
        s5_eep_ow_copy_page(data, 0x93, 1);
        s5_eep_ow_copy_page(data, 0x94, 1);
        s5_eep_ow_copy_page(data, 0x95, 0);
        s5_eep_ow_copy_page(data, 0x96, 1);
        s5_eep_ow_copy_page(data, 0x97, 1);
        for (r = 0x98; r <= 0x9d; r++) s5_eep_ow_copy_page(data, r, 0);
        for (r = 0x9e; r <= 0xaf; r++) s5_eep_ow_copy_page(data, r, 1);
        s5_eep_ow_copy_page(data, 0xb0, 0);
        s5_eep_ow_copy_page(data, 0xb1, 0);
        /* …脚本续至 ~0xC2（0x686c362c..0x686c37c2 段）*/
    } else if (flags_nib == 1) {
        /* 脚本 B（0x686c362c 跳入）：0x36..0x3D/0xF8..0xFB 长 + 0xBB..0xC2 混合 */
        for (r = 0x36; r <= 0x3d; r++) s5_eep_ow_copy_page(data, r, 1);
        for (r = 0xf8; r <= 0xfb; r++) s5_eep_ow_copy_page(data, r, 1);
        s5_eep_ow_copy_page(data, 0xbb, 0); s5_eep_ow_copy_page(data, 0xbc, 0);
        s5_eep_ow_copy_page(data, 0xbd, 0); s5_eep_ow_copy_page(data, 0xbe, 0);
        s5_eep_ow_copy_page(data, 0xbf, 0); s5_eep_ow_copy_page(data, 0xc0, 0);
        s5_eep_ow_copy_page(data, 0xc1, 1); s5_eep_ow_copy_page(data, 0xc2, 0);
        /* …尾部与脚本 A 合流 */
    } else {
        /* 脚本 C（缺省）：0x36..0x3D + 0xF8..0xFB，全为长页 */
        for (r = 0x36; r <= 0x3d; r++) s5_eep_ow_copy_page(data, r, 1);
        for (r = 0xf8; r <= 0xfb; r++) s5_eep_ow_copy_page(data, r, 1);
    }
    return 0;
}

/* =====================================================================
 * 068c37ce  eep_act_a / eep_act_b 应用（仅 flags==4）：
 *   memcpy(data, 0x06320000, flags<<7)  → 以实时"动作 EEPROM"影子覆盖前 flags*0x80 字节
 * ===================================================================== */
u32 s5_eep_act_apply(u32 data, u32 flags_nib)        /* VA 0x068c37ce */
{
    if (flags_nib != 4) return 0;
    s5_memcpy((void *)data, (void *)0x06320000, flags_nib << 7);  /* 4<<7=0x200 */
    return 0;
}

/* =====================================================================
 * 06867e0a  eep_fix 单页恢复：memcpy(data+page*0x200, 0x06300000+page*0x200, 0x200)
 * 主函数对 eep_fix(flags==4) 调 0xbf、0xff 两页。
 * ===================================================================== */
u32 s5_eep_fix_copy_page(u32 data, u32 page)         /* VA 0x06867e0a */
{
    s5_memcpy((void *)(data + (page << 9)), (void *)(0x06300000u + (page << 9)), 0x200);
    return 0;
}

/* =====================================================================
 * 068c37dc..068c3892  flags=2 六数据模板应用
 * 统一形态（以 068c37dc 为准，逐条反汇编实证）：
 *   u8@0x06318018 对应位为 1 → 跳过（用户数据保留掩码）：
 *     history bit0 | lens_hist bit1 | fileinfo bit2 | ninsho_db bit3
 *     wifi_info bit4 | menu_save bit5
 *   flags 低 nibble != 4 → 跳过；size != 期望值 → 跳过
 *   通过 → 068099b6(0x40000000+固定NAND偏移, data, size) 直写 flash
 * 目标地址与容器表 flash_off − 0x1240000 完全一致（见文件头）。
 * ===================================================================== */
u32 s5_tpl_history(u32 data, u32 size, u32 nib)      /* VA 0x068c37dc：期望 0x40000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x01) return 0;    /* 保留：历史记录 */
    if (nib != 4 || size != 0x40000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x0E60000, data, size);
}

u32 s5_tpl_lens_hist(u32 data, u32 size, u32 nib)    /* VA 0x068c3802：期望 0x60000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x02) return 0;    /* 保留：镜头历史 */
    if (nib != 4 || size != 0x60000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x0EA0000, data, size);
}

u32 s5_tpl_fileinfo(u32 data, u32 size, u32 nib)     /* VA 0x068c3826：期望 0xE0000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x04) return 0;    /* 保留：文件信息 */
    if (nib != 4 || size != 0xE0000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x26E0000, data, size);
}

u32 s5_tpl_ninsho_db(u32 data, u32 size, u32 nib)    /* VA 0x068c384a：期望 0xA0000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x08) return 0;    /* 保留：认证 DB */
    if (nib != 4 || size != 0xA0000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x27C0000, data, size);
}

u32 s5_tpl_wifi_info(u32 data, u32 size, u32 nib)    /* VA 0x068c386e：期望 0x20000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x10) return 0;    /* 保留：Wi-Fi 设置 */
    if (nib != 4 || size != 0x20000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x2880000, data, size);
}

u32 s5_tpl_menu_save(u32 data, u32 size, u32 nib)    /* VA 0x068c3892：期望 0x20000 */
{
    if (*(u8 *)(S5_UPD_CTRL + 0x18) & 0x20) return 0;    /* 保留：菜单设置 */
    if (nib != 4 || size != 0x20000) return 0;
    return s5_flash_write_at(S5_UPD_FLASHWIN_BASE + 0x28A0000, data, size);
}

/* =====================================================================
 * libc shim（更新器引用的运行库函数，Ghidra 全量展开为搬运循环）
 *   066c22b4 memcpy(dst,src,n)   —— 068c69ec/06867e0a/模板等直调
 *   066c261c memset0(dst,n)     —— 描述符清零
 *   066c259c memcpy(dst,src,n)  —— 描述符拷贝（无返回值使用差）
 *   068f905c strncmp(s1,s2,n)   —— NUL 感知，"USBCHARGE" 头判定
 * ===================================================================== */
extern void *memcpy(void *, const void *, unsigned int);
void s5_memcpy(void *dst, const void *src, u32 n)  { memcpy(dst, src, n); }   /* VA 0x066c22b4 */
void s5_memset0(void *dst, u32 n)                 { memset(dst, 0, n); }      /* VA 0x066c261c */
/* VA 0x066c259c 与 066c22b4 同为 memcpy，寄存器约定一致 */
extern void *s5_memcpy2(void *d, const void *s, u32 n);      /* VA 0x066c259c */

extern int strncmp(const char *, const char *, unsigned int);
int s5_strncmp(const char *s1, const char *s2, u32 n) { return strncmp(s1, s2, n); } /* VA 0x068f905c */
