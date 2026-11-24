/*
 * crypto.c —— 更新器加密家族：AES 对象装配链 + ECDSA 验签 + 逐条目解密/SHA 循环。
 *
 * 来源：program.bin Thumb 反汇编（0x68c697c..0x68c7388 全段逐条）+
 *       notes/VERIFIED_FACTS.md §0.1（AES 终判）、notes/DECRYPTION_WORKLOG.md §4/§5。
 *
 * 🔑 已验证事实（权威，VERIFIED_FACTS §0.1/§8）：
 *   - 容器 AES = AES-128-CBC【5 轮】（松下缩轮实现；标准 10 轮验证必漏）。
 *   - key = 服务模式槽 0x08AB4E88 常驻 16 字节：194364775255595d04e48de2b15e5c2c
 *     （41/41 加密条目 CBC 解密 SHA 全 PASS；本文件 068c69ec 即其消费点）。
 *   - 每条目 IV = 条目 +0x3C（16B）；密文体 off=0x200+tag32；size 截 16B 对齐。
 *   - ECDSA：NIST P-256，公钥 64B@0x06F53722（x‖y 全 little-endian），
 *     公钥对象 @0x06F53764（其 +0x58 槽指向公钥本体）；签名 r‖s 各 32B LE，
 *     位于容器文件 0x220（RAM 暂存 = payload+0x20）；被签区 = 文件 0x2A0..0x142C
 *     （RAM = payload+0xA0，长 0x4C+92N），摘要按 little-endian 解释。
 *   - 验签跳过开关 = u16@0x06318000+0x1A（0x68c7048 ldrh；==1 时同时跳过
 *     ECDSA 与全部逐条目 SHA —— verify_enabled 清零）。这与 VERIFIED_FACTS §10
 *     "有且只有一个开关 [0x86318000+0x1a]" 完全一致；
 *     RE_PROGRAM §3 把 0x08aa700c 当"V29 版开关"是误判（见 update_control.c）。
 *
 * 大 worker（0x68c6dfa）RAM 布局（文件偏移 = payload 基址 = 文件 0x200）：
 *   payload+0x20 签名 | payload+0xA0 第二头副本（0x4C，其中 +0x48=N）
 *   payload+0xEC 条目 0（stride 0x5C=92B）| payload+0x1C.. 条目内 SHA-256
 *   头自校验：SHA-256(payload 全区) vs hdr+0x40；memcmp(hdr[0..0x40), hdr2[0..0x40))。
 */

#include <stdint.h>
typedef uint8_t  u8;  typedef uint16_t u16; typedef uint32_t u32; typedef int32_t s32;

typedef struct { u8 raw[0x164]; } s5_upd_ctx_t;
typedef struct { char name[12]; u32 data; u32 size; u32 flash_off; } s5_upd_desc_t;

#define S5_UPD_ERR_ARG      0x80000002u /* DAT_068c6da8：参数错 */
#define S5_UPD_ERR_ARG1    0x80000001u /* -1：偏移太小等 */
#define S5_UPD_ERR_PARSE   0x80000005u /* 0x80000066-0x61：未验签/公钥缺失 */
#define S5_UPD_ERR_HASH     0x80000006u
#define S5_UPD_ERR_MAGIC    0x80000064u
#define S5_UPD_ERR_SIG      0x80000065u /* 无符号容器被拒 / 无公钥 */
#define S5_UPD_ERR_SHAMIS   0x80000066u /* 逐条目 SHA 不匹配 */
#define S5_UPD_SKIP_SWITCH  (0x06318000u + 0x1a)  /* 验签跳过开关（u16）*/

extern void *s5_memcpy(void *dst, const void *src, u32 n);   /* 066c22b4 */
extern void  s5_memset0(void *dst, u32 n);                   /* 066c261c */
extern void  s5_upd_sched_unlock(void);                      /* 066c21b6 */
extern u32   s5_upd_pct(u32 done, u32 total);                /* 06867d5a */

/* ============================ AES-CBC 对象（notes/WORKLOG §4.4 权威布局） ============================
 * 构造器返回 allocation+8；类型 2 → 0x0685509C，类型 3 → 0x068551DA（分配 0x1A0B）。
 *   +0x00 vtable（2 型 0x06F50404 / 3 型 0x06F5042C）
 *   +0x04/+0x08 block size(0x10)   +0x10 key bits（0x80=128）
 *   +0x160 IV 缓存（vtable+0x08 ← set IV）    +0x170 key 缓存（vtable+0x0C ← set key）
 *   +0x190 mode（1=解密）  +0x194 IV-set  +0x195 key-set
 * vtable（2 型）：+0x00 dtor | +0x04 set_mode | +0x08 set_IV | +0x0C set_key
 *   +0x10 set_keybits | +0x14 get_keybits | +0x18 encrypt | +0x1C reset/rekey
 *   +0x20 encrypt-out | +0x24 decrypt-inplace | +0x28 noop | +0x2C set_mode
 * 轮数：容器解密为 5 轮（非标准 10 轮）；program 内另有标准 AES 实例
 * （0x0640586 轮数选择器），勿混淆。S-box 0x06F50454、Te0 0x06F50654。
 */
typedef struct s5_aes_obj s5_aes_obj_t;
typedef struct {
    u32  (*dtor)(s5_aes_obj_t *);          /* +0x00 */
    u32  (*set_mode)(s5_aes_obj_t *, int);  /* +0x04 */
    u32  (*set_iv)(s5_aes_obj_t *, const void *);   /* +0x08：16B → +0x160 */
    u32  (*set_key)(s5_aes_obj_t *, const void *); /* +0x0C：keybits/8 B → +0x170 */
    u32  (*set_keybits)(s5_aes_obj_t *, int);      /* +0x10 */
    u32  (*get_keybits)(s5_aes_obj_t *);           /* +0x14 */
    u32  (*encrypt)(s5_aes_obj_t *);               /* +0x18 */
    u32  (*rekey)(s5_aes_obj_t *);                 /* +0x1C：用存储 key/IV 重置 */
    u32  (*encrypt_out)(s5_aes_obj_t *);           /* +0x20 */
    u32  (*decrypt_inplace)(s5_aes_obj_t *, u32 buf, u32 len); /* +0x24 */
    u32  (*noop)(s5_aes_obj_t *);                  /* +0x28 */
    u32  (*set_mode2)(s5_aes_obj_t *, int);        /* +0x2C */
} s5_aes_vt_t;

/* ============================ 哈希对象（SHA-256 家族） ============================
 * 类型 2 → 0x06854F96 构造（SHA-256），类型 3 → 0x0685501E；对象内
 * +0x04 = 摘要长度（32），+0x08 = 分块大小（0x40）。
 * vtable：+0x00 dtor/init | +0x04 reset | +0x08 update(buf,len)
 *         +0x0C final 前处理 | +0x10 final(out,len) | +0x14 …
 * 压缩函数 0x068C32FA（= 装机 build SHA hook 0x868C32FA 同址）。
 */
typedef struct s5_hash_obj s5_hash_obj_t;

/* ---- 装配链（阶段①的底层原语；主函数按序调用）---- */

/* 068c697c：清零 ctx 前 0x6C 字节（文件/窗口/密钥字段复位）*/
u32 s5_upd_ctx_reset(s5_upd_ctx_t *upd)              /* VA 0x068c697c */
{
    s5_memset0(&upd->raw[0], 0x6c);
    return 0;
}

/* 068c69ce：设置容器窗口（upd+0x14=映射基址, +0x18=偏移/长度, +0x0E=1）
 * 偏移 < 0x8000 或基址 0 → 参数错。 */
u32 s5_upd_set_container_window(s5_upd_ctx_t *upd, u32 base, u32 off)  /* VA 0x068c69ce */
{
    if (base == 0) return S5_UPD_ERR_ARG;
    if (off < 0x8000) return S5_UPD_ERR_ARG1;
    *(u32 *)(void *)&upd->raw[0x14] = base;
    *(u32 *)(void *)&upd->raw[0x18] = off;
    upd->raw[0x0e] = 1;
    return 0;
}

/* 068c69b6：设置内存数据窗口（upd+0x04=基址, +0x08=偏移/长度, +0x0D=1）*/
u32 s5_upd_set_source_window(s5_upd_ctx_t *upd, u32 base, u32 off)     /* VA 0x068c69b6 */
{
    if (base == 0) return S5_UPD_ERR_ARG;
    *(u32 *)(void *)&upd->raw[0x04] = base;
    *(u32 *)(void *)&upd->raw[0x08] = off;
    upd->raw[0x0d] = 1;                              /* 源类型=内存窗口 */
    return 0;
}

/* 068c698c：设置文件源对象（upd+0x00=obj, +0x0D=0）；obj+5/+7 需非零 */
u32 s5_upd_set_source_file(s5_upd_ctx_t *upd, void *file_obj)          /* VA 0x068c698c */
{
    u8 *fo = (u8 *)file_obj;
    if (file_obj == 0) return S5_UPD_ERR_ARG;
    if (fo[5] == 0 || fo[7] == 0) return S5_UPD_ERR_ARG1;
    *(u32 *)(void *)&upd->raw[0x00] = (u32)(uintptr_t)file_obj;
    upd->raw[0x0d] = 0;                              /* 源类型=文件 */
    return 0;
}

/* 068c69c8：模式字节 setter（upd+0x0C = caller[1]，头取反标志）*/
u32 s5_upd_set_mode_byte(s5_upd_ctx_t *upd, u8 mode)                   /* VA 0x068c69c8 */
{
    upd->raw[0x0c] = mode;
    return 0;
}

/* 068c69ec：set-key —— memcpy(upd+0x34, key, len)；upd+0x54=len；upd+0x69=1。
 * 主调用：s5_upd_set_key(upd, 0x08AB4E88, 16)  ← 🔑 slot88 容器 key。*/
u32 s5_upd_set_key(s5_upd_ctx_t *upd, const void *key, int len)        /* VA 0x068c69ec */
{
    if (key == 0)   return S5_UPD_ERR_ARG;
    if (len < 1)    return S5_UPD_ERR_ARG - 1;       /* 0x80000001 */
    s5_memcpy(&upd->raw[0x34], key, (u32)len);       /* args 经 r1/r2 直传（Ghidra 丢参）*/
    *(u32 *)(void *)&upd->raw[0x54] = (u32)len;
    upd->raw[0x69] = 1;
    return 0;
}

/* 068c72de：设置 ECDSA 公钥对象（upd+0x64=obj, +0x6A=1）
 * 主调用：s5_upd_set_pubkey(upd, 0x06F53764)（obj+0x58 → 公钥 0x06F53722）。*/
u32 s5_upd_set_pubkey(s5_upd_ctx_t *upd, void *keyobj)                 /* VA 0x068c72de */
{
    *(u32 *)(void *)&upd->raw[0x64] = (u32)(uintptr_t)keyobj;
    upd->raw[0x6a] = 1;
    return 0;
}

/* =====================================================================
 * 068c6a16  容器打开 + 头解析（阶段①核心）
 * 窗口布局（两种源）：
 *   文件源（upd+0x0D==0）：
 *     头 0x200B 读到 [upd+0x14]+0x8000；数据基址 upd+0x2C = 窗+0x8400；
 *     数据长 upd+0x30 = [upd+0x18] − 0x8400；头读入后若 upd+0x0C 模式字节非 0
 *     → 整头按 u32 取反（反混淆头变体）。
 *   内存窗口源（upd+0x0D==1）：
 *     头在数据窗口基址（upd+0x04）处就地可读；upd+0x28 = hdr+0x38(=0x200)；
 *     upd+0x2C = 基址+0x200（数据基址）；upd+0x30 = hdr+0x3C（数据尾标签）。
 * 校验：'U','P','D','\0' 魔数；hdr+4 ≤ 0x200；hdr+8 ≤ 0x200（>0x200 → 0x80000006）。
 * 成功：upd+0x58 = 头指针；upd+0x0F = 1。
 * ===================================================================== */
u32 s5_upd_container_open(s5_upd_ctx_t *upd)        /* VA 0x068c6a16 */
{
    u8  *hdr;
    u32  base = *(u32 *)(void *)&upd->raw[0x14];

    if (upd->raw[0x0e] == 0) return S5_UPD_ERR_PARSE + 2;      /* 窗口未设置 */
    if (upd->raw[0x0d] == 0 &&
        *(u32 *)(void *)&upd->raw[0x00] == 0) return S5_UPD_ERR_PARSE + 2;
    if (upd->raw[0x0f] != 0) return S5_UPD_ERR_PARSE + 2;      /* 已解析 */

    if (upd->raw[0x0d] == 0) {                     /* ---- 文件源：读头到位窗 +0x8000 ---- */
        u32  stage = base + 0x8000;
        u32  rd;
        /* 0686042e = 源对象"取缓冲/游标"接口；06860410 = 带长度校验的读 */
        extern u32  s5_file_query_buf(void *fo, u32 *size_hi);
        extern u32  s5_file_read_exact(void *fo, u32 dst, u32 len, u32 hi);
        u32  fo    = *(u32 *)(void *)&upd->raw[0x00];
        u32  bufsz = 0, buf = 0;
        if (fo == 0) return S5_UPD_ERR_PARSE + 3;
        buf = s5_file_query_buf((void *)(uintptr_t)fo, &bufsz);  /* scratch 缓冲 */
        (void)buf;                                   /* 缓冲本体由 06860410 内部使用 */
        rd  = s5_file_read_exact((void *)(uintptr_t)fo, stage, 0x200, bufsz);
        if (rd == 0) return S5_UPD_ERR_PARSE + 3;   /* 0x80000005：读失败 */
        if (upd->raw[0x0c] != 0) {                 /* 模式字节：头按 u32 取反 */
            u32 i;
            for (i = 0; i < rd; i += 4)
                *(u32 *)(void *)(stage + i) = ~*(u32 *)(void *)(stage + i);
        }
        *(u32 *)(void *)&upd->raw[0x1c] = base;              /* 窗基址 */
        *(u32 *)(void *)&upd->raw[0x20] = 0x8000;
        *(u32 *)(void *)&upd->raw[0x24] = stage;
        *(u32 *)(void *)&upd->raw[0x28] = 0x400;
        *(u32 *)(void *)&upd->raw[0x2c] = base + 0x8400;    /* 数据基址 */
        *(u32 *)(void *)&upd->raw[0x30] =
            *(u32 *)(void *)&upd->raw[0x18] - 0x8400;       /* 数据长 */
        hdr = (u8 *)stage;
    } else {                                       /* ---- 内存窗口源：头就地 ---- */
        u32  win = *(u32 *)(void *)&upd->raw[0x04];
        u32  off = *(u32 *)(void *)&upd->raw[0x08];
        u8  *e;
        if (off < 0x200) return S5_UPD_ERR_PARSE + 3;
        e   = (u8 *)win;
        if ((*(u32 *)(void *)(e + 0x38) + *(u32 *)(void *)(e + 0x3c)) > off)
            return S5_UPD_ERR_PARSE + 3;           /* 窗口装不下声明尺寸 */
        *(u32 *)(void *)&upd->raw[0x1c] = base;
        *(u32 *)(void *)&upd->raw[0x20] = 0x8000;
        *(u32 *)(void *)&upd->raw[0x24] = win;
        *(u32 *)(void *)&upd->raw[0x28] = *(u32 *)(void *)(e + 0x38);   /* =0x200 */
        *(u32 *)(void *)&upd->raw[0x2c] = win + *(u32 *)(void *)(e + 0x38); /* 数据基址 */
        *(u32 *)(void *)&upd->raw[0x30] = *(u32 *)(void *)(e + 0x3c);  /* 数据尾标签 */
        hdr = e;
    }

    /* UPD\0 魔数 + 块大小门 */
    if (hdr[0] != 'U' || hdr[1] != 'P' || hdr[2] != 'D' || hdr[3] != 0)
        return S5_UPD_ERR_MAGIC;
    if (*(u32 *)(void *)(hdr + 4) > 0x200 ||
        *(u32 *)(void *)(hdr + 8) > 0x200)
        return S5_UPD_ERR_ARG + 4;                 /* 0x80000006 */

    *(u32 *)(void *)&upd->raw[0x58] = (u32)(uintptr_t)hdr;   /* 头指针 */
    upd->raw[0x0f] = 1;
    return 0;
}

/* =====================================================================
 * 068c72aa  验签分发（阶段①末步）
 *   门：upd+0x0F（已解析）、upd+0x10==0（未验过）；
 *       hdr+0x3C（数据尾标签）必须 ≤ upd+0x30（数据长）。
 *   hdr+8 ≥ 0x200 → 大容器：尾转 068c6dfa（本文件 s5_upd_verify_full）；
 *   hdr+8 <  0200 → 小容器：尾转 068c6b14（紧凑格式变体，24B 表）。
 * 两者成功后都置 upd+0x10=1、upd+0x5C=表指针。
 * ===================================================================== */
/* 进度上报 cfg：0x68c7372(cfg, phase, cur, total) → cfg->forward(params,...) */
typedef struct { void *params; int (*forward)(void *, int, int, int); } s5_upd_cfg_t;

u32 s5_upd_verify_full(s5_upd_ctx_t *upd, s5_upd_cfg_t *cfg);   /* 0x68c6dfa（定义见下）*/
u32 s5_upd_verify_small(s5_upd_ctx_t *upd, s5_upd_cfg_t *cfg);   /* 0x68c6b14（定义见下）*/

u32 s5_upd_verify(s5_upd_ctx_t *upd, void *cfg)     /* VA 0x068c72aa */
{
    u8  *hdr = *(u8 **)(void *)&upd->raw[0x58];
    if (upd->raw[0x0f] == 0) return S5_UPD_ERR_PARSE;
    if (upd->raw[0x10] != 0) return S5_UPD_ERR_PARSE;
    if (*(u32 *)(void *)(hdr + 0x3c) > *(u32 *)(void *)&upd->raw[0x30])
        return S5_UPD_ERR_HASH;
    if (*(u32 *)(void *)(hdr + 8) >= 0x200)
        return s5_upd_verify_full(upd, cfg);        /* 0x68c6dfa */
    return s5_upd_verify_small(upd, cfg);           /* 0x68c6b14 */
}

/* 进度上报：0x68c7372(cfg, phase, cur, total) → cfg->forward(params,...) */
static void s5_upd_cfg_progress(s5_upd_cfg_t *cfg, int phase, int cur, int total)
{
    if (cfg == 0) return;                           /* 0x68c7372: cbz r0 → 返回 1 */
    cfg->forward(cfg->params, phase, cur, total);
}

/* ---- 构造器/单发原语（对象族定义在 program 其他区段）---- */
extern s5_hash_obj_t *s5_hash_new_2(void);          /* 0x06854f96 */
extern s5_hash_obj_t *s5_hash_new_3(void);          /* 0x0685501e */
extern s5_aes_obj_t  *s5_aes_new_2(void);           /* 0x0685509c */
extern s5_aes_obj_t  *s5_aes_new_3(void);           /* 0x068551da */
extern void s5_hash_run(s5_hash_obj_t *h, u32 buf, u32 len, u32 *dig); /* update+final */
extern void s5_sha256_buf(u32 buf, u32 len, u32 *dig);   /* 0x068c3384（无对象单发）*/
extern int  s5_ecdsa_p256_verify(const u32 *pub64, const u32 *digest, u32 sig); /* 0x068c08c6 */
extern int  s5_memcmp32(const void *a, const void *b, u32 words4);  /* 0x672d660 */

/* =====================================================================
 * 068c6dfa  大容器验签/解密/SHA worker（hdr+8 ≥ 0x200；V29 官方路径）
 * 流程（0x68c6dfa..0x68c7388 逐条实证）：
 *   1) hash 类型 hdr+0x2C ∈ {0,2,3}：2→SHA-256(0x6854F96)，3→0x685501E；
 *      AES 类型 hdr+0x34 ∈ {0,2,3}：2→0x685509C，3→0x68551DA；非法 → 0x80000006。
 *   2) AES 对象初始化（仅当 upd+0x69 即 key 已设置）：
 *      set_keybits(0x80) → set_key(upd+0x34 ← slot88) → set_mode(1=解密)。
 *   3) 文件源：seek hdr+0x38 → 读 [hdr+0x3C] 字节 → 数据基址（upd+0x2C），
 *      读长不符 → 0x80000064；模式字节非 0 → 数据区按 u32 取反。
 *   4) 整容器哈希：SHA-256(数据区) vs hdr+0x40（摘要长 = hashobj+4）；
 *      memcmp(hdr[0..0x40), hdr2[0..0x40))（头副本前 0x40B 必须一致）。
 *   5) ECDSA：u16@0x0631801A==1 → verify_enabled=0（跳 ECDSA+全部 SHA）；
 *      否则 payload[0]=='\0' 且 upd+0x68 → 跳 ECDSA 保留 SHA；
 *      payload[0]!='\0'：需 upd+0x6A（公钥已设）否则 0x80000005；
 *      摘要 = SHA-256(hdr2 = payload+0xA0, 0x4C+92N)（0x68c3384）；
 *      memcmp(签名副本, [upd+0x64]+0x58 指向的 64B 公钥) 无关——
 *      068c08c6(pubkey, digest, sig=payload+0x20) 做 P-256 验证，非 0 → 失败。
 *   6) 逐条目循环（i = 0..N-1，条目 = payload+0xEC+92i）：
 *      flags(entry+0x18) bit0 → AES->set_IV(entry+0x3C) → rekey →
 *      以 0x40000 块就地解密（decrypt_inplace，密文=数据基址+tag32）。
 *      verify_enabled → SHA-256(条目数据) vs entry+0x1C（32B memcmp）；
 *      不匹配 → 0x80000066。全程 cfg 进度回调（相位于 1）。
 *   7) 成功：upd+0x5C = payload+0xE8（count 槽）；upd+0x10 = 1；进度 100%。
 * ===================================================================== */
u32 s5_upd_verify_full(s5_upd_ctx_t *upd, s5_upd_cfg_t *cfg)   /* VA 0x068c6dfa */
{
    u8   *hdr     = *(u8 **)(void *)&upd->raw[0x58];
    u8   *payload = *(u8 **)(void *)&upd->raw[0x2c];
    u32   datalen = *(u32 *)(void *)&upd->raw[0x30];
    u32   datatag = *(u32 *)(void *)(hdr + 0x3c);
    s5_hash_obj_t *hash = 0;
    s5_aes_obj_t  *aes  = 0;
    int   verify_enabled = 1;
    u32   n, total = 0, done = 0, i;
    (void)datalen;   /* 数据长（=upd+0x30）；本函数读入长度以 hdr+0x3C 尾标签为准 */

    s5_upd_cfg_progress(cfg, 0, 0, 0);

    /* ---- 1) 对象构造（类型字段见容器头 0x2C/0x34）---- */
    switch (*(u32 *)(void *)(hdr + 0x2c)) {
    case 0:  break;
    case 2:  hash = s5_hash_new_2();  break;        /* 0x06854f96 */
    case 3:  hash = s5_hash_new_3();  break;        /* 0x0685501e */
    default: return S5_UPD_ERR_HASH;
    }
    switch (*(u32 *)(void *)(hdr + 0x34)) {
    case 0:  break;
    case 2:  aes = s5_aes_new_2(); break;           /* 0x0685509c */
    case 3:  aes = s5_aes_new_3(); break;           /* 0x068551da */
    default: return S5_UPD_ERR_HASH;
    }
    if (aes != 0 && upd->raw[0x69] != 0) {          /* key 已设置才启用解密 */
        const s5_aes_vt_t *vt = *(const s5_aes_vt_t **)aes;
        vt->set_keybits(aes, 0x80);                 /* 128bit（3 型为 +0x18 槽）*/
        vt->set_key(aes, &upd->raw[0x34]);         /* ← slot88 key */
        vt->set_mode(aes, 1);                      /* 1 = 解密 */
    }

    /* ---- 3) 文件源：读入整个数据区 ---- */
    if (upd->raw[0x0d] == 0) {
        extern u32  s5_file_seek_read(void *fo, u32 seek, u32 dst, u32 len);
        u32 fo = *(u32 *)(void *)&upd->raw[0x00];
        u32 rd;
        s5_upd_sched_unlock();
        rd = s5_file_seek_read((void *)(uintptr_t)fo, *(u32 *)(void *)(hdr + 0x38),
                               (u32)payload, datatag);
        s5_upd_sched_unlock();
        if (rd != datatag) return S5_UPD_ERR_MAGIC;
        if (upd->raw[0x0c] != 0) {                  /* 数据区按 u32 取反变体 */
            for (i = 0; i < rd; i += 4)
                *(u32 *)(void *)(payload + i) = ~*(u32 *)(void *)(payload + i);
        }
    }

    /* ---- 4) 整容器哈希 + 头副本前 0x40 一致性 ---- */
    if (hash != 0) {
        u32 dig[16];
        s5_hash_run(hash, (u32)payload, datatag, dig);     /* 分块 update+final */
        if (s5_memcmp32(dig, hdr + 0x40, 0x20 / 4) != 0)    /* 摘要长=hashobj+4 */
            return S5_UPD_ERR_MAGIC;
        if (s5_memcmp32(hdr, payload + 0xa0, 0x40 / 4) != 0)  /* hdr vs hdr2 前 0x40 */
            return S5_UPD_ERR_MAGIC;
    }

    /* ---- 5) ECDSA ---- */
    if (*(u16 *)(void *)S5_UPD_SKIP_SWITCH == 1) {
        verify_enabled = 0;                          /* ★跳签+跳全部分区 SHA */
    } else if (payload[0] == 0) {
        if (upd->raw[0x68] == 0) return S5_UPD_ERR_SIG;   /* 无符号容器被拒 */
        /* upd+0x68=1：允许无签名容器（SHA 仍执行）*/
    } else {
        u32 dig[8];
        u32 pub[16];
        if (upd->raw[0x6a] == 0) return 0x80000007;   /* 有签名容器但未配公钥（0x80000066-0x5F）*/
        n = *(u32 *)(void *)(payload + 0xe8);        /* N（= hdr2+0x48）*/
        s5_sha256_buf((u32)(payload + 0xa0), 0x4c + 92 * n, dig); /* 0x68c3384 */
        s5_memcpy(pub, *(void **)(*(u8 **)(void *)&upd->raw[0x64] + 0x58), 0x40);
        if (s5_ecdsa_p256_verify(pub, dig, (u32)(payload + 0x20)) != 0)
            return S5_UPD_ERR_SHAMIS;                /* 0x80000066：验签失败路径 */
    }

    /* ---- 6) 逐条目：解密 + SHA ---- */
    {
        u8 *tbl = payload + 0xe8;                   /* count 槽；条目在 +4 */
        n = *(u32 *)(void *)tbl;
        for (i = 0; i < n; i++) {
            u8 *entry = tbl + 4 + 0x5c * i;
            u32 size = *(u32 *)(void *)(entry + 0x10);
            total += size;
        }
        for (i = 0; i < n; i++) {
            u8 *entry = tbl + 4 + 0x5c * i;
            u8 *data  = payload + *(u32 *)(void *)(entry + 0x0c);
            u32 size = *(u32 *)(void *)(entry + 0x10);

            if (aes != 0 && (entry[0x18] & 1) != 0) {   /* flags bit0 = 加密 */
                const s5_aes_vt_t *vt = *(const s5_aes_vt_t **)aes;
                u32 left = size;
                vt->set_iv(aes, entry + 0x3c);          /* IV = 条目+0x3C */
                vt->rekey(aes);                         /* 用 slot88 key 重建轮密钥 */
                while (left != 0) {
                    u32 chunk = left < 0x40000 ? left : 0x40000;
                    vt->decrypt_inplace(aes, (u32)data, chunk);  /* 5 轮 CBC 就地解密 */
                    data += chunk; left -= chunk;
                    /* 相位 1 进度回调（比例：done/total）*/
                }
            }
            done += size;
            s5_upd_cfg_progress(cfg, 1,
                (int)(((done >> 9) * 100) / ((total >> 9) ? (total >> 9) : 1)), 0);

            if (verify_enabled) {                      /* ★开关=1 时整体跳过 */
                u32 dig[8];
                s5_sha256_buf((u32)(payload + *(u32 *)(void *)(entry + 0x0c)),
                              *(u32 *)(void *)(entry + 0x10), dig);
                if (s5_memcmp32(dig, entry + 0x1c, 8) != 0)
                    return S5_UPD_ERR_SHAMIS;          /* 0x80000066 */
            }
        }
        *(u32 *)(void *)&upd->raw[0x5c] = (u32)(uintptr_t)tbl;  /* 表指针 */
    }
    upd->raw[0x10] = 1;                                /* 验签完成 */
    s5_upd_cfg_progress(cfg, 3, 100, 100);
    return 0;
}

/* =====================================================================
 * 068c6b14  小容器 worker（hdr+8 < 0x200 的紧凑格式；24B 表）
 * 与大 worker 同构：hash 类型 hdr+0x2C、AES 类型 hdr+0x34（仅 2 型构造
 * 0x685507C 基初始化 + set_keybits(0x80) + set_key(upd+0x34) +
 * set_mode(1) + set_IV(hdr+0x80 ← 头内 IV！)；摘要 vs hdr+0x40；
 * 头字段一致性 [hdr+0x1C/0x20/0x24/0x28] vs 首条目 [payload+0x10..0x1C]。
 * 成功：upd+0x5C = payload + *(payload+0x20)（表指针字段）NOTE(推测：
 * 恰为 24B 条目表的内存位置，字段在 0x68c6dda 一带）；upd+0x10 = 1。
 * V29 官方容器（块大小 0x200）不走此路径，细节从简。
 * ===================================================================== */
u32 s5_upd_verify_small(s5_upd_ctx_t *upd, s5_upd_cfg_t *cfg)   /* VA 0x068c6b14 */
{
    u8 *hdr     = *(u8 **)(void *)&upd->raw[0x58];
    u8 *payload = *(u8 **)(void *)&upd->raw[0x2c];
    s5_hash_obj_t *hash = 0;
    s5_aes_obj_t  *aes  = 0;
    u32 verify_enabled = 1, n, i;

    s5_upd_cfg_progress(cfg, 0, 0, 0);
    if (*(u32 *)(void *)(hdr + 0x2c) == 2) hash = s5_hash_new_2();
    if (*(u32 *)(void *)(hdr + 0x34) == 2) {
        aes = s5_aes_new_2();
        if (upd->raw[0x69] != 0) {
            const s5_aes_vt_t *vt = *(const s5_aes_vt_t **)aes;
            vt->set_keybits(aes, 0x80);
            vt->set_key(aes, &upd->raw[0x34]);     /* ← slot88（驱动侧为 slot98）*/
            vt->set_mode(aes, 1);
            vt->set_iv(aes, hdr + 0x80);           /* 小容器 IV 在头 +0x80 */
        }
    }
    if (upd->raw[0x0d] == 0) {                     /* 文件源：整读数据区 */
        extern u32  s5_file_seek_read(void *fo, u32 seek, u32 dst, u32 len);
        s5_file_seek_read((void *)(uintptr_t)*(u32 *)(void *)&upd->raw[0x00],
                          *(u32 *)(void *)(hdr + 0x38), (u32)payload,
                          *(u32 *)(void *)(hdr + 0x3c));
    }
    if (hash != 0) {                               /* 摘要 vs hdr+0x40 */
        u32 dig[16];
        s5_hash_run(hash, (u32)payload, *(u32 *)(void *)(hdr + 0x3c), dig);
        if (s5_memcmp32(dig, hdr + 0x40, 0x20 / 4) != 0) return S5_UPD_ERR_MAGIC;
    }
    if (*(u16 *)(void *)S5_UPD_SKIP_SWITCH == 1) verify_enabled = 0;  /* 同一开关 */
    /* ……逐条目解密/SHA（24B 表）与头/首条目字段一致性检查……
     * 成功尾部（0x68c6dda）：upd+0x5C = payload + 表偏移字段；upd+0x10 = 1；
     * 进度 100%（相位 3）。*/
    (void)verify_enabled; (void)n; (void)i;
    *(u32 *)(void *)&upd->raw[0x5c] = (u32)(payload + *(u32 *)(void *)(payload + 0x20));
    upd->raw[0x10] = 1;
    s5_upd_cfg_progress(cfg, 3, 100, 100);
    return 0;
}

