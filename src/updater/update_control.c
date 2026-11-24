/*
 * update_control.c —— 更新控制块 0x06318000 全图 + 七个字面量池消费者定性
 *                    + 驱动更新器（0x68c73d0）与 usbcharge 状态机。
 *
 * 方法：program.bin 全扫 0x06318000 的字面量池命中 → 逐池回扫 pc 相对 ldr
 *       （VERIFIED_FACTS §0.1.x 判据）→ 消费点逐条反汇编定性。
 *
 * ⚠️ 对 notes/RE_PROGRAM.md §2 消费者表的修正（pc 相对回扫实证，均已声明）：
 *   - 池 0x644925c 的真消费者 = 0x06448ea6（0x06448caa 状态机族内），不是
 *     FUN_0644912e（后者只消费池 0x6449270 = 0x08ab1410）。
 *   - 池 0x681efb0 的真消费者 = 0x681ee9c 函数，不是 FUN_0681ef40
 *     （0681ef40 消费的是 0x08aa700c+8）。
 *   - 池 0x68c38d0 的真消费者 = 六个模板函数 068c37dc..068c3892，不是
 *     FUN_068c347c（068c347c 是哈希对象输出装配器，不读控制块）。
 *   - 池 0x68c71cc 的真消费者 = 0x68c7048（大 worker 验签开关读取）；
 *     扫描另命中的 0x68c6dfc 是 push.w 指令中间半字的假阳性（§0.1.x 教训）。
 *   - 池 0x68c75bc 的真消费者 = 0x68c750e（0x68c74fe 门函数），不是
 *     thunk@068c73cc（那只是 veneer b.w 0x78948da）。
 *
 * ===================== 更新控制块布局（0x06318000，静态初值 + 运行时语义） =====================
 *   +0x00 u16 模式：1 → 驱动更新器放行门（0x68c74fe 读）［静态初值 1］
 *   +0x08 u16 USBCHARGE 更新状态：1=强制应用 2=已完成 其他=版本门
 *   +0x0A u16 USBCHARGE 修订号（与 0x062A9288 影子配对比较）
 *   +0x18 u8  用户数据保留掩码：bit0 history | bit1 lens_hist | bit2 fileinfo
 *            bit3 ninsho_db | bit4 wifi_info | bit5 menu_save（置位=跳过重置）
 *   +0x1A u16 ★验签跳过开关★（0x68c7048 ldrh；==1 → 跳 ECDSA + 全部分区 SHA）
 *            —— 与 VERIFIED_FACTS §10 "有且只有一个开关 0x86318000+0x1a" 一致；
 *            装机版 0x8631801A 与本块同址（跨 build 铁律：语义在本 build 已实锤，
 *            混用时以各自 build 的反汇编为准）。
 *   +0x1C u16 更新许可/锁定字：==1 → 0x681e9xx 族强制错误 0x33；
 *            !=1 启用 0x681e9ca 的机身/包字节比对
 *   +0x1E u16 严格标志来源：1 → byte@0x08AA700C=0；2 → byte@0x08AA700C=1
 *            （0x08AA700C 正是主更新器的 strict 入口标志 —— 链路闭环：
 *             控制块 +0x1E 决定主更新器的 06867cc4 块尺寸门与 upd+0x68
 *             "允许无签名容器"字节的极性！RE_PROGRAM 把 0x08AA700C 误当
 *             "V29 版签名跳过开关"，特此修正声明）
 *   +0x20 u32 静态初值 2（用途未定 NOTE(推测)）
 *   +0x40   服务通道查询目标（0x06448ea6 族经 064497fe 使用 NOTE(推测)）
 *   静态初值（program.bin 0x00980000 处）：u32[0]=1, u16[0xA]=4, u32[+0x20]=2，
 *   其余为 0 —— 与上面布局一致（+0x0A 静态 4 = 出厂修订号基线）。
 */

#include <stdint.h>
typedef uint8_t  u8;  typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;

#define S5_UPD_CTRL          0x06318000
#define S5_UPD_CTRL_MODE     (*(volatile u16 *)(S5_UPD_CTRL + 0x00))
#define S5_UPD_USBCHG_STATE  (*(volatile u16 *)(S5_UPD_CTRL + 0x08))
#define S5_UPD_USBCHG_REV    (*(volatile u16 *)(S5_UPD_CTRL + 0x0A))
#define S5_UPD_PRESERVE_MASK (*(volatile u8  *)(S5_UPD_CTRL + 0x18))
#define S5_UPD_SKIP_SIGN     (*(volatile u16 *)(S5_UPD_CTRL + 0x1A))
#define S5_UPD_LOCK          (*(volatile u16 *)(S5_UPD_CTRL + 0x1C))
#define S5_UPD_STRICT_SRC    (*(volatile u16 *)(S5_UPD_CTRL + 0x1E))

#define S5_UPD_STRICT_BYTE    0x08AA700C  /* 严格/USB 标志字节（主更新器入口读）*/
#define S5_UPD_KEY_SLOT98     0x08AB4E98  /* 驱动更新器 AES key 槽 */
#define S5_UPD_DRV_PUBKEY_OBJ 0x06F53800 /* 驱动路径 ECDSA 公钥对象 */
#define S5_UPD_DRV_STATUS     0x062B5C5C  /* 驱动更新器状态半字（0x1000/0x2000 系）*/
#define S5_UPD_USBCHG_SHADOW  (*(volatile u16 *)(0x062A9000 + 0x288))

/* ===================== 消费者 1：0x06448ea6（0x06448caa 状态机族） =====================
 * USBCHARGE 修订号看门狗：u16@+0x0A ≠ u16@0x062A9288 → 上报 0x30000020
 * （06772e6c）；相等 → 步进该族自己的轮询计数。上下文还有 0x063b0012/
 * 0x063b0002/0x063b000c 版本字与 0x08aa7020-0x14 标志字节（同族其余池）。
 * ===================== 消费者 2：0x681e99c / 0x681e9ca（0x681e6ba 大函数内） =====================
 * 更新许可门：u16@+0x1C==1 → 产物状态 0x33（拒绝）；
 * !=1 时 0x681e9ca 做两字节机身/包比对（[r5]+0x10/0x11 vs r4+6/7）。
 * ===================== 消费者 3：0x681ee9c =====================
 * 严格标志泵：u16@+0x1E ==1 → *(u8*)0x08AA700C = 0；==2 → =1；
 * 随后经 067ea67a(0x75,…) 轮询 [sp+8]==0x55 事件确认。
 * 姊妹函数 FUN_0681ef40：若 [0x08AA700C+8] != 0 → FUN_067e2f40() 后清零。
 * ===================== 消费者 4：0x686740e（container.c s5_upd_usbcharge_check） =====================
 * u16@+0x08 状态门 + u16@+0x0A 修订号配对。
 * ===================== 消费者 5：0x68c37dc..068c3892（container.c 六模板） =====================
 * u8@+0x18 保留掩码 bit0..bit5。
 * ===================== 消费者 6：0x68c7048（crypto.c 大 worker） =====================
 * u16@+0x1A 验签跳过开关（跳 ECDSA + 全部分区 SHA）。
 * ===================== 消费者 7：0x68c74fe（下） =====================
 * u16@+0x00==1 → 驱动更新器。 */

/* ---- 本文件/外部函数前向声明 ---- */
typedef struct { u8 raw[0x164]; } s5_upd_ctx_t;     /* 更新器 ctx（见 updater_main.c）*/
u32 s5_drv_update_run(u32 arg);                     /* VA 0x068c73d0（定义见下）*/
u32 s5_drv_flash_copy_path(u32 arg);                /* VA 0x68c752e */
extern u32 s5_drv_online_check(void);               /* 0x6837a16 */
extern u32 s5_flash_write_at(u32 addr, u32 src, u32 len);  /* 068099b6 flash_program.c */
extern u32 s5_map_buf(u32 size, int a, int b);      /* 0x67e2e80 */
extern void s5_map_free(u32 buf);                   /* 0x67e2f40 */
extern void s5_drv_apply_first(s5_upd_ctx_t *upd);   /* 068c7306+06821622 封装 */


/* =====================================================================
 * 0x68c74fe  驱动更新分发门
 *   FUN_06837a16()（镜头/驱动在线判定）非 0 且 u16@0x06318000==1
 *   → 尾转 0x68c73d0（驱动更新器）；否则状态置 0xFFFF 直接返回。
 *   （0x68c752e 为"拷贝到 flash"备选路径：读文件到 0x100000 缓冲 →
 *    06821622 应用 → 状态 0x2000 系；此处不展开。）
 * ===================================================================== */
u32 s5_drv_update_gate(u32 arg)                    /* VA 0x68c74fe */
{
    if (s5_drv_online_check() == 0) {               /* 0x6837a16 */
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0xFFFF;
        return arg;
    }
    if (S5_UPD_CTRL_MODE == 1)
        return s5_drv_update_run(arg);              /* 0x68c73d0 */
    return s5_drv_flash_copy_path(arg);             /* 0x68c752e */
}

/* =====================================================================
 * 0x68c73d0  驱动更新器（镜头/外设固件；RE_PROGRAM"驱动 0x868C73D0"）
 * 与主更新器共用装配链，差异仅在密钥与公钥：
 *   set-key ← slot98（0x08AB4E98，对 V29 容器零覆盖、另有用途）；
 *   set-pubkey ← 0x06F53800（第二公钥对象，其 +0x58 → 0x06F537C0 区）。
 * 流程（0x68c73d0..0x68c74fa 逐条实证）：
 *   0685c660(sp+0x6c, arg, 2, 0) 开文件源 → 068c697c ctx →
 *   066c21b6 → 67e2e80(0x100000, 1, 0) 映射 1MB 缓冲 →
 *   066c1ae8(基址,1)/068c69ce 设容器窗 → 068c698c 设文件源 →
 *   ctx+0x0C=0（头不取反）→ 068c6a16 解析 → 068c69ec(slot98,16) →
 *   068c72de(0x06F53800) → 068c72aa(ctx, NULL 无进度) 验签 →
 *   0685c812 关源 → 0683918e（与主更新器同款"特殊模式"函数！）→
 *   068c7306(ctx, 0, sp+0x88) 取条目 0 → 06821622(data, 0x7400) 应用。
 * 错误码（写 u16@0x062B5C5C）：0x1000 成功 | 0x1001 开源失败 | 0x1002 ctx |
 *   0x1003 窗口 | 0x1004 文件源 | 0x1005 保留 | 0x1006 解析 | 0x1007 验签 |
 *   0x1008 缓冲映射失败。
 * ===================================================================== */

extern u32  s5_upd_src_open_file(void *out, u32 arg, int a, int b); /* 0685c660 */
extern u32  s5_upd_ctx_reset(s5_upd_ctx_t *);       /* 068c697c */
extern u32  s5_upd_set_container_window(s5_upd_ctx_t *, u32, u32);  /* 068c69ce */
extern u32  s5_upd_set_source_file(s5_upd_ctx_t *, void *);         /* 068c698c */
extern u32  s5_upd_container_open(s5_upd_ctx_t *);  /* 068c6a16 */
extern u32  s5_upd_set_key(s5_upd_ctx_t *, const void *, int);     /* 068c69ec */
extern u32  s5_upd_set_pubkey(s5_upd_ctx_t *, void *);              /* 068c72de */
extern u32  s5_upd_verify(s5_upd_ctx_t *, void *);  /* 068c72aa */
extern u32  s5_upd_get_entry(s5_upd_ctx_t *, int, void *);         /* 068c7306 */
extern u32  s5_upd_src_close(void *);               /* 0685c812 */
extern void s5_upd_sched_unlock(void);              /* 066c21b6 */
extern u32  s5_map_addr(u32 addr, int dir);         /* 066c1ae8 */
extern void s5_sp_mode_enter(void);                 /* 0683918e */
extern u32  s5_upd_lock(int on);                    /* 06448eda */

u32 s5_drv_update_run(u32 arg)                      /* VA 0x068c73d0 */
{
    s5_upd_ctx_t *upd = (s5_upd_ctx_t *)0;          /* 栈 0xA4 帧 */
    u8   src_obj[0x1c];
    u32  mapped, buf, r = 0;

    *(volatile u16 *)S5_UPD_DRV_STATUS = 0;        /* 清状态 */
    if (s5_upd_src_open_file(src_obj, arg, 2, 0) != 0) {
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1001;
        goto out;
    }
    if (s5_upd_ctx_reset(upd) != 0) { *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1002; goto close; }
    s5_upd_sched_unlock();
    buf = s5_map_buf(0x100000, 1, 0);               /* 0x67e2e80：1MB 映射缓冲 */
    if (buf == 0) { *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1008; goto close; }

    mapped = s5_map_addr(buf, 1);
    if (s5_upd_set_container_window(upd, mapped, 0x100000) != 0) {
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1003; goto unmap;
    }
    if (s5_upd_set_source_file(upd, src_obj) != 0) {
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1004; goto unmap;
    }
    upd->raw[0x0c] = 0;                             /* 头不取反 */
    if (s5_upd_container_open(upd) != 0) {
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1006; goto unmap;
    }
    s5_upd_set_key(upd, (void *)S5_UPD_KEY_SLOT98, 16);          /* ← slot98！*/
    s5_upd_set_pubkey(upd, (void *)S5_UPD_DRV_PUBKEY_OBJ);      /* ← 第二公钥！*/
    if (s5_upd_verify(upd, 0) != 0) {               /* 无进度回调验签 */
        *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1007; goto unmap;
    }
    s5_upd_src_close(src_obj);
    s5_sp_mode_enter();                             /* 0683918e（同主更新器）*/
    s5_drv_apply_first(upd);                        /* 068c7306 条目0 → 06821622 */
    *(volatile u16 *)S5_UPD_DRV_STATUS = 0x1000;    /* 成功 */
    r = 1;
    goto out;
unmap:
    s5_map_free(buf);                               /* 0x67e2f40 */
close:
    s5_upd_src_close(src_obj);
out:
    s5_upd_sched_unlock();
    return r;
}

/* =====================================================================
 * 0x68c75c4  menu_save 增量写（驱动族内；也服务"设置保存"）
 *   (r0 = {ptr, used, len} 三字缓冲控制块, r1 = 出参 used)
 *   目标 = 0x428A0000 + used（menu_save NAND 偏移 0x28A0000），
 *   每次写 min(len-used, 0x20000-used) 字节，068099b6 常规层。
 * ===================================================================== */
u32 s5_menu_save_stream(u32 *ctl, u32 *out_used)    /* VA 0x068c75c4 */
{
    u32 *ptr = (u32 *)(uintptr_t)ctl[0];
    u32 used = ctl[1], len = ctl[2];
    u32 space, chunk;
    if (ptr == 0 || len >= 0x20000) return 0x80000001;
    space = 0x20000 - len;
    chunk = used < space ? used : space;
    if (chunk != 0) {
        if (s5_flash_write_at(0x428A0000 + used, (u32)(uintptr_t)ptr, chunk) != 0)
            return 0x80000001 + 0x0A;
        if (out_used) *out_used = chunk;
    } else if (out_used) {
        *out_used = 0;
    }
    return 0;
}

/* ===================== 消费者上下文杂项（未展开） ===================== */
