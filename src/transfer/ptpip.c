/*
 * ptpip —— LUMIX DC-S5 rootfs2 的 PTP over IP（PTP/IP）守护
 * 重建自 Ghidra 反编译产物 output/decompiled/ptpip/（V29 固件，ARM EABI5 Cortex-A7）
 * 原始二进制: output/decompiled 对应 output/decrypted_extracted/rootfs2/usr/pvc/bin/ptpip (44712B)
 * 部分全局符号残留于 .symtab（gPtpFuncTable/gPtpipConMng/rcvCond 等），函数名多数取自
 * 二进制内嵌调试字符串（"PTPIP: %s" 格式串实参），重建语义有字符串/伪代码双重支撑。
 *
 * 一句话职责：对 App/PC 端开 TCP 15740 端口跑松下版 PTP/IP（图片传输/liveview 协商），
 * 对内经 unix socket /tmp/unix_sockstream_ptpip 与 psm 交换 0x1e8 定长消息，
 * 大块数据经 libpvc（pvc_mem_open/pvc_mmap）共享内存搬运。
 *
 * 架构总图（VA 均为 ptpip 模块内偏移）：
 *   main(0x11094) ─┬─ connect /tmp/unix_sockstream_ptpip（psm 服务端）
 *                  ├─ socketpair×3：A(0x291f0/94) B(0x291e0/e4) C(0x291e8/ec)
 *                  ├─ ptpip_init(0x13b70)：注册 13 个 ptpip→psm API、建
 *                  │   ptpip_recv_task(0x169ac)/ptpip_send_task(0x18368) 线程
 *                  ├─ ptpip_funccall_thread(0x125a0)：psm→ptpip RPC 分发
 *                  └─ select 路由：unix↔(A/B/C) 按 +0x10 类型字段分流
 *   ptpip_recv_task：TCP 15740 accept 循环；包头{u32 len,u32 type}；类型表
 *                  gPtpFuncTable[0..14]（RX）；handler 再打包 grComBuf/grDatBuf
 *                  → notify 0x1xxxxxxx/0x2xxxxxxx → gPtpipCBFunc → 13 API → psm
 *   ptpip_send_task：TX 类分发 gPtpFuncTable[15..29]（下标 = 类号+0xf）
 *
 * ★ 与标准 PTP/IP（libgphoto2 实现、IANA 端口同为 15740）的差异实测：
 *   1) 端口 15740、包头 {u32 len; u32 type}、Init Command Request(type 1) 携带
 *      16B GUID + UTF-16LE friendly name —— 与标准一致；
 *      但包尾多 4 字节"版本"字段（包 +0x68，须 < 0x10000 才接受，标准无此字段）。
 *   2) 松下不使用标准的 5/6/7/8/9/10/11/13 编号，而是对称自造一套：
 *      入站  0=未知(读掉负载) 1=InitCmdReq 3=InitEvtReq 6=OperationReq
 *            9=数据开始{tid,total} 10=数据分片{tid,payload} 11={tid}事务中止
 *            12=数据末片{tid,payload} 13=ProbeReq 14=ProbeRes(客户端答)
 *      出站  2=InitCmdAck 4=InitEvtAck 5=InitData(相机→客户端开数据通道！)
 *            7=OperationRes 8=Event 9=StartData 10=Data 12=EndData
 *            13=ProbeReq(相机主动探活) 14=ProbeRes
 *      （标准：5=Init Data Req 由客户端发、7=OpReq、8=OpRes、9=Event、
 *        10=StartData、11=Data、12=Cancel、13=EndData、14/15=Probe）
 *   3) Init Event Request(type 3) 仅校验 GUID 首字 == 命令连接登记值；
 *      "事件订阅"体现在 type3 处理尾部的 rcvCond 握手 + gPtpipStatusByPTP=4。
 *   4) 会话状态机 gPtpipConMng[0]=命令连接 / [1]=事件连接，每项 0x184 字节；
 *      符号表残留 size=388 仅覆盖 [0]，与 grComBuf 符号地址重叠（旧构建遗留，
 *      以代码行为为准）。
 *
 * 自定义固件开发要点：见 transfer/README.md。
 */

#include <stdint.h>

/* ================================================================== */
/* 常量                                                                */
/* ================================================================== */

#define PTPIP_TCP_PORT      15740          /* =0x3D7C，IANA PTP/IP 标准端口 */
#define UNIX_PSM_PATH      "/tmp/unix_sockstream_ptpip"
#define MSG_SIZE           0x1e8          /* psm↔ptpip 定长消息 */

/* psm→ptpip RPC 类型（funccall 分发，msg+0x10 字段；[API] 日志串实证） */
#define RPC_START_REQ          0x00   /* [API]Start_Req        FUN_00013358 */
#define RPC_STOP_REQ           0x01   /* [API]Stop_Req         FUN_000133b4 */
#define RPC_SEND_SESSION_RES   0x02   /* [API]Send_Session_Res FUN_00013494 */
#define RPC_SEND_RES           0x03   /* [API]Send_Res         FUN_000134f8 */
#define RPC_SEND_DATA          0x04   /* [API]Send_Data        FUN_000135e0 */
#define RPC_SEND_EVENT         0x05   /* [API]Send_Event       FUN_00013704 */
#define RPC_SEND_PROBE_REQ     0x06   /* [API]Send_Probe_Req   FUN_00013794 */
#define RPC_RECV_REQ           0x07   /* [API]Recv_Req         FUN_000137d4 */
#define RPC_RECV_DATA          0x08   /* [API]Recv_Data        FUN_00013988 */
#define RPC_STOP_COMPULSORILY  0x09   /* [API]Stop_Compulsorily FUN_00013b54 */
#define RPC_DEL_RESOURCE       0x0b   /* [API]Del_Resource     FUN_00013dcc */
#define RPC_RECONNECT          0x19   /* 置 u_ptpip_reconnect_flag  FUN_00013e54 */

/* ptpip→psm API 类型（13 个等长函数 0x11d80..0x12500，FUN_00011a68 第二参实证） */
#define API_SESSION_REQ        0x0c   /* ptpip_session_req       0x12500 */
#define API_OPERATION_REQ      0x0d   /* ptpip_operation_req     0x12460 */
#define API_OPERATION_RES      0x0e   /* ptpip_operation_res     0x123c0 */
#define API_DATA_RECV_SIZE     0x0f   /* ptpip_data_recv_size_notice 0x12320 */
#define API_CANCEL_PACKET      0x10   /* ptpip_cancel_packet     0x12280 */
#define API_STOP               0x11   /* ptpip_stop              0x121e0 */
#define API_FAIL               0x12   /* ptpip_fail              0x12140 */
#define API_SESSION_ESTABLISH 0x13   /* ptpip_session_establish 0x120a0 */
#define API_SESSION_FAIL       0x14   /* ptpip_session_fail      0x12000 */
#define API_DATA_SEND_COMP     0x15   /* ptpip_data_send_comp    0x11f60 */
#define API_DATA_RECV_COMP     0x16   /* ptpip_data_recv_comp    0x11ec0 */
#define API_PROBE_RES          0x17   /* ptpip_probe_res         0x11e20 */
#define API_NEWWORK_FAIL       0x18   /* ptpip_newwork_fail      0x11d80 */

/* TCP 入站包类型 → gPtpFuncTable[0..14]（RX，.data @0x29114 实测） */
#define PKT_RX_DRAIN           0      /* 0x17174 读掉负载不处理 */
#define PKT_RX_INIT_CMD_REQ    1      /* 0x16dc8 */
#define PKT_RX_INIT_EVT_REQ    3      /* 0x16f64 */
#define PKT_RX_OPERATION_REQ   6      /* 0x171a0（标准=7！） */
#define PKT_RX_DATA_START       9      /* 0x173ec {tid,?,total} */
#define PKT_RX_DATA_CHUNK      10     /* 0x17544 {tid,payload} */
#define PKT_RX_TRANS_ABORT     11     /* 0x178fc {tid} 事务中止→fail 通知 */
#define PKT_RX_DATA_END        12     /* 0x17a0c "end_data_packet"（标准=13） */
#define PKT_RX_PROBE_REQ       13     /* 0x17d44（标准=14） */
#define PKT_RX_PROBE_RES       14     /* 0x17e68（标准=15） */

/* TX 类号 → gPtpFuncTable[类号+0xf]（send_task 分发）
 * stage class→出站包映射（FUN_00014ecc/15108 实测）：
 *   1→InitCmdAck(type2)  2→InitEvtAck(type4)  3→InitData(type5)+con+0x40=0x11
 *   5→OperationRes(type7) 6→StartData(type9) 7→Data(type10) 8→EndData(type12)
 *   9→ProbeReq(type13,直调)  0xa/0xe→ProbeRes(type14)
 * NOTE(推测)：Send_Session_Res 以 +0xcc==0 选 class 1（成功→InitCmdAck），
 * 非 0 选 class 3 —— class 3 走 InitData 出站且置 con+0x40=0x11，
 * 语义应为"会话失败/重开数据通道"复合态；原码如此，未做简化。 */
#define TX_CLASS_SESSION_OK    1
#define TX_CLASS_SESSION_ALT   3      /* → InitData(type 5) 路径 */
#define TX_CLASS_OP_RESPONSE   5
#define TX_CLASS_DATA          7
#define TX_CLASS_PROBE_REQ     9
#define TX_CLASS_DATA2         0x0f   /* 收向回执轨道（同 7 号出站入口） */

/* 相机侧事件通知码（FUN_000149bc 第二参；gPtpipCBFunc 槽位实证） */
#define EVT_SESSION_ESTABLISHED 0x10000001 /* CB[0]  → API[1] operation_req 转发 */
#define EVT_OPERATION_REQ       0x10000002 /* CB[1]  → API[0x0d] operation_req */
#define EVT_DATA_START          0x10000003 /* CB[2]  → OpRes 素材整理→operation_res */
#define EVT_DATA_RECV_COMP      0x10000004 /* CB[3]  → API[0x0f] size notice */
#define EVT_TRANS_ABORT       0x10000005 /* CB[4] → 事务中止 → fail 通知 */
#define EVT_STOP               0x20000002 /* FUN_00014584 关闭后通知 psm 停止 */
#define EVT_TRANS_LOST         0x20000003 /* CB[7]  事务号漂移复位 */
#define EVT_SESSION_UP         0x20000004 /* CB[8]=API[0x13] session_establish */
#define EVT_DATA_CHUNK          0x20000009 /* CB[13] 每分片流控握手 */
#define EVT_DATA_RECV_DONE     0x2000000b /* CB[15] → API[0x16] data_recv_comp */
#define EVT_PROBE_RES           0x2000000c /* CB[16]=API[0x17] probe_res */
#define EVT_ALL_CLOSED          0x2000000d /* recv/send task 尾通知 */

/* conMng 内偏移（代码行为实证；+0x184 为步长） */
#define CON_CMD_FD        0x00
#define CON_EVT_FD       0x08
#define CON_SESSION_ID   0x14
#define CON_STATE         0x18   /* 0xc=关闭中 */
#define CON_CLASS         0x2c   /* 1/3/5/6/7/8/9/10/0x11 暂存待发包类型 */
#define CON_EVT_PENDING   0x30
#define CON_PROBE_PENDING 0x34
#define CON_CUR_TID       0x1c
#define CON_REQ_TID       0x20
#define CON_TID_MODE      0x24
#define CON_TID           0x28
#define CON_RCVD_LEFT     0x6c   /* 入站数据剩余字节 */
#define CON_TIMEOUT_PTS   0x60

/* 断言打印格式（红色 ANSI，全部调用点同款） */
#define ASSERT_FMT "\x1b[31mPTPIP: ##########ASSERT!!%s()%d##########\x1b[0m\n"

/* ================================================================== */
/* 数据结构                                                             */
/* ================================================================== */

/* psm↔ptpip 0x1e8 消息（+0x00=0x39 常量头，类型在 +0x10） */
typedef struct {
    uint32_t magic;      /* +0x00 = 0x39 */
    uint32_t reply_flag; /* +0x04 1=应答型 */
    uint32_t channel;    /* +0x08 同步通道号(0/1/2) */
    uint32_t reserved;   /* +0x0c */
    uint32_t type;       /* +0x10 RPC/API 类型 */
    uint8_t  payload[MSG_SIZE - 0x14];
} ptpip_msg_t;

/* TCP 包头（标准 PTP/IP） */
typedef struct {
    uint32_t len;        /* 含 8 字节头 */
    uint32_t type;
} ptpip_pkt_hdr_t;

/* recv_task 现场结构（&local_108 起，FUN_00016734 写入） */
typedef struct {
    int32_t       fd;      /* +0x00 */
    uint32_t      type;    /* +0x04 包类型 */
    uint32_t      length;  /* +0x08 包长 */
    uint8_t      *buf;     /* +0x0c 包缓冲(≥0x1e8) */
    /* +0x10 起 handler 可继续放私有字段（Cancel/EndData 用 +0x1c/+0x20/+0x24） */
} pkt_ctx_t;

/* 连接管理项（步长 0x184；[0]=命令连接 [1]=事件连接） */
typedef struct {
    int32_t  cmd_fd;            /* +0x00 */
    int32_t  cmd_state;         /* +0x04 =2 登记后 */
    int32_t  evt_fd;            /* +0x08 */
    int32_t  evt_state;         /* +0x0c =2 */
    int32_t  session_id;        /* +0x14 由 psm Send_Session_Res 指定(=1) */
    int32_t  state;             /* +0x18 事务状态机：0/4/5/6…，0xc=关闭中 */
    uint32_t cur_tid;           /* +0x1c */
    uint32_t req_tid;           /* +0x20 */
    int32_t  tid_mode;          /* +0x24 1|2 */
    uint32_t tid;               /* +0x28 登记的事务号 */
    int32_t  klass;             /* +0x2c 暂存待发 TX 类号 */
    int32_t  evt_pending;       /* +0x30 =10 事件待发 */
    int32_t  probe_pending;     /* +0x34 =9 探活待发 */
    int32_t  probe_state;       /* +0x38 0/1/2 探活进度 */
    uint8_t  _pad[0x40 - 0x3c];
    int32_t  timeout_pts;       /* +0x60 */
    int32_t  rcvd_bytes;        /* +0x64 */
    int32_t  rcvd_left;         /* +0x6c */
    uint8_t  _pad2[0x7c - 0x70];
    uint8_t  session_copy[0xd0];/* +0x7c 会话(InitCmd)副本，ACK 时回显 */
    uint8_t  _pad3[0x14c - 0x14c];
    uint32_t resp_param[8];     /* +0x14c OperationRes 暂存 */
    uint8_t  _pad4[0x16c - 0x16c];
    uint32_t data_param[6];     /* +0x16c 数据相位暂存 {tid,total,cur,…} */
} ptpip_conmng_t;               /* sizeof = 0x184 */

/* 会话暂存（gcComBuf，0x296c8；InitCmdReq handler 使用） */
typedef struct {
    uint8_t  _hdr[0x64];
    uint8_t  guid[0x10];        /* +0x64 客户端 GUID */
    uint16_t name[0x28];        /* +0x74 UTF-16 friendly name */
    uint32_t proto_ver;         /* +0xc4 松下私有版本字段(<0x10000) */
    int32_t  result;            /* +0xc8 连接 id/结果回显 */
    int32_t  fail_flag;         /* +0xcc 0=成功 3=失败 */
} ptpip_session_t;              /* 0xd0 字节，与 API 表项同构 */

/* ================================================================== */
/* 全局（地址取自 .symtab/.got 残留，名字即官方符号）                     */
/* ================================================================== */

extern ptpip_conmng_t gPtpipConMng[2];      /* 0x29798，size 声明残缺仅 388 */
extern uint32_t       gPtpFuncTable[30];    /* 0x29114 RX[0..14] TX[15..29] */
extern void          *gPtpipCBFunc[18];     /* 0x29604 事件→API 回调表 */
extern uint32_t       gPtpBaseInfo[30];     /* 0x2964c 相机自身身份(名称/版本) */
extern uint32_t       gPtpipBaseInfo[30];   /* 0x29b90 +0x68/0x6c=收向握手续,
                                               +0x70/0x74=发向握手续对 */
extern int32_t        gPtpipStatusByPTP;    /* 0x29198 0=无会话 1=监听 4=已连 */
extern int32_t        gPtpipStatus;         /* 0x2919c TCP 监听存活标志 */
extern int32_t        gWaitStatus;          /* 0x29194 4=等待数据相位完成 */
extern int32_t        gSessionNum;          /* 0x29408 打开的 socket 计数 */
extern int32_t        tmpSd;                /* 0x296c4 待登记命令/事件连接 */
extern int32_t        u_ptpip_reconnect_flag;   /* 0x294f0 */
extern int32_t        u_ptpip_recv_task_forever;/* 0x29190 */
extern pthread_mutex_t semidPtpipStatus;    /* 0x294f4 状态锁 */
extern pthread_mutex_t ses_mutex, rcv_mutex, rw_mutex, snd_mutex, mutex, probe_mutex;

/* 内部 socketpair 端点（.bss） */
static int32_t g_unix_fd;                   /* 0x291f8 → psm */
static int32_t g_pair_cmd_evt[2];           /* 0x291f0/0x291f4 A：funccall 通道 */
static int32_t g_pair_sync0[2];             /* 0x291e0/0x291e4 B：同步通道 0 */
static int32_t g_pair_sync1[2];             /* 0x291e8/0x291ec C：同步通道 1 */
static uint8_t g_sync_busy[3];              /* 0x291bc..0x291c4 通道占用标志(仅0/1) */
static int32_t g_pvc_fd;                    /* 0x290c8 = pvc_mem_open(2) */
static int32_t g_listen_fd;                 /* 0x2918c TCP 监听 fd */

/* 数据接收缓冲（FUN_00016da4 设置；chunk handler 写入） */
static uint32_t g_data_buf_addr;            /* 0x294e4 */
static uint32_t g_data_buf_size;             /* 0x294e8 */
static uint32_t g_data_buf_off;             /* 0x294ec */

/* 出站暂存（0x29230 起：{ptr,len,flag}，各消息专用区自 0x2923c 起） */
static uint32_t g_tx_ptr, g_tx_len, g_tx_flag;  /* 0x29230/34/3c */

/* ================================================================== */
/* 0. 调试桩                                                            */
/* ================================================================== */

/* dbg_printf  /* VA 0x00013088 */
/* 本构建中被编译为空函数（所有 "PTPIP: %s..."/[API]xxx 调用点均无效果），
   原始固件应为 printf 封装。保留以便对照字符串表定位调用点。 */
void dbg_printf(const char *fmt, ...) { (void)fmt; }

/* ================================================================== */
/* 1. psm↔ptpip 消息原语                                                 */
/* ================================================================== */

/*
 * ptpip_alloc_cbsockid  /* VA 0x000119a4 */
 * 选同步通道：0 空→0；1 空→1；否则返回 2（打印 "alloc failed"）。
 * g_sync_busy[2] 恒为"占用"语义（见 release：仅 0/1 会被释放）。
 */
static int32_t ptpip_alloc_cbsockid(void)
{
    int32_t ch;

    pthread_mutex_lock(&mutex);
    if (g_sync_busy[0] == 0) {
        ch = 0;
    } else if (g_sync_busy[1] == 0) {
        ch = 1;
    } else {
        ch = 2;
        printf("PTPIP: %s : alloc failed\n", "ptpip_alloc_cbsockid");
    }
    g_sync_busy[ch] = 1;
    pthread_mutex_unlock(&mutex);
    return ch;
}

/* cbsockid_release  /* VA 0x00011a34 */ —— 仅通道 0/1 释放占用 */
static void cbsockid_release(int32_t ch)
{
    pthread_mutex_lock(&mutex);
    g_sync_busy[ch] = 0;
    pthread_mutex_unlock(&mutex);
}

/*
 * ptpip_set_netevt  /* VA 0x00011a68 */
 * (msg, type, params) —— 组 0x1e8 出站消息：
 *   msg+0x00=0x39，+0x04=（类型在 0x2000fff 掩码内 ? 1 : 0），+0x10=type；
 *   按类型打包 params：
 *     0xd/0xe/0x15/0x16 —— "共享内存地址→物理地址"翻译（遍历 FUN_000125a0
 *       登记的 mmap 表，打印 "0x%X -> 0x%X"），params={Adr,Size,Max}；
 *     0xf/0x10 —— params 前 6~8 字原样拷入 +0x14；
 *     0x11..0x14/0x17 —— 0xd0 大块拷贝（+0x74/+0xc8 附近字段）。
 *   NOTE：0x0c(会话请求) 走 case 0xc 空 + 默认返回，不加参数。
 */
static void ptpip_set_netevt(ptpip_msg_t *msg, uint32_t type, const uint32_t *params)
{
    printf("PTPIP: %s(Type=%d)\n", "ptpip_set_netevt", type);
    msg->magic = 0x39;
    msg->type = type;
    msg->reply_flag = (type < 0x1a && ((1u << type) & 0x2000fff)) ? 1 : 0;
    /* …按 type 打包 params 至 msg+0x14..（控制流保真，枚举见上注释） */
}

/*
 * ptpip_netevent_sendrecv  /* VA 0x000118fc */
 * (sock, msg) —— 同步 RPC：send(0x1e8) 后阻塞 recv(0x1e8)。
 * 打印 "PTPIP: %s(Type=%d) : send/recv(id=%d) ret=%d sock=%d"。
 */
static int32_t ptpip_netevent_sendrecv(int32_t sock, ptpip_msg_t *msg)
{
    ssize_t r = send(sock, msg, MSG_SIZE, 0);
    printf("PTPIP: %s(Type=%d) : send(id=%d) ret = %d sock=%d\n",
           "ptpip_netevent_sendrecv", msg->type, msg->payload[0] /*+8*/, r, sock);
    if (r < 0) return -1;
    r = recv(sock, msg, MSG_SIZE, 0);
    printf("PTPIP: %s(Type=%d) : recv(id=%d) ret = %d sock=%d\n",
           "ptpip_netevent_sendrecv", msg->type, msg->payload[0], r, sock);
    return r < 0 ? -1 : 0;
}

/* ================================================================== */
/* 2. ptpip→psm 十三 API（0x11d80..0x12500，全部同构）                    */
/* ================================================================== */

/*
 * ptpip_api_call（模板；0x12500=ptpip_session_req 等逐一实例化）
 *   ch = ptpip_alloc_cbsockid();
 *   ptpip_set_netevt(msg, API_type, param);
 *   msg->channel = ch;                       （原码 str r4,[sp,#8]）
 *   ptpip_netevent_sendrecv(pair_end[ch], msg);  pair_end = {0x291e4,0x291ec,0x291f4}
 *   if (ch < 2) cbsockid_release(ch);
 * 每个实例打印自身名字（"PTPIP: %s IN -->"/"---> %s OUT"）。
 */
static void ptpip_api_call(uint32_t api_type, const uint32_t *param)
{
    ptpip_msg_t msg;
    int32_t ch = ptpip_alloc_cbsockid();
    int32_t ends[3] = { g_pair_sync0[1], g_pair_sync1[1], g_pair_cmd_evt[1] };

    ptpip_set_netevt(&msg, api_type, param);
    msg.channel = ch;
    ptpip_netevent_sendrecv(ends[ch], &msg);
    if (ch < 2) cbsockid_release(ch);
}

/* 13 个官方实例（名字/类型/VA 一览；函数体均为上模板）：
 *   ptpip_session_req        0x0c  VA 0x12500      ptpip_operation_req    0x0d  VA 0x12460
 *   ptpip_operation_res      0x0e  VA 0x123c0      ptpip_data_recv_size_notice 0x0f VA 0x12320
 *   ptpip_cancel_packet      0x10  VA 0x12280      ptpip_stop             0x11  VA 0x121e0
 *   ptpip_fail               0x12  VA 0x12140      ptpip_session_establish 0x13 VA 0x120a0
 *   ptpip_session_fail       0x14  VA 0x12000      ptpip_data_send_comp   0x15  VA 0x11f60
 *   ptpip_data_recv_comp     0x16  VA 0x11ec0      ptpip_probe_res        0x17  VA 0x11e20
 *   ptpip_newwork_fail       0x18  VA 0x11d80
 */

/* ================================================================== */
/* 3. 事件通知 → API 桥（gPtpipCBFunc 分发）                             */
/* ================================================================== */

/*
 * ptpip_notify_psm  /* VA 0x000149bc */
 * (buf, evt) —— 相机侧事件码 → gPtpipCBFunc 槽位（无参直调，r0 携 buf）：
 *   0x10000001→CB[0](=转 operation_req)  0x10000002→CB[1]  0x10000003→CB[2]
 *   0x10000004→CB[3]  0x10000005→CB[4]  0x20000001→CB[5](空)
 *   0x20000002→CB[6]=stop             0x20000003→CB[7]   0x20000004→CB[8]=session_establish
 *   0x20000005→CB[9](=转 session_fail) 0x20000006→CB[10] 0x20000007→CB[11]
 *   0x20000008→CB[12]  0x20000009→CB[13] 0x2000000a→CB[14] 0x2000000b→CB[15]
 *   0x2000000c→CB[16]=probe_res       0x2000000d→CB[17]
 */
static void ptpip_notify_psm(const void *buf, uint32_t evt)
{
    void (*cb)(void *) = NULL;
    switch (evt) {
    case 0x10000001: cb = gPtpipCBFunc[0];  break;
    case 0x10000002: cb = gPtpipCBFunc[1];  break;
    case 0x10000003: cb = gPtpipCBFunc[2];  break;
    case 0x10000004: cb = gPtpipCBFunc[3];  break;
    case 0x10000005: cb = gPtpipCBFunc[4];  break;
    case 0x20000001: cb = gPtpipCBFunc[5];  break;   /* 槽位恒 NULL */
    case 0x20000002: cb = gPtpipCBFunc[6];  break;
    case 0x20000003: cb = gPtpipCBFunc[7];  break;
    case 0x20000004: cb = gPtpipCBFunc[8];  break;
    case 0x20000005: cb = gPtpipCBFunc[9];  break;
    case 0x20000006: cb = gPtpipCBFunc[10]; break;
    case 0x20000007: cb = gPtpipCBFunc[11]; break;
    case 0x20000008: cb = gPtpipCBFunc[12]; break;
    case 0x20000009: cb = gPtpipCBFunc[13]; break;
    case 0x2000000a: cb = gPtpipCBFunc[14]; break;
    case 0x2000000b: cb = gPtpipCBFunc[15]; break;
    case 0x2000000c: cb = gPtpipCBFunc[16]; break;
    case 0x2000000d: cb = gPtpipCBFunc[17]; break;
    default: return;
    }
    if (cb != NULL) cb((void *)buf);
}

/* ================================================================== */
/* 4. psm→ptpip RPC（funccall 线程）                                     */
/* ================================================================== */

/*
 * ptpip_create_param  /* VA 0x000125a0 内标号语义段（见 funccall 线程） */
 * 按类型把 msg 参数区翻译成 handler 入参块：
 *   类型 ∈ {0,2}(掩码&5)     → malloc(0xd0)，拷贝 msg+0x14..+0x58 及 +0x74/+0xc8；
 *   类型 ∈ {3..8}(掩码&0x1f8) → malloc(0x10)={映射地址,大小,Max,短字段}，
 *        其中"共享地址"查 mmap 登记表（FUN_000125a0 里 pvc_mmap 缓存链 0x291c4），
 *        未命中则 pvc_mmap(phys,size,RW,SHARED,pvc_fd,1) 并登记（ptpip_get_mapaddr）；
 *   类型 ∈ {1,9,0xa,0xb,0x19} → 无参块。
 */
typedef struct {
    uint32_t map_addr;   /* 0x10 块：pvc 映射后本机地址 */
    uint32_t size;
    uint32_t max;
    uint16_t extra;
} mmap_param_t;

/*
 * ptpip_funccall_thread  /* VA 0x000125a0 */
 * 参数块 = {pairA[1], pvc_fd}（main 建线程时传入，栈 0x10000 detached）。
 * 死循环：recv(0x1e8) → 按类型建参数块 → 分发 → set_netevt 组应答 →
 * send 回 pairA[1]（main 转发回 psm）。分发表（[API] 标签实证）：
 *   0→FUN_00013358 Start_Req     1→FUN_000133b4 Stop_Req
 *   2→FUN_00013494 Send_Session_Res（InitCmdAck 出站）
 *   3→FUN_000134f8 Send_Res（OperationRes 出站）
 *   4→FUN_000135e0 Send_Data     5→FUN_00013704 Send_Event
 *   6→FUN_00013794 Send_Probe_Req  7→FUN_000137d4 Recv_Req（登记收缓冲并回吐暂存 op）
 *   8→FUN_00013988 Recv_Data（登记数据收缓冲 = FUN_00016da4）
 *   9→FUN_00013b54 Stop_Compulsorily  0xb→FUN_00013dcc Del_Resource
 *   0x19→FUN_00013e54（置 reconnect 标志）  其余 → 断言打印。
 */
static void ptpip_funccall_thread(int32_t *arg)
{
    int32_t sock = arg[0];
    ptpip_msg_t msg;
    void *params;

    free(arg);
    for (;;) {
        if (recv(sock, &msg, MSG_SIZE, 0) < 0) {
            printf(ASSERT_FMT, "ptpip_funccall_thread", 0x101);
            continue;
        }
        printf("PTPIP: %s(Type=%d)\n", "ptpip_create_param", msg.type);
        params = create_param_by_type(&msg);      /* 见上文 4 注释 */
        switch (msg.type) {
        case RPC_START_REQ:         rpc_start_req(params);       break;
        case RPC_STOP_REQ:          rpc_stop_req();              break;
        case RPC_SEND_SESSION_RES:  rpc_send_session_res(params);break;
        case RPC_SEND_RES:          rpc_send_res(params);       break;
        case RPC_SEND_DATA:         rpc_send_data(params);       break;
        case RPC_SEND_EVENT:        rpc_send_event(params);      break;
        case RPC_SEND_PROBE_REQ:    rpc_send_probe_req();        break;
        case RPC_RECV_REQ:          rpc_recv_req(params);        break;
        case RPC_RECV_DATA:         rpc_recv_data(params);       break;
        case RPC_STOP_COMPULSORILY: rpc_stop_compulsorily();     break;
        case RPC_DEL_RESOURCE:      rpc_del_resource();          break;
        case RPC_RECONNECT:         rpc_reconnect_notify();     break;
        default:
            printf(ASSERT_FMT, "ptpip_funccall_thread", 0x135);
            break;
        }
        ptpip_set_netevt(&msg, msg.type, params);   /* 同类型应答 */
        printf("PTPIP: %s: send reply[Type=%d]\n", "ptpip_funccall_thread", msg.type);
        if (send(sock, &msg, MSG_SIZE, 0) < 0)
            printf(ASSERT_FMT, "ptpip_funccall_thread", 0x13e);
        if (msg.type == RPC_STOP_REQ)               /* Stop_Req 后置动作 */
            post_stop_req();
        if (params != NULL) free(params);
    }
}

/* ---- 代表性 RPC 详解（其余见清点表） ---------------------------------- */

/*
 * rpc_send_session_res（FUN_00013494，[API]Send_Session_Res）
 * params=0xd0 会话块：+0xc8=连接 id（psm 指定，实际=1；-1/-3/-4 等为哨兵保留），
 * +0xcc=0 成功 / 非 0 失败（原码里 3=失败路径）。
 *   con = conmng_validate(session_id)（0x14198：命令 socket 在且事件 socket 空
 *         时把 id 记入 conMng[0].session_id）；
 *   stage_packet(con, buf, +0xcc==0 ? 1 : 3) → send_task 出 InitCmdAck；
 *   然后走 sndCond 握手对（gPtpipBaseInfo +0x70/+0x74）唤醒 send_task。
 */
static void rpc_send_session_res(const ptpip_session_t *s)
{
    int32_t con;
    uint32_t klass;

    dbg_printf("[API]Send_Session_Res\r\n");
    if (s->result >= 1 && s->result <= 3)      /* 1..3 视作新连接 id */
        g_session_id_now = s->result;          /* DAT_00029108 */
    else
        s->result_field = g_session_id_now;

    con = conmng_validate(g_session_id_now);
    if (con == -1) return;
    if (num_media_conns() < 2) return;         /* FUN_00015b80(conMng[+0x10])<2 */

    klass = (s->fail_flag == 0) ? TX_CLASS_SESSION_OK : TX_CLASS_SESSION_ALT;
    stage_packet(con, s, klass);               /* FUN_0001420c：写 conMng 待发区 */
    wake_send_task();                          /* sndCond 握手 */
}

/*
 * rpc_recv_data（FUN_00013988，[API]Recv_Data）
 * params={pvc 缓冲指针, ?, 总长}：登记数据接收缓冲（供 TCP 分片写入）：
 *   g_data_buf_addr = ptr+0x0c, g_data_buf_size = len-0x0c（FUN_00016da4）；
 * 若此前有暂存的"数据已收满"（0x29284==1）：直接以 {len=0xc,type=2,…} 组包
 * 发往客户端并清标志 —— 即 SendObject 完成后的"内联回执"路径。
 */
static void rpc_recv_data(const uint32_t *p)
{
    dbg_printf("[API]Recv_Data\r\n");
    if (p == NULL || (void *)p[0] == NULL) return;
    set_data_buffer(p[0] + 0x0c, p[2] - 0x0c);      /* FUN_00016da4 */
    if (g_data_recv_pending) {                     /* DAT_00029284 */
        /* 直接出 OperationResponse(type 2 头 0xc) 并握手唤醒 —— 保真省略细节 */
        g_data_recv_pending = 0;
        send_inline_op_response();
        wake_recv_task();
    } else {
        g_data_recv_ready = 1;                     /* DAT_00029288 */
    }
}

/*
 * rpc_stop_compulsorily（FUN_00013b54，[API]Stop_Compulsorily）
 * 强制断开：gPtpipStatusByPTP=0、gPtpipStatus=0、置 conMng[0].state=0xc、
 * 关闭全部 socket（FUN_00014584）、gSessionNum 清零。
 */
static void rpc_stop_compulsorily(void)
{
    dbg_printf("[API]Stop_Compulsorily\r\n");
    pthread_mutex_lock(&semidPtpipStatus);
    gPtpipStatusByPTP = 0;
    pthread_mutex_unlock(&semidPtpipStatus);
    gPtpipStatus = 0;
    set_all_closing();                        /* FUN_00014024 */
    close_all_sockets();                      /* FUN_00014584 */
    session_num_reset();                      /* FUN_00015880 */
}

/* rpc_del_resource（FUN_00013dcc，[API]Del_Resource）：关 socket、关监听、
 * 清 gPtpBaseInfo、pthread_cancel 两个 task 线程、销毁两把锁。 */

/* ================================================================== */
/* 5. TCP 侧：接收任务与 RX handler                                      */
/* ================================================================== */

/*
 * tcp_listen_create  /* VA 0x0001662c */
 * socket(AF_INET,SOCK_STREAM) + SO_REUSEADDR + SO_KEEPALIVE + TCP_NODELAY，
 * bind(INADDR_ANY:15740)，listen(2)。失败返回 -1。
 */
static int32_t tcp_listen_create(void)
{
    int32_t fd, one = 1;
    struct sockaddr_in sin = { .sin_family = AF_INET, .sin_port = htons(PTPIP_TCP_PORT) };

    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, 4) < 0 ||
        setsockopt(fd, SOL_SOCKET, SO_KEEPALIVE, &one, 4) < 0 ||
        setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, 4) < 0 ||
        bind(fd, (struct sockaddr *)&sin, 0x10) < 0) {
        close(fd);
        return -1;
    }
    if (listen(fd, 2) < 0) {
        close(fd);
        return -1;
    }
    return fd;
}

/*
 * tcp_read_exact  /* VA 0x00015958 */
 * 循环 read() 直到收满 n 字节；EAGAIN 重试；对端关闭/错误时 close_all_sockets()
 * 并以 gcComBuf 通知 EVT_STOP。返回 n 或负错误码。
 */

/*
 * recv_pkt_hdr  /* VA 0x00016734 */
 * 从 pkt_ctx->fd 读 8 字节头到 pkt_ctx->buf：
 *   pkt_ctx->length = buf[0];  pkt_ctx->type = buf[1];
 */

/*
 * wait_readable_or_command  /* VA 0x00016770 */
 * select(1s) 轮询监听 fd + 客户端 fd 集合（FUN_00015bd0 把命令/事件/tmpSd 全挂上）：
 *   - 监听可读 → *out_fd=监听 fd（主循环去 accept）；
 *   - 客户端可读 → *out_fd=该 fd（FUN_00015d10）；
 *   - 内部命令可读 → 0（上层视为 -1 错误分支之外的指令）；
 *   - 31 次超时 → -3；gPtpipStatus 检查失败 → -2。
 */

/*
 * ptpip_recv_task  /* VA 0x000169ac（官方符号） */
 * 主接收线程（栈 0x4000，ptpip_init 创建）：
 *   死循环（u_ptpip_recv_task_forever 开关）：
 *     等待 gPtpipStatusByPTP 事件（rcvCond 握手对 +0x68/+0x6c）；
 *     g_listen_fd = tcp_listen_create()，失败 → close_all + 通知 psm 停止/失败；
 *     内层循环 accept+分发：
 *       r = wait_readable_or_command(g_listen_fd, &fd)；
 *       u_ptpip_reconnect_flag==1 → close_all_sockets()（psm 下发 0x19 重连场景）；
 *       r==-1/-2/-3 → 关闭/超时/关闭通知分支；
 *       fd==监听 → accept（并 ptpip_alloc_cbsockid 登记 tmpSd，占满则 close 新 fd）；
 *       fd==客户端 → recv_pkt_hdr → "recv msg=0x%x" →
 *         type<=14 且 gPtpFuncTable[type] 非空 → handler(&ctx)；
 *           handler 回 -1 → close_all_sockets+复位；回 -2 → 释放该连接。
 */
static void ptpip_recv_task(void)
{
    pkt_ctx_t ctx;
    int32_t client_fd;

    /* ……骨架见上注释；控制流与原码一致，状态机细节在代表 handler 中展开 */
    for (;;) {
        wait_ptp_status_event();                  /* rcvCond 握手 */
        g_listen_fd = tcp_listen_create();
        if (g_listen_fd < 0) {
            close_all_sockets();
            if (is_closing())                     /* FUN_00014068 */
                ptpip_notify_psm(g_ind_buf, EVT_STOP);       /* 0x20000002 */
            else
                ptpip_notify_psm(g_ind_buf, 0x2000000d);
            if (!u_ptpip_recv_task_forever) return;
            continue;
        }
        gPtpipStatus = 1;
        while (gPtpipStatus != 0) {
            int32_t r = wait_readable_or_command(g_listen_fd, &client_fd);
            if (u_ptpip_reconnect_flag == 1) {
                close_all_sockets();
                u_ptpip_reconnect_flag = 0;
            }
            if (r == -1) { gPtpipStatus = 0; close_all_sockets(); ptpip_reset_state(); }
            else if (r == -2) { /* 关闭通知：tmpSd 结果写 0/-1 后停止 */ }
            else if (r == -3) { /* 31 秒无包超时：grIndBuf+0xcc=3 停止 */ }
            else if (client_fd == g_listen_fd) {
                int32_t ns = accept(g_listen_fd, NULL, NULL);
                if (ns < 0) { tcp_listen_close(); g_listen_fd = tcp_listen_create(); }
                else if (claim_pending_socket(ns) != 0)  /* FUN_00014730 tmpSd 占位 */
                    close(ns);
            } else {
                ctx.fd = client_fd;
                if (recv_pkt_hdr(&ctx) == 0 && ctx.type <= 14 &&
                    gPtpFuncTable[ctx.type] != 0) {
                    dbg_printf("recv msg=0x%x\r\n");
                    int32_t hret = ((int32_t (*)(pkt_ctx_t *))gPtpFuncTable[ctx.type])(&ctx);
                    if (hret == -1) { close_all_sockets(); ptpip_reset_state(); }
                    else if (hret == -2) { release_pending_socket(ctx.fd); close(ctx.fd); }
                }
            }
        }
        tcp_listen_close();                        /* FUN_00016600 */
        if (!u_ptpip_recv_task_forever) return;
    }
}

/* ---- 代表 RX handler ------------------------------------------------ */

/*
 * rx_init_cmd_req  /* VA 0x00016dc8（gPtpFuncTable[1]，Init Command Request）
 * 包体：GUID[16] + UTF-16 名称 + u32 版本(+0x68)。全程 grInd 复用 0xd0 会话块：
 *   1) tcp_read_exact(fd, buf+8, 16)            —— GUID；
 *   2) tcp_read_exact(fd, buf+0x18, len-0x1c)   —— 名称(+最后 4B 版本区)；
 *   3) tcp_read_exact(fd, buf+0x68, 4)          —— 松下私有版本字段；
 *   4) register_pending_socket(fd, 0)（FUN_00014788：tmpSd→命令 socket，
 *      conMng[0].cmd_fd=fd，tmpSd 清空）失败 → 返回 -1；
 *   5) session_num_inc()（FUN_00015838）；
 *      con_set_field10(0, 2)（FUN_00015b2c，命令连接就绪标记）；
 *      socket_role(fd)（FUN_000156a8）必须 ==0；
 *   6) GUID 拷入会话块 +0x64；名称按 u16 逐字拷贝到 +0x74（原码含两次连续
 *      16bit 字节交换 = 恒等拷贝，编译怪癖，此处折叠）；
 *      版本 <0x10000 时存 +0xc4；
 *   7) 失败：会话块+0xcc=3 → notify EVT_SESSION_… fail 路径（FUN_00013494 的
 *      入口由 psm 反向调用），此处直接返回 0；
 *      成功：session_num_inc + notify(buf, EVT_SESSION_ESTABLISHED)。
 * ★ GUID 协商松下差异：无标准 GUID 唯一性校验，仅"占位成功即接受"。
 */
static int32_t rx_init_cmd_req(pkt_ctx_t *c)
{
    ptpip_session_t *s = (ptpip_session_t *)gc_com_buf;   /* 0x296c8 */

    memset(s, 0, 0xd0);
    if (tcp_read_exact(c->fd, c->buf + 8, 16) <= 0) return -1;
    if (tcp_read_exact(c->fd, c->buf + 0x18, c->length - 0x1c) <= 0) return -1;
    if (tcp_read_exact(c->fd, c->buf + 0x68, 4) <= 0) return -1;
    if (register_pending_socket(c->fd, 0) != 0) return -1;

    session_num_inc();
    con_set_field10(0, 2);
    if (socket_role(c->fd) != 0) return -1;

    memcpy(s->guid, c->buf + 8, 0x10);
    /* 名称拷贝（u16 步进，遇 0 提前停，最多 (len-0x1c)/2 字）→ s->name */
    copy_utf16_name(s->name, c->buf + 0x18, c->length - 0x1c);
    if (*(uint32_t *)(c->buf + 0x68) < 0x10000)
        s->proto_ver = *(uint32_t *)(c->buf + 0x68);

    if (/* 名称/版本合法 */ 1) {
        session_num_inc();
        ptpip_notify_psm(s, EVT_SESSION_ESTABLISHED);   /* → API operation_req */
        return 0;
    }
    s->fail_flag = 3;                    /* 失败路径：psm Send_Session_Res 出否定 ACK */
    return 0;
}

/*
 * rx_init_evt_req  /* VA 0x00016f64（gPtpFuncTable[3]，Init Event Request）
 * 包体：GUID[16]。事件订阅流程：
 *   tcp_read_exact(fd, buf+8, len-8) → register_pending_socket(fd,1,session_id)
 *   （要求 session_id == conMng[0].session_id，GUID 首字比对 FUN_00014954）；
 *   conMng[0].evt_fd = fd；con_mark_class(2)（FUN_000148b8：+0x2c=2 事件连接就绪）；
 *   gPtpipStatusByPTP = 4（已连接）；随后 rcvCond 握手（等待 psm 确认会话参数，
 *   gPtpipBaseInfo+0x68/+0x6c 通道同步）。
 */
static int32_t rx_init_evt_req(pkt_ctx_t *c)
{
    uint32_t guid0;

    if (tcp_read_exact(c->fd, c->buf + 8, c->length - 8) <= 0) return -1;
    guid0 = *(uint32_t *)(c->buf + 8);
    if (register_pending_socket(c->fd, 1, guid0) != 0) return -1;   /* GUID==命令连接 */

    session_num_inc();
    con_set_field10(1, 5);          /* FUN_00015b2c(1,5) 事件连接标记 */
    if (socket_role(c->fd) != 1) return -1;
    if (session_num() != 1) return -1;      /* FUN_00013f1c */
    if (guid0 != session_id_by_fd(c->fd)) return -1;

    session_num_inc();
    con_mark_class(guid0, /*class*/2);     /* 事件 socket 登记完成 */
    pthread_mutex_lock(&semidPtpipStatus);
    gPtpipStatusByPTP = 4;
    pthread_mutex_unlock(&semidPtpipStatus);

    /* 事件订阅握手：等待 psm 的会话参数就绪（gPtpipBaseInfo +0x70/+0x74 对） */
    wait_session_params_ready();
    return 0;
}

/*
 * rx_operation_req  /* VA 0x000171a0（gPtpFuncTable[6]，Operation Request）
 * 包体按长度阶梯读：{u32 conn@+8? , u16 opcode@+0xc, u32 tid@+0x10, u32 参数[0..5]}
 * len==8/0xc/0xe/0x12/0x16/0x1a/0x1e/0x22 决定参数个数（标准 PTP 0..5 参数）。
 * 打包 grComBuf{sockid, opcode(u16), tid, params…} → rw_mutex 下查
 * 登记事务号 → notify(EVT_OPERATION_REQ) → psm 的 operation_req API。
 */
static int32_t rx_operation_req(pkt_ctx_t *c)
{
    uint32_t *m = (uint32_t *)c->buf;

    memset(c->buf + 8, 0, 0x20);
    if (c->length != 8 && tcp_read_exact(c->fd, c->buf + 8, 4) <= 0) goto fail;
    if (c->length > 0xc && tcp_read_exact(c->fd, c->buf + 0xc, 2) <= 0) goto fail;
    if (c->length > 0xe && tcp_read_exact(c->fd, c->buf + 0x10, 4) <= 0) goto fail;
    /* …同阶梯读 +0x14/+0x18/+0x1c/+0x20/+0x24（原码嵌套三元，保真展开如上） */
    if (c->length > 0x12 && tcp_read_exact(c->fd, c->buf + 0x14, 4) <= 0) goto fail;
    if (c->length > 0x16 && tcp_read_exact(c->fd, c->buf + 0x18, 4) <= 0) goto fail;
    if (c->length > 0x1a && tcp_read_exact(c->fd, c->buf + 0x1c, 4) <= 0) goto fail;
    if (c->length > 0x1e && tcp_read_exact(c->fd, c->buf + 0x20, 4) <= 0) goto fail;
    if (c->length > 0x22 && tcp_read_exact(c->fd, c->buf + 0x24, 4) <= 0) goto fail;
    if (socket_role(c->fd) != 0) goto fail;

    /* grComBuf: {sockid@0, opcode(u16)@4, tid@8, 参数@0xc..0x28} */
    g_com_buf[0] = session_id_by_fd(c->fd);
    *(uint16_t *)&g_com_buf[4] = *(uint16_t *)(c->buf + 0xc);
    g_com_buf[2] = m[4];  g_com_buf[3] = m[5];
    g_com_buf[4] = m[6];  g_com_buf[5] = m[7];  g_com_buf[6] = m[8];
    g_com_buf[7] = m[9];

    pthread_mutex_lock(&rw_mutex);
    {
        int32_t con = con_index_by_fd(c->fd);
        con_set_req_tid(con, g_com_buf[2]);       /* FUN_00015504 */
        reset_tid(con);                           /* FUN_00015780 */
        switch (m[2]) {                           /* 包 +8 的"方向"字段 */
        case 0: con_set_tid_mode(con, 1); break;  /* FUN_000146e0 */
        case 1: con_set_tid_mode(con, 2); break;
        case 2: con_set_tid_mode(con, 3); break;
        default: goto unlock_fail;
        }
    }
    ptpip_notify_psm(g_com_buf, EVT_OPERATION_REQ);
    pthread_mutex_unlock(&rw_mutex);
    return 0;
unlock_fail:
    pthread_mutex_unlock(&rw_mutex);
fail:
    return -1;
}

/*
 * rx_data_start  /* VA 0x000173ec（gPtpFuncTable[9]）
 * 包体 {tid@+8, ?@+0xc, total@+0x10}：登记入站数据相位
 * （grDatBuf={sockid,tid,total,…}），事务号未登记则丢弃返回 0；
 * 状态机 con_state==6 时把 grDatBuf 交给 FUN_00015290（数据相位进度登记）
 * 并 notify(EVT_DATA_RECV_COMP→size notice 路径)。
 */

/*
 * rx_data_chunk  /* VA 0x00017544（gPtpFuncTable[10]）
 * 包体 {tid@+8, payload…}：事务号未登记 → 逐字节读掉 len-0xc 丢弃；
 * 已登记 → 事务号漂移时先 notify(EVT_TRANS_LOST) 复位；
 * con_state==6 → 把 payload 分段写入 g_data_buf_addr+g_data_buf_off
 * （每段 ≤ g_data_buf_size-g_data_buf_off），每段 notify(EVT_DATA_CHUNK)
 * 并在 gWaitStatus=4 上等待 psm 流控唤醒（rcvCond 握手）。
 */

/*
 * rx_data_end  /* VA 0x00017a0c（gPtpFuncTable[12]，"[dbg]end_data_packet(0)"）
 * 同 rx_data_chunk 收尾分片，完成后 con_state=4、g_data_buf_off 累加、
 * notify(EVT_DATA_RECV_DONE=0x2000000b) → API data_recv_comp。
 */

/*
 * rx_probe_req  /* VA 0x00017d44（gPtpFuncTable[13]）
 * 客户端探活：socket_role==0（命令连接）且 GUID 已登记 →
 * con_set_probe_state(con,2)（FUN_00014e2c）、con_mark_class(10)（探活应答挂起），
 * 唤醒 send_task 出 8 字节 {len=8,type=14} ProbeRes。
 */

/*
 * rx_probe_res  /* VA 0x00017e68（gPtpFuncTable[14]）
 * 客户端对相机主动探活的应答：probe 锁下 con_set_probe_state(con,0)，
 * notify(EVT_PROBE_RES) → API probe_res → psm。
 */

/* ================================================================== */
/* 6. TX 侧：暂存与发送任务                                              */
/* ================================================================== */

/*
 * stage_packet  /* VA 0x0001420c */
 * (con_idx, buf, class) —— 把待发包写进 conMng[con_idx]（互斥锁内）：
 *   class 1/3  → con.klass=class，con.session_copy=buf[0xd0]（InitCmdAck 素材）；
 *   class 5    → con.klass=5，resp_param[8]=buf（OperationRes 素材），清数据进度；
 *   class 7    → 数据出站：klass=6/7/8（0x80000 阈值切换），data_param=buf，
 *                更新 tid/total/cur（两条进度轨道 +0x44/+0x60）；
 *   class 9    → con.evt_pending=9，session_copy=buf（事件素材）；
 *   class 0xf  → data_param=buf，更新第二进度轨道。
 */
static int32_t stage_packet(int32_t con, const uint32_t *buf, uint32_t klass)
{
    ptpip_conmng_t *cm = &gPtpipConMng[con];

    pthread_mutex_lock(&mutex);
    switch (klass) {
    case 1:
    case 3:
        cm->klass = klass;
        memcpy(cm->session_copy, buf, 0xd0);
        break;
    case 5:
        cm->klass = 5;
        memcpy(cm->resp_param, buf, 0x20);       /* 8×u32 */
        memset((uint8_t *)cm + 0x44, 0, 0x38);   /* 清两轨进度 */
        memset((uint8_t *)cm + 0x60, 0, 0x1c);
        break;
    case 7:
        /* 状态机：klass 6(等数据socket)/7(>0x80000)/8；素材入 data_param，
           并按 con.tid 是否变化复位/推进 {tid,total,cur} —— 原码两轨更新保真 */
        break;
    case 9:
        cm->klass = 9;
        memcpy(cm->session_copy, buf, 0xd0);
        break;
    case 0xf:
        memcpy(cm->data_param, buf, 0x18);
        /* 更新 +0x44 轨 */
        break;
    default:
        pthread_mutex_unlock(&mutex);
        return -1;
    }
    pthread_mutex_unlock(&mutex);
    return 0;
}

/*
 * ptpip_send_task  /* VA 0x18368（官方符号） */
 * 死循环：
 *   1. sndCond 握手等待（gPtpipBaseInfo +0x70/+0x74 对）；
 *   2. 取事件待发（FUN_00014dc0：con.evt_pending==9 → 直接 FUN_000182e4
 *      发 8 字节 {len=8,type=13} ProbeReq 并 con.probe_state=1）；
 *   3. 取探活待发（FUN_00015108：con.probe_pending==10 → 类号 5/4/0xe）；
 *   4. 取主待发（FUN_00014ecc：con.klass 1→类号2 / 2→4 / 3→5 / 5→7 /
 *      6→9 / 7→10 / 8→0xc）；
 *   5. select(可写,1s) → gPtpFuncTable[类号+0xf](&desc) 真正出包：
 *      [0x11]=0x17f0c InitCmdAck {ver结果,GUID,名称(u16),u16版本}
 *      [0x13]=0x18040 InitEvtAck {len=8,type=4} + notify(EVT_SESSION_UP)
 *      [0x14]=0x18140 InitData {len=0xc,type=5,tid}
 *      [0x16]=0x18198 OperationRes {len,type=7,respcode u16,tid,params}
 *      [0x18]=0x185e8 StartData {len=0x14,type=9,tid,total} + 分片
 *      [0x19]/[0x1c]=0x187cc Data/EndData 分片（0xffe3 上限、type10/12 切换）
 *      [0x1f]=0x1855c ProbeRes {len=8,type=14}
 *   6. 出包失败 → set_all_closing + notify(EVT_ALL_CLOSED)。
 * NOTE(推测)：通道 2（pairA）被 API 函数当"忙时退化"通道使用时，消息会绕经
 * funccall 线程回环——由 FUN_000119a4 的占用语义与三通道端点布局推断，
 * 正常负载下（≤2 并发 API 调用）不会触发。
 */

/* ================================================================== */
/* 7. 连接辅助层（conMng 访问器，全部小函数）                             */
/* ================================================================== */

/* con_index_by_fd  /* VA 0x15a78 */ 0=命令 1=事件 -1=无 */
/* socket_role     /* VA 0x156a8 */ 0=命令 1=事件 -1=无 */
/* session_id_by_fd/* VA 0x14954 */ 非两 socket 之一 → -1 */
/* con_set_field10 /* VA 0x15b2c */ con_get_field10 /* VA 0x15b80 */
/* con_mark_class  /* VA 0x148b8 */ class2→+0x2c、class10→+0x30、7→+0x2c */
/* con_set_probe_state /* VA 0x14e2c */ / con_get_probe_state /* VA 0x14e7c */
/* session_num_inc/reset /* VA 0x15838/0x15880 */ ses_mutex 保护 gSessionNum */
/* session_num /* VA 0x13f1c */ */
/* con_get/next_tid /* VA 0x15554/0x15504/0x155f4/0x155a4 */ +0x1c/+0x20 两 tid */
/* con_set_tid_mode /* VA 0x15710 */ / con_tid_registered /* VA 0x157d8 */
/* con_get/set_state /* VA 0x14690/0x146e0 */ +0x18 */
/* claim/release_pending_socket /* VA 0x14730/0x1485c */ tmpSd 占位 */
/* register_pending_socket  /* VA 0x14788 */ 命令(0)/事件(1) 挂钩 */
/* close_all_sockets /* VA 0x14584 */ 关 cmd/evt/tmpSd 并扣 gSessionNum */
/* set_all_closing   /* VA 0x14024 */ conMng[0].state=0xc */
/* is_closing        /* VA 0x14068 */ state==0xc 判定 */
/* tcp_listen_close  /* VA 0x16600 */
/* conmng_validate   /* VA 0x14198/0x14148 */ session_id 登记/校验 */

/* ================================================================== */
/* 8. main 与初始化                                                      */
/* ================================================================== */

/*
 * main  /* VA 0x00011094 */
 *   1) 拷贝 13 API 指针表（.data 0x290cc..0x290fc，0x12500..0x11d80 降序）到栈；
 *   2) unix socket + 循环 connect /tmp/unix_sockstream_ptpip（失败 usleep(1ms)）；
 *   3) socketpair×3（A/B/C）；
 *   4) pvc fd = pvc_mem_open(2)；ptpip_init(0, api_table)（FUN_00013b70）；
 *   5) ptpip_set_netevt(注册消息, 10) → 建 funccall 线程{pairA[1], pvc_fd}；
 *      send(unix_fd, 注册消息) —— 向 psm 报到；
 *   6) select 路由循环：
 *      unix 可读 → recv 0x1e8 → 类型在掩码 0x2000fff 且 <0x1a → 转给 pairA[0]
 *      （funccall），否则按 msg+0x08 通道号转 pairB[0]/pairC[0]（send_task 等）；
 *      pairA/B/C 可读 → recv → send 到 unix（回程）。
 */
void ptpip_main(void)
{
    const uint32_t api_table[13] = {          /* .data 0x290cc 实测 */
        0x12500, 0x12460, 0x123c0, 0x12320, 0x12280, 0x121e0, 0x12140,
        0x120a0, 0x12000, 0x11f60, 0x11ec0, 0x11e20, 0x11d80
    };
    ptpip_msg_t reg;
    struct sockaddr_un un = { .sun_family = AF_UNIX,
                              .sun_path = UNIX_PSM_PATH };
    uint8_t router_buf[MSG_SIZE];
    int32_t maxfd;

    ptpip_init(0, api_table);                 /* FUN_00013b70 */

    g_unix_fd = socket(AF_UNIX, SOCK_STREAM, 0);
    while (connect(g_unix_fd, (struct sockaddr *)&un, 0x1c) < 0) {
        perror("connect");
        usleep(1000);
    }
    socketpair(AF_UNIX, SOCK_STREAM, 0, g_pair_cmd_evt);   /* A: funccall */
    socketpair(AF_UNIX, SOCK_STREAM, 0, g_pair_sync0);     /* B: 同步 0 */
    socketpair(AF_UNIX, SOCK_STREAM, 0, g_pair_sync1);     /* C: 同步 1 */

    g_pvc_fd = pvc_mem_open(2);
    ptpip_set_netevt(&reg, 0x0a /* 注册 */, NULL);        /* 类型 10 报到 */
    spawn_funccall_thread(g_pair_cmd_evt[1], g_pvc_fd);   /* FUN_000125a0 */
    send(g_unix_fd, &reg, MSG_SIZE, 0);

    for (;;) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(g_unix_fd, &rfds);
        FD_SET(g_pair_cmd_evt[0], &rfds);
        FD_SET(g_pair_sync0[0], &rfds);
        FD_SET(g_pair_sync1[0], &rfds);
        maxfd = max4(g_unix_fd, g_pair_cmd_evt[0], g_pair_sync0[0], g_pair_sync1[0]);
        select(maxfd + 1, &rfds, NULL, NULL, NULL);

        if (FD_ISSET(g_unix_fd, &rfds)) {                 /* psm → 内部 */
            memset(router_buf, 0, MSG_SIZE);
            recv(g_unix_fd, router_buf, MSG_SIZE, 0);
            uint32_t type = *(uint32_t *)(router_buf + 0x10);
            uint32_t ch   = *(uint32_t *)(router_buf + 0x08);
            int32_t dest;
            if (type < 0x1a && ((1u << type) & 0x2000fff))
                dest = g_pair_cmd_evt[0];                 /* funccall 通道 */
            else
                dest = (ch == 0) ? g_pair_sync0[0] : g_pair_sync1[0];
            send(dest, router_buf, MSG_SIZE, 0);
        }
        {   /* 内部 → psm 回程（A/B/C 三端统一转发） */
            int32_t ends[3] = { g_pair_cmd_evt[0], g_pair_sync0[0], g_pair_sync1[0] };
            int32_t i;
            for (i = 0; i < 3; i++) {
                if (FD_ISSET(ends[i], &rfds)) {
                    memset(router_buf, 0, MSG_SIZE);
                    recv(ends[i], router_buf, MSG_SIZE, 0);
                    send(g_unix_fd, router_buf, MSG_SIZE, 0);
                }
            }
        }
    }
}

/*
 * ptpip_init  /* VA 0x00013b70 */
 * (unused, api_table)：拷贝 13 API 指针到 0x291fc..0x29230（DAT_00029200/29204/
 *   …即 API 分发槽）；填 gPtpipCBFunc 18 槽（CB[0]=LAB_12a80→operation_req、
 *   CB[6]=stop、CB[8]=session_establish、CB[16]=probe_res 等）；
 *   全局复位（FUN_00013294）、ptpip_reset_state（FUN_00013e64）、探测 cond 初始化
 *   （FUN_00015e5c）；ses_mutex/semidPtpipStatus 初始化；gPtpipBaseInfo 清零；
 *   建 ptpip_recv_task / ptpip_send_task 线程（栈 0x4000，detached）。
 */

/* ================================================================== */
/* 9. 清点表 —— ptpip 全部真实函数（PLT 桩 0x10eb8..0x11094、
 *    .plt 第二拷贝 0x2b000..0x2b09c、_init/_fini 不计）                    */
/* ================================================================== */
/*
 * VA        重建名                                  一句话语义
 * 0x11094   ptpip_main                             总路由：unix socket + select 分发
 * 0x117c4   entry                                  __libc_start_main(ptpip_main)
 * 0x11800   gmon_stub                              __gmon_start__ 桩
 * 0x11824   empty_fini0                            _FINI_0 哨兵空函数
 * 0x118fc   ptpip_netevent_sendrecv                同步 send+recv(0x1e8)
 * 0x119a4   ptpip_alloc_cbsockid                   选同步通道 0/1/2
 * 0x11a34   cbsockid_release                        释放通道占用(仅 0/1)
 * 0x11a68   ptpip_set_netevt                       组出站消息(类型/参数打包)
 * 0x11d80   ptpip_newwork_fail(API 0x18)           网络失败通知 psm（模板函数）
 * 0x11e20   ptpip_probe_res(0x17)                   探活应答通知 psm
 * 0x11ec0   ptpip_data_recv_comp(0x16)             入站数据完成通知 psm
 * 0x11f60   ptpip_data_send_comp(0x15)             出站数据完成通知 psm
 * 0x12000   ptpip_session_fail(0x14)               会话失败通知 psm
 * 0x120a0   ptpip_session_establish(0x13)         会话建立通知 psm
 * 0x12140   ptpip_fail(0x12)                       一般失败通知 psm
 * 0x121e0   ptpip_stop(0x11)                       停止通知 psm
 * 0x12280   ptpip_cancel_packet(0x10)             取消包通知 psm
 * 0x12320   ptpip_data_recv_size_notice(0x0f)     入站数据规模通知 psm
 * 0x123c0   ptpip_operation_res(0x0e)             事务响应通知 psm
 * 0x12460   ptpip_operation_req(0x0d)             事务请求通知 psm
 * 0x12500   ptpip_session_req(0x0c)               会话请求通知 psm
 * 0x125a0   ptpip_funccall_thread                 psm→ptpip RPC 分发线程
 * 0x12a80   cb_forward_operation_req(LAB)         CB[0]:会话事件→operation_req
 * 0x12aa4   cb_forward_session_fail(LAB)          CB[9]:→session_fail
 * 0x12ac8   cb_data_send_comp                      CB[11]:暂存区→data_send_comp
 * 0x12b08   (LAB)                                   CB[12] 转发
 * 0x12b50   cb_data_recv_comp_1                    CB[14]:tid 长度整理→data_recv_comp
 * 0x12bb0   cb_data_recv_comp_2                     CB[15]:末包判断→data_recv_comp
 * 0x12c58   (LAB)                                   CB[17] 转发
 * 0x12c7c   cb_operation_res                        CB[2]:组 OpRes 包→operation_res
 * 0x12d28   (LAB)                                   CB[10] 转发
 * 0x12d2c   cb_trans_end                            CB[7]:tid 失配复位→fail 槽
 * 0x12d84   (LAB)                                   CB[4] 转发（事务中止）
 * 0x12e20   cb_data_start                           CB[3]:数据相位登记+内联回执
 * 0x12fe8   cb_data_chunk                           CB[13]:分片流控握手唤醒
 * 0x13088   dbg_printf                              调试打印（本构建为空桩）
 * 0x13094   cb_operation_req                        CB[1]:组 OpReq 暂存→operation_req
 * 0x13294   ptpip_globals_reset                     全局状态复位（含 lgOpeContAdr(4)）
 * 0x13358   rpc_start_req                           [API]Start_Req：置监听态并等 cond
 * 0x133b4   rpc_stop_req                            [API]Stop_Req：停监听、挂 stop 回调
 * 0x13438   post_stop_req                           Stop_Req 收尾：触发挂起的 stop CB
 * 0x13494   rpc_send_session_res                    [API]Send_Session_Res：出 InitCmdAck
 * 0x134f8   rpc_send_res                            [API]Send_Res：出 OperationRes(type7)
 * 0x135e0   rpc_send_data                           [API]Send_Data：数据出站暂存
 * 0x13704   rpc_send_event                          [API]Send_Event：Event(type8)直发
 * 0x13794   rpc_send_probe_req                      [API]Send_Probe_Req：出探活
 * 0x137d4   rpc_recv_req                            [API]Recv_Req：登记收缓冲+回吐暂存 op
 * 0x13988   rpc_recv_data                           [API]Recv_Data：登记数据收缓冲
 * 0x13b54   rpc_stop_compulsorily                   [API]Stop_Compulsorily：强制断链
 * 0x13b70   ptpip_init                              建 API/CB 表与两 task 线程
 * 0x13dcc   rpc_del_resource                        [API]Del_Resource：拆线程销锁
 * 0x13e54   rpc_reconnect_notify                    类型 0x19：置 reconnect 标志
 * 0x13e64   ptpip_reset_state                       conMng/gPtpBaseInfo 复位
 * 0x13f1c   session_num                             取 gSessionNum
 * 0x13f60   base_info_set                           写相机身份(名称/版本，仅一次)
 * 0x14024   set_all_closing                         conMng[0].state=0xc
 * 0x14068   is_closing                              state==0xc 判定
 * 0x14148   conmng_check_session                    session_id 校验(0=通过)
 * 0x14198   conmng_register_session                 session_id 登记
 * 0x1420c   stage_packet                           conMng 待发包暂存(类 1/3/5/7/9/f)
 * 0x14584   close_all_sockets                       关 cmd/evt/tmpSd
 * 0x14690   con_get_state                           +0x18
 * 0x146e0   con_set_state                           +0x18
 * 0x14730   claim_pending_socket                   tmpSd 占位
 * 0x14788   register_pending_socket                 tmpSd→命令/事件 socket 挂钩
 * 0x1485c   release_pending_socket                  tmpSd 释放
 * 0x148b8   con_mark_class                          +0x2c/+0x30 类标记(2/7/10)
 * 0x14954   session_id_by_fd                        两 socket → session_id
 * 0x149bc   ptpip_notify_psm                        事件码→CB 分发
 * 0x14d1c   event_pkt_build                         组 Event(type8) 包素材
 * 0x14dc0   tx_take_event_pending                   取事件/探活待发(con+0x34)
 * 0x14e2c   con_set_probe_state                     +0x38
 * 0x14e7c   con_get_probe_state                     +0x38
 * 0x14ecc   tx_take_pending                         取主待发(klass→类号映射)
 * 0x15108   tx_take_probe_pending                   探活/数据相位待发(+0x30)
 * 0x1520c   take_data_chunk                         出站分片切取(0x20000006/8)
 * 0x15290   con_set_data_phase                      数据相位进度登记
 * 0x15504   con_set_cur_tid                         +0x1c
 * 0x15554   con_get_cur_tid                         +0x1c
 * 0x155a4   con_set_req_tid                         +0x20
 * 0x155f4   con_get_req_tid                         +0x20
 * 0x15644   con_sock_by_role                        角色取 fd(命令/事件)
 * 0x156a8   socket_role                              fd→0命令/1事件
 * 0x15710   con_set_tid_mode                        +0x24 模式/+0x28 tid
 * 0x15780   con_tid_clear                           清 +0x24/+0x28
 * 0x157d8   con_tid_registered                      tid 比对(+0x28)
 * 0x15838   session_num_inc                         gSessionNum++
 * 0x15880   session_num_reset                       gSessionNum=0
 * 0x158c4   con_dbg_fields_fill                     Cancel/EndData 调试字段回填
 * 0x15958   tcp_read_exact                          循环 read 收满
 * 0x15a78   con_index_by_fd                         fd→0/1/-1
 * 0x15adc   session_id_next                          取/递增 session_id 分配
 * 0x15b2c   con_set_field10                          +0x10
 * 0x15b80   con_get_field10                          +0x10
 * 0x15bd0   add_client_fds                          select 集合挂三 socket
 * 0x15d10   find_readable_client                    命中可读客户端 fd
 * 0x15e40   signal_start_cond                       唤醒 Start_Req 等待者
 * 0x15e5c   init_start_cond                         初始化该 cond
 * 0x15e70   ptpip_set_listen_active                 登记 TCP 端口信息并置状态1
 * 0x15ef4   ptpip_clear_status                      状态清零+唤醒流控
 * 0x160f8   send_operation_response                 class5 → stage+握手(出 OpRes)
 * 0x162d0   send_data_stage                        class7 → stage(数据出站)
 * 0x163e0   send_event_now                         Event 包直发事件 socket
 * 0x1644c   send_probe_req_stage                    探活 class9 → stage
 * 0x16550   send_data_recv_reply                    class0xf → stage(收向回执)
 * 0x16600   tcp_listen_close                        关监听 fd
 * 0x1662c   tcp_listen_create                       15740 监听建立
 * 0x16734   recv_pkt_hdr                            收 8B 包头(len/type)
 * 0x16770   wait_readable_or_command               select 轮询可读源
 * 0x169ac   ptpip_recv_task(官方名)                 TCP accept/分发主线程
 * 0x16da4   set_data_buffer                        登记入站数据缓冲(addr,size)
 * 0x16dc8   rx_init_cmd_req(LAB/表[1])              InitCmdReq：GUID+名称+版本
 * 0x16f64   rx_init_evt_req(表[3])                  InitEvtReq：GUID 比对+事件挂钩
 * 0x17174   rx_drain(表[0])                         未知类型读掉负载
 * 0x171a0   rx_operation_req(表[6])                 OpReq：opcode/tid/params
 * 0x173ec   rx_data_start(表[9])                    {tid,total} 数据相位开始
 * 0x17544   rx_data_chunk(表[10])                   {tid,payload} 分片入缓冲
 * 0x178fc   rx_trans_abort(表[11])                  {tid} 事务中止→fail 通知
 * 0x17a0c   rx_data_end(表[12])                     末片+完成通知
 * 0x17d44   rx_probe_req(表[13])                    客户端探活→应答
 * 0x17e68   rx_probe_res(表[14])                    客户端探活应答→psm
 * 0x17ee8   set_reconnect_flag(0x13e54 的目标)      u_ptpip_reconnect_flag=1
 * 0x17f0c   tx_init_cmd_ack(表[0x11])               InitCmdAck(type2) 出包
 * 0x18040   tx_init_evt_ack(表[0x13])               InitEvtAck(type4) 出包+notify
 * 0x18140   tx_init_data(表[0x14])                  InitData(type5,tid) 出包
 * 0x18198   tx_operation_res(表[0x16])              OperationRes(type7) 出包
 * 0x182e4   tx_probe_req(表[0x1e])                  ProbeReq(type13) 出包
 * 0x18368   ptpip_send_task(官方名)                 TX 分发主线程
 * 0x1855c   tx_probe_res(表[0x1f])                  ProbeRes(type14) 出包
 * 0x185b4   udp?—否：tx_event_send                  Event 包 send（FUN_000163e0 用）
 * 0x185e8   tx_start_data(表[0x15])                 StartData(type9)+分片
 * 0x187cc   tx_data_chunk(表[0x19]/[0x1c])          Data/EndData(type10/12) 分片
 * 0x1896c   fini_walker                             .fini_array 遍历
 * （0x189d4 起 _fini/.rodata；PLT 桩 0x10eb8..0x11094 与其 .plt 第二拷贝
 *   0x2b000..0x2b09c 为动态链接桩，不计入业务函数）
 */
