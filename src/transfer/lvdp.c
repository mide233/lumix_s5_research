/*
 * lvdp —— LUMIX DC-S5 rootfs2 的 LiveView 数据通路守护
 * （LVDP = LiveView Data Path；文件名对应 rootfs2/usr/pvc/bin/lvdp, 45596B）
 * 重建自 Ghidra 反编译产物 output/decompiled/lvdp/（V29 固件，ARM EABI5 Cortex-A7，
 * 二进制已剥离符号；消息类型名以 psm 模块的类型→名称函数为权威对拍）。
 *
 * 一句话职责：把相机机身产出的 liveview MJPEG 帧与音频按 PTS 节奏推给手机
 * App（UDP 自定义分片协议），反向接收 App 的 PTS 同步/探活/选帧包，并管理
 * /dev/mem 物理环形缓冲（Wp/Rp 双指针 + 丢帧标记）与 psm 的会话参数。
 *
 * 架构总图（VA 为 lvdp 模块内偏移）：
 *   main(0x113b8) ── connect /tmp/unix_sockstream_psm_lvdp（psm 服务端）
 *                ── bind+listen /tmp/unix_sockstream_lvdp_inside（内部邮箱）
 *                ── select 路由:
 *                    psm socket → dispatcher(0x13dc0, 0x60xx RPC)
 *                    inside accept（一线程一包一连接）→ 同 dispatcher
 *                    channel fd(0..5) → App UDP 包处理
 *                    可写 + 回执队列(0x1f8 节点链) → 回 psm / 直发 UDP
 *   线程：
 *     audio_streamer(0x140b0)：mq_audio 消费 → 0x38B 头+payload 分片直发
 *     keepalive_monitor(0x18ff0 LAB)：5s 周期，60s 超时 → 发 0x6029/0x6021
 *     wp_notify(0x1920c)：环形缓冲 Wp 推进 → 0xf006 直发 psm
 *   数据源：
 *     ① psm NOTIFY_JPG(0x6014)/NOTIFY_AUD(0x6015)：SysV shm 分块 → UDP
 *     ② 环形缓冲(/dev/mem 映射, NETRCV_INFO 0x6027 登记)：PTS→地址换算推送
 *     ③ mq_audio：12B 通知 {shm_id,pts,…} → shmat 取块分片
 *
 * ★ 关键发现（身份判定 + 协议骨架）：
 *  1) 消息类型 0x60xx 的官方名称直接取自 psm 的 netevt 名字函数
 *    （psm FUN_00030d48，权威）：0x6012 CIRCUIT_OPEN、0x6013 CIRCUIT_CLOSE、
 *    0x6014 NOTIFY_JPG、0x6015 NOTIFY_AUD、0x6016 JPEG_INFO、0x6017 AUDIO_INFO、
 *    0x6018 CLEAR_AV_INFO、0x601f START_SPEAKS、0x6020 STOP_SPEAKS、
 *    0x6021 SEND_KEEPALIVE、0x6027 NETRCV_INFO、0x6029 MISSING_KEEPALIVE、
 *    0x602d ABORT_SPEAK、0x6031 NETRCV_FREE、0x6042 NOTIFY_MYPORT。
 *  2) 六通道表（.data 0x2a250 起，每项 0x20B）：{active 字节@+0x2a258、
 *     u16 端口@+0x2a25a、ip 字符串[16]@+0x2a25c、u16 端口2@+0x2a26c、fd@+0x2a270}。
 *     CIRCUIT_OPEN 按 msg+0x10 的通道号开 UDP socket；1..3=媒体通道，
 *     4/5=探活通道（0x6021 每 5s 发 2 字节探活、收到即刷新时间戳）。
 *  3) UDP 包头两种：MJPEG 用 0x30B（MAC 地址 + PTS + seq + 媒体参数，大端）；
 *     音频/AV 信息用 0x38B（0x61 类型字节 + 全 ff 掩码 + 0x6016 存的电路参数）。
 *     单包 payload 上限 0xffe3（65507B，贴近 UDP 理论上限）。
 *  4) App→相机 UDP 控制包（FUN_00012248）：状态 2 首包带 PTS 建基准
 *     （"[LVDP] Set First PacketPts"），之后 PTS 同步包维持流控；状态 4 停止。
 *     另有 '!'(0x21) 头的"选帧请求"（FUN_000189d8）：按 PTS 区间从环形缓冲
 *     取 JPEG 回发，并向 psm 发 0x10000 通知 —— App 端可拖动回看。
 *  5) 环形缓冲管理器(0x2c488, 0x50B)：物理地址由 pvc_convaddr_be2nw 转换后
 *     /dev/mem mmap；PTS 步进 900（=1 个 90kHz 时基单位），0xa8c≈2700 单位
 *     为 watchdog 步长；Wp 通知消息 0xf006 {kind=2, Wp}。
 *
 * 自定义固件开发要点：见 transfer/README.md。
 */

#include <stdint.h>

/* ================================================================== */
/* 常量                                                                */
/* ================================================================== */

#define PSM_SOCK_PATH     "/tmp/unix_sockstream_psm_lvdp"
#define INSIDE_SOCK_PATH  "/tmp/unix_sockstream_lvdp_inside"
#define MQ_JPEG_NAME      "/mq_jpeg"      /* 12B 通知 {shm_id,pts,…}，maxmsg=3 */
#define MQ_AUDIO_NAME     "/mq_audio"     /* 同上，maxmsg=0x14 */
#define MSG_SIZE          0x1e8

/* psm → lvdp RPC（dispatcher switch 实证 + psm 官方名） */
#define EVT_CIRCUIT_OPEN      0x6012
#define EVT_CIRCUIT_CLOSE     0x6013
#define EVT_NOTIFY_JPG        0x6014
#define EVT_NOTIFY_AUD        0x6015
#define EVT_JPEG_INFO         0x6016
#define EVT_AUDIO_INFO        0x6017
#define EVT_CLEAR_AV_INFO     0x6018
#define EVT_START_SPEAKS      0x601f
#define EVT_STOP_SPEAKS       0x6020
#define EVT_SEND_KEEPALIVE    0x6021
#define EVT_NETRCV_INFO       0x6027
#define EVT_MISSING_KEEPALIVE 0x6029
#define EVT_ABORT_SPEAK       0x602d
#define EVT_NETRCV_KEEPALIVE  0x602f      /* psm 名表未命名（UNKNOWN） */
#define EVT_NETRCV_FREE       0x6031
#define EVT_NOTIFY_MYPORT     0x6042      /* lvdp → psm：UDP 发送口端口上报 */

/* NOTE(推测)：通道角色划分（1..3=媒体 UDP、4/5=探活 UDP、0=音频/AV 信息）依据
 * CIRCUIT_OPEN/SEND_KEEPALIVE/NOTIFY_JPG 各分支的通道号取用行为归纳，非字符串直证。 */

/* lvdp 内部消息 */
#define MSG_WP_NOTIFY         0xf006      /* {kind=2, +0x10=Wp} → 直发 psm */
#define MSG_WP_THREAD_END     0x301b      /* WpNotify 线程收尾 */
#define MSG_SPEAKS_REPLY      0x301c      /* START_SPEAKS 的端口回执类型 */
#define MSG_SPEAKS_QUEUED     0x6024      /* MISSING_KEEPALIVE 处理后回执 */
#define MSG_FRAME_REQ_DONE    0x10000     /* 选帧请求完成 → psm */
#define MSG_MEDIA_STATE       0x10007     /* MediaId/FPS/RATE/STATE 上报 */

#define UDP_PAYLOAD_MAX       0xffe3      /* 单 UDP 包 payload 上限 */
#define PTS_UNIT              900        /* 90kHz 时基单包 PTS 步进 */
#define RING_TICK_PTS         0xa8c      /* watchdog 单步 PTS */
#define KEEPALIVE_PERIOD_S   5
#define KEEPALIVE_TIMEOUT_MS 60000        /* 0xea60 */

/* ================================================================== */
/* 数据结构                                                             */
/* ================================================================== */

/* 六通道表项（.data 0x2a250+，实测布局） */
typedef struct {
    uint8_t  active;      /* 通道已开（0x2a258 相对） */
    uint8_t  _pad;
    uint16_t port_video;  /* App 侧视频端口（0x2a25a） */
    char     ip[16];      /* App IP 字符串（0x2a25c） */
    uint16_t port_audio;  /* App 侧音频端口（0x2a26c） */
    int32_t  fd;          /* 本地 UDP socket（0x2a270） */
} lvdp_channel_t;          /* 实际步长 0x20，含对齐填充 */
/* 注：Ghidra 以 0x2a270(fd) 为基下标访问，上表把相邻字段拼为结构便于阅读。 */

/* 环形缓冲管理器（0x2c488，0x50B，互斥锁在 +0x18；字段偏移自
 * FUN_000124e4/FUN_000120dc/FUN_00012248 实证） */
typedef struct {
    int32_t   state;         /* +0x00 0/1/2/4：挂起/运行/停止… */
    uint32_t  buf_top;       /* +0x04 环形物理首 */
    uint32_t  log_top;       /* +0x08 mmap 后逻辑首 */
    uint32_t  buf_size;      /* +0x0c 环形大小 */
    uint32_t  shm_start;     /* +0x10 由 psm 给的 shm 起始 */
    int32_t   devmem_fd;     /* +0x14 */
    pthread_mutex_t lock;    /* +0x18 */
    uint32_t  _pad[5];       /* +0x20..0x30 */
    uint32_t  start_pts;     /* +0x34 首包 PTS 基准 */
    uint32_t  timeout_pts;   /* +0x38 watchdog 计数（+0x34bc 步进） */
    uint32_t  last_wp;       /* +0x3c */
    uint32_t  timeout_base;  /* +0x40 超时窗（2.7M PTS 单位触发强推） */
    uint32_t  last_notify_wp;/* +0x44 */
    uint32_t  rcv_start_offset; /* +0x48 */
} lvdp_ring_t;

/* 回执节点（与 linuxutil 同款 0x1f8 链表） */
typedef struct reply_node {
    int32_t           dst_fd;   /* +0x00 回 psm/通道 */
    uint8_t           data[MSG_SIZE];
    struct reply_node *next;   /* +0x1f0 */
} reply_node_t;

/* psm 侧登记的 pvc 直收缓冲（0x6027 kind=1 / 0x602f / 0x6031；FUN_00018904 族） */
typedef struct {
    uint32_t phys;        /* +0x00 4K 对齐物理地址 */
    uint32_t log;         /* +0x04 pvc_mmap 逻辑地址 */
    uint32_t cur;         /* +0x08 */
    uint32_t rp;          /* +0x0c 读指针 */
    uint32_t size;        /* +0x10 */
    int32_t  fd;          /* +0x14 */
    int32_t  state;       /* +0x18 2=活动 */
} pvcbuf_t;

/* 0x60xx 消息（类型在 +0x00；与 ptpip 的 +0x10 布局不同族）。
 * 各 case 实际按字节偏移取字段（代码中以强制视图访问）：
 *   +0x10 通道/电路号/模式（0x6016 的 media_id 也打包在此）
 *   +0x12 u16 info 子类型（0x6017）；+0x14 端口/长度/pts；+0x18 参数；
 *   +0x1c 总长；+0x20 shm_id；+0x28 参数5。
 */
typedef struct {
    uint32_t type;        /* +0x00 */
    uint32_t kind;        /* +0x04 1=request 2=reply 型 */
    uint32_t id;          /* +0x08 */
    uint32_t result;      /* +0x0c */
    uint32_t channel;     /* +0x10 */
    uint32_t port;        /* +0x14 */
    uint32_t p1;          /* +0x18 */
    uint32_t p2;          /* +0x1c */
    uint8_t  payload[MSG_SIZE - 0x20];
} lvdp_msg_t;
/* 消息偏移取用宏（阅读等价形式） */
#define MSG_U16(m, off)   (*(uint16_t *)((uint8_t *)(m) + (off)))
#define MSG_U32(m, off)   (*(uint32_t *)((uint8_t *)(m) + (off)))

/* ================================================================== */
/* 全局（.bss/.data 地址）                                               */
/* ================================================================== */

static int32_t       g_psm_fd;            /* 0x2a238 */
static int32_t       g_pvc_fd0;           /* 0x2a23c = pvc_mem_open(0) */
static lvdp_channel_t g_ch[6];            /* 0x2a250..0x2a310 */
static uint8_t       g_circuit_active;    /* 0x2c414（0x6016 置 1） */
static uint16_t      g_circuit_media_id;  /* 0x2c3f8（0x6016 存） */
static uint16_t      g_circuit_kind;      /* 0x2c3fa */
static uint32_t      g_circuit_p1;        /* 0x2c3fc */
static uint32_t      g_circuit_p2;        /* 0x2c400 */
static uint16_t      g_circuit_p3;        /* 0x2c404 */
static uint16_t      g_circuit_p4;        /* 0x2c406 */
static uint32_t      g_circuit_p5;        /* 0x2c408 */
static uint32_t      g_circuit_p6;        /* 0x2c40c */
static uint32_t      g_circuit_p7;        /* 0x2c410 */
static uint8_t       g_audio_info_flags[3]; /* 0x2c416/417/418（AUDIO_INFO 解析） */
static int32_t       g_keepalive_last[2]; /* 0x2c458/0x2c45c 通道4/5 时间戳 */
static pthread_mutex_t g_keepalive_lock;  /* 0x2c440 */
static pthread_t     g_keepalive_thd;    /* 0x2c464 */
static uint8_t       g_keepalive_run;    /* 0x2c460 */
static pthread_t     g_wpnotify_thd;     /* 0x2c484 */
static pthread_mutex_t g_wpnotify_lock;  /* 0x2c468 */
static uint8_t       g_wpnotify_run;     /* 0x2c480 */
static reply_node_t *g_reply_head;       /* 0x2c43c */
static lvdp_ring_t   g_ring;             /* 0x2c488 */
static mqd_t         g_mq_jpeg, g_mq_audio; /* 0x2a24c/0x2a250 */
static pthread_t     g_audio_thd;        /* 0x2a254 */
static uint8_t       g_avmgr[0xf00];     /* 0x2b4a0 音频/推流管理器 */
static uint8_t       g_info_block[0x1100]; /* 0x2b4dc INFO 大块（pvc 拷贝） */
static uint32_t      g_info_state;       /* 0x2b4da(INFO kind 10/0xb/0xc/0xd) */

/* ================================================================== */
/* 基础原语                                                              */
/* ================================================================== */

/* time_ms  /* VA 0x12694 */ */
static int32_t time_ms(void)
{
    struct timeval tv;
    gettimeofday(&tv, NULL);
    return tv.tv_sec * 1000 + tv.tv_usec / 1000;
}

/* 大端序列化取字节（FUN_0001267c/74/84/8c） */
static uint8_t be_hi16(uint32_t v) { return (v & 0xffff) >> 8; }   /* 0x1267c */
static uint8_t be_lo16(uint32_t v) { return v & 0xff; }            /* 0x12674 */
static uint8_t be_b2(uint32_t v)    { return (v & 0xffffff) >> 16; }/* 0x12684 */
static uint8_t be_b3(uint32_t v)    { return v >> 24; }            /* 0x1268c */

/* shm 取块：shmat / 摘除并 IPC_RMID / 仅 IPC_RMID（0x12744/0x1277c/0x127a0） */
static void *shm_attach(int32_t id)                    /* VA 0x12744 */
{
    void *p = shmat(id, NULL, 0);
    if (p == (void *)-1) { shmctl(id, 0, NULL); return NULL; }
    return p;
}
static void shm_detach(int32_t id, void *p)            /* VA 0x1277c */
{ shmdt(p); shmctl(id, 0, NULL); }
static void shm_destroy(int32_t id)                   /* VA 0x127a0 */
{ shmctl(id, 0, NULL); }

/* mq_open 包装（O_RDWR, 0644）/ mq_close / mq(timed)receive / mq(timed)send
 * —— VA 0x12980 / 0x129a8 / 0x129cc / 0x12a70 */

/* build_reply_msg  /* VA 0x126fc */ —— 静态 0x1e8 区 {type,kind,id,result} */
static lvdp_msg_t *build_reply_msg(uint32_t type, uint32_t kind, uint32_t id, uint32_t r)
{
    static lvdp_msg_t m;
    memset(&m, 0, MSG_SIZE);
    m.type = type; m.kind = kind; m.id = id; m.result = r;
    return &m;
}

/* reply_enqueue_tail  /* VA 0x18d08 */ —— {dst_fd, msg} 尾插回执链 */
static int32_t reply_enqueue_tail(int32_t fd, const void *msg)
{
    reply_node_t *n = malloc(0x1f8);
    if (n == NULL) return 3;
    memset(n, 0, 0x1f8);
    n->dst_fd = fd;
    memcpy(n->data, msg, MSG_SIZE);
    /* 尾插 g_reply_head（保真略去遍历） */
    return 0;
}

/* reply_push_front  /* VA 0x18d9c */ —— 头插版本 */
/* reply_find  /* VA 0x18e08 */ / reply_remove  /* VA 0x18e50 */ —— 同 linuxutil */

/* send_to_lvdpmain  /* VA 0x18ed8 */ —— 工作线程给 main 发 0x1e8：
 * 每次新建 unix socket → connect INSIDE_SOCK_PATH → send → close
 * （错误打印 psmthd_sendto_psmmain/lvdpthd_sendto_lvdpmain 三连）。
 */
static int32_t send_to_lvdpmain(const void *msg)
{
    struct sockaddr_un un = { .sun_family = AF_UNIX };
    int32_t fd;
    strcpy(un.sun_path, INSIDE_SOCK_PATH);
    fd = socket(AF_UNIX, SOCK_STREAM, 0);
    if (fd < 0) { perror("psmthd_sendto_psmmain() socket\r\n"); return 1; }
    if (connect(fd, (struct sockaddr *)&un, 0x22) < 0) {
        perror("lvdpthd_sendto_lvdpmain() connect\r\n");
        close(fd);
        return 1;
    }
    if (send(fd, msg, MSG_SIZE, 0) < 0)
        perror("lvdpthd_sendto_lvdpmain() send\r\n");
    if (close(fd) < 0) { perror("lvdpthd_sendto_lvdpmain() close\r\n"); return 1; }
    return 0;
}

/* channel fd/端口访问器（0x195e8/0x196b0/0x195b4/0x19604/0x19580/0x1963c/0x19678）：
 *  get_ch_fd(ch) 取 0x2a270+ch*0x20 的 fd；
 *  set_ch_fd(ch,fd) 登记并返回"原为空"；
 *  ch_close(ch) 关 fd 并置 -1；ch_take_active(ch) 测试并清 active 字节；
 *  circuit0_active() 读 0x2a258；any_media_open() 查通道 1/2/3 的 active。 */

/* get_app_peer  /* VA 0x194c4 */ —— 依 fd 查通道表，回填 ip 串与两端口 */

/* udp_socket_open  /* VA 0x12d28 */ —— UDP socket + SO_RCVBUF(0x18000) + 可选 bind */
/* udp_bind_get_port  /* VA 0x12dfc */ —— bind(port)，port==0 则 getsockname 取临时端口 */

/* ================================================================== */
/* 主循环                                                                */
/* ================================================================== */

/*
 * main  /* VA 0x113b8 */
 *  1. 两个 unix socket：A 连 psm（重试 3ms 循环），B bind+listen 内部邮箱；
 *  2. 主 select 循环挂 [psm fd、inside listen、inside 已接受 fd、6 通道 fd]：
 *     - inside listen 可读 → accept 新工作线程连接；
 *     - inside conn 可读 → recv 0x1e8 → dispatcher → 关闭该连接（一包一连接）；
 *     - psm 可读 → dispatcher；
 *     - 通道 4/5 可读 → keepalive_seen(4/5)（FUN_000191a0）；
 *     - 通道 1/2/3 可读 → FUN_00012eb4 → App UDP 控制包处理；
 *     - psm 可写且回执链有节点 → send 回执；
 *     - 通道 fd 可写且回执链有节点 → FUN_00012f78（把回执当 UDP 数据推 App）。
 */
void lvdp_main(void)
{
    int32_t psm_fd = -1, inside_fd = -1, inside_conn = -1;
    uint8_t buf[MSG_SIZE];
    lvdp_msg_t *msg = (lvdp_msg_t *)buf;

    if (!unix_socket_create(&psm_fd) || !unix_socket_create(&inside_fd) ||
        !unix_bind_listen(inside_fd, 1, INSIDE_SOCK_PATH))
        exit(1);
    while (!unix_connect(psm_fd, PSM_SOCK_PATH))
        usleep(3000);
    g_psm_fd = psm_fd;

    for (;;) {
        fd_set rfds, wfds;
        int32_t fds[9], nfds, i;
        reply_node_t *pend;

        /* 组读集：psm、inside listen、inside conn、6 通道 —— 保真略 */
        FD_ZERO(&rfds); FD_ZERO(&wfds);
        collect_fds(fds, &nfds, &rfds);          /* 含通道 fd 全挂 */
        if (reply_find(psm_fd) != NULL) FD_SET(psm_fd, &wfds);
        for (i = 0; i < 6; i++)
            if (reply_find(get_ch_fd(i)) != NULL) FD_SET(get_ch_fd(i), &wfds);

        select(nfds, &rfds, &wfds, NULL, NULL);

        if (FD_ISSET(inside_fd, &rfds)) {                 /* 工作线程连入 */
            int32_t nc = accept(inside_fd, NULL, NULL);
            if (nc >= 0 && inside_conn == -1) inside_conn = nc;
        }
        if (inside_conn != -1 && FD_ISSET(inside_conn, &rfds)) {
            if (recv_msg(inside_conn, buf) == 1) {
                dispatcher(inside_conn, msg);
                close(inside_conn);                      /* 一包一连接 */
                inside_conn = -1;
            }
        }
        if (FD_ISSET(psm_fd, &rfds)) {
            if (recv_msg(psm_fd, buf) == 1)
                dispatcher(psm_fd, msg);
        }
        for (i = 4; i <= 5; i++)                          /* 探活通道 */
            if (FD_ISSET(get_ch_fd(i), &rfds)) keepalive_seen(i);
        for (i = 1; i <= 3; i++)                          /* 媒体通道入站 */
            if (FD_ISSET(get_ch_fd(i), &rfds))
                on_media_channel_readable(i);
        /* 可写回执冲刷：psm 侧走 reply_send；通道侧走 udp_send_from_reply */
        if (FD_ISSET(psm_fd, &wfds) && (pend = reply_find(psm_fd)) != NULL) {
            if (send(psm_fd, pend->data, MSG_SIZE, 0) == MSG_SIZE)
                reply_remove(pend);
        }
        for (i = 0; i < 6; i++) {
            int32_t fd = get_ch_fd(i);
            if (fd >= 0 && FD_ISSET(fd, &wfds) && (pend = reply_find(fd)) != NULL) {
                if (udp_send_from_reply(fd, pend->data) == 1)
                    reply_remove(pend);
            }
        }
    }
}

/* ================================================================== */
/* RPC 分发（psm / inside 共用）                                         */
/* ================================================================== */

/*
 * dispatcher  /* VA 0x13dc0 */
 * (src_fd, msg) —— 类型在 msg+0x00。逐 case（类型名 = psm 官方）：
 */
static uint32_t dispatcher(int32_t src_fd, lvdp_msg_t *msg)
{
    if (msg == NULL) return 2;

    switch (msg->type) {
    case EVT_CIRCUIT_OPEN: {                    /* 0x6012 */
        uint32_t r = circuit_open(src_fd, msg); /* FUN_0001372c：建 UDP 通道 */
        if (r != 0) return r;
        if (circuit0_active())                  /* 0x2a258 */
            audio_thread_start();               /* FUN_0001473c：mq+参数+线程 */
        return 0;
    }
    case EVT_CIRCUIT_CLOSE: {                   /* 0x6013 */
        lvdp_msg_t *rep;
        if (circuit0_active()) audio_thread_stop();   /* FUN_00014618 */
        if (any_media_open()) {                       /* FUN_00019678 */
            ch_take_active(msg->channel);              /* FUN_000196b0 前置 */
            media_state_flush();                       /* FUN_00018760 */
        }
        ch_close(msg->channel);                        /* FUN_00019604 */
        ch_close(0);                                   /* FUN_00012dec ×2 */
        rep = build_reply_msg(msg->type, 1, msg->id, 0);
        rep->result = (media_close_ok(msg->channel) != 1);
        if (get_ch_fd(4) < 0 && get_ch_fd(5) < 0)
            keepalive_thread_stop();                   /* FUN_00019150 */
        reply_enqueue_tail(src_fd, rep);
        return 0;
    }
    case EVT_NOTIFY_JPG: {                      /* 0x6014：shm JPEG → 分片 UDP */
        /* 布局实证：+0x10=模式(须2) +0x14=pts +0x18=完成标志 +0x1c=总长 +0x20=shm_id */
        uint32_t total = *(uint32_t *)((uint8_t *)msg + 0x1c);
        int32_t  shm_id = *(int32_t *)((uint8_t *)msg + 0x20);
        uint32_t pts = msg->port;
        void *shm;
        if (circuit0_active()) return 1;
        if (msg->channel != 2) return 2;       /* kind==2 表示 shm 模式 */
        shm = shm_attach(shm_id);
        if (shm == NULL) return 1;
        if (total == 0) {
            *(uint32_t *)((uint8_t *)msg + 0x18) = 0;
            int32_t fd = get_ch_fd(0);
            if (fd >= 0 || (fd = get_ch_fd(4)) >= 0) {
                shmdt(shm);
                reply_enqueue_tail(fd, msg);
                return 0;
            }
        } else {
            /* >0x37 时按 0xffe3 分片：每片组 {头,shm+offset} 经 FUN_00018020
               打 0x30B 头后入回执队列（通道 4/0 可写时 sendto） */
            jpg_chunked_enqueue(shm, total, pts);
        }
        shm_destroy(shm_id, shm);
        return 1;
    }
    case EVT_NOTIFY_AUD: {                     /* 0x6015：shm 音频单包直发 */
        uint32_t total = *(uint32_t *)((uint8_t *)msg + 0x1c);
        int32_t  shm_id = *(int32_t *)((uint8_t *)msg + 0x20);
        uint32_t pts = msg->port;
        void *shm;
        if (circuit0_active()) return 1;
        if (msg->channel != 2) return 2;
        shm = shm_attach(shm_id);
        if (shm == NULL) return 1;
        if (total < UDP_PAYLOAD_MAX && g_circuit_active) {
            av_header_send(total, pts, shm);   /* FUN_0001818c（0x6016 落地后才发） */
            *(uint32_t *)((uint8_t *)msg + 0x18) = 0;
            int32_t fd = get_ch_fd(0);
            if (fd >= 0 || (fd = get_ch_fd(4)) >= 0) {
                shmdt(shm);
                reply_enqueue_tail(fd, msg);
                return 0;
            }
        }
        shm_destroy(shm_id, shm);
        return 1;
    }
    case EVT_JPEG_INFO: {                      /* 0x6016：电路参数落地 */
        int was = (g_circuit_active == 1);
        g_circuit_media_id = MSG_U16(msg, 0x10);    /* u16@+0x10 */
        g_circuit_kind     = MSG_U16(msg, 0x12);     /* u16@+0x12 */
        g_circuit_p1 = MSG_U32(msg, 0x14);  g_circuit_p2 = MSG_U32(msg, 0x18);
        g_circuit_p3 = MSG_U16(msg, 0x1c);  g_circuit_p4 = MSG_U16(msg, 0x1e);
        g_circuit_p5 = MSG_U32(msg, 0x20);   g_circuit_p6 = MSG_U32(msg, 0x24);
        g_circuit_p7 = MSG_U32(msg, 0x28);  g_circuit_active = 1;
        return was;                            /* 首次=0，重复=1 */
    }
    case EVT_AUDIO_INFO: {                     /* 0x6017：pvc 大块 INFO 拷贝 */
        uint16_t kind = MSG_U16(msg, 0x12);         /* u16@+0x12 ∈ 10/0xb/0xc/0xd */
        if (kind == 10 || kind == 0xc || kind == 0xd) {
            g_info_state = kind;
            g_circuit_media_id = MSG_U16(msg, 0x10);
            g_audio_info_flags[0] = 1;
            /* pvc_memcpy_from_be(g_info_block, msg+0x14 物理地址,
               0xef4/0x3c/0xf1c/0xa8 按 kind) + 音频能力位解析 */
            return audio_info_copy(kind, msg);
        }
        if (kind == 0xb) {                     /* 特例：NETUTIL 状态联动 */
            uint32_t nw = pvc_convaddr_be2nw(MSG_U32(msg, 0x14));
            if (*(uint8_t *)(nw + 0xc) == 0 && (netutil_audio_state() & 1)) {
                if (circuit0_active()) av_socket_reopen(1);   /* FUN_00014838 */
                else                   audio_enable_notify(1); /* FUN_000112b4 */
                usleep(30000);
            }
            if (audio_info_copy(kind, msg) != 0) return 1;
            if (circuit0_active()) { av_socket_reopen(0); return 0; }
            if (audio_enable_pending()) { audio_enable_notify(0); return 0; }
        }
        return 1;
    }
    case EVT_CLEAR_AV_INFO: {                  /* 0x6018 */
        g_circuit_active = 0;
        g_circuit_p1 = g_circuit_p2 = 0;
        g_circuit_p5 = g_circuit_p6 = g_circuit_p7 = 0;
        g_circuit_media_id = g_circuit_kind = g_circuit_p3 = g_circuit_p4 = 0;
        ring_reset(&g_ring);                   /* FUN_00011f80 */
        ring_unmap(&g_ring);                   /* FUN_000121fc */
        ring_destroy(&g_ring);                 /* FUN_00011fa8 */
        return 0;
    }
    case EVT_START_SPEAKS: {                  /* 0x601f "LvdpEvt_FuncStartSpeaks" */
        /* ① 环形缓冲进入流送态：state 0→1(未挂) / 2..4→5(占线) / 否则置 2 并
              初始化 PTS 窗（FUN_00011fd0）；失败时 result=1、端口 0 */
        uint32_t r = ring_start_stream(&g_ring);       /* FUN_00011fd0 */
        msg->kind = 1;
        msg->result = (r != 0);
        uint16_t port = 0;
        if (r == 0) {
            int32_t fd = get_ch_fd(5);
            if (fd < 0) {                              /* 通道 5 未建则建之 */
                fd = udp_socket_open(0);
                if (fd == -1) { msg->result = 1; }
                else {
                    udp_bind_get_port(fd, 0);          /* 临时端口 */
                    set_ch_fd(5, fd);
                    ring_flag_need_close(&g_ring);     /* FUN_00012660 +0x4c=1 */
                }
            }
            if (fd >= 0) port = getsockname_port(fd);  /* 失败 perror("getsockname") */
            lvdp_msg_t *rep = build_reply_msg(MSG_SPEAKS_REPLY, 0, 0, 0);
            MSG_U16(rep, 0x14) = port;
            reply_enqueue_tail(src_fd, rep);
        } else {
            MSG_U16(msg, 0x14) = 0;                    /* 失败：端口字段清零 */
        }
        printf("LvdpEvt_FuncStartSpeaks pEvt->Result=%d , port=%d\n", msg->result, port);
        reply_enqueue_tail(src_fd, msg);
        return 0;
    }
    case EVT_STOP_SPEAKS: {                    /* 0x6020 */
        int32_t st = ring_state(&g_ring);      /* FUN_00012090 */
        msg->result = (st == 0 || st == 5) ? 0 : 1;
        if (msg->kind == 0) { msg->kind = 1; reply_enqueue_tail(src_fd, msg); }
        return 0;
    }
    case EVT_SEND_KEEPALIVE: {                 /* 0x6021：向 App 发 2B 探活 */
        int32_t fd;
        if ((fd = get_ch_fd(4)) >= 0) udp_send_keepalive(fd);
        if ((fd = get_ch_fd(5)) >= 0) udp_send_keepalive(fd);
        return 0;
    }
    case EVT_NETRCV_INFO: {                    /* 0x6027 */
        if (msg->channel == 0) { ring_reset(&g_ring); ring_attach(&g_ring, msg); }
        else if (msg->channel == 1) {
            /* 原码：pvcbuf_find(+0x1c) 后 pvcbuf_register(buf, +0x18, +0x14) */
            pvcbuf_t *b = pvcbuf_find(MSG_U32(msg, 0x1c));
            pvcbuf_register(b, MSG_U32(msg, 0x18), MSG_U32(msg, 0x14));
        }
        return 0;
    }
    case EVT_MISSING_KEEPALIVE: {              /* 0x6029 */
        keepalive_thread_stop();
        lvdp_msg_t *rep = build_reply_msg(MSG_SPEAKS_QUEUED, 2, 0, 0);
        reply_enqueue_tail(g_psm_fd, rep);
        return 0;
    }
    case EVT_ABORT_SPEAK: {                   /* 0x602d */
        uint32_t r = ring_set_stop(&g_ring);   /* FUN_00012090 */
        if (r == 0) {
            wpnotify_thread_stop();            /* FUN_000193f8 */
            lvdp_msg_t *rep = build_reply_msg(MSG_WP_THREAD_END, 0, 0, 0);
            reply_enqueue_tail(g_psm_fd, rep);
        }
        msg->result = 0; msg->kind = 1;
        reply_enqueue_tail(src_fd, msg);
        return r;
    }
    case EVT_NETRCV_KEEPALIVE: {              /* 0x602f：RP 推进 */
        pvcbuf_t *b = pvcbuf_find(MSG_U32(msg, 0x1c));
        if (b == NULL) return 1;
        return rp_update(b, MSG_U32(msg, 0x14));       /* FUN_00018c88 */
    }
    case EVT_NETRCV_FREE: {                   /* 0x6031 */
        pvcbuf_t *b = pvcbuf_find(MSG_U32(msg, 0x1c));
        if (b != NULL && msg->channel == 1) pvcbuf_free(b);  /* FUN_000188a0 */
        return 0;
    }
    default:
        return 1;
    }
}

/* ---- 代表 handler 详解 ----------------------------------------------- */

/*
 * circuit_open  /* VA 0x1372c */
 * (src_fd, msg) —— 0x6012：
 *   回执 = {type, kind=1, msg->id}；
 *   通道号==0 且通道 4 已开 → 直接回 result=0（复用）；
 *   udp_socket_open(msg->port)：失败回 result=1；
 *   通道号∈{4,5} → keepalive_thread_start()（FUN_000190d8）；
 *   通道号∈{1,2,3} → 媒体上下文分配（FUN_000185dc：timer_create 节拍器），
 *     端口 0 时取临时端口；set_ch_fd 登记；
 *   FUN_0001944c(通道号, 端口, msg+0x18 参数, u16@+0x28, media_id)：
 *     写通道表 ip/port 对 → 供 get_app_peer 反查。
 */
static uint32_t circuit_open(int32_t src_fd, lvdp_msg_t *msg)
{
    lvdp_msg_t *rep = build_reply_msg(msg->type, 1, msg->id, 0);
    int32_t fd, ch = msg->channel;

    if (ch == 0 && get_ch_fd(4) >= 0) {
        rep->result = 0;
        reply_enqueue_tail(src_fd, rep);
        return 0;
    }
    fd = udp_socket_open(msg->port);
    if (fd == -1) {
        rep->result = 1;
        reply_enqueue_tail(src_fd, rep);
        return 3;
    }
    if ((uint32_t)(ch - 4) < 2) {                 /* 4/5 */
        keepalive_thread_start();
        ch = msg->channel;
    }
    if ((uint32_t)(ch - 1) < 3) {                 /* 1/2/3 */
        if (media_ctx_alloc(MSG_U32(msg, 0x2c)) != 0) {      /* media_id@+0x2c */
            rep->result = 1;
            reply_enqueue_tail(src_fd, rep);
            return 1;
        }
        if (msg->port == 0)
            msg->port = udp_bind_get_port(fd, 0);/* 临时端口回填 */
    }
    set_ch_fd(msg->channel, fd);
    rep->result = (peer_book_update(msg->channel, msg->port,
                                   (char *)msg + 0x18 /*ip 参数段*/,
                                   MSG_U16(msg, 0x28), MSG_U32(msg, 0x2c)) != 1);
    reply_enqueue_tail(src_fd, rep);
    return 0;
}

/* ================================================================== */
/* 线程                                                                  */
/* ================================================================== */

/*
 * audio_thread_start  /* VA 0x1473c */
 * 把通道 fd/电路参数/音频能力块写入 g_avmgr(0x2b4a0)，若旧线程在先 join
 * （FUN_00014618 停止逻辑），再建 audio_streamer（栈 0x60000）。
 */
static void audio_thread_start(void)
{
    memcpy(&g_avmgr[0], &g_ch[0].fd, 4);          /* 参数块逐字搬运（保真） */
    audio_caps_pack(&g_avmgr[4]);                 /* FUN_00014998 */
    circuit_params_pack(&g_avmgr[0x14]);         /* FUN_0001491c */
    if (g_audio_thd != -1) audio_thread_stop();
    pthread_create(&g_audio_thd, &attr_60000, audio_streamer, g_avmgr);
}

/*
 * audio_streamer  /* VA 0x140b0 */
 * 消费 /mq_audio（FUN_00012980 打开；mq_timedreceive 1s 超时循环）：
 *   {shm_id, pts, …} → shm_attach → 按 (pts-start)/(块长) 切成 0x38 头+块
 *   （FUN_00013318 两段 send，首开 socket 后向 psm 发 0x6042 NOTIFY_MYPORT）
 *   PTS 每块步进 900；收尾 mq_close×2、pthread_exit。
 *   附加：FUN_00014078 为该线程的清理尾巴（mq_close×2 + 计数清零）。
 */
static void audio_streamer(uint32_t *mgr)
{
    mq_open_or_die(MQ_JPEG_NAME, 12, 3, &g_mq_jpeg);
    mq_open_or_die(MQ_AUDIO_NAME, 12, 0x14, &g_mq_audio);
    for (;;) {
        int32_t shm_id, pts;
        if (mq_timedreceive(g_mq_audio, &note, 12, 1000ms) != 0) {
            if (g_mq_audio == -1) mq_open_or_die(...);   /* 断线重开 */
            continue;
        }
        if (note.shm_id == -1) break;                    /* 停止通知 */
        /* …PTS 重建/分片/两段 send，见头注释；失败 FUN_000134bc 复位 … */
    }
    mq_close(g_mq_jpeg); mq_close(g_mq_audio);           /* FUN_00014078 */
    pthread_exit(NULL);
}

/*
 * keepalive_monitor  /* 线程体 VA 0x18ff0（LAB） */
 * 每 5s：now=time_ms()；与 g_keepalive_last[0]（通道4）/[1]（通道5）比对：
 *   超 60s 无探活 → 组 {0x6029, kind=2} 经 send_to_lvdpmain 投递
 *   （由 dispatcher 转成 MSG_SPEAKS_QUEUED 回 psm）；
 *   次超时 → 组 {0x6021, kind=2}（触发向 App 补发探活）。
 */
static void keepalive_monitor(void)
{
    for (;;) {
        sleep(KEEPALIVE_PERIOD_S);
        pthread_mutex_lock(&g_keepalive_lock);
        int32_t d0 = time_ms() - g_keepalive_last[0];
        int32_t d1 = time_ms() - g_keepalive_last[1];
        pthread_mutex_unlock(&g_keepalive_lock);
        lvdp_msg_t m;
        if (d0 > KEEPALIVE_TIMEOUT_MS || d1 > KEEPALIVE_TIMEOUT_MS) {
            memset(&m, 0, MSG_SIZE);
            m.type = (d0 > KEEPALIVE_TIMEOUT_MS) ? EVT_MISSING_KEEPALIVE
                                                 : EVT_SEND_KEEPALIVE;
            m.kind = 2;
            send_to_lvdpmain(&m);
        }
    }
}

/* keepalive_seen  /* VA 0x191a0 */ —— 通道 4/5 收到任何包即刷新对应时间戳 */
static void keepalive_seen(int32_t ch)
{
    pthread_mutex_lock(&g_keepalive_lock);
    g_keepalive_last[ch - 4] = time_ms();
    pthread_mutex_unlock(&g_keepalive_lock);
}

/*
 * wp_notify_thread  /* VA 0x1920c */
 * 周期把环形缓冲 Wp 报给 psm：不经过内部邮箱，直接对 g_psm_fd send（FUN_00013200）。
 * 每 300ms：ring_step_notify(&g_ring, g_psm_fd)（FUN_000124e4）：
 *   watchdog 计数 +0x34bc，超 2700000 单位触发 FUN_00011e48 强推 Wp；
 *   pts→offset 换算（FUN_00011bec，丢帧打 "[LVDP] Set LossFlag"）；
 *   组 {0xf006, kind=2, +0x10=Wp} → send(psm_fd)；状态 4 追平后退出：
 *   发 {0x301b} + "LvdpThd_WpNotify End!!!!!!!!!!!!!"。
 */
static void wp_notify_thread(void)
{
    int32_t fd = g_psm_fd;                    /* FUN_00013200 */
    if (ring_step_notify(&g_ring, fd) == 0) { time_ms(); return; }
    usleep(2000000);
    for (;;) {
        int32_t t0 = time_ms();
        if (ring_step_notify(&g_ring, fd) == 0) break;
        while (time_ms() - t0 < 300) usleep(10000);   /* 300ms 节拍 */
    }
    lvdp_msg_t m; memset(&m, 0, MSG_SIZE);
    m.type = MSG_WP_THREAD_END;
    send(fd, &m, MSG_SIZE, 0);
    puts("LvdpThd_WpNotify End!!!!!!!!!!!!!");
    g_wpnotify_run = 0;
    pthread_mutex_destroy(&g_wpnotify_lock);
}

/* ================================================================== */
/* 环形缓冲管理                                                          */
/* ================================================================== */

/*
 * ring_attach  /* VA 0x120dc */
 * (ring, msg) —— pvc_convaddr_be2nw(phys&~0xfff) → open("/dev/mem") →
 * mmap(size+页内偏移) → ring{state=1, buf_top, log_top, buf_size, devmem_fd,
 * rcv_start_offset}；打印 RingBufInfo PhyAdr/LogAdr 两行（原字符串实证）。
 */
/* ring_reset  /* VA 0x11f80 */ —— memset 0x50 + 锁初始化 */
/* ring_destroy /* VA 0x11fa8 */ —— 销锁 + 清零 */
/* ring_unmap  /* VA 0x121fc */ —— munmap + close(devmem_fd) */
/*
 * ring_step_notify  /* VA 0x124e4 */
 * watchdog pts 计数 +0x34bc；超时窗（2.7M 单位）触发 FUN_00011e48（内部再调
 * FUN_00011bec 做 pts→地址换算，遇跳变打印 "[LVDP] Set LossFlag"）；
 * 计算 Wp 后组 {0xf006, kind=2, +0x10=Wp} → send(psm_fd)；
 * 末包条件打印 "[LVDP] SetLastPacket"/"Last NotifyWp(Wp=…, TimeoutPts=…)"。
 */

/* ================================================================== */
/* App 侧入站包（媒体通道 1/2/3）                                        */
/* ================================================================== */

/*
 * on_media_channel_readable  /* VA 0x12eb4 的分发段 */
 * 通道 1/2/3 可读：FUN_000196b0 取通道端口上下文 + FUN_000185a4 媒体上下文
 * → 两类入站包：
 *   ① app_frame_request_recv（FUN_000189d8）：recvfrom 0xffff；
 *      <0x20 → "unknown udp packet.. (length = %#x)"；包 +0x10 为 '!'(0x21)
 *      且上下文 state==2 → FUN_00018484(pts 区间→环形地址) → readv(0x20 前缀
 *      +payload) → 组 {0x10000,…} 回 psm；readv 失败打印 "readv error %d(%d)"。
 *      NOTE(推测)：包语义为"按 PTS 区间选帧回看"（App 拖动进度条场景）。
 *   ② app_ctrl_recv（FUN_00012248）：ring 状态机驱动的 PTS 同步/停止包。
 */
static void on_media_channel_readable(int32_t ch)
{
    pvcbuf_t *b = media_ctx_find_by_ch(ch);
    app_ctrl_recv(b, get_ch_fd(ch));
}

/*
 * app_ctrl_recv  /* VA 0x12248（ring 状态机驱动） */
 * (mgr, fd)：
 *   state==2 → recvfrom 0xd8：解析大端 PTS；PTS==0 → 定基准
 *     （"[LVDP] Set First PacketPts = %d, precvBufAdr = 0x%p"）；
 *     否则拷 0xa0 参数块；PTS 写回 ring；
 *   state 0/4 → recvfrom 0x38："[LVDP] State Stop(Pts=%d)"（停止同步）；
 *   其余 → recv 2 + readv(0x38+0xa0)（周期同步包，含 0xa0000000 状态字）。
 */

/* ================================================================== */
/* 出站 UDP 包构造                                                       */
/* ================================================================== */

/*
 * mjpeg_header_build  /* VA 0x18020 */
 * (pts, seq, last, media_a, media_b, media_c, hdr30)：
 *   0x30 字节头，大端字段：+0..7 PTS/seq 掩码、+0x08 last 标志、
 *   +0x09..0x0e 本机 MAC（NETUTIL_GetMacAddr）、+0x10 =0x21、+0x11 =0xff、
 *   +0x12.. 媒体号/帧率/码率/状态（0x6016/0x6017 落地的全局）。
 *   常驻复位调用：FUN_00018020(0,-1,0,0,-1,-1,&DAT_0002a528)。
 */
/*
 * av_header_build  /* VA 0x1818c */
 * (pts, val, hdr38)：0x38 字节头，+0x10=0x61 类型字节、大量 0xff 掩码、
 *   后半为电路参数 g_circuit_*（JPEG_INFO 0x6016 存的那组）。
 */
/*
 * udp_two_part_send  /* VA 0x13318 */
 * (mgr, hdr, hdr_len, payload, payload_len)：
 *   首次调用：get_app_peer 取 App ip:port → UDP socket + connect；
 *   并向 psm 发 {0x6042, kind=2, +0x10=本机端口}（NOTIFY_MYPORT）；
 *   send(hdr) + send(payload)（MSG_OOB|MSG_DONTROUTE 0x8000 标志）；
 *   失败 perror("[LVDP] send(Data)")。
 *   对偶复位 FUN_000134bc：关 socket/pvc fd、上报端口 0。
 */

/* ================================================================== */
/* 清点表 —— lvdp 全部真实函数（PLT 桩 0x10f70..0x112a8、.plt 第二拷贝
 *    0x3b000.. 不计；_init/_fini/entry/_FINI_0/_INIT_0 略）                   */
/* ================================================================== */
/*
 * VA        重建名                                  一句话语义
 * 0x112b4   audio_enable_notify                     NETUTIL 音频位变化→0x6014 信息包×3 推 App
 * 0x113b8   lvdp_main                               select 路由主循环
 * 0x11a38   gmon_stub / 0x11a5c empty_fini0         链接器桩
 * 0x11b34   ring_pts_lookup                        (mgr,pts)→环形地址（越界判 0）
 * 0x11bec   ring_pts_to_addr                        pts→Wp 换算+丢帧标记("Set LossFlag")
 * 0x11e48   ring_timeout_advance                    watchdog 步进+"SetLastPacket"
 * 0x11f80   ring_reset / 0x11fa8 ring_destroy       0x50 管理器复位/销毁
 * 0x11fd0   ring_start_stream                       0x601f 入口：PTS 窗初始化置态 2
 * 0x12090   ring_state_getset                       取/置 ring.state（含 2..4 迁移清理）
 * 0x120dc   ring_attach                             /dev/mem 映射环形缓冲
 * 0x121fc   ring_unmap                              munmap+close
 * 0x12248   app_ctrl_recv                           App 控制包(PTS 同步/停止)状态机
 *           （FUN_00012eb4 把非 1/2/3 通道的未知 fd 也路由到此：探活杂包丢弃）
 * 0x124e4   ring_step_notify                        300ms 周期 Wp 通知(0xf006)
 * 0x12660   ring_flag_need_close                    mgr+0x4c=1+puts("LvdpAudioRcvMng_NeedSocketClose")
 * 0x12674/7c/84/8c be_lo16/hi16/b2/b3              大端取字节四件套
 * 0x12694   time_ms                                 gettimeofday→ms
 * 0x126f0   mem_free / 0x126fc build_reply_msg      free 包装 / 组回执消息
 * 0x12744   shm_attach / 0x1277c shm_detach         SysV shm 取块/摘除
 * 0x127a0   shm_destroy                            IPC_RMID
 * 0x12980   mq_open_wrap / 0x129a8 mq_close_wrap    /mq_jpeg /mq_audio
 * 0x129cc   mq_receive_wrap / 0x12a70 mq_send_wrap  mq 收/发(EAGAIN 自愈重发)
 * 0x12b30   unix_socket_create / 0x12b68 bind+listen 0x12bd0 accept 包装
 * 0x12c28   unix_connect / 0x12c70 recv_msg(0x1e8) / 0x12cdc send_msg(0x1e8)
 * 0x12d18   sock_close / 0x12d28 udp_socket_open     /dev/mem close 对
 * 0x12dec   fd_close                                通用 close
 * 0x12dfc   udp_bind_get_port                       bind(+临时端口)
 * 0x12eb4   on_media_channel_readable               媒体通道入站分发
 * 0x12f78   udp_send_from_reply                     回执→UDP（shm/内联两种负载）
 * 0x13138   udp_send_keepalive                      2 字节探活 → App
 * 0x131f0   set_psm_fd / 0x13200 get_psm_fd         0x2a238 存取
 * 0x13210   pvc_fd_open(0) / 0x13238 pvc_fd_close   直发媒体路径 fd（0x2a23c）
 * 0x13318   udp_two_part_send                       头+payload 两段 send(含 MYPORT 上报)
 * 0x134bc   udp_direct_sock_reset                    关直发 socket+上报端口0
 * 0x1353c   udp_send_or_reset / 0x1356c udp_send_to  发送辅助对（失败走 0x134bc）
 * 0x1372c   circuit_open                            0x6012 建 UDP 通道/探活线程
 * 0x14078   audio_streamer_cleanup                  mq_close×2+计数清零+pthread_exit
 * 0x140b0   audio_streamer                          mq_audio 消费+分片直发线程
 * 0x14618   audio_thread_stop                       mq 排空+join+残余清理
 * 0x14808   av_caps_bytes_pack                      音频能力位打包（0x14838 用）
 * 0x14838   av_socket_reopen                        音频位变化→mq 停止信号+能力刷新
 * 0x148fc   info_kind_get                           0x2b4da（10/0xb/0xc/0xd）
 * 0x1490c   media_id_get / 0x14f7c audio_flag0      0x2b4d8 / 0x2c416
 * 0x14f8c   audio_flag1_get / 0x14f9c audio_flag2   0x2c417/0x2c418
 * 0x1491c   circuit_params_pack                     0x6016 全参数→0x14 字块
 * 0x14998   audio_caps_pack                         0xb INFO→能力四字组
 * 0x14ae8   audio_info_copy                         0x6017：pvc_memcpy_from_be 四规格
 * 0x14e6c   circuit_active_get                      0x2c414
 * 0x18020   mjpeg_header_build                      0x30B MJPEG 头（MAC/PTS/seq）
 * 0x180a8   mjpeg_header_fill                        头后段填充（+0x24..0x30）
 * 0x1818c   av_header_build                         0x38B AV 头（0x61+ff 掩码）
 * 0x183a0   media_state_flush                        MediaId/FPS/RATE 打印+0x10007 上报
 * 0x18484   ring_range_lookup                       选帧请求 pts 区间→环形地址
 * 0x185a4   pvcbuf_find / 0x18760 media_ctx_flush    pvc 缓冲查找 / 媒体上下文收尾
 * 0x185dc   media_ctx_alloc                         timer_create 媒体节拍器（1/2/3 通道）
 * 0x188a0   pvcbuf_free                             pvc_munmap+close+清 0x18
 * 0x18904   pvcbuf_register                         4K 对齐校验+pvc_mem_open(2)+mmap
 * 0x189d8   app_frame_request_recv                  '!' 选帧包→readv→0x10000 通知
 * 0x18c88   rp_update                                RP 推进（回绕+单调校验）
 * 0x18d08   reply_enqueue_tail / 0x18d9c push_front  回执链表
 * 0x18e08   reply_find / 0x18e50 reply_remove        节点查找/摘链
 * 0x18ed8   send_to_lvdpmain                         工作线程→main 一次性邮箱
 * 0x18ff0   keepalive_monitor(线程体 LAB)            5s 周期探活监测
 * 0x190d8   keepalive_thread_start                   建监测线程（幂等）
 * 0x19150   keepalive_thread_stop                    cancel+锁销毁
 * 0x191a0   keepalive_seen                           通道 4/5 时间戳刷新
 * 0x1920c   wp_notify_thread                         Wp 推进+0xf006 通知线程
 * 0x1936c   wpnotify_thread_start / 0x193f8 stop     建线程(栈 0x40000)/停线程
 * 0x1944c   peer_book_update                         通道表 ip/port 登记（0x6012）
 * 0x194c4   get_app_peer                             fd→App ip+两端口
 * 0x19580   ch_take_active / 0x195b4 set_ch_fd       通道 active 测清 / fd 登记
 * 0x195e8   get_ch_fd                                0x2a270+ch*0x20
 * 0x19604   ch_close / 0x1963c circuit0_active       通道关闭 / 0x2a258 读
 * 0x19678   any_media_open                            通道 1/2/3 任一 active
 * 0x196b0   ch_field4_get                             0x2a274+ch*0x20（关闭配对用）
 * 0x196cc   fini_walker                               .fini_array 遍历
 * （0x19734 _fini；PLT 桩 0x10f70..0x112a8 与 .plt 第二拷贝 0x3b000.. 不计）
 */
