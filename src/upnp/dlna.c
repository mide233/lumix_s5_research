/*
 * ============================================================================
 *  Panasonic LUMIX DC-S5 固件 —— /usr/pvc/bin/dlna 重建源码（主入口/协议骨架/定制点）
 * ============================================================================
 *
 * 【身份与 lineage】
 *   ELF: 32-bit ARM LSB, 动态链接, stripped, prelinked；.text 0x11f98..0xfc6cc。
 *   依赖: libpthread librt libcrypto.so.1.0.0 libnetutil.so(松下) libpvc.so(松下) libc。
 *   【结论：无任何开源上游】。非 Platinum UPnP / libupnp / miniupnpd / CyberLink，
 *   而是松下自研 "NCE UPnP SDK"（USER-AGENT: Panasonic-UPnPSDK/1.00 DLNADOC/1.50），
 *   由三部分组成（函数内 __FILE__ 断言串直接给出原始源文件名）：
 *     1. nce_upnp_*.c   —— 自研 UPnP 栈（d_*=设备侧, c_*=控制点侧）
 *     2. kdm_prc*.c     —— KDM 应用层（DLNA 媒体服务器业务：SOAP 动作/内容数据）
 *     3. upp_av_xml_*.c —— AV XML 辅助库（特性表/公共 XML）
 *   作用：相机作为 DLNA DMS(M-DMS-1.50) + UPnP 设备（MediaServer/MediaRenderer/
 *         DPSPrinter/WANConnectionDevice 可选注册），由 psm 通过 fork+execl 拉起，
 *   通过 /tmp/unix_sockstream_psm_dlna 三个 UNIX 流套接字与 psm 通信。
 *
 * 【进程模型】（全部由本轮反编译验证）
 *   psm(父) --execl(mode,6 串,2 数,…)--> dlna
 *     main: 注册信号 → 解析 argv → 构建 app_start_config_t(回调表) → NceStart()
 *     NceStart: 3 个信号量 + 拉起 NceMainThread 线程(栈 0x25800, detached)
 *     NceMainThread: 命令套接字(127.0.0.1:55300/55301 UDP) + KdmAppInit(SysV 消息队列
 *       key 0x27750101) → 等"放行"信号量 → 事件循环(NceQueueGet→NceEventDispatch)
 *       直到收到内部事件 0x15(关机)。
 *   设备/控制点句柄表: 两张 malloc(0x149024) 大表（设备侧+CP侧）。
 *
 * 【地址→层速查】(详见 inventory_dlna.md 全函数清点)
 *   0x011f98  main(本文重建)            0x29608  NceStart
 *   0x2815c   NceEventDispatch          0x2ab04  NceStop
 *   0x3ae1c   KdmAppInit                0x3b280  KdmDeviceRegister
 *   0x3cfe0   KdmSoapActionExecute(服务分发)
 *   0x3ec2c   ContentDirectory 动作分发  0x40a14  ConnectionManager 动作分发
 *   0x0d46c0  设备描述 XML 生成(pana 扩展)         0xf6f90  设备侧 SOAP 请求处理
 * ============================================================================
 */

/* 说明：本文件是"可读重建"，不是可编译单元——保留了原始 32 位地址常量、
 * DAT_ 全局与栈布局；包含头仅用于类型参考。 */
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <signal.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <net/if.h>

/* ========================================================================== */
/* ===== 全局符号（.data/.bss，Ghidra DAT_ 归位）                            */
/* ========================================================================== */

typedef int32_t (*nce_app_cb_t)(int32_t status, void *info);

/* main 的 argv 解析结果 —— VA 0x120396c (.data)
 * psm 侧 execl("/usr/pvc/bin/dlna", mode_str, s1..s6 ... 见 psm/00039f20):
 *   execl(path, argv[0]=mode十进制串, 串1, 串2, 串3, argv[4]=option十进制串,
 *         串4, 串5, 串6, argv[8]=param十进制串, NULL) */
typedef struct {
    int32_t mode;    /* +0x00 strtol(argv[0])  模式号：选择回调表变体(<=1 / >1) */
    int32_t option;  /* +0x04 strtol(argv[4])  位掩码：bit1=描述/CP 变体, bit2=调试日志 */
    int32_t param;   /* +0x08 strtol(argv[8])  透传参数(语义未明) NOTE(推测) */
} dlna_args_t;
static dlna_args_t *g_args = (dlna_args_t *)0x120396c;

/* NCE 启动配置（main 构建，0xCC 字节；NceStart 原样存入 DAT_0014c8e4 = 0x14c8e4）。
 * 回调槽 = DAT_0014c8e4 + 0x34 + i*4 = DAT_0014c918 + i*4，被 NceEventDispatch 按事件号调用。
 * 各槽实际原型不同（1~5 参），故存原始地址，调用处经 CB() 转型。 */
typedef struct {
    uint32_t evt_ids[13];    /* +0x00 固定 10..22，与 NceEventDispatch case 0x0A..0x16(事件类)对应 NOTE(推测) */
    uint32_t cb[29];         /* +0x34 应用回调表（29 槽，NceStart 校验全部非空；存代码地址） */
    char friendly_name[32];  /* +0xA8 = argv[3] 截 32 字节（设备 friendlyName 源） */
    uint32_t log_level;      /* +0xC8 = (option & 4) ? 1 : 0；NceStart 校验必须 <2 */
} app_start_config_t;        /* 总长 0xCC */

/* 回调调用转型（原型按事件号各异，统一按可变形参调用） */
#define CB(slot, ...) ((int32_t (*)(int32_t, ...))NCE_APP_CFG->cb[slot])(__VA_ARGS__)

/* 关键全局 */
#define NCE_STATE          (*(int32_t *)0x14c5dc)  /* 0=未启 1=运行 2=已停 */
#define NCE_START_FLAGS    (*(uint32_t *)0x2354b4)/* bit0=就绪 bit1=启动失败完成 bit2=事件子系统OK bit3=停止请求 */
#define NCE_ROLE           (*(int32_t *)0x123a2c)  /* 运行角色 1..5，启动后经内部命令置位 NOTE(推测) */
#define NCE_FRIENDLY_NAME  ((char *)0x23546c)     /* 32B 设备名缓存 */
#define NCE_APP_CFG        ((app_start_config_t *)0x14c8e4) /* NceStart 保存的回调配置 */
#define NCE_EVT_DATA       ((uint8_t *)0x14d0f8)  /* 事件数据暂存区(各 case 复用) */
#define NCE_EVT_DATA2      ((uint8_t *)0x14d038)  /* 事件数据暂存区 2(0xacB) */
#define NCE_QUEUE_RUN      (*(int32_t *)0x119f60) /* 事件循环开标志 */
#define NCE_QUEUE_ID       (*(int32_t *)0x119f58) /* 事件队列 id */
#define NCE_LOG_LEVEL      (*(int32_t *)0x14f990)
#define PSM_SOCKS          ((int32_t *)0x12397c) /* 3 个 psm_dlna UNIX 流套接字 */
#define CMD_SOCK_A         (*(int32_t *)0x123a24)/* 127.0.0.1:55300 UDP 内部命令套接字 */
#define CMD_SOCK_B         (*(int32_t *)0x123a28)/* 127.0.0.1:55301 UDP */
#define EVT_SOCKPAIR       ((int32_t *)0x123990) /* socketpair(AF_UNIX,SOCK_STREAM) */
#define SEM_START          ((sem_t *)0x2354c8)  /* NceStart↔工作线程握手 */
#define SEM_APPGO          ((sem_t *)0x2354dc)   /* KDM 应用侧放行信号 */
#define SEM_STOP           ((sem_t *)0x2354b8)
#define SEM_QUEUE          ((sem_t *)0x2354ec)
#define DEV_HANDLE_TABLE   ((void *)0x123a30)    /* malloc(0x149024) 设备句柄表 */
#define CP_HANDLE_TABLE    ((void *)0x1441d0)    /* malloc(0x149024) 控制点句柄表 */

/* 事件队列：30 项环形，每项 0xa0=160B，基址 DAT_0017a3d4，头/尾 +0/+4，锁在 +0x8 */
#define NCE_QUEUE_BASE      ((uint8_t *)0x17a3d4)
#define NCE_QUEUE_DEPTH     30

/* ---- 重建中引用、但仅在清点表中给出语义的函数（前向说明，非本文件重放）----
 *   NceSsdpByebyeCp(0x2a968)/NceSsdpByebyeDev(0x20094)  SSDP byebye 广播
 *   NceThreadsJoinAll(0x2d8dc)                          停止时回收线程
 *   NceAdvertiseInit(0x2933c)                           SSDP alive 首播
 *   NceDeviceDescriptionBuild(0x20058)                  描述缓冲组装
 *   NceWorkerThreadCreate(0x2d778)                      定时器/工作线程(栈0x8000)
 *   NceQueuePostShutdown(0x294b8)                       投递 0x15 关机事件
 *   KdmWaitCompletion(0x421e8)                           等待动作执行完成(0x2005 超时)
 *   NceContentLengthGet(0x70298)                        应答长度统计
 *   KdmDevInfoRefer(0x64d00)/NceDevInfoRefer(0xdde10)   设备信息表查询
 *   NceHttpRespondSend(0x9f344)/NceHttpErrorSend(0xb3bf8) HTTP 应答发送
 *   NceSessionToSock(0xb0c40)                           会话→套接字
 *   NceInternal16(0x45970)/NceAllocMsgBuf(0x2d6ac)      内部事件 0x16 处理
 *   NceLog(0xa31c4)                                     日志(level,__FILE__,line,fmt)
 * -------------------------------------------------------------------------- */

/* 设备信息表项 —— 仅重建已验证字段偏移，其余为不透明区 NOTE(推测)：
 *   +0x000 UDN, +0x0be manufacturer, +0x17c modelName, +0x23a friendlyName,
 *   +0x3ff deviceType, +0x42ac 注册对端 IP, +0x83f modelNumber, +0x9c0 modelURL,
 *   +0x11c0 modelDescription, +0x1200 X_AdditionalFunction, +0x1220 X_FirmVersion,
 *   +0x1228 X_CamCategory, +0x1298 X_ProtocolVersion, +0x12a0 服务数(int16),
 *   +0x12a2+i*0x394 服务项（基址 0x668 服务类型 / 0x6fc 控制URL，项长 0x1e4）,
 *   +0x15c SOAP 动作回调指针, +0x174 服务数(uint16,控制 URL 匹配用) */
typedef struct { uint8_t opaque[0x4300]; } dev_info_t;

typedef struct {
    uint32_t status;           /* HTTP 状态码 */
    uint32_t content_length;
    const char *content_type;
    const char *body;
} nce_http_resp_t;              /* FUN_0009f344 的第 4 参(0x10B),NOTE(布局推测) */

typedef int32_t (*dev_soap_cb_t)(uint16_t session, uint32_t devhandle, void *req_info);

/* UPnP 服务类（KdmSoapActionExecute 用 action_id 高 4 位分发） */
#define SVC_CONTENTDIR     0x10000000u  /* urn:schemas-upnp-org:service:ContentDirectory:1 */
#define SVC_CONNMANAGER     0x30000000u /* urn:schemas-upnp-org:service:ConnectionManager:1 */
#define SVC_AVTRANSPORT     0x50000000u /* urn:schemas-upnp-org:service:AVTransport:1 */
#define SVC_WANIPCONN       0xe0000000u /* urn:schemas-upnp-org:service:WANIPConnection:1 */
#define SVC_DPS_CONNMGR     0xf0000000u /* urn:schemas-cipa-jp:service:DPSConnectionManager:1(CIPA DPS,配合 pana:X_PTPPortNo) */

/* ContentDirectory 动作号（位标志，KdmContentDirectoryActionDispatch） */
#define CD_ACTION_GETSEARCHCAP         0x10000001u /* GetSearchCapabilities */
#define CD_ACTION_GETSORTCAP           0x10000002u /* GetSortCapabilities */
#define CD_ACTION_GETSYSUPDATEID       0x10000004u /* GetSystemUpdateID */
#define CD_ACTION_BROWSE               0x10000008u /* Browse */
#define CD_ACTION_SEARCH               0x10000010u /* Search */
#define CD_ACTION_CREATEOBJ            0x10000020u /* CreateObject */
#define CD_ACTION_DESTROYOBJ           0x10000040u /* DestroyObject */
#define CD_ACTION_UPDATEOBJ            0x10000080u /* UpdateObject */
#define CD_ACTION_IMPORTRES            0x10000100u /* ImportResource */
#define CD_ACTION_EXPORTRES            0x10000200u /* ExportResource */
#define CD_ACTION_STOPTRANSFER         0x10000400u /* StopTransferResource */
#define CD_ACTION_GETTRANSFERPROG      0x10000800u /* GetTransferProgress */
#define CD_ACTION_DELETERES            0x10001000u /* DeleteResource */
#define CD_ACTION_CREATEREF            0x10002000u /* CreateReference */
#define CD_ACTION_GETFEATURELIST       0x10004000u /* GetFeatureList */
#define CD_ACTION_GETSVCRESETTOKEN     0x10008000u /* GetServiceResetToken */
#define CD_ACTION_X_GETSTARTINDEX      0x10010000u /* X_GetStartingIndex (松下扩展) */
#define CD_ACTION_X_XGETSTARTINDEX     0x10020000u /* X_XGetStartingIndex (松下扩展) */
#define CD_ACTION_X_UPLOADPROFILES     0x10080000u /* X_GetDLNAUploadProfiles (松下扩展) */
#define CD_ACTION_X_P87WEBAUM          0x10800000u /* X_p87GetWebAlbumInfo (松下扩展) */

/* ConnectionManager 动作号 */
#define CM_ACTION_GETCONNIDS           0x30000008u /* GetCurrentConnectionIDs */
#define CM_ACTION_GETCONNINFO          0x30000010u /* GetCurrentConnectionInfo */
#define CM_ACTION_GETPROTOINFO         0x30000001u /* GetProtocolInfo */

/* NCE 内部事件号（NceEventDispatch switch；0x15=关机） */
#define NCE_EVT_SHUTDOWN               0x15

/* 内部错误码（原文以负数返回，保持保真） */
#define NCE_E_ARGS      (-0x7d)  /* 参数/句柄无效 */
#define NCE_E_STATE     (-0x8c)  /* 未初始化(DAT_0017a7f8==0) */
#define NCE_E_NOACTION  (-0x8b)  /* 未知动作/服务 */
#define NCE_E_INTERNAL  (-0x67)
#define NCE_E_BUSY      (-0x75)
#define NCE_E_TIMEOUT   (-0x73)
#define KDM_E_SOAPINVAL (-0x86)  /* SOAP 参数非法 */
#define KDM_E_RANGE     (-0x75)  /* 参数越界(如 RequestedCount>=0x33) */
#define KDM_E_INTERNAL  (-0x67)  /* 0xffffff99:KDM 内部错误(原文件通用返回) */
#define KDM_E_NOARG     (-0x8e)  /* 0xffffff8e:缺少必需 SOAP 参数 */
#define KDM_E_NOSES     (-0x80)

/* ========================================================================== */
/* ===== 1. main —— VA 0x11f98（.text 起点；Ghidra 未建函数，标为 DAT_00011f98，
 *          本函数由 objdump 反汇编手工重建，控制流与常量逐条保真）            */
/* ========================================================================== */

/*
 * psm 调用形态（见 output/decompiled/psm/00039f20_FUN_00039f20.c）：
 *   execl("/usr/pvc/bin/dlna", mode_str, s+0x19, s+0x05, s+0x0f, opt_str,
 *         s+0x23, s+0x2d, s+0x37, param_str, NULL);
 * 即 argv[0] 是十进制模式串（非常规程序名），argc>1 才继续。
 */
int main(int argc, char *argv[]) /* VA 0x11f98 */
{
    app_start_config_t cfg;         /* 栈上 0xCC 字节（原始为 sp+0xa8 起） */
    char buf1[60], buf2[60], buf3[60], buf4[60], buf5[60], buf6[60]; /* 六个配置串(60B) */
    struct { int32_t code; } psm_err;
    int32_t i, ret;

    /* 1~4,6,8,9,11,13~15,10,12,17~22 全部注册到 0x1002930 —— 该地址位于
     * .rodata(0xfc6d4..0x1094bc) 而非代码段，一旦真正触发信号内核将直接强杀进程，
     * 等效"信号=硬退出，由 psm 重启"策略。NOTE(推测：设计意图) */
    {
        static const uint8_t sigs[] = {1,2,3,4,6,8,9,11,13,14,15,10,12,17,18,19,20,21,22};
        for (i = 0; i < (int)sizeof(sigs); i++)
            signal(sigs[i], (void (*)(int))0x1002930);
    }

    if (argc <= 1)
        return -1;

    g_args->mode   = (int32_t)strtol(argv[0], NULL, 10);  /* argv[0] 即模式号 */
    strcpy(buf1, argv[1]);
    strcpy(buf2, argv[2]);
    strcpy(buf3, argv[3]);                                /* 同名串再拷入 cfg.friendly_name */
    g_args->option = (int32_t)strtol(argv[4], NULL, 10);
    strcpy(buf4, argv[5]);
    strcpy(buf5, argv[6]);
    strcpy(buf6, argv[7]);
    g_args->param  = (int32_t)strtol(argv[8], NULL, 10);

    /* --- 构建 app_start_config_t（回调表 29 槽 + 事件号表） --- */
    for (i = 0; i < 13; i++)
        cfg.evt_ids[i] = 10 + i;               /* 10..22 */
    /* 起动结果回调 ×3（角色 1/3/2 各一槽，全部 0x13d3c） */
    cfg.cb[0]  = 0x13d3c;
    cfg.cb[1]  = 0x13d3c;
    cfg.cb[2]  = 0x13d3c;
    cfg.cb[3]  = 0x13de0;
    /* 槽位取值随 mode 与 option 变化（mode<=1 用 0x15a2c 组，mode>1 用 0x15028 组；
     * option&2 决定槽[8] 用 0x14748/0x1455c）——以下为 mode>1 分支实测值 */
    cfg.cb[4]  = 0x15028;
    cfg.cb[5]  = 0x14d98;
    cfg.cb[6]  = 0x15190;
    cfg.cb[7]  = 0x14320;
    cfg.cb[8]  = ((g_args->option & 2) ? 0x14748 : 0x1455c);
    cfg.cb[9]  = 0x14380;
    cfg.cb[10] = 0x14a54;
    cfg.cb[11] = 0x14aac;
    cfg.cb[12] = 0x14b08;
    cfg.cb[13] = 0x14ba4;
    cfg.cb[14] = 0x14b04;
    cfg.cb[15] = 0x14ca4;
    cfg.cb[16] = 0x13d3c;
    cfg.cb[17] = 0x148d4;
    cfg.cb[18] = 0x15db8;
    cfg.cb[19] = 0x152a0;
    cfg.cb[20] = 0x14d3c;
    cfg.cb[21] = 0x13d3c;
    cfg.cb[22] = 0x14380;
    cfg.cb[23] = 0x15e08;
    cfg.cb[24] = 0x15e0c;
    cfg.cb[25] = 0x15e10;
    cfg.cb[26] = 0x15e14;
    cfg.cb[27] = 0x15e18;
    cfg.cb[28] = 0x15d94;

    strncpy(cfg.friendly_name, buf3, 32);      /* 32 字节，含截断 */
    cfg.log_level = (g_args->option & 4) ? 1 : 0;

    ret = NceStart(&cfg);
    if (ret != 0) {
        /* 启动失败：把错误码 0xa000 经 psm 套接字 0 上报（消息体 0x1e8B） */
        psm_err.code = 0xa000;
        PsmNotifySend(PsmSockGet(0), -1, &psm_err);
        return -1;
    }
    return 0;  /* 成功路径 0x12374 未逐指令核对，按 ELF 控制流推断直接返回 NOTE(推测) */
}

/* ========================================================================== */
/* ===== 2. psm 胶水层                                                        */
/* ========================================================================== */

/* 经 psm UNIX 流套接字上报（消息体固定 0x1e8B；psm_dlna 家族可挂钩点） */
void PsmNotifySend(int fd, int32_t msg_type, void *info) /* VA 0x12dd0 */
{
    uint8_t msg[0x1e8];
    memset(msg, 0, sizeof(msg));
    *(int32_t *)(msg + 0) = 1;            /* 头部标志 */
    *(int32_t *)(msg + 4) = (msg_type != 0);/* 类型位 */
    *(int32_t *)(msg + 8) = *(int32_t *)info;   /* 首字透传(调用方给 0xa000 等错误码) */
    send(fd, msg, sizeof(msg), 0);
}

/* 连接 3 个 /tmp/unix_sockstream_psm_dlna（失败无限重试,usleep 轮询） */
int32_t PsmSocketsConnect(void) /* VA 0x12e34 */
{
    int32_t *p = PSM_SOCKS;
    struct sockaddr_un sa = {.sun_family = AF_UNIX,
                             .sun_path = "/tmp/unix_sockstream_psm_dlna"};
    do {
        *p = socket(AF_UNIX, SOCK_STREAM, 0);
        while (connect(*p, (struct sockaddr *)&sa, sizeof(sa) - 1) < 0) {
            perror("connect");
            usleep(1);
        }
        p++;
    } while (p != PSM_SOCKS + 3);
    return 0;
}

int32_t PsmSockGet(uint32_t idx) /* VA 0x12ee4 —— idx<3 返回对应 psm 套接字,否则 -1 */
{
    return (idx < 3) ? PSM_SOCKS[idx] : -1;
}

void EventSocketpairInit(void) /* VA 0x13c90 */
{
    socketpair(AF_UNIX, SOCK_STREAM, 0, EVT_SOCKPAIR);
}

void PsmNotifyLockInit(void) /* VA 0x15ef8 —— 上报计数锁 */
{
    *(int32_t *)0x1239ec = 0;
    sem_init((sem_t *)0x1239f0, 0, 1);
}

/* ========================================================================== */
/* ===== 3. NCE 栈核心（启动/停止/事件分发/队列）                              */
/* ========================================================================== */

void NceLogLevelSet(int32_t level) /* VA 0x168dc */
{
    NCE_LOG_LEVEL = level;
}

/* 内部命令套接字：UDP 127.0.0.1:55300 + 55301（psm/内部模块向本守护注入命令） */

/* 队列消息项（每项 0xa0B，此处只重建前 8B 语义；kind=内部事件号） */
typedef struct { uint32_t kind; void *data; } queue_msg_t;
int32_t NceCmdSocketsInit(void) /* VA 0x169a8 */
{
    struct sockaddr_in sa;
    CMD_SOCK_A = socket(AF_INET, SOCK_DGRAM, 0);
    if (CMD_SOCK_A < 0) return -1;
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = inet_addr("127.0.0.1");
    sa.sin_port = htons(0xd804);           /* 55300 */
    if (bind(CMD_SOCK_A, (struct sockaddr *)&sa, sizeof(sa)) != 0) return -1;
    CMD_SOCK_B = socket(AF_INET, SOCK_DGRAM, 0);
    if (CMD_SOCK_B < 0) { close(CMD_SOCK_A); return -1; }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_addr.s_addr = inet_addr("127.0.0.1");
    sa.sin_port = htons(0xd805);           /* 55301 */
    if (bind(CMD_SOCK_B, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        close(CMD_SOCK_A);
        return -1;
    }
    return 0;  /* 反编译体中尚有第三段分支（0x169a8+），同型 NOTE(未全量核对) */
}

void NceCmdSocketsClose(void) /* VA 0x16b74 */
{
    close(CMD_SOCK_A);
    close(CMD_SOCK_B);
}

int32_t NceSemInit(sem_t *s) /* VA 0x2d4f8 */
{
    int r = sem_init(s, 0, 0);
    if (r != 0) perror("sem_init error");
    return r == 0;
}

void NceSemPostFlag(sem_t *s, uint32_t flag) /* VA 0x2d54c —— 置启动标志并 V 操作 */
{
    NCE_START_FLAGS |= flag;
    sem_post(s);
}

int32_t NceSemWait(sem_t *s) /* VA 0x2d598 */
{
    sem_wait(s);
    return 1;
}

int32_t NceHandleTablesAlloc(void) /* VA 0x2938c —— 设备/CP 两张 0x149024B 句柄表 */
{
    /* DAT_00123a30 / DAT_001441d0 两个 .bss 指针 */
    void **dev = (void **)0x123a30, **cp = (void **)0x1441d0;
    if (*dev == NULL) *dev = malloc(0x149024);
    if (*cp == NULL)  *cp  = malloc(0x149024);
    return (DEV_HANDLE_TABLE != NULL && CP_HANDLE_TABLE != NULL);
}

/* NCE 主入口：由 main 调用。返回 0 成功；-4 已运行 / -3 参数 / -2 子系统失败 / -1 未就绪 */
/* 工作线程：初始化命令套接字与 KDM 子系统，等待放行后进入事件循环 */
void NceMainThread(void);            /* VA 0x29114（实现见下） */

int32_t NceStart(app_start_config_t *cfg) /* VA 0x29608 */
{
    pthread_attr_t *attr = (pthread_attr_t *)0x22f034;
    int i, ok = 1;

    if (NCE_STATE != 0) return -4;                       /* 已在运行 */
    if (cfg == NULL) return -3;
    for (i = 0; i < 29; i++)                              /* 回调表必须全非空 */
        if (cfg->cb[i] == NULL) { ok = 0; break; }
    if (!ok) return -3;
    if (cfg->log_level >= 2) return -3;

    NceLogLevelSet(cfg->log_level);
    if (cfg->friendly_name[0] == '\0' || strlen(cfg->friendly_name) > 0x1f)
        memset(NCE_FRIENDLY_NAME, 0, 0x20);
    else
        strcpy(NCE_FRIENDLY_NAME, cfg->friendly_name);

    NCE_START_FLAGS = 0;
    if (!NceSemInit(SEM_START) || !NceSemInit((sem_t *)0x2354dc) ||
        !NceSemInit((sem_t *)0x2354b8) || !NceSemInit((sem_t *)0x2354ec))
        return -2;

    if (pthread_attr_init(attr) != 0 ||
        pthread_attr_setdetachstate(attr, PTHREAD_CREATE_DETACHED) != 0 ||
        pthread_attr_setstacksize(attr, 0x25800) != 0 ||
        pthread_create((pthread_t *)0x23548c, attr, (void *)NceMainThread, NULL) != 0 ||
        pthread_attr_destroy(attr) != 0)
        return -2;

    NceSemWait(SEM_START);                 /* 阻塞等工作线程首次握手 */
    if (NCE_START_FLAGS & 2) return -2;     /* 工作线程失败完成 */
    if (!(NCE_START_FLAGS & 1)) return -1;  /* 未就绪 */
    memcpy(NCE_APP_CFG, cfg, 0xcc);         /* 保存应用回调配置 */
    *(int32_t *)0x14c8e0 = 0;
    if (!NceHandleTablesAlloc()) return -1;
    return 0;
}

/* 工作线程：初始化命令套接字与 KDM 子系统，等待放行后进入事件循环 */
void NceMainThread(void) /* VA 0x29114 */
{
    queue_msg_t msg;

    if (NceCmdSocketsInit() != 0) { NceSemPostFlag(SEM_START, 2); return; }
    if (KdmAppInit() != 0) {                       /* SysV msgget(0x27750101) */
        NceCmdSocketsClose();
        NceSemPostFlag(SEM_START, 2);
        return;
    }
    NceMsleep(5);
    if (NceWorkerThreadCreate() != 0) {            /* VA 0x2d778：定时器/工作线程,栈 0x8000 */
        KdmAppStop();
        NceSemPostFlag(SEM_START, 2);
        return;
    }
    if (NceSemWait((sem_t *)0x2354dc) == 0) {      /* 同步失败路径 */
        NceSemPostFlag(SEM_START, 2);
        return;
    }
    if (NCE_START_FLAGS & 8) {                     /* 停止请求 */
        NceSemPostFlag(SEM_START, 2);
        return;
    }
    if (!(NCE_START_FLAGS & 4)) {                  /* KDM 事件子系统未就绪 */
        NceSemPostFlag(SEM_START, 2);
        return;
    }
    NCE_STATE = 1;                                 /* 运行中 */
    NceSemPostFlag(SEM_START, 1);                 /* 唤醒 NceStart 完成 */

    /* ---- 事件主循环：环形队列取消息 → 分发；0x15 关机消息退出 ---- */
    while (NCE_QUEUE_RUN != 0) {
        if (NceQueueGet(NCE_QUEUE_ID, &msg) == 0) {
            if (msg.kind == NCE_EVT_SHUTDOWN)
                break;
            NceEventDispatch(&msg);
        }
    }
    pthread_exit(NULL);                            /* 不再返回 */
}

/* 停止：SSDP byebye → KDM 停 → 关套接字 → 清回调表 → 投递 0x15 关机消息 */
int32_t NceStop(void) /* VA 0x2ab04 */
{
    int i, r;
    if (NCE_STATE == 0) return 0;
    if (!NceHandleTablesAlloc()) return -1;
    if (NCE_STATE == 2) {                          /* byebye 广播（角色分支） */
        r = (NCE_ROLE == 1) ? NceSsdpByebyeCp() /* 0x2a968 */
                            : NceSsdpByebyeDev();/* 0x20094 */
        if (r != 0) return r;
        NCE_ROLE = 0;
    }
    for (i = 0; i < 11 && *(int32_t *)0x14f98c == 1; i++)   /* 等 SSDP 收尾 ≤110ms */
        NceMsleep(10);
    *(int32_t *)0x14f98c = 0;
    r = KdmAppStop();                              /* VA 0x3b0b4 */
    if (r != 0) return r;
    r = NceThreadsJoinAll();                       /* VA 0x2d8dc NOTE(推测语义) */
    if (r != 0) return r;
    NceMsleep(100);
    NCE_STATE = 0;
    *(int32_t *)0x123a18 = 0;
    NceCmdSocketsClose();
    memset(NCE_APP_CFG, 0, 0xcc);                  /* 清回调表 */
    NceQueueLock();
    r = NceQueuePostShutdown(0x15, 0);             /* 投递关机事件 */
    NceQueueUnlock();
    if (r != 0) return -2;
    NceMsleep(100);
    return 0;
}

/* 环形队列取消息：头尾相等则阻塞(持锁自旋)，取出后头指针 +1 并回绕 */

int32_t NceQueueGet(int32_t qid, queue_msg_t *out) /* VA 0x3a82c */
{
    uint8_t *q = NCE_QUEUE_BASE + qid * 0xa0;
    while (*(int32_t *)(q + 0) == *(int32_t *)(q + 4))
        pthread_mutex_lock((pthread_mutex_t *)(q + 8));   /* NOTE(锁语义推测) */
    *out = *(queue_msg_t *)(NCE_QUEUE_BASE + qid * 0xa0 +
                           *(int32_t *)(q + 4) * 0xa0 + 8);
    *(int32_t *)(q + 4) += 1;
    if (*(int32_t *)(q + 4) >= NCE_QUEUE_DEPTH)
        *(int32_t *)(q + 4) = 0;
    return 0;
}

void NceQueueLock(void)   { pthread_mutex_lock((pthread_mutex_t *)0x123a08); } /* VA 0x3a9fc NOTE(推测:队列锁) */
void NceQueueUnlock(void) { pthread_mutex_unlock((pthread_mutex_t *)0x123a08); } /* VA 0x3aa48 */
int32_t NceMsleep(uint32_t ms) /* VA 0x3aa94 */
{
    usleep(ms * 1000);
    return 0;
}

/* 事件分发骨架：按内部事件号取数 → 调用应用回调表（NCE_APP_CFG->cb[…]）。
 * 回调槽物理地址 = 0x14c918 + slot*4（cb[0]=0x14c918 … cb[0x20]=0x14c984）。
 * 各 case 的取数函数负责把事件数据填到 NCE_EVT_DATA(0x14d0f8)/NCE_EVT_DATA2。 */
int32_t NceEventDispatch(queue_msg_t *msg) /* VA 0x2815c */
{
    int32_t st;
    switch (msg->kind) {
    case 0x0: /* 设备启动结果：0x24B 设备信息 → 角色分派回调 cb[0]/cb[1]/cb[2]/cb[0x10]/cb[0x14] */
        if (NCE_ROLE == 1) {                       /* CP+DMS: 起 SSDP 线程(0x27e98,栈0x20000,detached) */
            /* pthread_attr 序列 + pthread_create(&0x235468, attr, 0x27e98, 0)，
             * 失败时 cb[0](-2)；细节见 0002815c_FUN_0002815c.c 第 44~75 行 */
            return CB(0, -2);
        } else {
            NceAdvertiseInit(0);                   /* VA 0x2933c NOTE(推测:SSDP 首播) */
            st = NceDeviceDescriptionBuild();      /* VA 0x20058 NOTE(推测) */
            if (st == 0) NCE_STATE = 2;
            switch (NCE_ROLE) {
            case 3:  return CB(1, st);
            case 2:  return CB(2, st);
            case 4:  return CB(0x10, st);
            case 5:  return CB(0x14, st);
            default: return CB(0, st);
            }
        }
    case 0x1: st = NceCpSearchResultStore(0) /*参数体见原函数*/; return CB(6, st, NCE_EVT_DATA);
    case 0x3: st = NceCpResponseStore(0) /*参数体见原函数*/;    return CB(7, st, NCE_EVT_DATA);
    case 0x4: /* SOAP 动作到达：0x124B 请求块 */
        st = NceSoapReqParse(NCE_EVT_DATA);      /* VA 0x1aa24 */
        if (st == 0) st = NceSoapReqRoute(NCE_EVT_DATA); /* 0x1bb88 */
        return CB(8, st, NULL, 0, 0, 0);
    case 0x8: st = NceCpSearchDoneStore(0) /*参数体见原函数*/;  return CB(9, st, NCE_EVT_DATA);
    case 0x9:  st = NceGenaDataStore(0xb4, 0); return CB(4, st, 0xb);
    case 0xa:  st = NceGenaDataStore(0, 0);    return CB(4, st, 1);
    case 0xb:  st = NceGenaDataStore(0, 0);    return CB(4, st, 2);
    case 0xc:  st = NceGenaDataStore(0, 0);    return CB(4, st, 3);
    case 0xd:  st = NceCpDataStore(0x14, 0);   return CB(5, st, NCE_EVT_DATA);
    case 0xe:  st = NceCpDataStore(0xa, 0);    return CB(0x14, st, NCE_EVT_DATA);
    case 0xf:  st = NceCpDataStore(0x18, 0);   return CB(0x18, st, NCE_EVT_DATA);
    case 0x10: st = NceCpDataStore(1, 0);      return CB(4, st, 0xc);
    case 0x11: st = NceCpDataStore(0xc, 0);    return CB(4, st, 0xd);
    case 0x12: st = NceCpDataStore(0, 0);       return CB(4, st, 0x15);
    case 0x13: st = NceCpDataStore(0, 0);       return CB(4, st, 0x16);
    case 0x14: /* SSDP 搜索目标(8 字) */
        return CB(0x10, NceSsdpSearchTargetStore(0), *(int32_t *)NCE_EVT_DATA);
    case 0x16: /* 内部：FUN_00045970 处理,无应用回调 */
        return (NceInternal16(0) == 0) ? 0 : NceAllocMsgBuf(0x80); /* NceAllocMsgBuf=VA 0x2d6ac NOTE(推测) */
    case 0x17: st = NceStatusStore(0xac, 0);  return CB(0x14, st, NCE_EVT_DATA);
    case 0x18: st = NceStatusCmp(0xac, 0);    return CB(0x18, st, NCE_EVT_DATA);
    case 0x19: st = NceStatusGet(0xac, 0);    return CB(0x1c, st);
    case 0x1a: st = NceStatusGet2(0xac, 0);   return CB(0x20, st);
    case 0x1b: st = NceStatusStore(0x10, 0);   return CB(0x21, st, NCE_EVT_DATA);
    }
    return 0;
}

/* ========================================================================== */
/* ===== 4. KDM 应用层（SOCK 动作 / ContentDirectory / ConnectionManager）    */
/* ========================================================================== */

/* KDM 子系统初始化（FUN_0003ae1c 摘要）：内部数据初始化 + SysV 消息队列
 * msgget(0x27750101, 0666|IPC_CREAT) + 两把互斥锁(0x235508/0x235520)。 */

/* 设备注册（FUN_0003b280 摘要）：按参数位掩码选择设备类型
 *   bit2 MediaServer:1 / bit3 MediaRenderer:1 / bit4 DPSPrinter:1 / bit5 WANConnectionDevice:1
 * 每设备再按服务 id（0x10000000=ContentDirectory, 0x30000000=ConnectionManager, …）
 * 组装服务 URN 列表（64B/设备类型, 0x41B/服务项）交 NCE 注册。 */

/* 服务级 SOAP 动作分发：action_id 高 4 位 = 服务类；低 28 位 = 动作号。
 * 结果写入 out+0x18/0x1c（服务类+动作号），out+0x20 起为动作结果块(0x102e0B)。
 * 动作执行经 KdmRequestForward(0x6061c, SysV 队列) 送往 KDM 内容子系统，
 * 应答互斥锁 0x235520 保护。 */
int32_t KdmSoapActionExecute(int16_t dev, int16_t svc, uint32_t action_id,
                             int32_t session, int32_t out) /* VA 0x3cfe0 */
{
    int32_t *result = (int32_t *)(out + 0x20);
    const char *svc_urn;
    int32_t st, txn;

    if (*(uint8_t *)0x17a7f8 == 0) return NCE_E_STATE;   /* KDM 未初始化 */
    if (session == 0 || out == 0)   return NCE_E_ARGS;

    KdmActionResultClear(result);                        /* memset 0x102e0 */
    *(uint32_t *)(out + 0x18) = action_id & 0xf0000000;
    *(uint32_t *)(out + 0x1c) = action_id;

    switch (action_id & 0xf0000000) {
    case SVC_CONTENTDIR:
        st = KdmContentDirectoryActionDispatch(action_id, session, out);
        svc_urn = "urn:schemas-upnp-org:service:ContentDirectory:1";
        break;
    case SVC_CONNMANAGER:
        st = KdmConnectionManagerActionDispatch(action_id, session, out);
        svc_urn = "urn:schemas-upnp-org:service:ConnectionManager:1";
        break;
    case SVC_AVTRANSPORT:
        st = KdmAvTransportActionDispatch(action_id, session, out); /* VA 0x3dbc0 */
        svc_urn = "urn:schemas-upnp-org:service:AVTransport:1";
        break;
    case SVC_WANIPCONN:
        st = KdmWanIpConnectionActionDispatch(action_id, session, out); /* VA 0x40e98 */
        svc_urn = "urn:schemas-upnp-org:service:WANIPConnection:1";
        break;
    case SVC_DPS_CONNMGR:
        st = KdmDpsConnectionManagerActionDispatch(action_id, session, out); /* VA 0x40cf4 */
        svc_urn = "urn:schemas-cipa-jp:service:DPSConnectionManager:1";
        break;
    default:
        return NCE_E_NOACTION;
    }
    if (st < 0) return st;
    strncpy((char *)(result + 0xa), svc_urn, 0x41);       /* 记录来源服务 */

    pthread_mutex_lock((pthread_mutex_t *)0x235520);
    txn = KdmRequestForward(dev, svc, result, out + 0x20); /* VA 0x6061c：SysV 队列转发 */
    pthread_mutex_unlock((pthread_mutex_t *)0x235520);
    if (txn == -1) return NCE_E_TIMEOUT;
    if (txn == -2) return NCE_E_BUSY;
    if (txn == -3 || txn == -4 || txn == -5) return NCE_E_INTERNAL;
    if (txn == -10) return NCE_E_STATE;
    if (txn == -11) return KDM_E_NOSES;
    if (txn == -21) return NCE_E_NOACTION;
    if (txn < 0) return NCE_E_INTERNAL;

    st = KdmWaitCompletion(0x2005, txn, out);            /* VA 0x421e8：等执行完成 NOTE(推测语义) */
    if (st == KDM_E_SOAPINVAL) return st;
    if (st < 0) return NCE_E_INTERNAL;
    return txn;
}

/* ContentDirectory 动作分发（动作号=位标志）。成功时把动作名写回 out+0x20。 */
int32_t KdmContentDirectoryActionDispatch(uint32_t action_id, int32_t session, int32_t out) /* VA 0x3ec2c */
{
    char *result = (char *)(out + 0x20);
    int32_t st; const char *name;

    if (session == 0 || out == 0) return NCE_E_ARGS;
    switch (action_id) {
    case CD_ACTION_GETSEARCHCAP:     name = "GetSearchCapabilities";     st = KdmCd_GetSearchCapabilities(session, result); break;
    case CD_ACTION_GETSORTCAP:       name = "GetSortCapabilities";       st = KdmCd_GetSortCapabilities(session, result); break;
    case CD_ACTION_GETSYSUPDATEID:   name = "GetSystemUpdateID";         st = KdmCd_GetSystemUpdateID(session, result); break;
    case CD_ACTION_BROWSE:          name = "Browse";                    st = KdmCd_Browse(session, result); break;
    case CD_ACTION_SEARCH:          name = "Search";                    st = KdmCd_Search(session, result); break;
    case CD_ACTION_CREATEOBJ:       name = "CreateObject";              st = KdmCd_CreateObject(session, result); break;
    case CD_ACTION_DESTROYOBJ:      name = "DestroyObject";             st = KdmCd_DestroyObject(session, result); break;
    case CD_ACTION_UPDATEOBJ:       name = "UpdateObject";              st = KdmCd_UpdateObject(session, result); break;
    case CD_ACTION_IMPORTRES:       name = "ImportResource";            st = KdmCd_ImportResource(session, result); break;
    case CD_ACTION_EXPORTRES:       name = "ExportResource";            st = KdmCd_ExportResource(session, result); break;
    case CD_ACTION_STOPTRANSFER:    name = "StopTransferResource";      st = KdmCd_StopTransferResource(session, result); break;
    case CD_ACTION_GETTRANSFERPROG: name = "GetTransferProgress";       st = KdmCd_GetTransferProgress(session, result); break;
    case CD_ACTION_DELETERES:       name = "DeleteResource";            st = KdmCd_DeleteResource(session, result); break;
    case CD_ACTION_CREATEREF:       name = "CreateReference";           st = KdmCd_CreateReference(session, result); break;
    case CD_ACTION_GETFEATURELIST:  name = "GetFeatureList";            st = KdmCd_GetFeatureList(session, result); break;
    case CD_ACTION_GETSVCRESETTOKEN:name = "GetServiceResetToken";      st = KdmCd_GetServiceResetToken(session, result); break;
    case CD_ACTION_X_UPLOADPROFILES: name = "X_GetDLNAUploadProfiles";  st = KdmCd_X_GetDLNAUploadProfiles(session, result); break;
    case CD_ACTION_X_P87WEBAUM:     name = "X_p87GetWebAlbumInfo";      st = KdmCd_X_p87GetWebAlbumInfo(session, result); break;
    default:                        /* 松下扩展动作 */
        st = KdmCdExtActionDispatch(action_id, &name, session, result); /* VA 0xb5388 */
        if (st == KDM_E_SOAPINVAL) st = NCE_E_NOACTION;
        if (st >= 0) { strncpy(result, name, 0x28); return st; }
        return st;
    }
    if (st >= 0) strncpy(result, name, 0x28);
    return st;
}

/* ConnectionManager 动作分发（动作号=位标志）。无扩展动作时回 "ExtendedAction"。 */
int32_t KdmConnectionManagerActionDispatch(uint32_t action_id, int32_t session, int32_t out) /* VA 0x40a14 */
{
    char *result = (char *)(out + 0x20);
    int32_t st; const char *name;

    if (session == 0 || out == 0) return NCE_E_ARGS;
    switch (action_id) {
    case CM_ACTION_GETCONNIDS:   name = "GetCurrentConnectionIDs"; st = KdmCm_GetCurrentConnectionIDs(session, result); break;
    case CM_ACTION_GETCONNINFO:  name = "GetCurrentConnectionInfo"; st = KdmCm_GetCurrentConnectionInfo(session, result); break;
    case CM_ACTION_GETPROTOINFO: name = "GetProtocolInfo";         st = KdmCm_GetProtocolInfo(session, result); break;
    default:
        st = KdmCmExtActionDispatch(action_id, &name, session, result); /* VA 0xb5448：恒 "ExtendedAction" 错误 */
        if (st == KDM_E_SOAPINVAL) st = NCE_E_NOACTION;
        if (st >= 0) strncpy(result, name, 0x28);
        return st;
    }
    if (st >= 0) strncpy(result, name, 0x28);
    return st;
}

/* Browse 处理：从 SOAP 请求块(req+0x204 起 Filter, req+0x1b0c 起 SortCriteria,
 * req+0x202 BrowseFlag, req+0x1b04/0x1b08 StartingIndex/RequestedCount,
 * req+0x100 起 ObjectID)抽取参数并组装 Browse 参数集(键值对)。
 * 这是【定制点】：想改浏览行为/分页上限，从这里入手。 */
int32_t KdmCd_Browse(int32_t req, char *result) /* VA 0x3f0a4 */
{
    char object_id[0x101], filter[0x23fe], sort_crit[0x2fe], tmp[12];
    char *param_set = result;    /* 结果块复用为参数集(KdmActionResultClear 后重建) */
    int32_t st;

    KdmActionResultClear(param_set);
    /* Filter */
    st = KdmSoapParamExtract(req + 0x204, 0x2e0, param_set); if (st) return KDM_E_RANGE;
    st = KdmSoapParamCheck(param_set, 0xbff);               if (st) return KDM_E_RANGE;
    if (*(char *)param_set != '\0' && KdmSoapValueCopy(param_set, filter, sizeof(filter)) != 0)
        return KDM_E_INTERNAL;
    /* SortCriteria */
    KdmActionResultClear(param_set);
    st = KdmSoapParamExtract(req + 0x1b0c, 0x2e0, param_set); if (st) return KDM_E_RANGE;
    st = KdmSoapParamCheck(param_set, 0xff);                  if (st) return KDM_E_RANGE;
    if (KdmSoapValueCopy(param_set, sort_crit, sizeof(sort_crit)) != 0) return KDM_E_INTERNAL;
    /* ObjectID / BrowseFlag */
    KdmActionResultClear(param_set);
    st = KdmSoapReqValidate(req, 0x100);
    if (st == KDM_E_SOAPINVAL - 2) return KDM_E_RANGE;
    if (st == KDM_E_SOAPINVAL + 0x14) return KDM_E_NOSES + 3; /* -0x6e:无 ObjectID 参数 */
    if (st != 0) return KDM_E_INTERNAL;
    if (KdmSoapValueCopy(req, object_id, sizeof(object_id)) != 0) return KDM_E_INTERNAL;
    if (KdmSoapParamSet(param_set, "ObjectID", object_id) != 0) return KDM_E_INTERNAL;

    if (*(uint8_t *)(req + 0x202) == 1)
        { if (KdmSoapParamSet(param_set, "BrowseFlag", "BrowseMetadata") != 0) return KDM_E_INTERNAL; }
    else if (*(uint8_t *)(req + 0x202) == 2)
        { if (KdmSoapParamSet(param_set, "BrowseFlag", "BrowseDirectChildren") != 0) return KDM_E_INTERNAL; }
    else
        return KDM_E_RANGE;

    if (KdmSoapParamSet(param_set, "Filter", filter) != 0) return KDM_E_INTERNAL;
    snprintf(tmp, sizeof(tmp), "%u", *(uint32_t *)(req + 0x1b04));
    if (KdmSoapParamSet(param_set, "StartingIndex", tmp) != 0) return KDM_E_INTERNAL;
    if (*(uint32_t *)(req + 0x1b08) >= 0x33)          /* RequestedCount 上限 0x32(定制点) */
        return KDM_E_RANGE;
    snprintf(tmp, sizeof(tmp), "%u", *(uint32_t *)(req + 0x1b08));
    if (KdmSoapParamSet(param_set, "RequestedCount", tmp) != 0) return KDM_E_INTERNAL;
    if (KdmSoapParamSet(param_set, "SortCriteria", sort_crit) != 0) return KDM_E_INTERNAL;
    return 0;
}

/* GetProtocolInfo：清空结果块即返回（真正的协议列表由 KDM 内容子系统填充）。 */
int32_t KdmCm_GetProtocolInfo(int32_t session, char *result) /* VA 0x40c94 */
{
    if (session == 0 || result == NULL) return NCE_E_ARGS;
    if (KdmActionResultClear(result) != 0) return KDM_E_INTERNAL;
    return 0;
}

int32_t KdmActionResultClear(void *result) /* VA 0x6d440 —— memset 0x102e0 */
{
    if (result == NULL) return -1;
    memset(result, 0, 0x102e0);
    return 0;
}

/* ========================================================================== */
/* ===== 5. NCE 设备侧 HTTP/SOAP（协议骨架）                                  */
/* ========================================================================== */

/* 设备描述 XML 模板（.rodata 0x106efc，经 .data 指针 0x121f8c 引用）：
 * <?xml…><root xmlns=upnp-device-1-0 xmlns:pana="urn:schemas-panasonic-com:pana"%s>
 *  <deviceType>%s</deviceType><friendlyName>%s</friendlyName><manufacturer>%s…
 *  <dlna:X_DLNADOC …>M-DMS-1.50</dlna:X_DLNADOC>%s×7<serviceList>
 * 设备信息块布局(0x24 系列偏移)：+0x3ff deviceType, +0x23a friendlyName, +0x0 UDN,
 * +0xbe manufacturer, +0x17c modelName, +0x83f modelNumber, +0x11c0 modelDescription,
 * +0xdc0 serialNumber, +0x9c0 modelURL, +0x32c4 manufacturerURL,
 * +0x1200 X_AdditionalFunction, +0x1220 X_FirmVersion, +0x1228 X_CamCategory,
 * +0x1298 X_ProtocolVersion, +0x12a0 服务数, +0x12a2+服务项(0x394B/项)。 */
void NceDeviceDescriptionSend(int32_t session, uint32_t work) /* VA 0xd46c0 */
{
    char pana_addfn[0x100], pana_firmver[0x100], pana_camcat[0x100];
    char pana_protover[0x100], pana_misc[0x100], pana_ptp[0x100], pana_misc2[0x100];
    nce_http_resp_t resp = { .status = 200, .content_type = "text/xml; charset=\"utf-8\"" };
    dev_info_t *dev = KdmDevInfoRefer(*(int16_t *)(session + 6)); /* VA 0x64d00 */

    if (session == 0) return;
    if (dev == NULL) {                                    /* 无设备信息 → 500 */
        resp.status = 500;
        resp.content_length = 0;
        resp.body = NULL;
        NceHttpRespondSend(*(uint16_t *)(session + 0x1a), work, &resp);
        return;
    }
    memset((void *)0x21c23c, 0, 0x60ed);                  /* 描述缓冲(0xbss) */
    if (*(uint8_t *)0x1cf944 == 0) {                     /* 完整描述(pana 扩展) */
        memset(pana_addfn, 0, sizeof(pana_addfn));
        if (*(char *)(dev + 0x1200) != '\0')
            snprintf(pana_addfn, sizeof(pana_addfn),
                     "<pana:X_AdditionalFunction>%s</pana:X_AdditionalFunction>", (char *)(dev + 0x1200));
        memset(pana_firmver, 0, sizeof(pana_firmver));
        if (*(char *)(dev + 0x1220) != '\0')
            snprintf(pana_firmver, sizeof(pana_firmver),
                     "<pana:X_FirmVersion>%s</pana:X_FirmVersion>", (char *)(dev + 0x1220));
        memset(pana_camcat, 0, sizeof(pana_camcat));
        if (*(char *)(dev + 0x1228) != '\0')
            snprintf(pana_camcat, sizeof(pana_camcat),
                     "<pana:X_CamCategory>%s</pana:X_CamCategory>", (char *)(dev + 0x1228));
        memset(pana_misc, 0, sizeof(pana_misc));
        memset(pana_misc2, 0, sizeof(pana_misc2));
        memset(pana_protover, 0, sizeof(pana_protover));
        strncpy(pana_ptp, "<pana:X_PTPPortNo>15740</pana:X_PTPPortNo>", 0x2b);
        /* PTP/IP 固定端口 15740 —— 与 ptpip 守护联动(定制点) */
        if (*(char *)(dev + 0x1298) != '\0')
            snprintf(pana_protover, sizeof(pana_protover),
                     "<pana:X_ProtocolVersion>%s</pana:X_ProtocolVersion>", (char *)(dev + 0x1298));
        snprintf((char *)0x21c23c, 0x60ed, (char *)0x121f8c /*=XML 模板*/,
                 pana_misc2,              /* %s0 */
                 (char *)(dev + 0x3ff),   /* deviceType */
                 (char *)(dev + 0x23a),   /* friendlyName */
                 (char *)(dev + 0x0),     /* UDN */
                 (char *)(dev + 0xbe),    /* manufacturer */
                 (char *)(dev + 0x17c),   /* modelName */
                 (char *)(dev + 0x83f),   /* modelNumber */
                 (char *)(dev + 0x11c0),  /* modelDescription */
                 (char *)(dev + 0xdc0),   /* serialNumber */
                 (char *)(dev + 0x9c0),    /* modelURL */
                 (char *)(dev + 0x32c4),  /* manufacturerURL */
                 pana_addfn, pana_firmver, pana_protover, pana_camcat,
                 pana_misc, pana_misc2, pana_ptp);
    } else {                                              /* 精简描述（无 pana 扩展） */
        snprintf((char *)0x21c23c, 0x60ed, (char *)0x121f98 /*=精简模板*/,
                 (char *)(dev + 0x3ff), (char *)(dev + 0x23a), (char *)(dev + 0x0),
                 (char *)(dev + 0xbe), (char *)(dev + 0x17c), (char *)(dev + 0x83f),
                 (char *)(dev + 0x32ac), (char *)(dev + 0x43f), (char *)(dev + 0x32c4));
    }
    for (int16_t i = 0; i < *(int16_t *)(dev + 0x12a0); i++) {   /* 服务表 */
        memset((void *)0x22232c, 0, 0x415);
        snprintf((char *)0x22232c, 0x415, (char *)0x121f90 /*=service 模板*/,
                 (char *)(dev + i * 0x394 + 0x12a2),      /* serviceType */
                 (char *)(dev + i * 0x394 + 0x12e3),      /* serviceId */
                 (char *)(dev + 0x2fb),                   /* 本机 URL 前缀 */
                 (char *)(dev + i * 0x394 + 0x1323),      /* SCPD URL */
                 (char *)(dev + 0x2fb),
                 (char *)(dev + i * 0x394 + 0x142a),      /* 控制 URL */
                 (char *)(dev + 0x2fb),
                 (char *)(dev + i * 0x394 + 0x1530),      /* 事件 URL */
                 (char *)(dev + 0x32c4 + 0));             /* manufacturerURL 槽位复用 NOTE(推测) */
        strcat((char *)0x21c23c, (char *)0x22232c);
    }
    strcat((char *)0x21c23c, (char *)0x121f94);           /* 收尾标签 */

    resp.status = 200;
    resp.content_length = (*(uint16_t *)(session + 0x1c) != 0) ? NceContentLengthGet() : 0;
    resp.body = (char *)0x21c23c;
    NceHttpRespondSend(*(uint16_t *)(session + 0x1a), work, &resp);
}

/* 设备侧 SOAP 请求处理（nce_upnp_d_soap.c）：
 *  校验设备句柄 → 对端 IP 必须与注册 IP 一致 → 解析 HTTP/1.x 行与
 *  SOAPACTION/CONTENT-TYPE/HOST 头 → 与设备服务表(devinfo+0x6fc,项长 0x1e4,
 *  数量 devinfo+0x174)匹配控制 URL → 剥离 "urn:…:service:X:v#Action" →
 *  QueryStateVariable 特判(control-1-0) → 校验服务类型与表项(devinfo+0x668)一致 →
 *  调用设备 SOAP 回调 devinfo+0x15c(session, devhandle, 请求信息)。
 * 失败路径回 HTTP 400/500/404/501/412/505 等。 */
#define HTTP_STATUS_VERSION_NOT_SUP  505
#define HTTP_STATUS_BAD_REQUEST      400
#define HTTP_STATUS_NOT_FOUND        404
#define HTTP_STATUS_PRECOND_FAILED   412
#define HTTP_STATUS_INTERNAL         500
#define HTTP_STATUS_UNSUPPORTED_TYPE 415
#define HTTP_STATUS_NOT_IMPLEMENTED  501

typedef struct {
    uint8_t *work;          /* 请求工作区 */
    char     url[0x80];     /* 解析出的控制 URL */
    char     content_type[0x50];
    char     soap_action[0x50];   /* "服务类型#动作名" */
    char     host[0x14];
    /* …(原函数为 12B 工作句柄组,此处语义化) */
} nce_soap_req_t;

int32_t NceDSoapRequestHandler(uint32_t devhandle, uint16_t session, uint32_t work) /* VA 0xf6f90 */
{
    nce_soap_req_t info;
    dev_info_t *dev = NceDevInfoRefer(devhandle);        /* VA 0xdde10 */
    char peer_ip[16];
    struct sockaddr_in peer;
    socklen_t peerlen = sizeof(peer);
    char *p, *action, *svctype;
    uint32_t i, http_major, http_minor;

    if (dev == NULL) {
        NceHttpErrorSend(500, session, work);
        NceLog(3, "nce_upnp_d_soap.c", 0xc0, "devinfo");
        return 5;
    }
    if (getpeername(NceSessionToSock(session), (struct sockaddr *)&peer, &peerlen) != 0) {
        NceLog(3, "nce_upnp_d_soap.c", 0x106, "getpeername failed");
        NceHttpErrorSend(500, session, work);
        return 0x5d;
    }
    if (inet_ntop(AF_INET, &peer.sin_addr, peer_ip, sizeof(peer_ip)) == NULL) {
        NceLog(3, "nce_upnp_d_soap.c", 0xfd, "Failed to convert IP address to string");
        NceHttpErrorSend(500, session, work);
        return 0x5d;
    }
    if (strcmp(peer_ip, (char *)(dev + 0x42ac)) != 0) {   /* 只服务注册对端(源校验) */
        NceHttpErrorSend(403 /* 原始码 0x193=403 */, session, work);
        return 0x5d;
    }
    /* — HTTP 头行 "HTTP/1.x" 解析(原体 0x13..0x1c8 行号段) — */
    if (!NceHttpReadLine(work, &http_major, &http_minor)) {
        NceHttpErrorSend(400, session, work);
        NceLog(2, "nce_upnp_d_soap.c", 0x15c, "http header");
        return 0x5d;
    }
    if (http_major != 1) {
        NceHttpErrorSend(HTTP_STATUS_VERSION_NOT_SUP, session, work); /* 505 */
        return 0x5d;
    }
    if (NceHttpParseHeaders(work, &info, 3,
                            "SOAPACTION:", "CONTENT-TYPE:", "HOST:") != 0) {
        NceHttpErrorSend(400, session, work);
        return 0x5d;
    }
    if (0x7f < strlen(info.soap_action)) {              /* SOAPACTION 头过长 */
        NceHttpErrorSend(0x19e /*414*/, session, work);
        return 0x37;
    }
    /* URL → 服务表匹配 */
    p = info.url;
    if (strncasecmp(p, "http://", 7) == 0) { /* 剥绝对 URL 到路径 */
        for (i = 0; i < 3 && (p = strchr(p, '/')) != NULL; i++)
            if (i < 2) p++;
        if (p == NULL) p = "/";
    }
    for (i = 0; i < *(uint16_t *)(dev + 0x174); i++)
        if (strncmp(p, (char *)(dev + i * 0x1e4 + 0x6fc), 0x80) == 0)
            break;
    if (i == *(uint16_t *)(dev + 0x174)) {              /* 无匹配控制 URL */
        NceHttpErrorSend(HTTP_STATUS_PRECOND_FAILED /* 原码 0x194=404 */, session, work);
        return 0x54;
    }
    /* SOAPACTION: 剥引号与命名空间 */
    action = strchr(info.soap_action, '#');
    action = (action != NULL) ? action + 1 : info.soap_action;
    if (strlen(action) > 0x4f) {                        /* 动作名 >79B(原文在服务匹配前) */
        NceHttpErrorSend(0x19d /*413*/, session, work);
        return 0x37;
    }
    if (strncasecmp(info.soap_action, "urn:schemas-upnp-org:control-1-0",
                    strlen("urn:schemas-upnp-org:control-1-0")) != 0) {
        svctype = strstr(info.soap_action, ":service:");
        if (svctype == NULL) svctype = NULL;
        else {
            svctype += 9;
            svctype = strchr(svctype, ':');
            if (svctype != NULL) { svctype++; *svctype = '\0'; }
        }
        if (strncasecmp(info.soap_action, (char *)(dev + i * 0x1e4 + 0x668),
                        strlen(info.soap_action)) != 0) {   /* 服务类型必须匹配 */
            NceHttpErrorSend(400, session, work);
            return 0x37;
        }
    } else {
        /* QueryStateVariable 走 control-1-0，动作名必须就是 QueryStateVariable */
        if (strcasecmp(action, "QueryStateVariable") != 0) {
            NceHttpErrorSend(400, session, work);
            return 0x37;
        }
    }
    /* content-type 必须含 text/xml */
    if (strncasecmp(info.content_type, "text/xml", 8) == 0) {
        info.work = (uint8_t *)work;
        ((dev_soap_cb_t)*(uint32_t *)(dev + 0x15c))(session, devhandle, &info);
        return 0;   /* 回调负责生成 SOAP 应答 */
    }
    NceHttpErrorSend(HTTP_STATUS_UNSUPPORTED_TYPE /* 原码 0x19f=415 */, session, work);
    return 0x5d;
}

/* 控制点侧 SOAP 请求头（nce_upnp_c_soap.c, VA 0x9b090 内嵌模板）——lineage 铁证：
 *   M-POST %s HTTP/1.1\r\n…MAN: "http://schemas.xmlsoap.org/soap/envelope/"; ns=01\r\n
 *   USER-AGENT: Panasonic-UPnPSDK/1.00 DLNADOC/1.50\r\n01-SOAPACTION: "%s#%s"…
 *   POST %s HTTP/1.1\r\n…USER-AGENT: Panasonic-UPnPSDK/1.00 DLNADOC/1.50\r\n
 *   SOAPACTION: "%s#%s"…                                          */

/* 本机 IP/掩码获取（nce_upnp 工具层）：NETUTIL_GetEtherDevName() 指定接口 */
int32_t NceGetLocalIp(struct in_addr *out_ip, struct in_addr *out_mask) /* VA 0x94a90 */
{
    struct ifreq ifr;  /* 需 <net/if.h>,重建文件仅示意 */
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) return -2;
    strcpy(ifr.ifr_name, NETUTIL_GetEtherDevName());
    if (ioctl(s, 0x8915 /*SIOCGIFADDR*/, &ifr) < 0) {   /* IP */
        perror("ioctl");
        close(s);
        return -3;
    }
    out_ip->s_addr = ((struct sockaddr_in *)&ifr.ifr_addr)->sin_addr.s_addr;
    if (ioctl(s, 0x891b /*SIOCGIFNETMASK*/, &ifr) < 0) { /* 掩码 */
        close(s);
        return -4;
    }
    out_mask->s_addr = ((struct sockaddr_in *)&ifr.ifr_netmask)->sin_addr.s_addr;
    close(s);
    return 0;
}

/* ========================================================================== */
/*
 * 其余 1600+ 函数不在此重放：按层清点于 inventory_dlna.md
 *   —— nce_upnp_{d,c}_{ssdp,soap,http,gena,data,if}.c 层、nce_upnp_{mem,timer,
 *      util,recv,func,mem_header,if}.c 层、kdm_prc*.c 层、upp_av_xml_*.c 层。
 * 松下定制点速查：
 *   - 描述 XML 的 pana: 命名空间扩展(X_FirmVersion/X_ProtocolVersion/X_CamCategory/
 *     X_AdditionalFunction/X_PTPPortNo=15740/X_RatingNum/X_BkkProtocolVersion)
 *   - ContentDirectory 扩展动作 X_GetStartingIndex/X_XGetStartingIndex/
 *     X_GetDLNAUploadProfiles/X_p87GetWebAlbumInfo；RequestedCount 上限 0x32
 *   - /cgi-bin/upnp/get_device_description.cgi、/cgi-bin/upnp/control/bbrcontrol1
 *     （"bbr" 控制服务,与 Panasonic UPS upsVersion.pxni.panasonic.com UPS-1.00 同现）
 *   - CIPA DPSConnectionManager(DPS 图片直连) 与 AVTransport/WANIPConnection 注册
 * ============================================================================
 */
