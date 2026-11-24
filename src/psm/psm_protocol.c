/*
 * ============================================================================
 *  psm_protocol.c — Panasonic LUMIX DC-S5 psm CGI 协议面重建
 * ============================================================================
 *  对象: rootfs2/usr/pvc/bin/psm (V29, 475844B stripped ELF)
 *  来源: output/decompiled/psm/ (Ghidra 12.2 全量反编译)
 *  权威笔记: notes/RE_PSM_CGI.md (全链拓扑/边界审计结论，本文档与其一致)
 *
 *  全链: smartphone/browser → lighttpd → cam.fcgi(/cam.cgi) → AF_UNIX
 *        /tmp/unix_sockstream_psm_cgi → psm(本文件) → 内部 socket → 主控固件
 *
 *  本文件内容:
 *    §1 488B(0x1E8) 消息/应答 typedef struct 重建（psm_message.h 风格）
 *    §2 三张权威名称表 + 事件包(evtpack)结构
 *    §3 psm 主循环(epoll) + socket 服务端记录表
 *    §4 PsmEvt_Request 主分发器 + 0x6000 GET / 0x601e POST 两个 CGI 入口全文重建
 *    §5 mode 两级分发(28 项) 全文重建（mode=1 的 type 预处理层按原控制流整理）
 *    §6 CGI 参数解析原语 (mode/type/value/value2/NetType)
 *    §7 应答回写通路 (内联/shm/X-Sendfile + XML 错误体)
 *
 *  命名约定: 函数名 = psm_<域>_<动作>；原始 Ghidra 名以 "[VA 0x…]" 注释保留。
 *  无日志串支撑的语义一律标注 NOTE(推测)。
 * ============================================================================
 */

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

/* ============================================================================
 * §1 488B 消息帧（请求/应答共用一块内存，按阶段解释字段）
 * ============================================================================
 *  请求方向 cam.fcgi → psm（由 cam_fcgi.c 组装，本文件消费）:
 *    send() 必须恰好发出 0x1E8 字节，recv() 必须收满 0x1E8（见
 *    psm_com_unix_socket_recv() 的 sizeof 断言）。
 *  应答方向 psm → cam.fcgi（psm_create_reply_msg_to_cgi() 组装）。
 */

#define PSM_CGI_MSG_SIZE      0x1E8u   /* 488B 固定双向帧长 */
#define PSM_CGI_REQ_TIMEOUT_S 5        /* cam.fcgi 默认 socket 超时(秒) */
#define PSM_CGI_GETSTATE_TIMEOUT_S 2   /* mode=getstate 特例超时(秒)，见 cam_fcgi.c */

/* +0x00 命令码（cam.fcgi → psm） */
#define PSM_CGI_EVT_GET       0x6000u  /* GET 请求（QUERY_STRING 查询）*/
#define PSM_CGI_EVT_GETSHMID  0x601Eu  /* POST 请求：向 psm 索取/复用 SysV shm */

/* +0x10 应答 resp_type（psm → cam.fcgi），请求阶段该偏移是 REMOTE_ADDR */
#define PSM_CGI_RESP_INLINE   0u       /* 内联数据：+0x14=len, +0x18=data(≤448B) */
#define PSM_CGI_RESP_SHM      1u       /* SysV shm：  +0x14=len, +0x18=shm id */
#define PSM_CGI_RESP_SENDFILE 3u       /* X-LIGHTTPD-send-file: +0x14=文件路径串 */

/* 内联阈值：应答体 < 0x1C1(449) 走内联，否则建 shm（内联区容量 0x1D0=464B）*/
#define PSM_CGI_INLINE_MAX    0x1C1u

/* CGI 层错误码（PsmCom_CgiSendError 的输入，→ XML 结果映射见 §7）*/
#define PSM_CGI_ERR_NONE      0u
#define PSM_CGI_ERR_INTERNAL  1u   /* → err_critical（含"password-less mode"拒绝）*/
#define PSM_CGI_ERR_PARAM     2u   /* → err_param */
#define PSM_CGI_ERR_EVPACK   3u   /* → err_critical */
#define PSM_CGI_ERR_CREATE   4u   /* → err_critical */
#define PSM_CGI_ERR_BUSY     5u   /* → err_busy */
#define PSM_CGI_ERR_KICK     6u   /* → err_already_connected（挤掉旧手机）*/

/* ---------------- 请求帧（GET 组装 / POST 复用同一布局） ---------------- */
typedef struct {
    uint32_t evt;                /* +0x00: 0x6000(GET) / 0x601e(POST) */
    uint32_t type;              /* +0x04: 恒 0（cam.fcgi 置 0；应答阶段=1）*/
    uint32_t req_id;            /* +0x08: 恒 0（cam.fcgi 不设置）*/
    uint32_t rsvd_0c;           /* +0x0C: 未用（应答阶段=result）*/
    char     remote_addr[16];   /* +0x10: REMOTE_ADDR，strlen<0x10 保证 NUL 收尾 */
    uint8_t  pad_20[0x44];      /* +0x20: 未用 */
    char     boundary[72];      /* +0x64: POST multipart boundary，"--"+值 ≤71B+NUL */
    uint8_t  pad_ac[4];         /* +0xAC: 未用 */
    const long *content_len;    /* +0xB0: POST: 指向 CONTENT_LENGTH 的栈变量 */
    char     query[304];        /* +0xB8: URL 解码后 QUERY_STRING(≤192B 源)；
                                   psm 侧在 +0x1DA(query[290]) 强制补 NUL */
} psm_cgi_request_t;            /* sizeof == 0x1E8，静态断言于协议两侧 */

/* ---------------- 应答帧（psm 组装，覆盖同一块 488B 内存） ---------------- */
typedef struct {
    uint32_t evt;               /* +0x00: 回显 0x6000 */
    uint32_t type;              /* +0x04: 1 = 应答标记 */
    uint32_t req_id;            /* +0x08: 回显请求 req_id */
    uint32_t result;            /* +0x0C: 0=成功；0x601e 应答 1=拒绝（无可用 shm）*/
    uint32_t resp_type;         /* +0x10: PSM_CGI_RESP_INLINE/SHM/SENDFILE */
    union {                      /* +0x14 */
        uint32_t len;           /*   resp 0/1: 数据长度 */
        char     filename[72];  /*   resp 3: X-LIGHTTPD-send-file 路径串（原样透传）*/
    } resp_arg;
    union {                      /* +0x18 */
        uint8_t  data[0x1D0];   /*   resp 0: 内联数据体（含 "Content-Type:..." 头）*/
        int32_t  shm_id;        /*   resp 1: SysV shm id（cam.fcgi 读出后 IPC_RMID）*/
    } payload;
} psm_cgi_response_t;

/* ============================================================================
 * §2 权威名称表（.data 固定地址，客户端写查询串时必须使用这些拼写）
 * ============================================================================
 */

/* mode 表: 0x6CD6C 起 28 项，8B/项 {value, name} —— 无 mode 8！
 * GET 查询示例: mode=getstate / mode=1 / mode=setsetting …（大小写敏感）*/
typedef struct {
    uint32_t value;
    const char *name;
} psm_name_code_t;

extern const psm_name_code_t psm_mode_table[28];          /* VA 0x6CD6C */
extern const psm_name_code_t psm_cgi_type_table[236];     /* VA 0x6D4F4 */
extern const psm_name_code_t psm_value_table[194];        /* VA 0x6CEA4 */
extern const psm_name_code_t psm_value2_table[311];       /* VA 0x6C370 */

/* 语义哨兵（查表失败返回值）*/
#define PSM_CGI_TYPE_INVALID 0x11Du   /* type 未知 */
#define PSM_CGI_VALUE_INVALID 0x1ADu /* value 未命中 value 表 */
#define PSM_CGI_VALUE2_ABSENT 0x137u  /* value2 参数缺失 */
#define PSM_CGI_VALUE2_INVALID 0x138u /* value2 未命中 value2 表 */

/* NetType 描述表: 0x62160 起 238 项(0..0xED)，12B/项。
 * NetType = 内部设置命名空间（与 CGI type 码不同！）：psm 用
 * "type=<NetType 名>" 直接在这里按名匹配取码；value 字符串也按本表取序号。
 * 注意: analysis/psm_type_table.json 的 idx 与本表反向 —— idx = 237 - NetType。
 * 例: NetType 0   name="videoquality"  (内部枚举名 RECMODE, 77 项值)
 *     NetType 3   name="whitebalance"   (31 项值)
 *     NetType 150 name="iso"            (43 项值)
 *     NetType 232 name="photostyle2"    (36 项值)
 *     NetType 237 name=NULL（表尾空槽）*/
typedef struct {
    const char  *name;     /* +0x00: CGI 侧可见名（与 0x66b70 的内部枚举名表并行，
                              个别条目词汇不同，如 NetType0: "videoquality"/RECMODE）*/
    const char **vals;     /* +0x04: char* 值字符串数组 */
    uint32_t     nvals;    /* +0x08: 值个数（末位多为 NULL 占位）*/
} psm_nettype_desc_t;      /* stride 0x0C */

extern const psm_nettype_desc_t psm_nettype_table[238];   /* VA 0x62160 */

/* 事件包(0x3E0=992B): CGI 处理器把"请求上下文 + 内部命令"打包，
 * 经内部 socket(索引 0) 发往主控侧，应答回配后由回调把 488B 应答写回 CGI sock。
 * 内存布局见 psm_evtpack_create()。*/
typedef int (*psm_evtpack_cb_t)(const uint32_t *reply /*488B*/,
                                uint32_t *pack_msg /*pack+0x1E8*/,
                                void *pack,
                                int cgi_sock);

typedef struct {
    uint8_t   req[0x1E8];       /* +0x000: 原 488B CGI 请求帧（上下文）*/
    /* ---- 以下 +0x1E8 起即"内部 488B 消息"，原样 send() ---- */
    uint32_t  pack_type;        /* +0x1E8: 内部命令码(0/1/0xC/0x1C/4/5/0x16/0x17/0x1000…) */
    uint32_t  int_type;         /* +0x1EC: 0 */
    uint32_t  int_req_id;       /* +0x1F0: 自增流水号(全局 0x94608++)，应答按它回配 */
    uint32_t  int_result;       /* +0x1F4: 应答方向使用 */
    uint32_t  arg[0x76];        /* +0x1F8..+0x3CC: 命令参数区(NetType/NetValue/…) */
    /* ---- 管理字段 ---- */
    psm_evtpack_cb_t cb;        /* +0x3D0: type=1 应答回调 */
    void     *cb_arg;           /* +0x3D4: type=2 应答回调 */
    int32_t   cgi_sock;         /* +0x3D8: 最终 488B 应答的写回 socket */
    void     *next;             /* +0x3DC: 活动链表 next */
} psm_evtpack_t;                /* sizeof == 0x3E0 */

/* ============================================================================
 * §3 psm 主循环与 socket 服务端
 * ============================================================================
 */

/* socket fd 池: 0x9486C 起 18 项，psm_com_unix_socket_get(idx) 取用。
 * 索引 0 = 内部通道（CGI 处理器经它把 evtpack 发往主控侧代理进程）。*/
#define PSM_SOCK_INTERNAL 0

/* psm 启动时创建的 AF_UNIX 服务端记录表（.data 0x92BB8，0x2C/项，以
 * path==NULL 项结尾）。与 CGI 相关的是 rec[0]：
 *   { fd=-1, 状态@0x9DC34, backlog=5, path="/tmp/unix_sockstream_psm_cgi",
 *     init=psm_server_socket_create, epoll_in=psm_cgi_sock_recv }
 * 其余记录: inside/lvdp/dlna/overnat/nwa/nws/picmate/ustream/lldpd/ptpip… */
typedef struct {
    int32_t       fd;        /* +0x00 */
    void         *state;     /* +0x04 */
    int32_t       backlog;   /* +0x08 */
    const char   *path;      /* +0x0C（也是链表结束标志）*/
    void        (*init)(void *rec);      /* +0x10 */
    void        (*unused_14)(void *rec); /* +0x14（nwa/nws/picmate=客户端连接）*/
    void        (*poll_18)(void *rec);   /* +0x18 */
    void        (*poll_1c)(void *rec);   /* +0x1C */
    void        (*epoll_in)(void *rec, void *ev);  /* +0x20: 收包→PsmEvt_Request */
    void        (*epoll_24)(void *rec, void *ev);  /* +0x24 */
    void        (*epoll_28)(void *rec, void *ev);  /* +0x28 */
} psm_sock_module_t;

extern const psm_sock_module_t psm_sock_modules[];   /* VA 0x92BB8 */
extern const char PSM_SOCKET_PATH_CGI[];             /* "/tmp/unix_sockstream_psm_cgi" @0x8062C */

/*
 * void psm_main(void)                                    VA 0x12B68 (原 FUN_00012b68)
 * 摘要重建（4339 行主分发器之外的宿主循环）：
 *   signal(SIGPIPE, SIG_IGN); signal(SIGUSR1, handler);
 *   unlink("/tmp/unix_sockstream_psm_cgi");    ← 相机侧每次启动先摘旧 socket 文件
 *   unlink("/tmp/unix_sockstream_psm_lvdp");
 *   各 .bss 状态表初始化; sock fd 池(0x94868..0x948B0) 全置 -1;
 *   epfd = epoll_create1(0);
 *   for (rec = psm_sock_modules; rec->path; rec++)   ← init 逐项建服务端/客户端
 *       if (rec->init) rec->init(rec);              （psm_server_socket_create）
 *   for (;;) {
 *       for (rec…; rec->poll_18) { poll_18/poll_1c } ← 每轮例行回调
 *       n = epoll_wait(epfd, evs, 0x20, -1);         ← EINTR 后重试
 *       for (ev…) for (rec…) { epoll_in/24/28 }      ← 收包→PsmEvt_Request
 *   }
 * 任何不可恢复错误走 psm_fatal(行号, "main") 直接 abort（原 FUN_0005bbe4）。
 */

/*
 * int psm_server_socket_create(void *rec)              VA 0x5C360 (原 FUN_0005c360)
 *   fd = socket(AF_UNIX, SOCK_STREAM, 0)（psm_com_unix_socket_create, VA 0x324F8）
 *   psm_com_unix_socket_listen(fd, rec->backlog, rec->path)  ← bind+listen
 *   psm_epoll_add(fd, 1, 1)
 * 失败即 psm_fatal("psm_createServerSocket")。
 */

/* VA 0x325B0 (原 FUN_000325b0)，日志名 PsmCom_UnixSocketListen */
static bool psm_com_unix_socket_listen(int fd, int backlog, const char *path)
{
    struct sockaddr_un_ { uint16_t sun_family; char sun_path[108]; } addr;
    addr.sun_family = AF_UNIX;
    strcpy(addr.sun_path, path);
    if (bind(fd, (const void *)&addr, offsetof(typeof(addr), sun_path) + strlen(path) + 1) < 0)
        return false;                       /* ASSERT "PsmCom_UnixSocketListen" 0x62 */
    return listen(fd, backlog) >= 0;        /* ASSERT 0x6a */
}

/* VA 0x32D00 (原 FUN_00032d00)，日志名 PsmCom_UnixSocketGet */
static int psm_com_unix_socket_get(int idx)
{
    if (idx < 0x12)
        return psm_sock_fd_pool[idx];      /* .data 0x9486C */
    /* ASSERT "PsmCom_UnixSocketGet" 0x153 */
    return -1;
}

/* VA 0x2F358 (原 FUN_0002f358)：全局请求流水号（0x94608 自增）*/
static uint32_t psm_com_next_req_id(void);

/* ============================================================================
 * §4 收包原语 + PsmEvt_Request 主分发器（CGI 相关部分全文重建）
 * ============================================================================
 */

/* VA 0x327E0 (原 FUN_000327e0)，日志名 PsmCom_UnixSocketRecv
 * 收满 488B 并做事件码白名单校验；返回 0=成功。
 * 调用方（epoll 回调 VA 0x5BF88/0x5BB4C/0x5BE34）：收包成功 → PsmEvt_Request；
 * 收包失败 → 关闭 fd 并吊销该 fd 上全部活动 evtpack（防止 CGI 应答悬空）。*/
static int psm_com_unix_socket_recv(int fd, uint8_t msg[PSM_CGI_MSG_SIZE])
{
    ssize_t n = recv(fd, msg, PSM_CGI_MSG_SIZE, 0);
    if (n != PSM_CGI_MSG_SIZE) {
        /* ASSERT "PsmCom_UnixSocketRecv" 0xAF：
           "error:recv sock[%d], size[%d], sizeof(NET_EVT_MSG)[488], errno[%d]" */
        return 1;
    }
    /* 事件码白名单（CGI 的 0x6000/0x601e 在 0x6013..0x601e 区段命中；
       其余为 NFS/DLNA/PTPIP/LiveView 等内部事件，见主分发器 switch 摘要）*/
    switch (*(uint32_t *)msg) {
    case 0x11:  case 0x2004: case 0x200A: case 0x200C:
    case 0x6014: case 0x6015: case 0x6016: case 0x6017:
    case 0x601A: case 0x601D: case 0x601E: case 0x6000:
    case 0x602F: case 0xF006: case 0x6002: case 0x6033:
    case 0xE006: case 0xE007: case 0x10007: case 0x10008:
        /* 命中：调试日志打印 Evt/Type/ReqId/Result 后放行 */
        return 0;
    default:
        /* NOTE(推测): 白名单未命中分支原函数同样返回 0（放行给主分发器，
           由主分发器的 default 分支回 warning: unknown pEvt->Evt）*/
        return 0;
    }
}

/* ============================================================================
 * VA 0x3A3F4 (原 FUN_0003a3f4)，日志名 PsmEvt_Request —— 1059 函数中的主分发器
 * (4339 行)。原函数按 *pEvt->Evt 一刀切为十余个区段：
 *   0x0D-0x0F  PsmEvt_MngRequest      (DHCPc/DHCPd/IP 设置，网络管理)
 *   0x23       PsmEvt_NfsFunction     (主控侧应答泵：type!=0 → psm_req_evt_rsv
 *                                      按事件码+流水号回配活动 evtpack)
 *   0x2x       PwLess/IPSearch/HighlightContent/ELCTest 等
 *   0xA000-0xA01A PsmEvt_DlnaFunction  (DLNA/net 控制，含应答泵)
 *   0xE006/0xE007, 0x10002..  (LiveView/媒体)
 *   0x601A     PsmEvt_InsideDhcpcResult
 *   0x601E     PsmEvt_GetShmid_CgiRequest  ← POST 入口（本文件全文重建）
 *   0x6000     PsmEvt_CgiRequest           ← GET 入口（本文件全文重建）
 * 以下仅重建 CGI 面；其余分支一律保持原语义不再展开。
 * ============================================================================
 */
static uint32_t psm_evt_request(int fd, uint32_t pEvt[PSM_CGI_MSG_SIZE / 4]);

/* ---------------- 0x601E：POST 入口（取/建 shm，应答回 cam.fcgi） -------------
 * VA 0x3A3F4 内 inlined（源码行号 0x488..0x4B1），日志名 PsmEvt_GetShmid_CgiRequest */
static uint32_t psm_evt_getshmid_cgi_request(int fd, uint32_t pEvt[122])
{
    char *query = (char *)&pEvt[0x2E];              /* +0xB8 查询串 */
    int   shm_id, shm_size, mode;

    *(uint8_t *)((int)pEvt + 0x1DA) = 0;            /* query[290] 强制 NUL，同 GET */

    if (*query == '\0') {                          /* 无查询串 → 拒绝 */
        /* log: "PsmEvt_GetShmid_CgiRequest" 0x493 "warning: no query" */
        psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
        /* 注意：原码此处"拒绝后继续走取 shm 流程"（无 return），见下 */
    }

    mode = psm_cgi_get_mode(query);                 /* "mode=" → 0..0x1C */
    if (mode == 0x1A) {                             /* delcmd：专用大缓冲 */
        shm_id   = psm_shared_mem_get(3, 0xF014);   /* shmget(key 0xD, 61444B) */
        shm_size = 0xF014;
        psm_delcmd_state_reset();                   /* VA 0x17090，复位删除状态 */
    } else {
        shm_id   = psm_senddata_shm_id();           /* DAT_0x90CAC，senddata 链预建 */
        shm_size = psm_senddata_shm_size();         /* DAT_0x9354C */
    }

    /* 应答帧：evt=0x601e 回显, type=1, req_id=pEvt[2], result=0x0C */
    uint32_t *reply = psm_evt_frame_build(pEvt[0], 1, pEvt[2], 0);   /* VA 0x2F428 */
    if (shm_id != -1 && shm_size >= 1) {
        reply[3] = 0;                               /* +0x0C result = ok */
        reply[4] = PSM_CGI_RESP_SHM;               /* +0x10 应答类型 = shm */
        reply[5] = shm_size;                       /* +0x14 缓冲尺寸 */
        reply[6] = shm_id;                          /* +0x18 shm id */
    } else {
        /* ASSERT "PsmEvt_GetShmid_CgiRequest" 0x4B1 */
        reply[3] = 1;                               /* +0x0C result = err */
    }
    psm_req_sndqueue_add(fd, reply);                /* 488B 应答入队，写回同一 fd */
    return 0;
}

/* ---------------- 0x6000：GET 入口（mode/type 两级分发） ----------------------
 * VA 0x3A3F4 内 inlined（源码行号 0x381..0x4B8），日志名 PsmEvt_CgiRequest。
 * 重建为独立函数，控制流/常量与原码一致。*/
static uint32_t psm_evt_cgi_request(int fd, uint32_t pEvt[122])
{
    char   *ip    = (char *)&pEvt[4];              /* +0x10 REMOTE_ADDR */
    char   *query = (char *)&pEvt[0x2E];           /* +0xB8 查询串 */
    char     val_buf[0x80];                       /* value 串缓冲（mode 各分支复用）*/
    char     val2_buf[0x80];                      /* value2 串缓冲 */
    unsigned long msec, pts1, pts2;
    int      v, v2, type;
    int      mode;
    uint32_t ret;

    *(uint8_t *)((int)pEvt + 0x1DA) = 0;           /* query[290] 强制 NUL（psm 防线）*/

    if (*query == '\0') {
        /* log 0x394 "warning: no query" */
        goto no_query;
    }
    /* log: "PSM:%08u Ip[%s],Query[%s]" —— 请求两要素 */

    if (*ip == '\0') {
        /* log 0x39E "warning: no Ip" */
no_query:
        psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);   /* err_param */
        return 0;
    }

    /* ---- 访问控制（notes/RE_PSM_CGI.md §3.1 权威） ---- */
    if (strcmp(ip, "127.0.0.1") != 0) {
        if (!psm_cmd_pwless_access_deny(ip)) {     /* 已配对设备（本机 IP 表内）*/
            /* 与"当前连接的智能手机"比对：换新手机接入时挤掉旧会话 */
            psm_pairing_register_ip(ip);           /* VA 0x43C80 */
            psm_pairing_poll();                    /* VA 0x43D60 */
            psm_pairing_notify_ip(ip);              /* VA 0x43A54 */
            if (psm_pairing_compare_ip(ip) == 0 &&  /* VA 0x43DE8 */
                psm_pairing_kick_state() == 0 &&    /* VA 0x2FBD0 */
                psm_cgi_get_mode(query) != 0x12) {  /* mode!=exclusion */
                /* log: "kick smartphone... ip[%s]" */
                psm_com_cgi_send_error(PSM_CGI_ERR_KICK, pEvt[2], fd);
                return 0;                           /* → err_already_connected */
            }
        } else {
            /* 密码-less 配对模式下的陌生设备：仅放行 mode=accctrl(0x17) */
            if (psm_cgi_get_mode(query) != 0x17) {
                /* log: "## warning: Deny access beacuse the password-less mode. ##"
                   （原文拼写 beacuse）*/
                psm_com_cgi_send_error(PSM_CGI_ERR_INTERNAL, pEvt[2], fd);
                return 0;                           /* → err_critical */
            }
        }
    }

    /* ---- 第一级：mode 分发（28 项表 @0x6CD6C，mode 8 不存在） ---- */
    mode = psm_cgi_get_mode(query);
    switch (mode) {

    case 0x00: {  /* getsetting：读当前设置值 */
        int nettype = psm_com_cgi_query2nettype(query);   /* type 名 → NetType */
        if (nettype == 0x68)                            /* pa  */
            return psm_cmd_getsetting_setup(fd, pEvt, nettype);   /* VA 0x2B8E0 */
        if (nettype == 0x67)                            /* clock */
            return psm_cmd_getsetting_clock(pEvt, fd);          /* VA 0x1C37C */
        if (nettype == 0x69)                            /* hm   */
            return psm_cmd_getsetting_home_mon_id(pEvt, fd);    /* VA 0x1C184 */
        return psm_cmd_getsetting(pEvt, fd, nettype);            /* VA 0x1BEC0 */
    }

    case 0x01:   /* setsetting：236 type 主体（→ §5）*/
        return psm_cgi_request_setsetting(fd, pEvt);

    case 0x02: { /* startstream：value=端口(1..65535) */
        if (psm_net_state_get() == 3) {                 /* VA 0x41834, DAT_0x94CCC */
            if (psm_cgi_get_value2(query) == 9)         /* value2=9 → "framerate 1fps mode" */
                ; /* log "framerate 1fps mode" */
            else
                ; /* log "framerate default mode" */
            char ip_zero[16]; memset(ip_zero, 0, 16);   /* 本机占位 IP */
            ret = psm_cmd_startstream(pEvt, fd, ip_zero, 0);     /* VA 0x2CB9C */
        } else if (psm_net_state_get() == 0 &&
                   psm_cgi_get_value_string(query, val_buf, 6) == 0 &&
                   (unsigned long)strtol(val_buf, NULL, 10) - 1 < 0xFFFF) {
            ret = psm_cmd_startstream(pEvt, fd, ip,
                                      (uint16_t)strtol(val_buf, NULL, 10));
        } else if (psm_net_state_get() == 4 || psm_net_state_get() == 5) {
            return 0;   /* NOTE: 已在流态时"静默成功"——不回 488B 应答，
                           cam.fcgi 将等到 recv 超时（quirk，客户端注意）*/
        } else {
            /* log "warning: illegal port number" → err_param */
            psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
            return 2;
        }
        break;
    }

    case 0x03:   /* stopstream */
        return psm_cmd_stopstream(pEvt, fd);            /* VA 0x2D0E0 */

    case 0x04: { /* getstate：type 仅区分 keep_alive */
        int type = psm_cgi_get_type(query);
        if (type == 0xF7)                               /* keep_alive */
            return psm_cmd_getstate_keepalive(pEvt, fd, ip);    /* VA 0x1C6C8 */
        return psm_cmd_getstate(pEvt, fd, ip);                  /* VA 0x1C5E8 */
    }

    case 0x05: { /* getinfo：type 细分 12 个只读信息面 */
        int type = psm_cgi_get_type(query);
        switch (type) {
        case 0x0E: return psm_cmd_getinfo_capability(pEvt, fd);   /* VA 0x19F24 */
        case 0x0F: return psm_cmd_getinfo_curmenu(pEvt, fd);      /* VA 0x1B4D0 */
        case 0x10: return psm_cmd_getinfo_allmenu(pEvt, fd);      /* VA 0x19660 */
        case 0x44: return psm_cmd_getinfo_curmode(pEvt, fd);      /* VA 0x1AA10 */
        case 0x45: return psm_cmd_getinfo_ddd(pEvt, fd);          /* VA 0x1ABA0 */
        case 0x46: return psm_cmd_getinfo_connectioninfo(pEvt, fd);/* VA 0x1A814 */
        case 0x47: return psm_cmd_getinfo_deviceinfo(pEvt, fd);   /* VA 0x1AD4C */
        case 0x48: return psm_cmd_getinfo_highlight(pEvt, fd);    /* VA 0x1AEDC */
        case 0x4E: return psm_cmd_getinfo_multiphoto(pEvt, fd);   /* VA 0x1B700 */
        case 0x73: return psm_cmd_getinfo_initialsetinfo(pEvt, fd);/* VA 0x1B06C */
        case 0xF9: return psm_cmd_getinfo_lens(pEvt, fd);         /* VA 0x1B248 */
        case 0xFA: return psm_cmd_getinfo_camsetting(pEvt, fd);   /* VA 0x199EC */
        default:   return psm_cgi_param_err(fd, pEvt[2]);         /* err_param */
        }
    }

    case 0x06: { /* camcmd：value=动词（remote 快门/变焦，见 psm_handlers.c）*/
        int value = psm_cgi_get_value(query);
        if (value == PSM_CGI_VALUE_INVALID)
            goto unknown_value;
        return psm_cmd_camcmd(pEvt, fd, value);                  /* VA 0x134C0 */
    }

    case 0x07: { /* get_content_info：value(≤32B)=内容标识 */
        if (psm_cgi_get_value_string(query, val_buf, 0x20) == 0)
            return psm_cmd_get_content_info(pEvt, val_buf, fd);  /* VA 0x194C0 */
        if (psm_state_gate() == 0)                               /* VA 0x48408 */
            goto unknown_mode;
        val_buf[0] &= 0xFFFFFF00;                     /* NOTE: 原 auStack_148[0]&~0xFF */
        return psm_cmd_get_content_info(pEvt, val_buf, fd);
    }

    case 0x09:    /* getprogress：type 决定进度种类 */
        return psm_cmd_getprogress(pEvt, fd, psm_cgi_get_type(query)); /* VA 0x1B8E4 */

    case 0x0A: { /* startsenddata：type+value(尺寸>0)（value2 仅 type=0x51）*/
        int type = psm_cgi_get_type(query);
        long size;
        if (psm_cgi_get_value_string(query, val_buf, 0xC) != 0)
            goto err_param;
        size = strtol(val_buf, NULL, 10);
        if (size <= 0) { /* log "warning: illegal size" */ goto err_param; }
        if (type == 0x51) {                       /* geodata 需要 value2(≤32B) */
            if (psm_cgi_get_value2_string(query, val2_buf, 0x20) > 8)
                goto err_param;
        }
        return psm_cmd_startsenddata(pEvt, fd, type, size);      /* VA 0x24B10 */
    }

    case 0x0B:   return psm_cmd_requestsenddata(pEvt, fd);       /* VA 0x24E84 */
    case 0x0C:   return psm_cmd_endsenddata(pEvt, fd);          /* VA 0x24F6C */
    case 0x0D:   return psm_cmd_abortsenddata(pEvt, fd);        /* VA 0x25AF0 */

    case 0x0E: { /* senddata：value2=分片参数（内容上传/下载主体）*/
        vret2 = psm_cgi_get_value2_string(query, val2_buf, 0x20);
        if (vret2 == 0) {
            /* log "PsmEvt_CgiRequest:0x416 : %s" */
            return psm_cmd_senddata(pEvt, fd, val2_buf);      /* VA 0x25D68 */
        }
        if (vret2 != 8) goto err_param;
        return psm_cmd_senddata(pEvt, fd, NULL);
    }

    case 0x0F: { /* playcmd：回放控制，type 0x5C..0x63,0x63 */
        switch (psm_cgi_get_type(query)) {
        case 0x5C: { /* setplayscene: value=端口 value2=场景 */
            if (psm_cgi_get_value_string(query, val_buf, 6) != 0 ||
                (unsigned long)strtol(val_buf, NULL, 10) - 1 >= 0xFFFF ||
                psm_cgi_get_value2_string(query, val2_buf, 0x20) != 0) {
                /* log "warning: illegal port number" */ goto err_param;
            }
            return psm_cmd_playcmd_setplayscene(pEvt, fd, ip,
                    (uint16_t)strtol(val_buf, NULL, 10));       /* VA 0x1F550 */
        }
        case 0x5D: return psm_cmd_playcmd_start(pEvt, fd);      /* VA 0x1F628 */
        case 0x5E: { /* resumestart: value=msec(≤12B) value2 */
            if (psm_cgi_get_value_string(query, val_buf, 0xC) != 0) {
msec_err:
                /* log "warning: illegal msec" / "msec can't strtoul errno:%d" */
                goto err_param;
            }
            errno = 0; msec = strtoul(val_buf, NULL, 10);
            if (errno != 0) goto msec_err;
            return psm_cmd_playcmd_resumestart(pEvt, fd, msec,
                    psm_cgi_get_value2(query));                 /* VA 0x1F718 */
        }
        case 0x5F: return psm_cmd_playcmd_stop(pEvt, fd);       /* VA 0x1F85C */
        case 0x60: return psm_cmd_playcmd_pause(pEvt, fd);      /* VA 0x1F8F8 */
        case 0x61: { /* restart: value=msec(≤12B) value2(≤32B) */
            if (psm_cgi_get_value_string(query, val_buf, 0xC) != 0) goto msec_err;
            errno = 0; msec = strtoul(val_buf, NULL, 10);
            if (errno != 0) goto msec_err;
            return psm_cmd_playcmd_restart(pEvt, fd, msec,   /* VA 0x1F994 */
                                           psm_cgi_get_value2(query));
        }
        case 0x62: { /* iskip: value=msec value2 */           /* VA 0x1FAE0 同构 */
        case 99:   { /* setplaysection: value=StartPTS value2=EndPTS */
            if (psm_cgi_get_value_string(query, val_buf, 0xC) != 0) goto msec_err;
            errno = 0; pts1 = strtoul(val_buf, NULL, 10);
            if (errno != 0) goto msec_err;                       /* "pts can't strtoul" */
            if (psm_cgi_get_value2_string(query, val2_buf, 0xC) != 0) {
                /* log "warning: illegal EndPTS" */ goto err_param;
            }
            errno = 0; pts2 = strtoul(val2_buf, NULL, 10);
            if (errno != 0) goto msec_err;                       /* "pts2 can't strtoul" */
            return psm_cmd_playcmd_setplaysection(pEvt, fd, pts1, pts2); /* VA 0x1FBD8 */
        }
        default: goto err_param;
        }
    }

    case 0x10: { /* editcmd：内容整理，type 0x4A/0x64..0x6B/0x74/0x75 */
        switch (psm_cgi_get_type(query)) {
        case 0x4A: return psm_cmd_edit_format(pEvt, fd,
                          psm_cgi_get_value(query));            /* VA 0x17148 */
        case 0x64: case 0x65: {  /* protecton/protectoff: value=内容号(≤32B) */
            if (psm_cgi_get_value_string(query, val_buf, 0x20) != 0) goto err_param;
            return psm_cmd_edit_protect(pEvt, fd, val_buf, type); /* VA 0x17274 */
        }
        case 0x66: case 0x67:    /* ratingon/ratingoff: value(≤32B) → VA 0x173B8 */
            if (psm_cgi_get_value_string(query, val_buf, 0x20) != 0) goto err_param;
            return psm_cmd_edit_rating(pEvt, fd, val_buf);       /* VA 0x173B8 */
        case 0x68: { /* rating: value(≤32B)+value2(≤8B 数字且 <6) */
            if (psm_cgi_get_value_string(query, val_buf, 0x20) != 0 ||
                psm_cgi_get_value2_string(query, val2_buf, 8) != 0)
                goto err_param;
            errno = 0; msec = strtoul(val2_buf, NULL, 10);
            if (errno != 0 || msec >= 6) goto err_param;
            return psm_cmd_edit_rating4(pEvt, fd, val_buf, (uint8_t)msec); /* VA 0x173B8 参态 */
        }
        case 0x69: { /* splitdeletecheck: value(≤32B)+value2=PTS(≤12B) */
            if (psm_cgi_get_value_string(query, val_buf, 0x20) != 0 ||
                psm_cgi_get_value2_string(query, val2_buf, 0xC) != 0)
                goto err_param;
            errno = 0; msec = strtoul(val2_buf, NULL, 10);
            if (errno != 0) { /* log "illegal PTS" */ goto err_param; }
            return psm_cmd_edit_splitdeletecheck(pEvt, fd, val_buf, msec); /* VA 0x17660 */
        }
        case 0x6A: case 0x6B: { /* frontside_/backside_delete: 同 0x69 形态 */
            if (psm_cgi_get_value_string(query, val_buf, 0x20) != 0 ||
                psm_cgi_get_value2_string(query, val2_buf, 0xC) != 0)
                goto err_param;
            errno = 0; msec = strtoul(val2_buf, NULL, 10);
            if (errno != 0) { /* log "illegal PTS" */ goto err_param; }
            return psm_cmd_edit_sidedelete(pEvt, fd, val_buf, msec);  /* VA 0x17514 */
        }
        case 0x74: { /* deleteall: value/value2 均走数值表 */
            v  = psm_cgi_get_value(query);
            v2 = psm_cgi_get_value2(query);
            return psm_cmd_edit_deleteall(pEvt, fd, v, v2);     /* VA 0x17758 */
        }
        case 0x75: return psm_cmd_edit_deletecancel(pEvt, fd);  /* VA 0x178E8 */
        default: goto err_param;
        }
    }

    case 0x11: { /* speak：type start/stop */
        switch (psm_cgi_get_type(query)) {
        case 0x5D: return psm_cmd_speak_start(pEvt, fd, 0x5D, PSM_CGI_VALUE_INVALID);
        case 0x5F: return psm_cmd_speak_stop(pEvt, fd, 0x5F, PSM_CGI_VALUE_INVALID);
        default:   goto err_param;                  /* VA 0x2C6D4 / 0x2C77C */
        }
    }

    case 0x12:   /* exclusion：新手机接管，踢掉旧会话并回 ok */
        psm_exclusion_takeover();                  /* VA 0x2CDA4 */
        psm_pairing_notify_ip(ip);                 /* VA 0x43A54 */
        psm_send_ok_reply(pEvt[2], fd);           /* VA 0x302F0: <camrply>ok */
        return 0;

    case 0x13: { /* pantiltcmd：云台，type 0x7B..0x80/0x9D..0xA6 */
        switch (type = psm_cgi_get_type(query)) {
        case 0x7B: return psm_cmd_pantilt_autostart(pEvt, fd, 0x7B);      /* VA 0x1E2C0 */
        case 0x7C: return psm_cmd_pantilt_autopause(pEvt, fd, 0x7C);     /* VA 0x1E330 */
        case 0x7D: case 0x7E: {  /* pantiltstart/stop: value=步进值(数值表) */
            v = psm_cgi_get_value(query);
            if (type == 0x7D)
                return psm_cmd_pantilt_start(pEvt, fd, 0x7D, v);  /* VA 0x1E3A0 */
            return psm_cmd_pantilt_stop(pEvt, fd, 0x7E, v);      /* VA 0x1E424 */
        }
        case 0x7F: return psm_cmd_pantilt_checkstart(pEvt, fd, 0x7F);    /* VA 0x1E4A8 */
        case 0x80: return psm_cmd_pantilt_checkstop(pEvt, fd, 0x80);     /* VA 0x1E518 */
        case 0x9D: case 0x9E: case 0xA1: {  /* set/delposition, presetstart */
            v = psm_cgi_get_value(query);
            return psm_cmd_pantilt_position(pEvt, fd, type, v);         /* VA 0x1E67C */
        }
        case 0x9F: case 0xA0: case 0xA2: case 0xA3:
        case 0xA4: case 0xA5: case 0xA6:   /* getposinfo..delrounddata */
            return psm_cmd_pantilt_query(pEvt, fd, type);                /* VA 0x1E588 */
        default: goto err_param;
        }
    }

    case 0x14:   /* anmastcmd：type 原样透传（不校验）→ 动画/马达测试 */
        return psm_cmd_anmastcmd(pEvt, fd, psm_cgi_get_type(query)); /* VA 0x130D4 */

    case 0x15:   /* camctrl：触屏/对焦控制（0xB7..0xC3, 0xAD/0xAF/0xB0/0xB2/
                     0xBD/0xC3/0x11A/0x11B 专属处理，其余 type 走通用
                     psm_cmd_camctrl_generic VA 0x1485C；详见 psm_handlers.c）*/
        return psm_cgi_request_camctrl(fd, pEvt);

    case 0x16: { /* wirelesstwin：双机联动 */
        switch (type = psm_cgi_get_type(query)) {
        case 0x5F: return psm_cmd_wt_stop(pEvt, fd);             /* VA 0x2E61C */
        case 0x5D: return psm_cmd_wt_start(pEvt, fd);            /* VA 0x2E4A0 */
        case 0xA9: { /* maininfo: value=msec */
            if (psm_cgi_get_value_string(query, val_buf, 0xC) != 0 ||
                errno, (msec = strtoul(val_buf, NULL, 10)), errno != 0) {
                /* ASSERT "PsmEvt_CgiWirelessTwinCmdRequest" 0x839 */ goto err_param;
            }
            return psm_cmd_wt_maininfo(pEvt, fd, msec);         /* VA 0x2EF34 */
        }
        default: goto err_param;
        }
    }

    case 0x17: { /* accctrl：配对请求（唯一对陌生设备开放的 mode）*/
        switch (type = psm_cgi_get_type(query)) {
        case 0xAA: {  /* req_acc: value=ID value2=PASS（各 ≤128B）*/
            psm_cgi_get_value_string(query, val_buf, 0x80);   /* 失败仅 ASSERT 日志 */
            psm_cgi_get_value2_string(query, val2_buf, 0x80);
            return psm_cmd_accctrl_req(pEvt, fd, val_buf, val2_buf); /* VA 0x2013C */
        }
        case 0xAB:    /* req_acc_can: value(≤128B) */
            if (psm_cgi_get_value_string(query, val_buf, 0x80) != 0)
                /* ASSERT "PsmEvt_CgiAccctrlCmdRequest" 0x860 仅日志 */;
            return psm_cmd_accctrl_cancel(pEvt, fd, val_buf);    /* VA 0x2028C */
        default: goto err_param;
        }
    }

    case 0x18: { /* set_thumb_prefetch_info: value+value2（各 ≤128B）*/
        if (psm_cgi_get_value_string(query, val_buf, 0x80) != 0 ||
            psm_cgi_get_value2_string(query, val2_buf, 0x80) != 0)
            goto unknown_value;
        return psm_cmd_set_thumb_prefetch_info(pEvt, fd, val_buf, val2_buf); /* VA 0x283CC */
    }

    case 0x19: { /* notify：时间/传输通知 */
        switch (type = psm_cgi_get_type(query)) {
        case 0x5A:  /* clock: value=时间串(≤128B) */
            if (psm_cgi_get_value_string(query, val_buf, 0x80) != 0)
                goto unknown_netvalue;
            return psm_cmd_notify_clock(pEvt, fd, 0x5A, val_buf);   /* VA 0x1DD0C */
        case 0x108: { /* transfer: value=数值 value2=串(≤128B) */
            v = psm_cgi_get_value(query);
            if (v == PSM_CGI_VALUE_INVALID) goto unknown_netvalue;
            if (psm_cgi_get_value2_string(query, val2_buf, 0x80) != 0)
                goto unknown_value2;
            return psm_cmd_notify_transfer(pEvt, fd, 0x108, v, val2_buf); /* VA 0x1DE60 */
        }
        default: /* log "warning:unknown param value time" */ goto err_param;
        }
    }

    case 0x1A: { /* delcmd：删除任务 */
        switch (type = psm_cgi_get_type(query)) {
        case 0xFB: { /* delete: value=序号(1..99) */
            if (psm_cgi_get_value_string(query, val_buf, 0x80) == 0 &&
                (unsigned long)strtol(val_buf, NULL, 10) - 1 < 99)
                return psm_cmd_delcmd_delete(pEvt, fd, strtol(val_buf, NULL, 10));
            /* log "warning: illegal number" */ goto err_param;    /* VA 0x16D30 */
        }
        case 0xFC: return psm_cmd_delcmd_cancel(pEvt, fd);          /* VA 0x16E94 */
        default: goto err_param;
        }
    }

    case 0x1B:   /* getlvsrcport：取 liveview 源端口 */
        return psm_cmd_getlvsrcport(pEvt, fd);                     /* VA 0x2CE24 */

    case 0x1C:   /* facteth：产测以太网（type 未用）*/
        return psm_cmd_facteth(pEvt, fd);                          /* VA 0x17BA0 */

    default:
        /* log 0x46B "warning: unknown mode pQuery[%s]" */
unknown_mode:
        psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
        return 0;
    }

    /* ---- 统一收尾（所有 mode 分支共用，未在中途 return 的分支落到这里）----
       ret==0 → 静默返回（应答已由处理器经 evtpack 回调异步写出）；
       ret∈{2,5} → psm_com_cgi_send_error(ret) 写错误 XML 且不上抛；
       其余错误码 → 同样写错误 XML，但把 ret 上抛给 epoll 层。
       （原码 LAB_00037708/00037774/00037788 三段式收尾）*/
err_param:
    psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
    return 0;
unknown_value:      /* log "warning:unknown param value" */
unknown_netvalue:  /* log "warning:unknown param NetValue" */
unknown_value2:    /* log "warning:unknown param value2" */
    goto err_param;
}

/* ============================================================================
 * §5 mode=1 setsetting 的 type 两级分发（CGI type 236 项的主体消费面）
 * ============================================================================
 * 原码为三层嵌套判定（值预处理组 → value2 组 → 终端 handler），以下按原
 * 控制流重组为可读形态。value/value2 均先落在 128B 栈缓冲（0x80），NetValue
 * 经 NetType 值表把 value 串转为序号——全程无 sprintf/strcat 二次拼接
 * （notes/RE_PSM_CGI.md §3.4 审计结论）。
 */

static uint32_t psm_cgi_request_setsetting(int fd, uint32_t pEvt[122])
{
    char    *query  = (char *)&pEvt[0x2E];
    char     value_str[0x80];      /* "value"  → 串 */
    char     value2_str[0x80];      /* "value2" → 串 */
    int      nettype = 0, netvalue = 0;
    int      have_netvalue = 0;
    int      vret, vret2;           /* value / value2 解析结果 */
    int      v_missing = 0;       /* value 缺失标记（uVar17==8 语义）*/
    uint32_t type;

    type = psm_cgi_get_type(query);            /* "type=" → CGI type 码 */
    if (type == PSM_CGI_TYPE_INVALID)           /* 未知名 → 走通用 NetValue 流程 */
        type = (uint32_t)-1;                    /* NOTE: 原码 0x11D 不在特殊组，
                                                   由通用分支兜底报错 */

    /* ---- 值预处理层（决定本 type 需要 value 串还是 NetValue）----
       A组(必须 value 串, 再按状态门决定是否还要 NetValue):
          0xDA videorectime, 0xF5 bracket_focus_shoot_num, 0xDD touch_type,
          0xDE grp_typ, 0x10D..0x10F interval_*
          —— 状态门(0x48408): ==0 时改要求 NetValue，!=0 时要求 value 串
       B组(先 value 串, 成功则再要求 NetValue; value 缺失→置 missing 标记):
          0xD2 creativectrl, 0xE4 filter_setting, 0xC9 colormode,
          0x107 photostyle, 0x114 photostyle2
       C组(NetValue 或 value 串, 由状态门二选一):
          0x94 focal, 0x95 shtrspeed
       D组(NetValue): 0x00 recmode, 0xCE afmode, 0xCF drivemode, 0x112 videoquality_filter
       E组(仅 NetValue): 0x02 whitebalance（状态门==0 时）
       其余 type: 不预处理，由终端分发兜底再解析 NetValue */
    switch (type) {
    case 0xDA: case 0xF5: case 0xDD: case 0xDE:
    case 0x10D: case 0x10E: case 0x10F: case 0x43: case 0x5A:
        if (psm_cgi_get_value_string(query, value_str, 0x80) != 0)
            goto value_err;                      /* → err_param */
        goto gate_netvalue;
    case 0xB9: case 0xB7:                        /* mot_conv / stop_motion 同上 */
        if (psm_cgi_get_value_string(query, value_str, 0x80) != 0)
            goto value_err;
gate_netvalue:
        if (psm_state_gate() == 0) {
            if (psm_com_cgi_query2nettypevalue(query, &nettype, &netvalue) != 0)
                goto netvalue_err;
            have_netvalue = 1;
        }
        break;

    case 0xD2: case 0xE4: case 0xC9: case 0x107: case 0x114:
        vret = psm_cgi_get_value_string(query, value_str, 0x80);
        if (vret == 8) { v_missing = 1; break; }   /* value 缺失 → 终端层处理 */
        if (vret != 0) goto value_err;
        /* fallthrough: 再取 NetValue */
    case 0x00: case 0xCE: case 0xCF: case 0x112:
netvalue_only:
        if (psm_com_cgi_query2nettypevalue(query, &nettype, &netvalue) != 0)
            goto netvalue_err;                     /* log "couldn't make NetType, NetValue" */
        have_netvalue = 1;
        break;

    case 0x94: case 0x95:
        if (psm_state_gate() == 0) goto netvalue_only;
        if (psm_cgi_get_value_string(query, value_str, 0x80) != 0)
            goto value_err;
        break;

    case 0x02:
        if (psm_state_gate() == 0) goto netvalue_only;
        vret = psm_cgi_get_value_string(query, value_str, 0x80);
        if (vret == 8) { v_missing = 1; break; }
        if (vret != 0) goto value_err;
        break;

    default:
        break;                                     /* 终端层兜底 */
    }

    /* ---- value2 预处理层（仅这些 type 读 "value2" 串）---- */
    vret2 = 0;
    switch (type) {
    case 0xD2: case 0xC9: case 0x107: case 0x114: case 0xE4:
        vret2 = psm_cgi_get_value2_string(query, value2_str, 0x80);
        /* 0=ok / 8=缺失（允许） / 其它=err → "unknown param value2" */
        if (vret2 != 0 && vret2 != 8) goto value2_err;
        break;
    case 0x02:                                     /* whitebalance（状态门!=0 时）*/
        if (psm_state_gate() != 0) {
            vret2 = psm_cgi_get_value2_string(query, value2_str, 0x80);
            if (vret2 != 0 && vret2 != 8) goto value2_err;
        }
        break;
    default:
        break;
    }

    /* ---- 终端分发 ---- */
    switch (type) {

    /* picmate 凭据: value = "<ID>/<PASS>"（'/' 拆分，各自解密后截断 129/17B）*/
    case 0x43:
        return psm_cmd_picmate_account(pEvt, fd, 0x43, value_str);   /* VA 0x2B38C */

    /* systemmenu/contentnum/connectpriority: value 走数值表后专用 setup 命令 */
    case 0x57: case 0x58: case 0x59:
        return psm_cmd_setup_setsetting(pEvt, fd, type,
                                        psm_cgi_get_value(query));  /* VA 0x2BC50 */

    /* clock: value 串 + value2 数值 → 9 字段时钟设置（强制 NUL 防线在此）*/
    case 0x5A:
        return psm_cmd_setup_setsetting_clock(pEvt, fd, value_str,
                                              psm_cgi_get_value2(query)); /* VA 0x2C36C */

    /* delapinfo: value=home(0x14E)/value2=broadcast(0xB)/home2(0xC) → 四档 */
    case 0x5B: {
        int v  = psm_cgi_get_value(query);
        int v2 = psm_cgi_get_value2(query);
        int sub = (v == 0x14E) ? 0x14E : (v2 == 0xB) ? 0x151 :
                  (v2 == 0xC) ? 0x152 : 0x150;
        return psm_cmd_setup_setsetting(pEvt, fd, 0x5B, sub);
    }

    /* wb_semipro: NetValue(+value2 修正) → 白平衡微调 */
    case 0x89:
        if (!have_netvalue)
            psm_com_cgi_query2nettypevalue(query, &nettype, &netvalue);
        if (netvalue == 3)                     /* 色温档需 value2 修正量 */
            psm_cgi_get_value2(query);
        return psm_cmd_setsetting_wb_semipro(pEvt, fd, nettype, netvalue); /* VA 0x2B698 */

    /* liveviewinfo: value=1fps..30fps(0x16F..0x173) → 帧率映射 */
    case 0xAC:
        return psm_cmd_setsetting_liveviewinfo(pEvt, fd,
                        psm_cgi_get_value(query),
                        psm_cgi_get_value2(query));                  /* VA 0x2B518 */

    /* device_name: NetType + value 串 */
    case 0xDF:
        return psm_cmd_setsetting_device_name(pEvt, fd,
                        psm_com_cgi_query2nettype(query), value_str); /* VA 0x28AE4 */

    /* 五个 NetType+value 串型（0xDD..0xDE, 0xDA, 0xF5, 0x10D..0x10F）*/
    case 0xDA: case 0xDD: case 0xDE: case 0xF5: case 0x10D: case 0x10E: case 0x10F:
        return psm_cmd_setsetting_nettype_str(pEvt, fd,
                        psm_com_cgi_query2nettype(query), value_str); /* VA 0x287F0 */

    case 0xB9:   /* mot_conv: value 串 */
        return psm_cmd_setsetting_mot_conv(pEvt, fd, value_str);     /* VA 0x28C2C */

    case 0xB7:   /* stop_motion: NetType + value 串 */
        return psm_cmd_setsetting_stop_motion(pEvt, fd,
                        psm_com_cgi_query2nettype(query), value_str); /* VA 0x28F34 */

    /* focal/shtrspeed: 拍摄中(状态门!=0)走串型，否则 NetValue 型 */
    case 0x94:
        if (psm_state_gate() == 0)
            return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);
        return psm_cmd_setsetting_focal_str(pEvt, fd,
                        psm_com_cgi_query2nettype(query), value_str); /* VA 0x29184 */
    case 0x95:
        if (psm_state_gate() == 0)
            return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);
        return psm_cmd_setsetting_shtrspeed_str(pEvt, fd,
                        psm_com_cgi_query2nettype(query), value_str); /* VA 0x293D0 */

    /* recmode: NetValue 动作簇 → 仅 NetType 的动作型设置 */
    case 0x00:
        if (psm_cgi_get_value2(query) == PSM_CGI_VALUE2_ABSENT &&
            ((netvalue == 0 || netvalue == 0x1C || (netvalue & 0xFFFFFFEFU) == 0xE ||
              netvalue - 0x18 < 3)))
            return psm_cmd_setsetting_with_value2(pEvt, fd, nettype, netvalue, 0);
        if (netvalue == 0 || netvalue == 0xE || netvalue == 0x18 ||
            (netvalue == 0x19 && psm_cgi_get_value2(query) != PSM_CGI_VALUE2_ABSENT) ||
            netvalue == 0x1A || netvalue == 0x1C || netvalue == 0x1E)
            return psm_cmd_setsetting_with_value2(pEvt, fd, nettype, netvalue, 0);
        /* log "warning:unknown param NetValue" */
        goto netvalue_err;

    /* afmode: value2 越界校验（0x138 拒绝；NetValue 4/5/0xE..0x11 限定
       value2 ∈ 0xAA..0xAC / 0x9F..0xA5 / 0xA6..0xA8 等），通过即动作型 */
    case 0xCE:
        if (psm_cgi_get_value2(query) == PSM_CGI_VALUE2_INVALID)
            goto value2_err;                      /* log "unknown value2 parameter" */
        /* NetValue∈{4,5,0xE,0xF,0x10,0x11} 时 value2 必须落在指定码段 */
        return psm_cmd_setsetting_with_value2(pEvt, fd, nettype, netvalue, 0);

    /* drivemode: value2 缺失且 NetValue∈bitmask 0x64D{1,2,3,4,7,8,9,10,11}
       → 动作型；value2 存在且 NetValue∈{1..4,7..10} → 动作型；否则 NetValue 型 */
    case 0xCF: {
        int v2 = psm_cgi_get_value2(query);
        if (v2 == PSM_CGI_VALUE2_ABSENT) {
            if (netvalue - 1 < 0xB && (1u << (netvalue - 1) & 0x64Du))
                return psm_cmd_setsetting_with_value2(pEvt, fd, nettype, netvalue, 0);
            return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);
        }
        switch (netvalue) {                       /* {1,2,3,4,7,8,9,10,11} */
        case 1: case 2: case 3: case 4: case 7: case 8: case 9: case 10: case 11:
            return psm_cmd_setsetting_with_value2(pEvt, fd, nettype, netvalue, 0);
        default:
            goto netvalue_err;                     /* log "unknown param NetValue" */
        }
    }

    /* whitebalance: value2(0x14..0x1D bitmask 0x3C1) → K 值微调型 */
    case 0x02:
        if (psm_state_gate() == 0)
            return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);
        if (v_missing) { netvalue = -1; nettype = 3; }
        if (vret2 == 0) {
            if (9 < netvalue - 0x14 || (1u << (netvalue - 0x14) & 0x3C1u) == 0)
                goto value2_err;                   /* log "unknown param Value2" */
            return psm_cmd_setsetting_wb_k(pEvt, fd, nettype, netvalue); /* VA 0x29744 */
        }
        if (netvalue == -1) goto netvalue_err;     /* "unknown NetValue, NetValue2" */
        return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);

    /* colormode: value2 缺省 NetValue=0x91；value2 串 → 七段逗号参数
       (contrast/sharpness/saturation/NR/color/chroma_phase/style/grain) */
    case 0xC9:
        if (v_missing) { netvalue = -1; nettype = 0x91; }
        if (vret2 == 0)
            return psm_cmd_setsetting_colormode(pEvt, fd, nettype,
                                                netvalue, value2_str);  /* VA 0x298E0 */
        if (netvalue != -1)
            return psm_cmd_setsetting_colormode(pEvt, fd, nettype, netvalue, value2_str);
        goto netvalue_err;

    /* photostyle / photostyle2: value2 缺省 NetValue 0xDD / 0xE8 */
    case 0x107:
        if (v_missing) { netvalue = -1; nettype = 0xDD; }
        return psm_cmd_setsetting_photostyle(pEvt, fd, nettype, netvalue, vret2 == 0 ? value2_str : NULL);
        /* VA 0x29EDC；0x114 同构 → VA 0x2A554（缺省 0xE8）*/

    /* creativectrl / filter_setting: value2 缺省 0x9B / 0xB2；
       NetValue∈{0,0xE} 且带 value2 → 拒绝 */
    case 0xD2: case 0xE4:
        if (v_missing) { netvalue = -1; nettype = (type == 0xD2) ? 0x9B : 0xB2; }
        if (vret2 == 0) {
            if (netvalue == 0 || netvalue == 0xE) goto value2_err;
            return psm_cmd_setsetting_creativectrl(pEvt, fd, nettype, netvalue);
        }                                     /* VA 0x2AE10 */
        if (netvalue == -1) goto netvalue_err;
        return psm_cmd_setsetting_creativectrl(pEvt, fd, nettype, netvalue);

    /* videoquality_filter: value2 必须有效（缺失/未知都拒绝）*/
    case 0x112:
        if (psm_cgi_get_value2(query) - PSM_CGI_VALUE2_ABSENT < 2)
            goto value2_err;
        return psm_cmd_setsetting_vqfilter(pEvt, fd, nettype, netvalue); /* VA 0x2B1A8 */

    /* ---- 通用兜底：一切其余 type 都走 NetValue 型设置 ---- */
    default:
        if (!have_netvalue) {
            if (psm_com_cgi_query2nettypevalue(query, &nettype, &netvalue) != 0) {
                /* log "couldn't make NetType, NetValue" → type 名不在 NetType 表 */
                psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
                return 0;
            }
        }
        return psm_cmd_setsetting(pEvt, fd, nettype, netvalue);   /* VA 0x286FC */
    }

value_err:     /* log "warning:unknown param value" */
netvalue_err:  /* log "warning:unknown param NetValue" */
value2_err:    /* log "warning:unknown param value2" */
    psm_com_cgi_send_error(PSM_CGI_ERR_PARAM, pEvt[2], fd);
    return 0;
}

/* ============================================================================
 * §6 CGI 参数解析原语（全部有界，notes/RE_PSM_CGI.md §3.2 审计 PASS）
 * ============================================================================
 */

/* VA 0x36B2C (原 FUN_00036b2c)，日志名 PsmCgi_GetQueryString —— 参数读取原语
 * 返回: 0=命中并复制; 1=参数名后无值(空); 2=值超长【唯一边角:此时缓冲未补
 *        NUL,由调用方负责】; 8=参数不存在。
 * 边界: "先写后查"——写满 param_4 即 return 2 不再写；正常结束补 NUL；
 *       值长==param_4 时 return 2 且不补 NUL（psm 各调用点自带防线，如
 *       PsmCmd_SetupSetsettingClock 在 buf+0x7F 强制 NUL）。*/
static int psm_cgi_get_query_string(const char *query, const char *param,
                                    char *out, size_t out_size)
{
    size_t param_len, i;
    char *p;

    if (!query || !param || !out || out_size == 0) {
        /* ASSERT "PsmCgi_GetQueryString" 0x7AD */
        return 1;
    }
    param_len = strlen(param);

    /* 定位 "<param>="（跳过同名但非紧跟 '=' 的出现）*/
    for (;;) {
        p = strstr(query, param);
        if (!p) return 8;                        /* 参数不存在 */
        query = p + param_len;
        if (*query == '=' && query[1] != '\0' && query[1] != '&')
            break;                               /* 命中带值出现 */
        if (*query == '\0') return 1;
    }
    query++;                                     /* 跳过 '=' */

    /* 复制到 '&' 或结尾；先写后查：写满即停 */
    for (i = 0; ; i++, query++) {
        out[i] = *query;                         /* NOTE: 原码先写后查（见上）*/
        if (*query == '\0' || *query == '&') break;
        if (i == out_size)
            return 2;                            /* 超长，未补 NUL —— 唯一边角 */
    }
    if (i < out_size) { out[i] = 0; return 0; }  /* 正常补 NUL */
    return 2;                                    /* 恰好写满，不补 NUL */
}

/* VA 0x36C9C (原 FUN_00036c9c)，日志名 PsmCgi_GetMode —— "mode=" → 0..0x1C
 * 24B 栈缓冲(0x18 上限)，未命中返回 8。28 项名称表 @0x6CD6C/0x6CD70。*/
static int psm_cgi_get_mode(const char *query)
{
    char name[0x18];
    int i;

    if (!query) { /* ASSERT "PsmCgi_GetMode" 0x670 */ return 8; }
    if (psm_cgi_get_query_string(query, "mode", name, sizeof(name)) != 0) {
        /* log 0x673 "warning: notfound mode parameter" */
        return 8;
    }
    for (i = 0; i < 28; i++)
        if (strcmp(name, psm_mode_table[i].name) == 0)
            return (int)psm_mode_table[i].value;
    return 8;
}

/* VA 0x37304 (原 FUN_00037304)，日志名 PsmCgi_GetType —— "type=" → CGI 码
 * 31B 栈缓冲(0x1F 上限)，未命中返回 0x11D(PSM_CGI_TYPE_INVALID)。
 * 236 项名称表 @0x6D4F4/0x6D4F8。*/
static int psm_cgi_get_type(const char *query)
{
    char name[0x1F];
    int i;

    if (!query) { /* ASSERT "PsmCgi_GetType" 0x685 */ return PSM_CGI_TYPE_INVALID; }
    if (psm_cgi_get_query_string(query, "type", name, sizeof(name)) != 0) {
        /* log 0x688 "warning: notfound type parameter" */
        return PSM_CGI_TYPE_INVALID;
    }
    for (i = 0; i < 236; i++)
        if (strcmp(name, psm_cgi_type_table[i].name) == 0)
            return (int)psm_cgi_type_table[i].value;
    return PSM_CGI_TYPE_INVALID;
}

/* VA 0x3718C (原 FUN_0003718c)，日志名 PsmCgi_GetValueString —— "value" → 串
 * 长度上限由调用者传入（CgiRequest 层一律 0x80=128B）。
 * 返回 0=ok / 1=值异常(超长) / 8=参数不存在。*/
static int psm_cgi_get_value_string(const char *query, char *out, size_t out_size)
{
    int r;
    if (!query || !out) { /* ASSERT "PsmCgi_GetValueString" 0x70B */ return 0x1AD; }
    r = psm_cgi_get_query_string(query, "value", out, out_size);
    if (r == 0) return 0;
    if (r == 8) return 8;
    /* log "warning: notfound value parameter" */
    return 1;
}

/* VA 0x37248 (原 FUN_00037248)，日志名 PsmCgi_GetValue2String —— "value2" 同构 */
static int psm_cgi_get_value2_string(const char *query, char *out, size_t out_size)
{
    int r;
    if (!query || !out) { /* ASSERT "PsmCgi_GetValue2String" 0x72A */ return 0x1AD; }
    r = psm_cgi_get_query_string(query, "value2", out, out_size);
    if (r == 0) return 0;
    if (r == 8) return 8;
    /* log "warning: notfound value2 parameter" */
    return 1;
}

/* VA 0x3707C (原 FUN_0003707c)，日志名 PsmCgi_GetValue —— "value" → 数值码
 * 132B 栈缓冲，194 项值表 @0x6CEA4/0x6CEA8；未命中返回 0x1AD。*/
static int psm_cgi_get_value(const char *query)
{
    char name[0x84];
    int i;

    if (!query) { /* ASSERT "PsmCgi_GetValue" 0x699 */ return PSM_CGI_VALUE_INVALID; }
    if (psm_cgi_get_query_string(query, "value", name, 0x80) != 0) {
        /* log "warning: notfound value parameter" */
        return PSM_CGI_VALUE_INVALID;
    }
    for (i = 0; i < 194; i++)
        if (strcmp(name, psm_value_table[i].name) == 0)
            return (int)psm_value_table[i].value;
    return PSM_CGI_VALUE_INVALID;
}

/* VA 0x36F28 (原 FUN_00036f28)，日志名 PsmCgi_GetValue2 —— "value2" → 数值码
 * 132B 栈缓冲，311 项表 @0x6C370/0x6C374。
 * 返回: 0x137=参数不存在 / 0x138=未命中表 / 其它=值码。*/
static int psm_cgi_get_value2(const char *query)
{
    char name[0x84];
    int i;

    if (!query) { /* ASSERT "PsmCgi_GetValue2" 0x6B0 */ return PSM_CGI_VALUE2_INVALID; }
    if (psm_cgi_get_query_string(query, "value2", name, 0x80) == 8)
        return PSM_CGI_VALUE2_ABSENT;
    for (i = 0; i < 311; i++)
        if (strcmp(name, psm_value2_table[i].name) == 0)
            return (int)psm_value2_table[i].value;
    /* log "PsmCgi_SearchValue2Tbl" 0x789 "warning: unknown value2 parameter" */
    return PSM_CGI_VALUE2_INVALID;
}

/* VA 0x303C8 (原 FUN_000303c8)，日志名 PsmCom_CgiQuery2NetType ——
 * "type=" 的名字直接在 NetType 表按名匹配 → NetType 0..0xED。
 * 注意与 PsmCgi_GetType 是两张不同表: 本表 238 项、值=内部命名空间。
 * 特例: NetType 5 ("hispeedrec") 折叠为 0（与 videoquality 共享值表）。*/
static int psm_com_cgi_query2nettype(const char *query)
{
    char name[0x1F];
    int i;

    if (!query) { /* ASSERT "PsmCom_CgiQuery2NetType" 0x9FA */ return -1; }
    if (psm_cgi_get_query_string(query, "type", name, sizeof(name)) != 0) {
        /* log "warning: notfound type parameter" */
        return -1;
    }
    /* 原码从表尾(0xED)向前扫到 0 —— 语义等价于正序全表匹配 */
    for (i = 0xED; i >= 0; i--) {
        if (psm_nettype_table[i].name == NULL) continue;
        if (strcmp(psm_nettype_table[i].name, name) == 0)
            return (i == 5) ? 0 : i;             /* hispeedrec → NetType 0 */
    }
    return -1;
}

/* VA 0x30524 (原 FUN_00030524)，日志名 PsmCom_CgiQuery2NetTypeValue ——
 * "type"+"value" 一并解析为 (NetType, NetValue)。value 必须命中该 NetType
 * 的值串表(FUN_000304C4 序号匹配)，否则 -1。三组特例同 psm_nettype_value_get。*/
static int psm_com_cgi_query2nettypevalue(const char *query,
                                          int *nettype, int *netvalue)
{
    char tname[0x1F], vname[0x80];
    int i, v;

    if (!query) { /* ASSERT "PsmCom_CgiQuery2NetTypeValue" 0xA20 */ return -1; }
    if (psm_cgi_get_query_string(query, "type",  tname, sizeof(tname)) != 0) {
        /* log "warning: notfound type parameter" */
        return -1;
    }
    if (psm_cgi_get_query_string(query, "value", vname, 0x80) != 0) {
        /* log "warning: notfound value parameter" */
        return -1;
    }
    /* 原码从表尾向表头扫（等价于全表匹配）*/
    for (i = 0xED; i >= 0; i--) {
        const psm_nettype_desc_t *nt = &psm_nettype_table[i];
        if (nt->name == NULL) continue;
        if (strcmp(nt->name, tname) != 0) continue;
        v = psm_value_index_lookup(nt->vals, vname);        /* VA 0x304C4: strcmp 序号 */
        if (v == -1) continue;
        if (i == 5) { i = 0; }                              /* hispeedrec 折叠 */
        else if (v == 3 && i == 0xC2) { v = 0; }            /* current_sd 槽位修正 */
        else if (v == 0x12 && i == 99) { v = 1; }           /* aspect_pictsize 槽位修正 */
        *nettype = i; *netvalue = v;
        return 0;
    }
    /* log "warning: notfound value parameter" */
    return -1;
}

/* VA 0x30348 (原 FUN_00030348) —— NetType+值序号 → 值串（应答 XML 用）。
 * 越界防线: nettype>0xED 或 序号≥nvals → 返回 ""（空串）。*/
static const char *psm_nettype_value_get(uint32_t nettype, uint32_t index)
{
    if (nettype == 0xC2 && index == 0) index = 3;           /* 特例同上 */
    else if (nettype == 99 && index == 1) index = 0x12;
    else if (nettype > 0xED) return "";
    if (index < psm_nettype_table[nettype].nvals)
        return psm_nettype_table[nettype].vals[index];
    return "";
}

/* VA 0x32158 (原 FUN_00032158) —— NetType → 内部枚举名（调试日志用）。
 * 0x66B70 起 238 项 char* 指针表（与 NetType 表同序，词汇为
 * NET_DATA_SETTING_TYPE_* 枚举名，如 [0]="NET_DATA_SETTING_TYPE_RECMODE"）。*/
static const char *psm_nettype_enum_name(uint32_t nettype)
{
    static const char *const names[238];      /* VA 0x66B70 */
    if (nettype < 0xED) return names[nettype];
    return "UNKNOWN_TYPE";
}

/* VA 0x48408 (原 FUN_00048408) —— 状态门（拍摄/回放等模式判定）。
 * (DAT_0x92579 ? FUN_000482BC() : DAT_0x95014) & 0xC0 == 0x40。
 * mode=1 的 value 形态与 0x94/0x95 双路径选择都由它决定。*/
static bool psm_state_gate(void);

/* ============================================================================
 * §7 应答回写通路（488B 内联 / SysV shm / X-Sendfile + XML 错误体）
 * ============================================================================
 */

/* VA 0x16B04 (原 FUN_00016b04)，日志名 Psm_CreateReplyMsgToCgi ——
 * 组装 488B 应答帧：len<0x1C1 → 内联(type 0)；否则把数据拷进新建 shm
 * (VA 0x2F57C Psm_SharedMemCopy: 轮询 5 个固定 key，>3s 未释放的先 IPC_RMID)
 * → type 1 + shm id。*/
static void psm_create_reply_msg_to_cgi(uint32_t evt, uint32_t req_id,
                                        const void *data, uint32_t len,
                                        psm_cgi_response_t *out)
{
    memset(out, 0, PSM_CGI_MSG_SIZE);
    out->evt  = evt;                       /* 回显 0x6000 */
    out->type = 1;                         /* 应答标记 */
    out->req_id = req_id;
    out->result  = 0;
    if (len < PSM_CGI_INLINE_MAX) {
        out->resp_type = PSM_CGI_RESP_INLINE;
        out->resp_arg.len = len;
        memcpy(out->payload.data, data, len);
        return;
    }
    int shm_id = psm_shared_mem_copy2(data, 0, len);       /* VA 0x2F57C */
    if (shm_id == -1) {
        /* ASSERT 0x88 */ out->result = 1;                /* 内部失败 → err */
        return;
    }
    out->resp_type = PSM_CGI_RESP_SHM;
    out->resp_arg.len = len;
    out->payload.shm_id = shm_id;
}

/* VA 0x16BFC (原 FUN_00016bfc)，日志名 Psm_SendReplyMsgToCgi ——
 * 组帧 + 释放数据缓冲 + 入队写回 CGI socket。*/
static void psm_send_reply_msg_to_cgi(uint32_t evt, uint32_t req_id, int sock,
                                      const void *data, int len)
{
    psm_cgi_response_t msg;
    if (data == NULL && len != 0) {
        /* ASSERT "Psm_SendReplyMsgToCgi" 0x58（原码: 1-data 指针合法性判）*/
        return;
    }
    psm_create_reply_msg_to_cgi(evt, req_id, data, len, &msg);
    if (data) psm_free(data);                              /* VA 0x2F3F0 */
    psm_req_sndqueue_add(sock, &msg);
}

/* VA 0x44B70 (原 FUN_00044b70)，日志名 PsmReq_SndQueueAdd ——
 * 504B 节点 {sock, 488B msg, next} 挂入发送队列(.bss 0x94DCC)，
 * 由主循环写回 socket。这是 psm→cam.fcgi 的唯一出口。*/
static int psm_req_sndqueue_add(int sock, const void *msg488)
{
    struct snd_node { int32_t sock; uint8_t msg[PSM_CGI_MSG_SIZE];
                      struct snd_node *next; } *node, *tail;
    if (!msg488) { /* ASSERT "PsmReq_SndQueueAdd" 0x1F */ return 2; }
    node = psm_alloc(sizeof *node + 8);                    /* VA 0x2F370(0x1F8) */
    if (!node)   { /* ASSERT 0x23 */ return 3; }
    memset(node, 0, 0x1F8);
    node->sock = sock;
    memcpy(node->msg, msg488, PSM_CGI_MSG_SIZE);
    /* 尾插全局队列 */
    return 0;
}

/* VA 0x2F470 (原 FUN_0002f470)，日志名 Psm_SharedMemGet ——
 * POST 0x601e 应答用: 区域 3 → shmget(key 0xD, size)；区域 4 → key 0xE。*/
static int psm_shared_mem_get(int area, size_t size)
{
    key_t key = (area == 3) ? 0xD : (area == 4) ? 0xE : -1;
    if (key == -1) { /* ASSERT "Psm_SharedMemGet" 0x88 */ return -1; }
    int id = shmget(key, size, 0600);
    if (id == -1) { /* ASSERT 0x93 */ return -1; }
    return id;
}

/* VA 0x301EC (原 FUN_000301ec)，日志名 PsmCom_CgiSendError ——
 * CGI 层错误码 → XML 结果体 → 488B 应答写回。
 *   ret 1/3/4 → err_critical(2)   ret 2 → err_param(3)
 *   ret 5     → err_busy(1)       ret 6 → err_already_connected(7)
 *   其它     → ASSERT（仍按 err_critical 发送）*/
static void psm_com_cgi_send_error(int ret, uint32_t req_id, int sock)
{
    int xml_code;
    if (ret == 0) {
        /* log "PsmCom_CgiSendError" 0x9A4 —— 0 也走一次（原码如此）*/
        return;
    }
    switch (ret) {
    case PSM_CGI_ERR_PARAM: xml_code = 3;  break;
    case PSM_CGI_ERR_BUSY:  xml_code = 1;  break;
    case PSM_CGI_ERR_KICK:  xml_code = 7;  break;
    case PSM_CGI_ERR_INTERNAL:
    case PSM_CGI_ERR_EVPACK:
    case PSM_CGI_ERR_CREATE:
    default:               xml_code = 2;  break;      /* ASSERT 0x9BB */
    }
    char *body; int body_len;
    psm_xml_get_result_body(xml_code, &body, &body_len);
    psm_send_reply_msg_to_cgi(PSM_CGI_EVT_GET, req_id, sock, body, body_len);
}

/* VA 0x30184 (原 FUN_00030184) —— 内部 result 码 → XML 结果体（异步应答路径）。
 * 62 字节映射表 @0x6210C: 0→ok; 1..16→err_critical; 17→err_sysytem_error;
 * 18→err_param; 19→err_busy; 20→err_media; 21→err_noremain; 22→err_protected;
 * 25→err_reject; 26→err_full_data; 34→err_already_connected; 50/51→
 * wifi_reset/ok_under_research; …（完整 62 项见 dump 注释）*/
static void psm_com_cgi_send_result(int result, uint32_t req_id, int sock)
{
    static const uint8_t map[62] = {           /* VA 0x6210C */
        0,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,2,14,3,1,10,12,4,2,2,5,9,13,2,
        19,20,21,22,23,7,11,24,25,26,27,18,15,17,28,2,2,2,2,2,2,29,30,
        16,31,32,33,34,2,35,36,37,38 };
    char *body; int body_len;
    uint8_t xml_code = (result < 0x3E) ? map[result] : 2;
    psm_xml_get_result_body(xml_code, &body, &body_len);
    psm_send_reply_msg_to_cgi(PSM_CGI_EVT_GET, req_id, sock, body, body_len);
}

/* VA 0x524B0 (原 FUN_000524b0)，日志名 PsmXml_getResultBody ——
 * 错误/简单应答体（asprintf 分配，含 FCGI 头!）:
 *   "Content-Type: text/xml\r\n\r\n"
 *   "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\r\n"
 *   "<camrply><result>%s</result></camrply>"
 * %s 来自 psm_xml_get_param_str()（VA 0x338C8, 0..0xF4 的结果词表:
 *   0 ok / 1 err_busy / 2 err_critical / 3 err_param / 4 err_protected /
 *   5 err_reject / 6 wait / 7 err_already_connected / 8 error /
 *   9 err_full_data / 10 err_media / 11 err_no_data / 12 err_noremain /
 *   13 ok_no_need / 14 err_sysytem_error / 15 err_non_support /
 *   17 err_lens_error / 19 err_temperature / 22 err_battery / …）。*/
static bool psm_xml_get_result_body(int xml_code, char **out_body, int *out_len)
{
    if (xml_code > 0x26) { /* ASSERT "PsmXml_getResultBody" 0x138 */ return true; }
    const char *word = psm_xml_get_param_str(xml_code);     /* VA 0x338C8 */
    if (!word)        { /* ASSERT 0x13D */ return true; }
    *out_len = asprintf(out_body,
        "Content-Type: text/xml\r\n\r\n<?xml version=\"1.0\" "
        "encoding=\"UTF-8\"?>\r\n<camrply><result>%s</result></camrply>", word);
    if (*out_len == -1) *out_body = NULL;
    return *out_len == -1;
}

/* ============================================================================
 * 附: 事件包基建（CGI 处理器全部经它走异步应答）
 * ============================================================================
 */

/* VA 0x44ADC (原 FUN_00044adc) —— evtpack 创建（memset 0x3E0 后填字段）*/
static int psm_evtpack_create(psm_evtpack_t *pack, uint32_t pack_type,
                              const void *req488, int cgi_sock,
                              psm_evtpack_cb_t cb, void *cb_arg)
{
    if (!pack || !req488) return 2;
    memset(pack, 0, 0x3E0);
    memcpy(pack->req, req488, 0x1E8);        /* 原请求帧做上下文 */
    pack->pack_type = pack_type;             /* +0x1E8 内部命令码 */
    pack->int_req_id = 0;                     /* +0x1EC */
    pack->cgi_sock   = cgi_sock;              /* +0x3D8 */
    pack->cb         = cb;                    /* +0x3D0 */
    pack->cb_arg     = cb_arg;                /* +0x3D4 */
    return 0;
}

/* VA 0x44808 (原 FUN_00044808)，日志名 PsmReq_EvtpackSend ——
 * 打流水号 → 内部消息(=pack+0x1E8 的 488B)经内部 socket 发送 → pack 入活动表。
 * 调用形态: psm_req_evtpack_send(psm_com_unix_socket_get(0), pack)。*/
static int psm_req_evtpack_send(int sock, psm_evtpack_t *pack)
{
    if (!pack) { /* ASSERT "PsmReq_EvtpackSend" 0x26 */ return 1; }
    pack->int_req_id = psm_com_next_req_id();            /* +0x1F0 = 0x94608 自增 */
    psm_req_evt_send(sock, &pack->pack_type);            /* VA 0x4465C → SndQueueAdd */
    psm_req_active_evtpack_add(pack);                   /* VA 0x44750: 拷贝 0x3E0 挂链 */
    return 0;
}

/* VA 0x44934 (原 FUN_00044934)，日志名 PsmReq_EvtRsv —— 主控侧应答回配：
 * 在活动表按 (应答 evt == pack_type, 应答 +0x08 == 流水号) 找包；
 * 应答 type==1 → 调 pack->cb(应答, 内部消息, pack, cgi_sock)（CGI XML 生成）；
 * 应答 type==2 → 调 pack->cb_arg；未命中 → ASSERT "Evtpack not found"。
 * cgi 侧处理器的回调最终都收敛到 psm_send_reply_msg_to_cgi()。*/
static int psm_req_evt_rsv(uint32_t reply488[122]);

/* ============================================================================
 * 本文件重建结束。236 个 type 处理器的逐项清点与代表性实现见 psm_handlers.c；
 * 前端 cam.fcgi 全链见 cam_fcgi.c；客户端视角的完整 API 见 psm_api_reference.md。
 * ============================================================================
 */
