/*
 * updater_main.c —— LUMIX DC-S5 固件更新器主循环（V29 官方 program.bin）
 *
 * 来源：output/decompiled/program_seed/0686749e_entry_686749e.c（417 行全文）
 *       + program.bin 反汇编复核（VA 0x0686749e..0x06867b40，Thumb）。
 * 本文件 = 主函数四阶段完整重建：①容器装配（AES/ECDSA）②48 表项分类扫描
 * ③逐项应用 ④三步 flash 编程 + 收尾。
 *
 * ⚠️ 与 notes/RE_PROGRAM.md §3 的两处修正（以 program.bin 直读为准，已声明冲突）：
 *   1) 验签跳过开关不是 *0x6867748(=0x08aa700c)。真正的开关 = u16@0x06318000+0x1A
 *      （0x68c7048 处 ldrh，与 VERIFIED_FACTS §10 用户结论一致）；0x08aa700c 是另一
 *      个"严格/USB 标志"字节（由更新控制块 +0x1E 驱动，见 update_control.c）。
 *   2) 0x6867b8c/b98/ba4 处的池串是 "eep_ow_a"/"eep_ow_b"/"eep_adj"，
 *      不是 "EXTF/RLXU/INT"（全 program.bin 无 EXTF/RLXU 字符串）。
 *
 * ⚠️ 五项集齐门的精确语义（修正 RE_PROGRAM 的"缺一即中止"）：
 *   门只在 hdr+0x20 bit17 置位、或（storage 基址非缺省且 bit16 置位）时生效；
 *   V29 官方容器 bit17=0、storage 基址=缺省 0x92 → 直接过门（不带五项检查）。
 */

#ifndef S5_UPDATER_TYPES
#define S5_UPDATER_TYPES

#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int8_t   s8;
typedef int32_t  s32;

/* ============================ 更新器上下文（栈上 0x164 字节） ============================
 * 由 crypto.c 中的装配链构造/消费；字段偏移全部经反汇编实证：
 *   +0x00  文件源对象指针（068c698c 设置；USB/文件容器路径）
 *   +0x04  内存窗口基址（068c69b6 设置：映射后的数据区基址）
 *   +0x08  内存窗口偏移/长度（068c69b6 第二参）
 *   +0x0C  模式字节（=caller[1]；置位时 068c6a16 把读入的 0x200 头按 u32 取反）
 *   +0x0D  源类型：0=文件对象（068c698c），1=内存窗口（068c69b6）
 *   +0x0E  容器窗口已设置标志（068c69ce）
 *   +0x0F  容器已解析标志（068c6a16 置 1）
 *   +0x10  已验签/表已定位标志（068c6dfa 成功后置 1；068c72f6/068c7306 的门）
 *   +0x14  容器窗口基址（映射后的 0x0FC00000 窗）
 *   +0x18  容器窗口偏移/长度（缺省 0x703E0000）
 *   +0x1C..+0x30 由 068c6a16 填充的窗口布局（文件源时头落 +0x8000，数据落 +0x8400）
 *   +0x2C  数据基址（payload base；= 窗口基址+0x8400 或 数据窗口基址+0x200）
 *   +0x30  数据总长（文件源 = hdr+0x3C 数据尾标签；窗口源同）
 *   +0x34  AES-128 key（16B，068c69ec 从 slot88 拷入）
 *   +0x54  key 长度（068c69ec）
 *   +0x58  容器头指针（→文件前 0x200 字节，068c6a16 填充）
 *   +0x5C  表指针（→count 字；*ptr=条目数 N，其后 4+N*stride 为条目；
 *          大容器 stride=0x5C，小容器 stride=0x18；068c6dfa 成功尾部填充）
 *   +0x64  ECDSA 公钥对象指针（068c72de ← 0x06F53764；其 +0x58 槽 → 公钥本体 0x06F53722）
 *   +0x68  "允许无签名容器"字节（strict==0 时主函数置 1；见 crypto.c 0x68c70a4 判定）
 *   +0x69  key 已设置标志（068c69ec）
 *   +0x6A  公钥已设置标志（068c72de）
 *   +0x88  strict 标志副本（主函数入口保存，贯穿全流程）
 */
typedef struct {
    u8    raw[0x164];
} s5_upd_ctx_t;

/* ============================ 24B 表项描述符（068c7306 输出） ============================ */
typedef struct {
    char name[12];   /* +0x00 条目名（ strncpy 12B，NUL 结尾）*/
    u32  data;       /* +0x0C 数据在 RAM 的绝对地址 = ctx+0x2C + tag32 */
    u32  size;       /* +0x10 条目长度 */
    u32  flash_off;  /* +0x14 flash 偏移 */
} s5_upd_desc_t;     /* 恰 24B；stride 与源格式无关，源表 stride 可为 0x5C 或 0x18 */

/* ============================ 进度上下文与参数 ============================
 * 主函数第二参 param_2 = {u32 handle; fn cb} —— 菜单层的进度接收器；
 * 06867d8c(ctx,phase,cur,total) → ctx->cb(ctx->handle, phase, cur, total)。
 * 装配期另组一个 6 字参数数组（0x6867758e 处构造），回调 0x68677477 做线性缩放。
 */
typedef struct {
    u32 handle;                       /* +0x00 */
    int (*cb)(u32 handle, int phase, int cur, int total); /* +0x04 */
} s5_upd_progress_t;

typedef struct {
    s5_upd_progress_t *progress;      /* +0x00 外层 cfg（068c72aa 第二参指向此处）*/
    int (*forward)(void *params, int phase, int cur, int total); /* +0x04 = 0x06867477 */
} s5_upd_verify_cfg_t;

/* ============================ loader 块写命令（0x30 字节） ============================
 * 阶段④第一片（loader1+2+3 一次性连写）传给 06860a52 的命令块。
 */
typedef struct {
    u32 mode;        /* +0x00 构造时取回调槽旧值 & 0xFFFFFF00（低字节清零 → 模式 0）*/
    u32 pad04;       /* +0x04 */
    u32 src;         /* +0x08 loader1 数据 RAM 地址（三 loader 在容器内物理相邻）*/
    u32 pad0c;       /* +0x0C = 0 */
    u32 first_len;   /* +0x10 = 0x1000（首片长度）*/
    u32 pad14;       /* +0x14 = 0 */
    u32 src_end;     /* +0x18 = src + 0x1000（64 位低）*/
    u32 src_end_hi;  /* +0x1C 进位 */
    u32 rest_len;    /* +0x20 = (loader1+2+3 尺寸和) - 0x1000（64 位低）*/
    u32 rest_hi;     /* +0x24 = 0xFFFFFFFF（64 位高，借位形）*/
    u32 part_unit;   /* +0x28 storage 分区基址单位（u16 有效；缺省 0x92）*/
    u32 pad2c;       /* +0x2C = 0 */
} s5_upd_loader_cmd_t;

#endif /* S5_UPDATER_TYPES */

/* ============================ 池常量（program.bin 直读实证） ============================ */
#define S5_UPD_ERR_BASE          0x80000064u /* DAT_06867b88；-0x58 = 通用失败码 0x8000000C */
#define S5_UPD_FLASH_SRC_BASE    0x0FC00000u /* 缺省容器窗口基址（经 066c1ae8 映射）*/
#define S5_UPD_FLASH_SRC_OFF     0x703E0000u /* iRam0686774c：缺省容器窗口偏移 */
#define S5_UPD_STRICT_BYTE       0x08AA700C  /* "严格/USB"标志字节（≠0 → 严格模式）*/
#define S5_UPD_KEY_SLOT88        0x08AB4E88  /* 容器 AES-128 key 槽（16B 常驻）*/
#define S5_UPD_ECDSA_KEYOBJ      0x06F53764  /* ECDSA 公钥对象；其 +0x58 → 公钥 0x06F53722 */
#define S5_UPD_PROGRESS_FORWARD  0x06867477  /* cfg 回调（本文件内 s5_upd_progress_forward）*/
#define S5_UPD_STORAGE_UNIT_DEF  0x92u       /* storage 分区缺省基址单位（<<0x11 = 0x1240000）*/

/* caller（param_1）字段索引 */
#define S5_CALL_USB_HANDLE   0   /* [0] 非 0 → 走 USB/文件源（0685c660 打开）*/
#define S5_CALL_INVERT_HDR   1   /* [1] 低字节 → ctx+0x0C（头取反标志）*/
#define S5_CALL_MODE         2   /* [2] ==3 → 模式 3：全部条目跳过"应用"步 */
#define S5_CALL_SPECIAL      3   /* [3] 低字节非 0 → 收尾特殊链 0683918e/0685fcca/06878f74 */
#define S5_CALL_SRC_BASE     5   /* [5] 数据窗口基址（066c1b4c 反向映射后给 068c69b6）*/
#define S5_CALL_SRC_OFF      6   /* [6] 数据窗口偏移 */
#define S5_CALL_CNT_BASE     7   /* [7] 容器窗口基址；0 → 缺省 0x0FC00000 */
#define S5_CALL_CNT_OFF      8   /* [8] 容器窗口偏移；缺省 0x703E0000 */
#define S5_CALL_BODY_VER    16   /* [+0x10] 装机版本（06867cc4 版本门右值）*/

/* 外部函数（本模块各文件；命名见各文件头）*/
extern u32  s5_map_addr(u32 addr, int dir);              /* VA 0x066c1ae8（1=正映射）*/
extern u32  s5_map_addr_rev(u32 addr, int dir);          /* VA 0x066c1b4c（0=反向）*/
extern void s5_upd_led_notify(int id, int state);       /* VA 0x068604fe 更新状态灯 */
extern void s5_upd_sched_unlock(void);                  /* VA 0x066c21b6 */
extern void s5_upd_delay_ms(int ms);                    /* VA 0x066c23e8 */
extern u32  s5_upd_src_open_file(void *out, u32 usb, int kind, int zero); /* VA 0x0685c660 */
extern u32  s5_upd_src_close(void *src);                /* VA 0x0685c812 */
extern u32  s5_upd_progress(s5_upd_progress_t *p, int phase, int cur, int total); /* VA 0x06867d8c */
extern void s5_upd_led_restore(void);                   /* VA 0x06867d6e */
extern u32  s5_upd_ctx_reset(s5_upd_ctx_t *upd);       /* VA 0x068c697c：memset(upd,0,0x6C) */
extern u32  s5_upd_set_container_window(s5_upd_ctx_t *upd, u32 base, u32 off); /* VA 0x068c69ce */
extern u32  s5_upd_set_source_window(s5_upd_ctx_t *upd, u32 base, u32 off);    /* VA 0x068c69b6 */
extern u32  s5_upd_set_source_file(s5_upd_ctx_t *upd, void *file_obj);        /* VA 0x068c698c */
extern u32  s5_upd_container_open(s5_upd_ctx_t *upd);   /* VA 0x068c6a16：UPD 头解析 */
extern u32  s5_upd_check_header(u32 hdr, int *caller, u32 strict); /* VA 0x06867cc4 准入门 */
extern u32  s5_upd_set_key(s5_upd_ctx_t *upd, const void *key, int len);  /* VA 0x068c69ec */
extern u32  s5_upd_set_pubkey(s5_upd_ctx_t *upd, void *keyobj);           /* VA 0x068c72de */
extern u32  s5_upd_verify(s5_upd_ctx_t *upd, s5_upd_verify_cfg_t *cfg);    /* VA 0x068c72aa */
extern u32  s5_upd_entry_count(s5_upd_ctx_t *upd);      /* VA 0x068c72f6 */
extern u32  s5_upd_get_entry(s5_upd_ctx_t *upd, int idx, s5_upd_desc_t *out); /* VA 0x068c7306 */
extern int  s5_upd_name_cmp(const char *a, const char *b); /* VA 0x066bdd24（NUL 终止比较）*/
extern void s5_memcpy(void *dst, const void *src, u32 n); /* VA 0x066c22b4 */
extern void s5_memset0(void *dst, u32 n);                /* VA 0x066c261c */
extern u32  s5_upd_result_check(s5_upd_ctx_t *upd, int n); /* VA 0x06867da4 usbcharge 终检 */
extern u32  s5_upd_pct(u32 done, u32 total);            /* VA 0x06867d5a = done*100/total */
/* 阶段③应用族（container.c）*/
extern u32  s5_eep_ow_apply(u32 data, u32 strict, u32 flags_nib);  /* VA 0x068c351c */
extern u32  s5_eep_act_apply(u32 data, u32 flags_nib);              /* VA 0x068c37ce */
extern u32  s5_eep_fix_copy_page(u32 data, u32 page);               /* VA 0x06867e0a */
extern u32  s5_tpl_history(u32 d,u32 s,u32 f);   extern u32 s5_tpl_lens_hist(u32 d,u32 s,u32 f);
extern u32  s5_tpl_fileinfo(u32 d,u32 s,u32 f);  extern u32 s5_tpl_ninsho_db(u32 d,u32 s,u32 f);
extern u32  s5_tpl_wifi_info(u32 d,u32 s,u32 f); extern u32 s5_tpl_menu_save(u32 d,u32 s,u32 f);
/* 阶段④ flash 族（flash_program.c）*/
extern u32  s5_flash_loader_erase_check(void);          /* VA 0x068096da（bit17 前置）*/
extern u32  s5_flash_begin(void);                       /* VA 0x06860964(1) */
extern u32  s5_flash_end(void);                         /* VA 0x06860990 */
extern u32  s5_flash_loader_block(s5_upd_loader_cmd_t *cmd);     /* VA 0x06860a52 */
extern u32  s5_flash_select_data_part(int zero, u32 unit_m4);    /* VA 0x0680970a */
extern u32  s5_flash_write_program(u32 size, u32 data);          /* VA 0x0680972e */
extern u32  s5_flash_write_sectors(u32 sec, u32 nsec, u32 data); /* VA 0x06809758 */
extern void s5_upd_misc_notify(void);                   /* VA 0x0644e6ee（更新期静音/通知）*/
extern void s5_upd_finish_reboot(void);                 /* VA 0x0642c112（非类型 4 收尾）*/
extern void s5_sp_mode_enter(void);                     /* VA 0x0683918e */
extern void s5_sp_usb_flush(void);                      /* VA 0x0685fcca（NOTE 推测）*/
extern void s5_sp_panel_sync(void);                     /* VA 0x06878f74（NOTE 推测）*/

/* 更新器进度前向回调（cfg.forward；VA 0x06867477）
 * 入参 (params, phase, cur, weight)；缩放后尾转 06867d8c：
 *   cur_out   = p[2] + weight*p[3]/100   （p[2]=0, p[3]=100 → weight）
 *   extra_out = p[4] + weight*p[5]/100   （p[4]=0, p[5]=0x32 → weight/2）
 *   06867d8c(p[0]=param_2 进度对象, p[1]=相位, cur_out, extra_out)
 * p = 阶段①构造的 {param_2, 相位, 0, 100, 0, 0x32}（0x686758e 处）。*/
static int s5_upd_progress_forward(void *params, int phase, int cur, int weight)
{
    int *p = (int *)params;
    int cur_out   = p[2] + weight * p[3] / 100;
    int extra_out = p[4] + weight * p[5] / 100;
    (void)phase; (void)cur;
    s5_upd_progress((s5_upd_progress_t *)(uintptr_t)p[0], p[1], cur_out, extra_out);
    return 1;
}

/* ======================= 主函数：V29 官方更新循环（四阶段） =======================
 * 入口 VA 0x0686749E (Thumb)，与装机 build 0x8686749E 同地址零漂移。
 * caller（param_1）：更新请求描述（菜单/驱动层构造，见 S5_CALL_* 索引）。
 * progress（param_2）：{handle, cb} 进度接收器；NULL → 不带进度回调做验签。
 * 返回：0 = 成功；S5_UPD_ERR_BASE 系列为错误（-0x58 = 0x8000000C 通用失败等）。
 */
int s5_upd_main(int *caller, s5_upd_progress_t *progress) /* VA 0x0686749e (Thumb) */
{
    s5_upd_ctx_t upd;                    /* 栈上 0x164 字节（Ghidra auStack_190 基）*/
    u8   src_obj[0x1c];                  /* USB/文件源对象（0685c660 输出，Ghidra auStack_f0）*/
    s5_upd_desc_t desc;                  /* 复用槽：验签 cfg→条目描述符（Ghidra piStack_124）*/
    s5_upd_desc_t desc_loader1, desc_loader2, desc_loader3;
    s5_upd_desc_t desc_program, desc_storage;
    s5_upd_loader_cmd_t cmd;             /* 与 desc 同一栈区复用（阶段④第一片）*/
    int  prog_params[6];                 /* {handle, phase, 0, 100, 0, 0x32} */
    s5_upd_verify_cfg_t cfg;
    u32  strict;                         /* uStack_108：*S5_UPD_STRICT_BYTE != 0 */
    u32  src_base, src_off, cnt_base_mapped;
    int  usb_opened = 0;                 /* bVar1 */
    int  ctx_opened = 0;                 /* iStack_34 */
    u32  hdr;                            /* iStack_44（= upd+0x58 头指针）*/
    int  n, i, r;
    int  found_l1 = 0, found_l2 = 0, found_l3 = 0, found_prog = 0, found_stor = 0;
    int  require_five;                    /* bVar11：hdr+0x20 bit17 */
    u32  hdr_bit16 = 0;                   /* uStack_f8 */
    u32  total_bytes = 0;                 /* iVar10：全表尺寸和 */
    u32  storage_unit, storage_base;      /* uVar5 / iStack_38 */
    u32  loader_block_size;               /* 三 loader 尺寸和 */
    u32  loader1_data;                    /* uStack_3c = desc_loader1.data */
    u32  bytes_done = 0;                  /* piVar9：进度累计 */
    u32  err = 0;

    /* ---------- 阶段 0：来源选择 + 严格标志 ---------- */
    strict = *(u8 *)S5_UPD_STRICT_BYTE != 0;          /* 0x68674a4：ldrb [0x08aa700c] */
    src_base = caller[S5_CALL_CNT_BASE];
    if (src_base == 0) {
        src_base = S5_UPD_FLASH_SRC_BASE;             /* 0x0FC00000 */
        src_off  = S5_UPD_FLASH_SRC_OFF;              /* 0x703E0000 */
    } else {
        src_off = caller[S5_CALL_CNT_OFF];
    }
    cnt_base_mapped = s5_map_addr(src_base, 1);       /* 0x68674c4 bl 0x66c1ae8 */

    s5_upd_led_notify(3, 1);                           /* 0x68604fe：更新状态灯 */
    s5_upd_led_notify(1, 2);
    s5_upd_progress(progress, 0, 0, 0);                /* func_06867d8c(p,0,0,0) */
    prog_params[0] = (int)(uintptr_t)progress;

    if (caller[S5_CALL_USB_HANDLE] != 0) {             /* USB 源：打开文件容器 */
        r = s5_upd_src_open_file(src_obj, (u32)caller[S5_CALL_USB_HANDLE], 2, 0);
        if (r != 0) { err = r; goto exit_restore; }  /* code_r0x06867b3e（返回打开错误码）*/
        usb_opened = 1;
    }

    /* ---------- 阶段 1：容器装配 + AES/ECDSA + 验签 ---------- */
    r = s5_upd_ctx_reset(&upd);                       /* 068c697c：memset(upd,0,0x6C) */
    if (r == 0) {
        ctx_opened = 1;
        if (strict == 0)
            upd.raw[0x68] = 1;                        /* 允许无签名容器（0x6867514）*/
        s5_upd_sched_unlock();

        for (;;) {                                    /* 各步失败 → 统一失败出口 */
            r = s5_upd_set_container_window(&upd, cnt_base_mapped, src_off); /* 068c69ce */
            if (r) goto fail;
            if (caller[S5_CALL_USB_HANDLE] == 0) {
                u32 data_base = s5_map_addr_rev((u32)caller[S5_CALL_SRC_BASE], 0);
                r = s5_upd_set_source_window(&upd, data_base, (u32)caller[S5_CALL_SRC_OFF]);
            } else {
                r = s5_upd_set_source_file(&upd, src_obj);      /* 068c698c */
            }
            if (r) goto fail;

            upd.raw[0x0c] = (u8)caller[S5_CALL_INVERT_HDR];      /* 头取反模式字节 */
            r = s5_upd_container_open(&upd);                    /* 068c6a16：UPD\0 头解析 */
            if (r) goto fail;

            hdr = *(u32 *)(void *)&upd.raw[0x58];               /* 头指针（ctx+0x58）*/
            r = s5_upd_check_header(hdr, caller, strict);       /* 06867cc4 准入门 */
            if (r) goto fail;

            s5_upd_set_key(&upd, (void *)S5_UPD_KEY_SLOT88, 16);   /* 068c69ec：slot88 */
            s5_upd_set_pubkey(&upd, (void *)S5_UPD_ECDSA_KEYOBJ); /* 068c72de */

            if (progress != 0) {
                /* cfg 外层（0x6867758e）：{params 指针, 前向回调} */
                prog_params[1] = 0;  prog_params[2] = 0;
                prog_params[3] = 100; prog_params[4] = 0;  prog_params[5] = 0x32;
                cfg.progress = (s5_upd_progress_t *)(void *)prog_params;
                cfg.forward  = (int (*)(void *, int, int, int))(uintptr_t)S5_UPD_PROGRESS_FORWARD;
                r = s5_upd_verify(&upd, &cfg);            /* 068c72aa → 068c6dfa 验签 */
            } else {
                r = s5_upd_verify(&upd, 0);               /* 无进度回调 */
            }
            if (r) goto fail;
            break;                                       /* 全链成功 */
        }

        if (usb_opened) {                                /* 关闭 USB 源 */
            s5_upd_src_close(src_obj);
            usb_opened = 0;
        }
        s5_upd_progress(progress, 1, 0, 0x32);
        prog_params[1] = 1;                              /* phase 1 */
        s5_upd_led_notify(3, 1);
        s5_upd_led_notify(1, 2);
        s5_upd_misc_notify();                            /* 0x0644e6ee */

        /* 五个 loader/program/storage 描述符清零 */
        s5_memset0(&desc_loader1, sizeof(desc_loader1));
        s5_memset0(&desc_loader2, sizeof(desc_loader2));
        s5_memset0(&desc_loader3, sizeof(desc_loader3));
        s5_memset0(&desc_program,  sizeof(desc_program));
        s5_memset0(&desc_storage,  sizeof(desc_storage));

        /* ---------- 阶段 2：第一遍全表分类扫描 ---------- */
        {   u32 hdr_flags = *(u32 *)(void *)(hdr + 0x20);
            if ((s32)(hdr_flags << 0x0e) < 0) require_five = 1;   /* bit17：强制五项门 */
            else {
                require_five = 0;
                if ((s32)(hdr_flags << 0x0f) < 0) hdr_bit16 = 1;  /* bit16 */
            }
        }
        n = s5_upd_entry_count(&upd);                    /* 068c72f6 */

        for (i = 0; i < n; i++) {
            s5_memset0(&desc, sizeof(desc));
            s5_upd_get_entry(&upd, i, &desc);           /* 068c7306 */
            if (s5_upd_name_cmp(desc.name, "loader1") == 0) {
                s5_memcpy(&desc_loader1, &desc, sizeof(desc)); found_l1 = 1;
            } else if (s5_upd_name_cmp(desc.name, "loader2") == 0) {
                s5_memcpy(&desc_loader2, &desc, sizeof(desc)); found_l2 = 1;
            } else if (s5_upd_name_cmp(desc.name, "loader3") == 0) {
                s5_memcpy(&desc_loader3, &desc, sizeof(desc)); found_l3 = 1;
            } else if (s5_upd_name_cmp(desc.name, "program") == 0) {
                s5_memcpy(&desc_program, &desc, sizeof(desc)); found_prog = 1;
            } else if (s5_upd_name_cmp(desc.name, "storage") == 0) {
                /* storage 必须是空占位条目（size==0），非空 → 0x80000064 */
                if (desc.size != 0) { err = S5_UPD_ERR_BASE; goto exit_fail; }
                s5_memcpy(&desc_storage, &desc, sizeof(desc)); found_stor = 1;
            }
            total_bytes += desc.size;                   /* 累计全部条目尺寸 */
        }

        /* storage 分区基址：缺省 0x92 单位（<<0x11 = 0x1240000）；表内可改 */
        storage_unit = S5_UPD_STORAGE_UNIT_DEF;
        if (found_stor)
            storage_unit = desc_storage.flash_off >> 0x11;
        storage_base = storage_unit << 0x11;            /* iStack_38 */

        /* 五项集齐门（精确语义见文件头注释）：
         * bit17 → 门生效；否则 storage 基址缺省 → 免门直通；
         * 基址非缺省：bit16 → 门生效，无 bit16 → 直接失败。*/
        if (!require_five) {
            if (storage_unit == S5_UPD_STORAGE_UNIT_DEF) goto pass2;
            if (hdr_bit16 == 0) { err = S5_UPD_ERR_BASE; goto exit_fail; }
            require_five = 1;
        }
        if (!((u32)found_l1 & found_l2 & found_l3 & found_prog & found_stor)) {
            err = S5_UPD_ERR_BASE;                     /* 五项不齐 */
            goto exit_fail;
        }

pass2:
        /* ---------- 阶段 3：第二遍逐项应用 ---------- */
        for (i = 0; i < n; i++) {
            u32 flags_nib = *(u8 *)(void *)(hdr + 0x20) & 0xf;
            s5_memset0(&desc, sizeof(desc));
            s5_upd_get_entry(&upd, i, &desc);

            if (s5_upd_name_cmp(desc.name, "loader1") == 0) continue;
            if (s5_upd_name_cmp(desc.name, "loader2") == 0) continue;
            if (s5_upd_name_cmp(desc.name, "loader3") == 0) continue;
            if (s5_upd_name_cmp(desc.name, "program") == 0) continue;
            if (s5_upd_name_cmp(desc.name, "storage") == 0) continue;
            if (caller[S5_CALL_MODE] == 3) continue;    /* 模式 3：不做任何应用 */

            /* EEPROM 家族：先以相机实时影子覆盖容器镜像（保设备唯一数据）*/
            if (s5_upd_name_cmp(desc.name, "eep_ow_a") == 0 ||
                s5_upd_name_cmp(desc.name, "eep_ow_b") == 0) {
                s5_eep_ow_apply(desc.data, strict, flags_nib);      /* 068c351c */
            } else if (s5_upd_name_cmp(desc.name, "eep_adj") == 0) {
                s5_memcpy((void *)desc.data, (void *)0x062E0000, 0x20000); /* 活校准影子 */
            } else if (s5_upd_name_cmp(desc.name, "eep_fix") == 0) {
                if (flags_nib == 4) {                   /* 0x68678a4：flags 低 nibble==4 */
                    /* 用机身实时数据修 eep_fix 镜像（0x0631c020 处为 "DC-S5" 机型串）*/
                    s5_memcpy((void *)(desc.data + 0x1c020), (void *)0x0631C020, 0x10);
                    s5_memcpy((void *)(desc.data + 0x1c040), (void *)0x0631C040, 6);
                    s5_eep_fix_copy_page(desc.data, 0xbf);          /* ←0x06300000+0xbf*0x200 */
                    s5_eep_fix_copy_page(desc.data, 0xff);          /* ←0x06300000+0xff*0x200 */
                }
            } else if (s5_upd_name_cmp(desc.name, "eep_act_a") == 0 ||
                       s5_upd_name_cmp(desc.name, "eep_act_b") == 0) {
                s5_eep_act_apply(desc.data, flags_nib);             /* 068c37ce：←0x06320000 */
            }
            /* flags=2 六数据模板：verify 过后由 068c37dc..068c3892 写目标区 */
            else if (s5_upd_name_cmp(desc.name, "history") == 0)
                s5_tpl_history(desc.data, desc.size, flags_nib);
            else if (s5_upd_name_cmp(desc.name, "lens_hist") == 0)
                s5_tpl_lens_hist(desc.data, desc.size, flags_nib);
            else if (s5_upd_name_cmp(desc.name, "fileinfo") == 0)
                s5_tpl_fileinfo(desc.data, desc.size, flags_nib);
            else if (s5_upd_name_cmp(desc.name, "ninsho_db") == 0)
                s5_tpl_ninsho_db(desc.data, desc.size, flags_nib);
            else if (s5_upd_name_cmp(desc.name, "wifi_info") == 0)
                s5_tpl_wifi_info(desc.data, desc.size, flags_nib);
            else if (s5_upd_name_cmp(desc.name, "menu_save") == 0)
                s5_tpl_menu_save(desc.data, desc.size, flags_nib);
            /* 其余名（usbcharge、postboot1..5、hm/hr 协处理器等）阶段④统一按表写 flash */
        }

        /* ---------- 阶段 4：flash 编程三步 + 收尾 ---------- */
        /* 4.0 usbcharge 终检（0x6867da4：读当前区→状态/版本门→需要时补写）*/
        if (s5_upd_result_check(&upd, n) == 0) {
            err = S5_UPD_ERR_BASE - 0x58;               /* 0x8000000C */
            goto exit_fail;
        }

        if (total_bytes != 0) {
            /* --- 第一片：loader1+2+3 一次性连写（容器内三段物理相邻）--- */
            if (found_l1 && found_l2 && found_l3) {
                loader_block_size = desc_loader1.size + desc_loader2.size + desc_loader3.size;
                loader1_data = desc_loader1.data;
                if (require_five && s5_flash_loader_erase_check() != 0) {
                    err = S5_UPD_ERR_BASE - 0x58;       /* bit17 加密容器前置擦除失败 */
                    goto exit_fail;
                }
                s5_flash_begin();                       /* 06860964(1) 取 flash 临界区 */

                /* 命令块与 desc 复用同一栈区；mode 取回调槽旧值 & ~0xFF（低字节=0）*/
                cmd.mode       = (u32)S5_UPD_PROGRESS_FORWARD & 0xFFFFFF00u;
                cmd.src        = loader1_data;
                cmd.first_len  = 0x1000;
                cmd.src_end    = loader1_data + 0x1000;             /* 64 位低 */
                cmd.src_end_hi = (loader1_data + 0x1000 < loader1_data) ? 1u : 0u;
                cmd.rest_len   = loader_block_size - 0x1000;        /* 64 位低 */
                cmd.rest_hi    = 0xFFFFFFFFu;                       /* 借位形高字 */
                cmd.part_unit  = storage_unit;
                cmd.pad04 = cmd.pad0c = cmd.pad14 = cmd.pad2c = 0;

                r = s5_flash_loader_block(&cmd);        /* 06860a52 → 06407758 */
                s5_flash_end();                         /* 06860990 */
                if (r == 0) {
                    u32 pct;
                    bytes_done = loader_block_size;
                    /* 进度：06867d8c(p, 1, pct, pct*0x32/100 + 0x32) */
                    pct = s5_upd_pct(bytes_done, total_bytes);
                    s5_upd_progress(progress, 1, (int)pct, (int)((pct * 0x32) / 100 + 0x32));
                } else {
                    err = S5_UPD_ERR_BASE - 0x58;       /* 0x8000000C */
                    goto exit_fail;
                }
            }

            /* --- 第二片：program（先选数据分区，再整段写入）--- */
            if (found_prog) {
                if (s5_flash_select_data_part(0, storage_unit - 4) != 0 ||
                    s5_flash_write_program(desc_program.size, desc_program.data) != 0) {
                    err = S5_UPD_ERR_BASE - 0x58;
                    goto exit_fail;
                }
                bytes_done += desc_program.size;
                {
                    u32 pct = s5_upd_pct(bytes_done, total_bytes);
                    s5_upd_progress(progress, 1, (int)pct, (int)((pct * 0x32) / 100 + 0x32));
                }
            }

            /* --- 第三片：其余表项按 512B 扇区连写（基址=storage 分区相对）--- */
            for (i = 0; i < n; i++) {
                s5_memset0(&desc, sizeof(desc));
                s5_upd_get_entry(&upd, i, &desc);
                if (s5_upd_name_cmp(desc.name, "loader1") == 0) continue;
                if (s5_upd_name_cmp(desc.name, "loader2") == 0) continue;
                if (s5_upd_name_cmp(desc.name, "loader3") == 0) continue;
                if (s5_upd_name_cmp(desc.name, "program") == 0) continue;
                if (s5_upd_name_cmp(desc.name, "storage") == 0) continue;
                if (desc.size == 0) continue;

                if (s5_flash_write_sectors((desc.flash_off - storage_base) >> 9,
                                           desc.size >> 9, desc.data) != 0) {
                    err = S5_UPD_ERR_BASE - 0x58;
                    goto exit_fail;
                }
                bytes_done += desc.size;
                {
                    u32 pct = s5_upd_pct(bytes_done, total_bytes);
                    s5_upd_progress(progress, 1, (int)pct, (int)((pct * 0x32) / 100 + 0x32));
                }
            }
        }

        /* ---------- 收尾 ---------- */
        s5_upd_progress(progress, 2, 100, 100);         /* 100% */
        s5_upd_delay_ms(1000);                          /* 066c23e8(1000) */
        s5_upd_led_restore();                           /* 06867d6e */
        if ((*(u8 *)(void *)(hdr + 0x20) & 0xf) != 4)
            s5_upd_finish_reboot();                     /* 0642c112：类型≠4 的复位收尾 */
        if ((s8)caller[S5_CALL_SPECIAL] != 0) {         /* 特殊模式链 */
            s5_sp_mode_enter();                         /* 0683918e */
            s5_sp_usb_flush();                          /* 0685fcca NOTE(推测) */
            s5_sp_panel_sync();                         /* 06878f74 NOTE(推测) */
        }
        goto exit_restore;
    }

fail:                                                   /* 阶段 1 任一步失败 */
    err = r;
exit_fail:
    ;
exit_restore:                                          /* code_r0x06867b28 */
    if (ctx_opened) {
        /* 原址仅剩死代码（mov r0,sp; movs r0,#0; nop）——无实际清理调用 */
    }
    if (usb_opened) {
        s5_upd_src_close(src_obj);
    }
    s5_upd_sched_unlock();                              /* 066c21b6 */
    s5_upd_led_restore();                              /* 06867d6e */
    return (int)err;
}
