/*
 * ============================================================================
 *  cam_fcgi.c — Panasonic LUMIX DC-S5 cam.fcgi 前端全链重建
 * ============================================================================
 *  对象: rootfs1/etc/www/cam.fcgi (V29, 10616B stripped ELF, FCGI, /cam.cgi)
 *  来源: output/decompiled/cam_fcgi/ (Ghidra 12.2, 85 函数)
 *  权威笔记: notes/RE_PSM_CGI.md —— "cam_fcgi 层（薄转发器，边界审计 PASS）"
 *
 *  职责一句话: 把 lighttpd 送来的 FCGI 环境变量(QUERY_STRING/REMOTE_ADDR/
 *  CONTENT_LENGTH/CONTENT_TYPE) 组装成 488B(0x1E8) 消息，经 AF_UNIX
 *  /tmp/unix_sockstream_psm_cgi 与 psm 一来一回，再把 psm 应答
 *  (内联/SysV shm/X-LIGHTTPD-send-file) 原样吐给 HTTP 客户端。
 *
 *  自身不做任何 HTTP 协议解析（lighttpd 负责），也不做业务——全部真实
 *  处理在 psm 侧（见 psm_protocol.c / psm_handlers.c）。
 *  审计结论(notes 权威): 本层无溢出；REMOTE_ADDR<0x10、QUERY<0xC0、
 *  boundary≤0x47/0x48、POST 分片上限由 psm 给出的缓冲尺寸决定。
 *
 *  命名约定: 函数名 = cam_fcgi_<动作>；原始名以 "[VA 0x…]" 注释保留。
 * ============================================================================
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdlib.h>
#include <errno.h>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/socket.h>
#include <sys/shm.h>
#include <unistd.h>

/* ============================================================================
 * 常量与 488B 消息布局（与 psm_protocol.c §1 严格一致）
 * ============================================================================
 */

#define CAM_MSG_SIZE        0x1E8u            /* 488B 固定双向帧长 */
#define CAM_EVT_GET         0x6000u           /* GET 查询 */
#define CAM_EVT_GETSHMID    0x601Eu           /* POST: 向 psm 索取分片 shm */
#define CAM_QUERY_MAX       0xC0              /* QUERY_STRING 源串上限 192B
                                                (%XX 只会变短 → 解码后必然仍 ≤192) */
#define CAM_ADDR_MAX        0x10              /* REMOTE_ADDR strlen 上限(≤15+NUL) */
#define CAM_TIMEOUT_DEFAULT 5                 /* 秒，SO_SNDTIMEO/SO_RCVTIMEO */
#define CAM_TIMEOUT_GETSTATE 2                /* mode=getstate 特例(轮询友好) */
#define CAM_POST_PUMP_RETRY 5                 /* 分片泵失败重试上限(100ms 间隔) */

#define CAM_RESP_INLINE 0u                    /* +0x10 应答类型 */
#define CAM_RESP_SHM    1u
#define CAM_RESP_FILE   3u

/* 消息帧字段偏移（请求方向由本层写，应答方向由本层读）*/
#define CAM_OFF_EVT     0x00    /* u32: 0x6000/0x601e；应答回显 */
#define CAM_OFF_TYPE    0x04    /* u32: 写 0；应答=1 */
#define CAM_OFF_REQID   0x08    /* u32: 写 0 */
#define CAM_OFF_RESULT  0x0C    /* 应答 result（0x601e 应答时读）*/
#define CAM_OFF_RSPTYPE 0x10    /* 请求: REMOTE_ADDR 起点 / 应答: 类型 */
#define CAM_OFF_ARG     0x14    /* 应答: len 或 filename(type 3) */
#define CAM_OFF_PAYLOAD 0x18    /* 应答: 内联数据 或 shm id */
#define CAM_OFF_BOUND   0x64    /* POST: "--"+boundary(≤71B+NUL) */
#define CAM_OFF_CLENPTR 0xB0    /* POST: 指向 CONTENT_LENGTH 的栈变量 */
#define CAM_OFF_QUERY   0xB8    /* URL 解码后 QUERY_STRING(≤304B 区) */

/* POST 分片泵的串行化锁文件（.rodata 0x223F4 表：两路备份）*/
static const char *const cam_fcgi_lock_files[] = {   /* VA 0x223F4 */
    "/tmp/camcgi1.lock", "/tmp/camcgi2.lock", NULL
};

static const char PSM_SOCKET_PATH[] = "/tmp/unix_sockstream_psm_cgi";
/* 原码把路径拆成两段栈写入: "/tmp/unix_sockst" + "ream_psm_cgi"
   （Ghidra 显示为逐字符赋值 + strncpy(local_44e,"ream_psm_cgi",0xd)）*/

/* ============================================================================
 * 小工具（独立函数形态存在但被主循环内联使用，Ghidra 有独立体）
 * ============================================================================
 */

/* VA 0x1197C (原 FUN_0001197c) —— FCGI 层错误 XML 直写。
 * err: 1=err_param 2=err_busy 其它=err_critical（含 0）。*/
static void cam_fcgi_send_error_xml(int err)
{
    FCGI_printf("%s", "Content-Type: text/xml\r\n\r\n");
    FCGI_printf("%s", "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n");
    if (err == 1) {
        FCGI_printf("%s", "<camrply><result>err_param</result></camrply>");
        return;
    }
    if (err == 2)
        FCGI_printf("%s", "<camrply><result>err_busy</result></camrply>");
    else
        FCGI_printf("%s", "<camrply><result>err_critical</result></camrply>");
}

/* VA 0x11354 (原 FUN_00011354) —— socket + 可选收/发超时 */
static int cam_fcgi_socket_open(int rcv_timeout_s, int snd_timeout_s)
{
    int fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (rcv_timeout_s > 0) {
        struct timeval tv = { rcv_timeout_s, 0 };
        if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0) {
            close(fd); return -1;
        }
    }
    if (snd_timeout_s > 0) {
        struct timeval tv = { snd_timeout_s, 0 };
        if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) != 0) {
            close(fd); return -1;
        }
    }
    return fd;
}

/* VA 0x1148C (原 FUN_0001148c) —— shm 读取完毕后的清理（detach+IPC_RMID）*/
static void cam_fcgi_shm_destroy(int shm_id, const void *addr)
{
    shmdt(addr);
    shmctl(shm_id, IPC_RMID, NULL);
}

/* VA 0x11518 (原 FUN_00011518) —— 按应答类型把 psm 应答写回 FCGI stdout。
 * msg488: psm 的 488B 应答帧（复用请求内存）。返回 0=已写 / -1=失败。
 *   type 0 内联: fwrite(msg+0x18, 1, msg+0x14)
 *   type 1 shm : shmat(msg+0x18) → fwrite(len=msg+0x14) → 销毁
 *   type 3 文件: FCGI_printf("Content-Type: xml\r\n"
 *                             "X-LIGHTTPD-send-file: %s\r\n\r\n", msg+0x14)
 * （lighttpd 的 X-LIGHTTPD-send-file 特性：由 web server 直接把文件送出，
 *  文件名由 psm 提供在 +0x14 —— 下载链路，客户端不感知）*/
static int cam_fcgi_write_response(const uint8_t *msg488)
{
    uint32_t resp_type = *(const uint32_t *)(msg488 + CAM_OFF_RSPTYPE);
    uint32_t arg       = *(const uint32_t *)(msg488 + CAM_OFF_ARG);

    if (resp_type == CAM_RESP_SHM) {
        int   shm_id = *(const int32_t *)(msg488 + CAM_OFF_PAYLOAD);
        void *addr   = shmat(shm_id, NULL, 0);
        if (addr == (void *)-1) {
            cam_fcgi_shm_destroy(shm_id, addr);      /* IPC_RMID 防泄漏 */
            return -1;
        }
        if (addr == NULL) return -1;
        FCGI_fwrite(addr, 1, arg, FCGI_stdout);
        FCGI_fflush(FCGI_stdout);
        cam_fcgi_shm_destroy(shm_id, addr);
        return 0;
    }
    if (resp_type == CAM_RESP_INLINE) {
        FCGI_fwrite(msg488 + CAM_OFF_PAYLOAD, 1, arg, FCGI_stdout);
        FCGI_fflush(FCGI_stdout);
        return 0;
    }
    if (resp_type == CAM_RESP_FILE) {
        FCGI_printf("Content-Type: xml\r\nX-LIGHTTPD-send-file: %s\r\n\r\n",
                    msg488 + CAM_OFF_ARG);
        return 0;
    }
    return -1;                                      /* 未知应答类型 */
}

/* VA 0x115FC (原 FUN_000115fc) —— 通用"一发一收一回写"封装。
 * 与主循环内联版本语义一致（主循环没有调用它——历史遗留的同源工具函数，
 * 佐证原工程有独立的 psm 客户端模块），保留以便理解协议时序:
 *   flags bit0: 收完不解析直接成功；bit1: 发送后 sleep(rcv) 再收(不发)。*/
static int cam_fcgi_psm_roundtrip(uint8_t *msg488, int rcv_timeout_s,
                                  int snd_timeout_s, uint32_t flags)
{
    int fd = cam_fcgi_socket_open(rcv_timeout_s, snd_timeout_s);
    if (fd < 0) return -1;
    do {
        struct sockaddr_un addr = { AF_UNIX, PSM_SOCKET_PATH };
        if (connect(fd, (const void *)&addr, sizeof addr) != 0) break;
        if (send(fd, msg488, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE) break;
        if (flags & 2) { sleep(rcv_timeout_s); close(fd); return 0; }
        if (recv(fd, msg488, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE) break;
        if (flags & 1) { close(fd); return 0; }
        close(fd);
        return cam_fcgi_write_response(msg488);
    } while (0);
    close(fd);
    return -1;
}

/* VA 0x11900 (原 FUN_00011900) —— 锁文件打开+flock(EX) 串行化
 * （POST 分片泵使用；两路备份路径逐个尝试）*/
static int cam_fcgi_lock_acquire(const char *const *paths)
{
    for (; *paths; paths++) {
        int fd = open(*paths, O_CREAT | O_WRONLY, 0666);
        if (fd == -1) continue;
        if (flock(fd, LOCK_EX) == 0) return fd;
        close(fd);
    }
    return -1;
}

/* VA 0x11960 (原 FUN_00011960) */
static void cam_fcgi_lock_release(int fd)
{
    flock(fd, LOCK_UN);
    close(fd);
}

/* ============================================================================
 * 请求消息组装
 * ============================================================================
 */

/* VA 0x11C74 (原 FUN_00011c74) —— GET/POST 共用初始化
 * ① REMOTE_ADDR: strlen<0x10 才拷入 msg+0x10（含 NUL，≤16B 区）
 * ② QUERY_STRING: strlen<0xC0 才做 URL 解码 → msg+0xB8
 * ③ evt=0x6000 / type=0
 * 边界(notes 权威): %XX 解码只会使串变短；'+' → ' '；非法转义按字面 '%'。
 * 返回 0=成功 / -1=环境变量缺失或超长（主循环直接回 err_critical）。*/
static int cam_fcgi_request_init(uint8_t msg[CAM_MSG_SIZE])
{
    const char *addr  = getenv("REMOTE_ADDR");
    const char *query = getenv("QUERY_STRING");
    size_t len, i, w;

    if (msg == NULL || addr == NULL) return -1;

    *(uint32_t *)(msg + CAM_OFF_TYPE) = 0;
    *(uint32_t *)(msg + CAM_OFF_EVT)  = CAM_EVT_GET;

    len = strlen(addr);
    if (len >= CAM_ADDR_MAX) return -1;      /* ≥16B 的地址直接拒绝 */
    memcpy(msg + CAM_OFF_RSPTYPE, addr, len + 1);

    if (query == NULL) return -1;
    len = strlen(query);
    if (len >= CAM_QUERY_MAX) return -1;     /* ≥192B 查询串直接拒绝 */

    /* URL 解码: '+'→' '; "%XY" 两字符十六进制(strtol, 需整体消耗且 <0x100)
       → 单字节；其余字面。解码后仍以 NUL 收尾。*/
    w = 0;
    for (i = 0; query[i] != '\0'; ) {
        if (query[i] == '+') {
            msg[CAM_OFF_QUERY + w++] = ' ';
            i++;
            continue;
        }
        if (query[i] == '%') {
            char hex[3] = { query[i + 1], query[i + 2], 0 };
            char *end;
            long v = strtol(hex, &end, 16);
            if (*end == '\0' && v < 0x100) {
                msg[CAM_OFF_QUERY + w++] = (char)v;
                i += 3;
                continue;
            }
            /* 非法转义: 按字面 '%' 输出 */
        }
        msg[CAM_OFF_QUERY + w++] = query[i++];
    }
    msg[CAM_OFF_QUERY + w] = '\0';
    return 0;
}

/* VA 0x11DB8 (原 FUN_00011db8) —— CONTENT_TYPE 中解析 multipart boundary
 * 输出形如 "--<boundary>" 到 out(76B)：
 *   带引号: strlen<0x48, 复制除右引号外的全部（≤71B+NUL）
 *   不带引号: strlen<0x47, 原样含 NUL
 * 返回 0/-1（notes 权威: 76B 栈缓冲安全）。*/
static int cam_fcgi_parse_boundary(const char *content_type, char out[76])
{
    const char *p;
    size_t len;

    if (!content_type || !out) return -1;
    p = strstr(content_type, "boundary=");
    if (!p) return -1;

    out[0] = '-'; out[1] = '-';               /* multipart 分隔符前导 "--" */
    if (p[9] == '"') {                        /* 带引号形式 */
        p += 10;
        len = strlen(p);
        if (len >= 0x48) return -1;
        strncpy(out + 2, p, len - 1);         /* 不复制结尾引号 */
        out[2 + len - 1] = '\0';
        return 0;
    }
    len = strlen(p + 9);
    if (len >= 0x47) return -1;
    memcpy(out + 2, p + 9, len + 1);          /* 原样含 NUL */
    return 0;
}

/* VA 0x11E78 (原 FUN_00011e78) —— POST 初始化
 * ① CONTENT_LENGTH → strtol → *content_len（供分片泵）
 * ② msg+0xB0 = &content_len（psm 侧通过它知道长度变量的位置——
 *    帧内存的是指针! 仅本进程栈有效）
 * ③ CONTENT_TYPE 的 boundary → msg+0x64
 * 返回 0/-1。*/
static int cam_fcgi_post_init(uint8_t msg[CAM_MSG_SIZE], long *content_len)
{
    const char *clen  = getenv("CONTENT_LENGTH");
    const char *ctype = getenv("CONTENT_TYPE");
    char boundary[76];

    if (!msg || !content_len || !ctype || !clen) return -1;

    memset(boundary, 0, 0x49);
    *content_len = strtol(clen, NULL, 10);
    *(long **)(msg + CAM_OFF_CLENPTR) = content_len;
    if (cam_fcgi_parse_boundary(ctype, boundary) != 0) return -1;
    strcpy((char *)(msg + CAM_OFF_BOUND), boundary);
    return 0;
}

/* ============================================================================
 * POST 分片泵
 * ============================================================================
 */

/* VA 0x119F4 (原 FUN_000119f4) —— 单轮分片:
 * ① 锁 /tmp/camcgi{1,2}.lock（flock EX —— 多请求串行化）
 * ② 组 0x601e 帧: 仅 evt=0x601e + query(从 GET 帧 +0xB8 拷 0x123=291B)，
 *    无 IP/boundary
 * ③ 连 psm → send/recv 各 488B
 * ④ psm 应答 {+0x14=尺寸, +0x18=shm id}: shmat →
 *    n = FCGI_fread(shm, 1, min(剩余, 尺寸))   ← 上限由 psm 侧决定!
 * ⑤ *uploaded += n; shmdt; 解锁
 * 返回 n(本轮读取字节数) / -1(失败)。FCGI_ferror → -1。*/
static int cam_fcgi_post_pump_chunk(const uint8_t get_msg[CAM_MSG_SIZE],
                                    long content_len, long *uploaded)
{
    uint8_t msg[CAM_MSG_SIZE];
    uint8_t shm_msg[CAM_MSG_SIZE];
    int lock_fd, fd;
    long remain, chunk;
    void *addr;

    memset(shm_msg, 0, CAM_MSG_SIZE);
    lock_fd = cam_fcgi_lock_acquire(cam_fcgi_lock_files);
    if (lock_fd == -1) return -1;

    /* 0x601e 帧: evt + 查询串区，其余 0 */
    *(uint32_t *)(shm_msg + CAM_OFF_EVT) = CAM_EVT_GETSHMID;
    memcpy(shm_msg + CAM_OFF_QUERY, get_msg + CAM_OFF_QUERY, 0x123);

    fd = cam_fcgi_socket_open(CAM_TIMEOUT_DEFAULT, CAM_TIMEOUT_DEFAULT);
    if (fd < 0) { cam_fcgi_lock_release(lock_fd); return -1; }

    struct sockaddr_un sa = { AF_UNIX, PSM_SOCKET_PATH };
    if (connect(fd, (const void *)&sa, sizeof sa) != 0 ||
        send(fd, shm_msg, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE) {
        close(fd); cam_fcgi_lock_release(lock_fd); return -1;
    }
    if (recv(fd, shm_msg, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE) {
        close(fd); cam_fcgi_lock_release(lock_fd); return -1;
    }
    close(fd);
    cam_fcgi_lock_release(lock_fd);

    /* psm 应答: +0x14 = 本次可用缓冲尺寸, +0x18 = shm id */
    {
        uint32_t shm_size = *(uint32_t *)(shm_msg + CAM_OFF_ARG);
        int      shm_id   = *(int32_t  *)(shm_msg + CAM_OFF_PAYLOAD);
        addr = shmat(shm_id, NULL, 0);
        if (addr == (void *)-1) { shmctl(shm_id, IPC_RMID, NULL); return -1; }
        if (addr == NULL) return -1;

        remain = content_len - *uploaded;
        chunk  = (remain < (long)shm_size) ? remain : (long)shm_size;

        long n = FCGI_fread(addr, 1, chunk, FCGI_stdin);
        if (FCGI_ferror(FCGI_stdin)) { shmdt(addr); return -1; }
        *uploaded += n;
        shmdt(addr);
        return (int)n;
    }
}

/* ============================================================================
 * 主循环 —— VA 0x10ABC (原 FUN_00010abc)，entry VA 0x110E4
 * ============================================================================
 * GET  时序:  组帧(0x6000) ──> psm ──> 应答(type 0/1/3) ──> 回写
 * POST 时序:  组帧(0x6000+boundary+clen 指针)
 *             循环 { 0x601e 索取 shm → FCGI_stdin 读 body 填 shm }
 *             未读完时: 把 0x6000 帧再发给 psm 一次（应答丢弃，仅驱动
 *                       psm 消费已上传分片），继续泵
 *             读完时:   0x6000 帧发 psm → 最终应答(type 0/1/3) 回写
 * ============================================================================
 */
int main(void)
{
    uint8_t msg[CAM_MSG_SIZE];      /* 请求帧（GET 组装 / POST 复用）*/
    uint8_t xfer[CAM_MSG_SIZE];     /* POST 末段往返帧（0x6000 副本）*/
    long    content_len, uploaded;
    int     rcv_timeout;
    const char *method;

    for (;;) {
        if (FCGI_Accept() < 0)
            return 0;

        memset(msg, 0, CAM_MSG_SIZE);
        method = getenv("REQUEST_METHOD");
        if (method == NULL || cam_fcgi_request_init(msg) != 0) {
            cam_fcgi_send_error_xml(0);              /* err_critical */
            continue;                                 /* → 下一个请求 */
        }

        /* ------------------------------ GET ------------------------------ */
        if (strcmp(method, "GET") == 0) {
            /* mode=getstate 走 2s 短超时（高频轮询友好），其余 5s */
            rcv_timeout = (strncmp((char *)(msg + CAM_OFF_QUERY),
                                   "mode=getstate", 13) == 0)
                          ? CAM_TIMEOUT_GETSTATE : CAM_TIMEOUT_DEFAULT;

            int fd = cam_fcgi_socket_open(rcv_timeout, rcv_timeout);
            if (fd < 0) {
                cam_fcgi_send_error_xml(rcv_timeout == 2 ? 2 : 0);
                continue;
            }
            struct sockaddr_un sa = { AF_UNIX, PSM_SOCKET_PATH };
            if (connect(fd, (const void *)&sa, sizeof sa) != 0 ||
                send(fd, msg, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE ||
                recv(fd, msg, CAM_MSG_SIZE, 0) != CAM_MSG_SIZE) {
                close(fd);
                cam_fcgi_send_error_xml(rcv_timeout == 2 ? 2 : 0);
                continue;
            }
            close(fd);
            if (cam_fcgi_write_response(msg) != 0)
                cam_fcgi_send_error_xml(rcv_timeout == 2 ? 2 : 0);
            continue;                                 /* → 下一个请求 */
        }

        /* ------------------------------ POST ----------------------------- */
        if (strcmp(method, "POST") != 0)
            continue;                                /* 其余方法忽略 */

        content_len = 0;
        uploaded   = 0;
        if (cam_fcgi_post_init(msg, &content_len) != 0) {
            cam_fcgi_send_error_xml(0);
            continue;
        }

        /* 分片泵: 失败重试 ≤5 次(100ms 间隔)；期间若 body 已读完则放弃 */
        int retry = 0, n;
        for (;;) {
            n = cam_fcgi_post_pump_chunk(msg, content_len, &uploaded);
            if (n >= 0) break;
            if (retry > CAM_POST_PUMP_RETRY) {
                cam_fcgi_send_error_xml(0);
                return 0;                 /* 泵持续失败: 写 err 后进程退出，
                                             由 lighttpd 拉起新实例 */
            }
            retry++;
            usleep(100000);
            if (content_len <= uploaded)
                break;
        }

        /* body 已全部送入 psm 侧 shm —— 发 0x6000 帧收最终应答 */
        memcpy(xfer, msg, CAM_MSG_SIZE);
        for (;;) {
            if (uploaded >= content_len) {
                /* 完整上传: 最终应答写回客户端 */
                int fd = cam_fcgi_socket_open(CAM_TIMEOUT_DEFAULT,
                                              CAM_TIMEOUT_DEFAULT);
                struct sockaddr_un sa = { AF_UNIX, PSM_SOCKET_PATH };
                if (fd >= 0 && connect(fd, (const void *)&sa, sizeof sa) == 0 &&
                    send(fd, xfer, CAM_MSG_SIZE, 0) == CAM_MSG_SIZE &&
                    recv(fd, xfer, CAM_MSG_SIZE, 0) == CAM_MSG_SIZE) {
                    close(fd);
                    cam_fcgi_write_response(xfer);    /* type 0/1/3 */
                } else {
                    if (fd >= 0) close(fd);
                    cam_fcgi_send_error_xml(0);
                }
                break;
            }
            /* 部分上传: 0x6000 帧再发一次驱动 psm 消费分片，应答丢弃 */
            int fd = cam_fcgi_socket_open(CAM_TIMEOUT_DEFAULT,
                                          CAM_TIMEOUT_DEFAULT);
            struct sockaddr_un sa = { AF_UNIX, PSM_SOCKET_PATH };
            if (fd >= 0 && connect(fd, (const void *)&sa, sizeof sa) == 0 &&
                send(fd, xfer, CAM_MSG_SIZE, 0) == CAM_MSG_SIZE &&
                recv(fd, xfer, CAM_MSG_SIZE, 0) == CAM_MSG_SIZE) {
                close(fd);
                if (content_len <= uploaded)
                    break;                             /* 已读完 → 收尾 */
            } else {
                if (fd >= 0) close(fd);
                cam_fcgi_send_error_xml(0);
                break;
            }
            /* 未读完 → 回到分片泵继续 */
            n = cam_fcgi_post_pump_chunk(msg, content_len, &uploaded);
            if (n < 0) {
                if (++retry > CAM_POST_PUMP_RETRY) {
                    cam_fcgi_send_error_xml(0);
                    return 0;
                }
                usleep(100000);
                if (content_len <= uploaded) break;
                n = cam_fcgi_post_pump_chunk(msg, content_len, &uploaded);
            }
        }
        /* → 下一个 FCGI 请求 */
    }
}

/* ============================================================================
 * 协议面备忘（重建时交叉验证过的行为细节）:
 *  1. send/recv 必须各恰好 488B——短包一律按失败处理（两端都有断言）。
 *  2. GET 的 mode=getstate 特例只认查询串前缀 "mode=getstate"（strncmp 13B）。
 *  3. POST 时 psm 每轮 0x601e 应答给出 (shm id, 尺寸)，cam.fcgi 只负责
 *     把 FCGI stdin 填进 shm——上限完全由 psm 侧控制（审计 PASS 的关键）。
 *  4. POST 的 0x6000 末段会重复利用同一查询串；mode=delcmd(0x1A) 在 psm
 *     侧用专用 61444B 大 shm（key 0xD），其余 POST 用 senddata 链预建 shm。
 *  5. 分片泵全程持有 /tmp/camcgi{1,2}.lock 串行锁。
 * ============================================================================
 */
