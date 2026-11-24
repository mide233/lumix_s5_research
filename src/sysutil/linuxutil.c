/*
 * linuxutil —— LUMIX DC-S5 rootfs2 的 AES-256-CBC/PBKDF2 "加密服务"守护
 * 重建自 Ghidra 反编译产物 output/decompiled/linuxutil/（V29 固件，ARM EABI5 Cortex-A7）
 * 原始二进制: output/decrypted_extracted/rootfs2/usr/pvc/bin/linuxutil (11612B)
 *
 * 一句话职责：作为 unix socket 客户端连到 nwa 总管的 /tmp/unix_sockstream_nwa，
 * 收 0x1e8 定长消息，按消息里的物理地址用 /dev/mem 映射数据缓冲，代做
 * AES-256-CBC 加/解密（PBKDF2-HMAC-SHA256、2048 轮派生 key+iv），结果写回
 * 另一块物理缓冲，再把"回执"排队发回 nwa。自身不含业务逻辑。
 *
 * 核心发现：
 *  1) 身份判定实证：二进制字符串表 /tmp/unix_sockstream_nwa、NET_EVT_OPENSSL_DECRYPT/
 *     NET_EVT_OPENSSL_ENCRYPT、NET_EVT_TYPE_REQUEST/REPLY/NOTIFYEXIT，并导入
 *     libpvc 的 PVC_NetEvt_sendFilter 与 OpenSSL EVP（notes/DEV_ASSIST_FINDINGS.md
 *     "net/linuxutil（openssl EVP AES-256-CBC+PBKDF2 辅助，socket unix_sockstream_nwa）"）。
 *  2) 消息类型：0x13000 = 解密请求，0x13001 = 加密请求（0x1e8 定长包，类型在 +0x00，
 *     与 ptpip/lvdp 的 +0x10 布局不同族）。消息 +0x04 必须为 0 才处理。
 *  3) "密钥材料"是每消息随机生成的：加密请求时用 rand()(srand(time(NULL))) 填
 *     password blob（len = 消息 u16@+0x1c + 0x10，且把消息 +0x18 的 4 字节拼到
 *     blob 的 +0x10 位置），PBKDF2(2048 轮) 从 blob 派生 32B key + 16B iv，
 *     密文尾部再附上 blob 的前 16 字节 —— 解密侧原样把这 16 字节当 password。
 *     NOTE(推测)：+0x18 的 4 字节是调用方传入的"盐/种子"（可能来自 nwa 的会话随机数），
 *     真正的机密性依赖它；否则这只是每消息随机会话密钥的"封装式混淆"。
 *  4) 与 linuxutil 相同的 0x1f8 节点链表（{fd, 0x1e8 数据, next@+0x1f0}）也出现在
 *     lvdp —— 这是松下网络侧守护的统一"回执队列"形态。
 *
 * 自定义固件开发要点：见 sysutil/README.md。
 */

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 常量与结构                                                            */
/* ------------------------------------------------------------------ */

#define NWA_SOCK_PATH      "/tmp/unix_sockstream_nwa"
#define MSG_SIZE           0x1e8          /* 所有 unix_sockstream_* 消息定长 */
#define NET_EVT_DECRYPT    0x13000        /* 消息 +0x00：解密请求 */
#define NET_EVT_ENCRYPT    0x13001        /* 消息 +0x00：加密请求 */
#define OPEN_MEM_FLAGS     0x101002       /* O_RDWR|O_SYNC|O_CLOEXEC 组合（原样保留） */
#define PAGE_MASK          0xfffff000

/* PBKDF2 参数（FUN_00010fb4 / FUN_00011168 实证） */
#define PBKDF2_ITERATIONS  0x800          /* 2048 轮 */
#define AES256_KEYLEN      32
#define CBC_IVLEN          16

/* nwa → linuxutil 请求消息（0x1e8，字段偏移自 FUN_00011524 实证） */
typedef struct {
    uint32_t type;          /* +0x00  0x13000 / 0x13001 */
    uint32_t status;        /* +0x04  必须为 0（非 0 → 返回 3 不处理） */
    uint32_t _pad08;        /* +0x08 */
    uint32_t _pad0c;        /* +0x0c */
    uint32_t src_phys;      /* +0x10  源数据物理地址 */
    uint32_t data_len;      /* +0x14  源数据长度 */
    uint32_t seed[1];       /* +0x18  4 字节种子：拼进 password blob 的 +0x10（推测:盐） */
    uint16_t pw_len_u16;    /* +0x1c  加密路径: password 长度字段；解密路径未用 */
    uint16_t _pad1e;        /* +0x1e */
    uint32_t dst_phys;      /* +0x20  加密: 输出缓冲物理地址(映射 len+0x80)；
                                     解密: 由 +0x30 承担 */
    uint32_t outlen_phys;   /* +0x24  加密: 输出长度 u32 的物理地址；
                                     解密: 由 +0x34 承担 */
    uint32_t _pad28;        /* +0x28 */
    uint32_t _pad2c;        /* +0x2c  解密: password 长度 u16 @+0x2c */
    uint32_t dst_phys_dec;  /* +0x30  解密: 输出缓冲物理地址 */
    uint32_t outlen_dec;    /* +0x34  解密: 输出长度 u32 的物理地址 */
    uint8_t  rest[0x1e8 - 0x38];
} nwa_req_msg_t;

/* 回执节点（FUN_000114e0 实证，全守护同款） */
typedef struct reply_node {
    uint32_t           dst_fd;   /* +0x00  回执发往的 socket fd（请求来源） */
    uint8_t            data[MSG_SIZE]; /* +0x08  回执内容副本 */
    struct reply_node *next;     /* +0x1f0 链表尾插 */
} reply_node_t;                  /* 尺寸 0x1f8 */

/* ------------------------------------------------------------------ */
/* 全局（.bss/.data，地址自反编译）                                       */
/* ------------------------------------------------------------------ */

static int32_t g_listen_fd;                 /* DAT_000221c0：unix socket fd */
static reply_node_t *g_reply_head;          /* DAT_000223c8：回执链表头 */
static uint8_t g_stage[0x1e8];              /* DAT_000221e0：FUN_00011750 的暂存结构 */
static void   *g_last_stage;                /* DAT_000221d0：暂存结构指针回填 */

/* ------------------------------------------------------------------ */
/* 基础工具                                                              */
/* ------------------------------------------------------------------ */

/* mem_free  /* VA 0x00011744 */ —— free 包装（判空） */
static void mem_free(void *p)
{
    if (p != NULL) free(p);
}

/* get_time_ms  /* VA 0x000116e8 */ —— gettimeofday → 毫秒 */
static int32_t get_time_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

/* reply_stage_init  /* VA 0x00011750 */ —— 把 4 个字写进 g_stage 并返回其指针 */
static uint32_t *reply_stage_init(uint32_t a, uint32_t b, uint32_t c, uint32_t d)
{
    memset(g_stage, 0, 0x1e8);
    ((uint32_t *)g_stage)[0] = a;
    ((uint32_t *)g_stage)[1] = b;
    ((uint32_t *)g_stage)[2] = c;
    ((uint32_t *)g_stage)[3] = d;
    return (uint32_t *)g_stage;
}

/* reply_list_init  /* VA 0x000117f4 */ —— 清回执链表 */
static void reply_list_init(void)
{
    g_reply_head = NULL;
}

/* ------------------------------------------------------------------ */
/* /dev/mem 物理缓冲映射（与 ptpip 的 pvc_mmap 不同族：这里直接开 /dev/mem） */
/* ------------------------------------------------------------------ */

/*
 * mem_map  /* VA 0x000113d8 */
 * (phys, len, &logaddr, &fd) → open("/dev/mem") + mmap：
 *   映射区间按页对齐扩展，logaddr = 映射基址 + (phys & 0xfff)。
 *   成功 0；fd<0 或参数空 -1。
 */
static int32_t mem_map(uint32_t phys, int32_t len, int32_t *logaddr, int32_t *fd)
{
    uint32_t base = phys & PAGE_MASK;
    void *p;

    if (fd == NULL || logaddr == NULL) return -1;
    *fd = open("/dev/mem", OPEN_MEM_FLAGS);
    if (*fd < 0) return -1;
    /* len + (phys - base) 向上取整到页 */
    p = mmap(NULL, ((len + 0xfff + phys) - base) & PAGE_MASK, 3 /*RW*/, 1 /*SHARED*/,
             *fd, base);
    if (p == (void *)-1) {
        close(*fd);
        return -1;
    }
    *logaddr = (int32_t)p + (phys - base);
    return 0;
}

/* mem_unmap  /* VA 0x00011498 */ —— munmap 同区间 + close(fd)；失败 -1 */
static int32_t mem_unmap(uint32_t phys, int32_t len, int32_t fd)
{
    if (munmap((void *)(phys & PAGE_MASK),
               ((len + 0xfff + phys) - (phys & PAGE_MASK)) & PAGE_MASK) != 0)
        return -1;
    close(fd);
    return 0;
}

/* ------------------------------------------------------------------ */
/* 加密核心（OpenSSL EVP）                                               */
/* ------------------------------------------------------------------ */

/*
 * aes256cbc_decrypt  /* VA 0x00010fb4 */
 * (src, src_len, password, pw_len, out, out_len)：
 *   EVP_aes_256_cbc；PKCS5_PBKDF2_HMAC(password, pw_len, salt=NULL, iter=2048,
 *   SHA256, key32+iv16) → key/iv；EVP_CipherInit(enc=0 解密) + Update + Final。
 *   返回 0 成功（out_len 含 Final 块）；1 失败（stderr 写 "EVP_Cipher*: failure"）。
 *   原码细节：输出尾写 '\0'（out[*out_len] = 0）。
 */
static int32_t aes256cbc_decrypt(const uint8_t *src, int32_t src_len,
                                 const char *password, int32_t pw_len,
                                 uint8_t *out, int32_t *out_len)
{
    const EVP_CIPHER *cipher = EVP_aes_256_cbc();
    uint32_t key_len = EVP_CIPHER_key_length(cipher);   /* 32 */
    uint32_t iv_len  = EVP_CIPHER_iv_length(cipher);     /* 16 */
    EVP_CIPHER_CTX *ctx;
    uint8_t key[64], iv[16], derived[key_len + iv_len];
    int32_t final_len = 0;

    PKCS5_PBKDF2_HMAC(password, pw_len, NULL, 0, PBKDF2_ITERATIONS,
                     EVP_sha256(), key_len + iv_len, derived);
    memcpy(key, derived, key_len);
    memcpy(iv,  derived + key_len, iv_len);

    ctx = EVP_CIPHER_CTX_new();
    if (EVP_CipherInit(ctx, cipher, key, iv, /*enc=*/0) != 1) {
        fwrite("EVP_CipherInit: failure\n", 1, 0x18, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        out[0] = '\0';
        return 1;
    }
    if (EVP_CipherUpdate(ctx, out, out_len, src, src_len) != 1) {
        fwrite("EVP_CipherUpdate: failure\n", 1, 0x1a, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        out[0] = '\0';
        return 1;
    }
    if (EVP_CipherFinal(ctx, out + *out_len, &final_len) != 1) {
        fwrite("EVP_CipherFinal: failure\n", 1, 0x19, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        out[0] = '\0';
        return 1;
    }
    *out_len += final_len;
    EVP_CIPHER_CTX_free(ctx);
    out[*out_len] = '\0';
    return 0;
}

/*
 * aes256cbc_encrypt  /* VA 0x00011168 */
 * (src, src_len, password_blob, pw_len, out, out_len)：
 *   同上但 enc=1；加密完成后把 password_blob[0..16) 追加在密文尾部
 *   （out_len += 0x10）—— 解密方以此 16 字节作为 PBKDF2 输入。
 *   返回 0 成功；1 失败。入口对 (src,out,password) 判空（原码以 salt 哨兵
 *   三态复用实现，重写为直白判空，语义保真）。
 */
static uint32_t aes256cbc_encrypt(const uint8_t *src, int32_t src_len,
                                  const char *pw_blob, int32_t pw_len,
                                  uint8_t *out, int32_t *out_len)
{
    const EVP_CIPHER *cipher = EVP_aes_256_cbc();
    uint32_t key_len = EVP_CIPHER_key_length(cipher);
    uint32_t iv_len  = EVP_CIPHER_iv_length(cipher);
    EVP_CIPHER_CTX *ctx;
    uint8_t key[64], iv[16], derived[key_len + iv_len];
    int32_t upd_len = 0, final_len = 0;

    (void)EVP_CIPHER_block_size(cipher);

    if (out == NULL) return 1;
    if (src == NULL || src_len == 0) { /* 原码三态哨兵：空输入也走 PBKDF2 路径 */
        if (src == NULL) return 1;
    }

    PKCS5_PBKDF2_HMAC(pw_blob, pw_len, NULL, 0, PBKDF2_ITERATIONS,
                      EVP_sha256(), key_len + iv_len, derived);
    memcpy(key, derived, key_len);
    memcpy(iv,  derived + key_len, iv_len);

    ctx = EVP_CIPHER_CTX_new();
    if (EVP_CipherInit(ctx, cipher, key, iv, /*enc=*/1) != 1) {
        fwrite("EVP_CipherInit: failure\n", 1, 0x18, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        return 1;
    }
    if (EVP_CipherUpdate(ctx, out, &upd_len, src, src_len) != 1) {
        fwrite("EVP_CipherUpdate: failure\n", 1, 0x1a, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        return 1;
    }
    if (EVP_CipherFinal(ctx, out + upd_len, &final_len) != 1) {
        fwrite("EVP_CipherFinal: failure\n", 1, 0x19, stderr);
        *out_len = 0;
        EVP_CIPHER_CTX_free(ctx);
        return 1;
    }
    *out_len = upd_len + final_len;

    /* 密文尾附 password 前 16 字节（4 次 u32 拷贝） */
    memcpy(out + *out_len, pw_blob, 0x10);
    *out_len += 0x10;
    return 0;
}

/*
 * password_blob_build  /* VA 0x00010f54 */
 * (blob, blob_len, seed4)：
 *   srand(time(NULL))；blob[0..blob_len) ← rand() 低字节填充；
 *   再把 seed4 的 4 字节写到 blob[0x10..0x14)。
 *   blob_len = 请求消息 u16@+0x1c + 0x10（FUN_00011524 加密路径实证）。
 */
static void password_blob_build(uint8_t *blob, int32_t blob_len, const uint8_t *seed4)
{
    int32_t i;

    srand((uint32_t)time(NULL));
    for (i = 0; i < blob_len; i++)
        blob[i] = (uint8_t)rand();

    blob[0x10] = seed4[0];
    blob[0x11] = seed4[1];
    blob[0x12] = seed4[2];
    blob[0x13] = seed4[3];
}

/* ------------------------------------------------------------------ */
/* 回执链表                                                              */
/* ------------------------------------------------------------------ */

/*
 * reply_channel_register  /* VA 0x000114e0 */
 * (dst_fd, req_msg, result)：
 *   先用 req_msg 前几个字段组一个回执暂存（reply_stage_init），把指针记到
 *   g_last_stage；再 malloc 0x1f8 节点 {dst_fd, 暂存副本, next=NULL} 尾插链表。
 *   返回 0；malloc 失败 4；暂存失败 3。
 * NOTE(推测)：回执内容 {请求类型, 1, 消息+0x08, result} —— 对应字符串
 *   NET_EVT_TYPE_REPLY 语义；+0x08 字段是请求回显 id。
 */
static int32_t reply_channel_register(uint32_t dst_fd, uint32_t *req_msg, int32_t result)
{
    uint32_t *stage = reply_stage_init(req_msg[0], 1, req_msg[2],
                                       result != 0);
    reply_node_t *node;

    g_last_stage = stage;
    if (stage == NULL) return 3;

    node = malloc(0x1f8);
    if (node == NULL) return 4;
    memset(node, 0, 0x1f8);
    node->dst_fd = dst_fd;
    memcpy(node->data, stage, 0x1e8);
    node->next = NULL;

    if (g_reply_head == NULL) {
        g_reply_head = node;
        return 0;
    }
    reply_node_t *tail = g_reply_head;
    while (tail->next != NULL) tail = tail->next;
    tail->next = node;
    return 0;
}

/* reply_channel_find  /* VA 0x0001189c */ —— 按 dst_fd 找回执节点 */
static reply_node_t *reply_channel_find(int32_t dst_fd)
{
    reply_node_t *n;
    for (n = g_reply_head; n != NULL && n->dst_fd != dst_fd; n = n->next)
        ;
    return n;
}

/*
 * reply_channel_remove  /* VA 0x000118d4 */
 * 入参是节点指针（原码 DAT_000223c8 == param_1 比较即为节点判等）：
 *   头节点 → 头指针下移；否则前驱摘链；随后 free 节点。找不到返回 2。
 */
static int32_t reply_channel_remove(reply_node_t *node)
{
    reply_node_t *prev, *cur;

    if (node == NULL) return 3;
    if (g_reply_head == node) {
        g_reply_head = node->next;
        mem_free(node);
        return 0;
    }
    if (g_reply_head != NULL) {
        for (prev = g_reply_head; (cur = prev->next) != NULL; prev = cur) {
            if (cur == node) {
                prev->next = cur->next;
                mem_free(node);
                return 0;
            }
        }
    }
    return 2;
}

/* ------------------------------------------------------------------ */
/* socket 基础                                                           */
/* ------------------------------------------------------------------ */

static int32_t unix_socket_create(int32_t *fd)     /* VA 0x0001195c */
{
    if (fd == NULL) return 0;
    *fd = socket(AF_UNIX, SOCK_STREAM, 0);
    return *fd >= 0;
}

static int32_t unix_connect(int32_t fd, const char *path)  /* VA 0x000119fc */
{
    struct sockaddr_un un = { .sun_family = AF_UNIX };
    int32_t r;

    strcpy(un.sun_path, path);
    r = connect(fd, (struct sockaddr *)&un, sizeof(un));
    return r >= 0;
}

/* recv_msg  /* VA 0x00011a9c */ —— fd 可读时 recv 恰好 0x1e8 字节 */
static int32_t recv_msg(uint32_t fd, fd_set *set, uint8_t *buf)
{
    if (buf == NULL || set == NULL) return 0;
    if ((int32_t)fd < 0) return 0;
    if (!FD_ISSET(fd, set)) return 0;
    return recv(fd, buf, MSG_SIZE, 0) == MSG_SIZE;
}

/* send_msg  /* VA 0x00011b08 */ —— send 恰好 0x1e8 字节 */
static int32_t send_msg(int32_t fd, const uint8_t *buf)
{
    if (buf == NULL) return 0;
    return send(fd, buf, MSG_SIZE, 0) == MSG_SIZE;
}

static int32_t sock_close(int32_t fd)              /* VA 0x00011b38 */
{
    close(fd);
    return 1;
}

/* ------------------------------------------------------------------ */
/* 请求分发                                                              */
/* ------------------------------------------------------------------ */

/*
 * handle_nwa_request  /* VA 0x00011524 */
 * (src_fd, msg) —— 0x13000 / 0x13001 两类请求的处理主体。
 *   0x13000（解密）:
 *     mem_map(+0x10 源, +0x14 len) / mem_map(+0x30 目的) / mem_map(+0x34 4B 长度字)
 *     → aes256cbc_decrypt(src, len, password=msg+0x18, pw_len=u16@+0x2c,
 *                         dst, &out_len) → 全部 mem_unmap → 回执 result
 *     （0=成功, 2=加密失败）。
 *   0x13001（加密）:
 *     mem_map(+0x10 源, +0x14 len) / mem_map(+0x20 目的, len+0x80) /
 *     mem_map(+0x24 4B 长度字)
 *     → password_blob_build(blob, u16@+0x1c + 0x10, seed=msg+0x18)
 *     → aes256cbc_encrypt(src, len, blob, blob_len, dst, &out_len)
 *     → mem_unmap ×3 → 回执。
 *   其它类型 → 返回 3（不回执）。
 *   加密目的缓冲比源长 0x80：容纳 PKCS#7 填充 + 尾附的 16B password 片段。
 */
static int32_t handle_nwa_request(uint32_t src_fd, uint32_t *msg)
{
    int32_t log_src, fd_src, log_dst, fd_dst, log_len, fd_len;
    int32_t out_len, ret;

    if (msg == NULL || msg[1] != 0)   /* +0x04 状态字段非 0 → 拒收 */
        return 3;

    if (msg[0] == NET_EVT_DECRYPT) {
        uint8_t blob_local[0x1e8]; (void)blob_local;
        mem_map(msg[4],  msg[5], &log_src, &fd_src);
        mem_map(msg[0xc], msg[5], &log_dst, &fd_dst);
        mem_map(msg[0xd], 4,      &log_len, &fd_len);
        ret = aes256cbc_decrypt((uint8_t *)log_src, msg[5],
                                (const char *)&msg[6],     /* +0x18 password */
                                (int16_t)msg[0xb],          /* u16@+0x2c 长度 */
                                (uint8_t *)log_dst, &out_len);
        mem_unmap(msg[4],  msg[5], fd_src);
        mem_unmap(msg[0xc], msg[5], fd_dst);
        mem_unmap(log_len, 4,      fd_len);
        reply_channel_register(src_fd, msg, ret == 0 ? 0 : 2);
        return ret;
    }

    if (msg[0] == NET_EVT_ENCRYPT) {
        uint8_t blob[0x100]; /* 上限：u16@+0x1c + 0x10，实际远小于此 */
        int32_t blob_len = (int16_t)msg[7] + 0x10;   /* u16@+0x1c */

        mem_map(msg[4], msg[5], &log_src, &fd_src);
        mem_map(msg[8], msg[5] + 0x80, &log_dst, &fd_dst);
        mem_map(msg[9], 4, &log_len, &fd_len);
        password_blob_build(blob, blob_len, (const uint8_t *)&msg[6]); /* seed@+0x18 */
        ret = aes256cbc_encrypt((const uint8_t *)log_src, msg[5],
                                (const char *)blob, blob_len,
                                (uint8_t *)log_dst, &out_len);
        mem_unmap(msg[4], msg[5], fd_src);
        mem_unmap(msg[8], msg[5] + 0x80, fd_dst);
        mem_unmap(log_len, 4, fd_len);
        reply_channel_register(src_fd, msg, ret == 0 ? 0 : 2);
        return ret;
    }

    return 3;
}

/* ------------------------------------------------------------------ */
/* 主循环                                                                */
/* ------------------------------------------------------------------ */

/*
 * main  /* VA 0x00010c5c */
 *   1. unix_socket_create → 连 NWA_SOCK_PATH（失败 exit(1)）；
 *   2. 死循环每 3ms 重试 connect 直到成功（usleep(3000)）；
 *   3. PVC_NetEvt_sendFilter(fd, 6) —— 向 nwa 注册自己的事件过滤器（NOTE(推测)：
 *      过滤器号 6 = OpenSSL 加解密事件通道，psm/lvdp 各自号段见对应模块）；
 *   4. select(读=fd, 写=fd) 主循环：
 *      - 可读 → recv_msg → handle_nwa_request；
 *      - 可写且存在以 fd 为键的回执节点 → send_msg(fd, node+8)（即节点里的 0x1e8
 *        回执）→ reply_channel_remove。
 *   Ghidra 对 select fd_set 的清零/置位展开成裸循环，此处折叠为 FD_ZERO/FD_SET。
 */
void linuxutil_main(void)
{
    int32_t  fd = -1;
    uint8_t  req[MSG_SIZE];
    fd_set   rfds, wfds;
    reply_node_t *node;

    reply_list_init();

    if (!unix_socket_create(&fd))
        exit(1);
    g_listen_fd = fd;

    while (!unix_connect(fd, NWA_SOCK_PATH))
        usleep(3000);

    PVC_NetEvt_sendFilter(fd, 6);

    for (;;) {
        FD_ZERO(&rfds);
        FD_ZERO(&wfds);
        FD_SET(fd, &rfds);
        if ((node = reply_channel_find(fd)) != NULL)
            FD_SET(fd, &wfds);

        select(fd + 1, &rfds, &wfds, NULL, NULL);

        if (recv_msg(fd, &rfds, req))
            handle_nwa_request(fd, (uint32_t *)req);

        node = reply_channel_find(fd);
        if (node != NULL && FD_ISSET(fd, &wfds)) {
            if (send_msg(fd, node->data)) {
                reply_channel_remove(node);   /* 原码按节点指针摘链并 free */
            }
        }
    }
    /* 原码尾部的空 do{}while(1) 为不可达哨兵，略 */
}

/*
 * entry  /* VA 0x00010e1c */ —— __libc_start_main(main, ...) */
void entry(int argc, char **argv, char **envp)
{
    __libc_start_main(linuxutil_main, argc, envp,
                      fini_walker, (void *)0x106e0, 0);
    abort();
}

/* fini_walker  /* VA 0x00011b48 */ —— 遍历 .fini_array（@0x21ffc，1 项） */
void fini_walker(void)
{
    void (**fp)(void) = (void (**)(void))0x21ffc;
    int i;

    _init();
    for (i = 0; i < 1; i++) {
        fp++;
        (*fp)();
    }
}

/* 空桩（保留完整性） */
void gmon_stub(void)      /* VA 0x00010e58 */ { __gmon_start__(); }
void empty_fini_0(void)  /* VA 0x00010e7c */ { }
