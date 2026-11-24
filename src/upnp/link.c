/*
 * ============================================================================
 *  Panasonic LUMIX DC-S5 固件 —— /usr/pvc/bin/link 重建源码（主入口/消息循环/链路 API）
 * ============================================================================
 *
 * 【身份与 lineage】
 *   ELF: 32-bit ARM LSB, 动态链接, stripped；.text 0x11dc0..0x24b94。
 *   依赖: libstdc++(C++) libpthread libm libgcc libnetutil.so(松下) libpvc.so(松下) libc。
 *   【结论：无开源上游】。这是松下自研的 Wi-Fi/以太网链路管理守护（C++，类名直接
 *   留在日志串里）：LinkApiCore(事件 API) / LinkDevice(LinkDevWlan, LinkDevSyeth) /
 *   LinkWlanLibWpasl(wpa_supplicant+hostapd 适配层) / LinkOsApi。
 *   不是 NetworkManager/wpa_cli 封装库——它直接 execl /usr/pvc/bin/wpa_supplicant、
 *   /usr/pvc/bin/hostapd，并用 wpa_ctrl 式 UNIX 数据报套接字(0x23e40 自带实现)
 *   与之交互；AP 侧支持 rt3070 / rtl8821au USB 加密狗(经 syeth.ko 伪以太网)。
 *
 * 【职责一句话】
 *   监听 /tmp 下 4 个 UNIX 流套接字(nwa/nws_link/pwlcallback/link_lldpd)，
 *   收 0x1e8 字节 NET_EVT_MSG 事件 → MainMessageLoop 分发给 LinkApiCore::xxx →
 *   驱动 Wi-Fi STA/AP/WPS/无线电法测试/以太网/LLDP，异步结果经 WPASL 回调送回。
 *
 * 【谁在用】
 *   nwa(网络 Web 应用)、nws(网络监视)、psm 等经这些套接字下发事件；
 *   wpa_supplicant/hostapd 的回调经 /tmp/unix_sockstream_pwlcallback 回灌(事件 0x6041)。
 * ============================================================================
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/select.h>
#include <errno.h>

/* ========================================================================== */
/* ===== NET_EVT_* 事件号（VA 0x25b28 处 48 项 (id,名字) 官方表，原文照录）     */
/* ========================================================================== */

#define NET_EVT_WIFI_SET_CONFIG              0x3000  /* 特例：仅打印"throw... replay" */
#define NET_EVT_WIFI_STA_START               0x3001
#define NET_EVT_WIFI_STA_CANCEL              0x3002  /* 成功时合成 0x3001 终止回执 */
#define NET_EVT_WIFI_STA_SCAN_AP             0x3003
#define NET_EVT_WIFI_STA_SCAN_AP_CANCEL      0x3004  /* 合成 0x3003 回执 */
#define NET_EVT_WIFI_STA_WPS_ALL_START       0x3005
#define NET_EVT_WIFI_STA_WPS_ALL_CANCEL      0x3006  /* 合成 0x3005 回执 */
#define NET_EVT_WIFI_STA_SCAN_WPS_AP         0x3007
#define NET_EVT_WIFI_STA_SCAN_WPS_AP_CANCEL  0x3008  /* 合成 0x3007 回执 */
#define NET_EVT_WIFI_STA_GET_WPS_PIN         0x3009
#define NET_EVT_WIFI_STA_START_WPS_PIN       0x300a
#define NET_EVT_WIFI_STA_CANCEL_WPS_PIN      0x300b  /* 合成 0x300a 回执 */
#define NET_EVT_WIFI_STA_START_WPS_PBC       0x300c
#define NET_EVT_WIFI_STA_CANCEL_WPS_PBC      0x300d  /* 合成 0x300c 回执 */
#define NET_EVT_WIFI_STA_STOP                0x300e
#define NET_EVT_WIFI_GET_STATUS              0x300f  /* 载荷 0x90B,带缓存 DAT_0003e1b0 */
#define NET_EVT_WIFI_AP_START               0x3010
#define NET_EVT_WIFI_AP_STOP                 0x3011
#define NET_EVT_WIFI_AP_START_WPS            0x3012
#define NET_EVT_WIFI_AP_STOP_WPS             0x3013
#define NET_EVT_WIFI_UPDATE_AP_STATUS        0x3014
#define NET_EVT_WIFI_RADIOLAW_TEST           0x3015
#define NET_EVT_WIFI_AP_CHECK                0x3016
#define NET_EVT_WIFI_AP_CHECK_CANCEL         0x3017  /* 合成 0x3016 回执 */
#define NET_EVT_WIFI_STA_DISCONNECT         0x3018
#define NET_EVT_WIFI_STA_RECONNECT           0x3019
#define NET_EVT_WIFI_GET_UMOD_RSSI           0x301a  /* 原表此 id 出现两次(0x301a 重复) */
#define NET_EVT_FNC_LINK_RESTART_GET_STATUS  0x301b  /* 置 DAT_0003d30c=1(启用状态缓存) */
#define NET_EVT_FNC_LINK_STOP_GET_STATUS     0x301c  /* 置 DAT_0003d30c=0 */
#define NET_EVT_FNC_LINK_ENABLE_MAC_FILTER   0x301d
#define NET_EVT_FNC_LINK_DISABLE_MAC_FILTER  0x301e
#define NET_EVT_WIFI_PING_TEST               0x301f  /* 仅断言(未实现) */
#define NET_EVT_WIFI_STA_START_LINK          0x3020  /* 名称表有,分发未见 */
#define NET_EVT_WIFI_AP_START_LINK           0x3022  /* 名称表有,分发未见 */
#define NET_EVT_START_WIFI_DEVICE            0x5005
#define NET_EVT_STOP_WIFI_DEVICE             0x5006
#define NET_EVT_START_MFG_DEVICE             0x5007  /* 制造/治具模式启动 */
#define NET_EVT_STOP_MFG_DEVICE              0x5008
#define NET_EVT_FNC_LINK_PWL_CB_INFO         0x6019  /* 旧 PWL 回调(现走断言路径) */
#define NET_EVT_FNC_LINK_GET_DRIVER_ERROR     0x6033
#define NET_EVT_FNC_LINK_WPASL_CB_INFO       0x6041  /* WPASL 回调入口 */
#define NET_EVT_ETH_START_DEVICE             0x8001
#define NET_EVT_ETH_STOP_DEVICE              0x8002
#define NET_EVT_ETH_NOTIFY_STATE_CHANGE      0x8003  /* 名称表有,分发未见 */
#define NET_EVT_LLDP_START                   0x8004
#define NET_EVT_LLDP_NOTIFY_POWER_SUPLY      0x8005  /* 唯一 type=2(通知)放行项 */
#define NET_EVT_ETH_LED                      0x8006

/* NET_EVT_MSG —— 0x1e8 字节事件消息（nwa/nws/link 全家统一格式） */
typedef struct {
    uint32_t event;    /* +0x00 事件号（NET_EVT_*） */
    uint32_t type;     /* +0x04 0=请求 1=应答 2=通知 */
    uint32_t sender;   /* +0x08 发送方/应用 id（回执时抄回 DAT_0003d79c） */
    uint32_t result;   /* +0x0c LINK_ERR 结果码 */
    uint8_t  payload[0x1d8]; /* +0x10 NET_DATA_* 载荷（如 WPS PinCode 在 +0x44,MAC 在 +0x14） */
} net_evt_msg_t;

/* NET_DATA_* 载荷类型 —— 除 STA/WIFI_CONFIG 外未重建字段，按 0x1d8B 不透明处理 */
typedef struct { uint8_t opaque[0x1d8]; } net_data_wifi_scan_arg_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_wifi_wps_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_ap_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_ap_check_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_radiolaw_test_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_umod_rssi_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_link_macfilter_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_wifi_ap_wps_info_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_eth_config_t;
typedef struct { uint8_t opaque[0x1d8]; } net_data_onoff_value_t;

typedef struct {           /* NET_DATA_STA_INFO（已验证字段） */
    uint8_t  opaque[0x54];
    char     ssid[33];      /* +0x54 */
    uint8_t  _pad[0x78 - 0x54 - 33];
    uint32_t auth;          /* +0x78 */
    uint16_t auth_word;     /* +0x7c */
    uint8_t  flag;          /* +0x80 */
    uint8_t  flag2;         /* +0x81 */
    char     key[65];       /* +0x84 */
    uint8_t  tail[0x1d8 - 0x84 - 65];
} net_data_sta_info_t;

typedef struct {           /* NET_DATA_WIFI_CONFIG（已验证字段） */
    uint32_t type;          /* +0x00 设备形态字 */
    uint8_t  _pad[2];       /* +0x04 */
    char     country[2];    /* +0x06/+0x07 国家码(如 'J','P') → setCountry */
    uint8_t  app_data[0x1d8 - 8]; /* +0x08 起,setAppCfg(lib, cfg+2字节) 指向此处 */
} net_data_wifi_config_t;

typedef struct {           /* NET_DATA_WPASL_CB_INFO（已验证字段） */
    uint32_t kind;          /* +0x00 回调种类 0/1/2/4/5/6/7/9/10 */
    uint32_t _pad[2];
    uint32_t must_respond;  /* +0x0c 非零则需回送 WPASL */
    uint8_t  tail[0x1d8 - 0x10];
} net_data_wpasl_cb_t;

/* LinkDevice 抽象（400B 对象；仅重建 vtable 调用形态） */
typedef struct { uint32_t vt[0x64]; } link_device_t;

/* LinkReply 的结果码映射表（.rodata DAT_00027664，11 项） */
static const uint32_t g_reply_code_table[11] = {
    0x0, 0x2, 0x1, 0x3, 0x4, 0x5, 0x10, 0x1, 0x1, 0x1, 0x39
};

/* ---- 关键全局（.data/.bss） ---- */
#define g_lib           (*(void **)0x3d7a0)      /* LinkWlanLib 单例(WPASL 实现) */
#define g_reply_sender  (*(uint32_t *)0x3d79c)  /* 当前请求方 id */
#define g_status_cache  ((uint8_t *)0x3e1b0)   /* 0x90B Wi-Fi 状态缓存 */
#define g_status_cached (*(int32_t *)0x3d30c)  /* 缓存开关(0x301b/0x301c) */
#define g_ssid_cur      ((char *)0x3d7a4)      /* 当前 STA SSID(33B) */
#define g_flag_3d7c4    (*(int32_t *)0x3d7c4)
#define g_flag_3d798    (*(uint32_t *)0x3d798)  /* NET_DATA_STA_INFO +0x80 透传 */
#define g_wlan_fds      ((int32_t *)0x3d310)   /* 套接字表: [0]nwa [1]nws_link [2]空 [3]pwlcallback [4]link_lldpd */
#define g_fd_max        (*(int32_t *)0x3e2c0)
#define g_fd_set        ((fd_set *)0x3e240)

#define LINK_ASSERT(fn, line) \
    printf("\x1b[31mLINK:##########ASSERT!!%s()%d##########\x1b[0m\n", (fn), (line))

/* ========================================================================== */
/* ===== 1. 进程入口                                                          */
/* ========================================================================== */

int main(void) /* VA 0x11dc0 */
{
    int r;
    puts("LinkProcessStart.");
    r = LinkGlobalsInit();
    if (r != 0)
        LINK_ASSERT("main", 0x30);   /* DAT_00027638="main" */
    MainMessageLoop();
    puts("LinkProcessEnd.");
    return 0;
}

int32_t LinkGlobalsInit(void) /* VA 0x11f44 */
{
    memset((void *)0x3d3e8, 0, 0x3a4);       /* KDM 链路全局区 */
    *(int32_t *)0x3d798 = 0x7fffffff;         /* 超时/看护参数 */
    *(int32_t *)0x3d794 = 0;
    *(int32_t *)0x3d78c = 0;
    *(int32_t *)0x3d790 = 0;
    *(int32_t *)0x3d796 = 0;
    g_reply_sender = 0;
    return 0;
}

/* ---- 前向声明（定义见下文各段） ---- */
int32_t  LinkSocketInit(void);                 /* VA 0x16f84 */
int32_t  LinkReceiveMsg(net_evt_msg_t *out);   /* VA 0x16db0 */
static int32_t LinkRecvDirect(int fd, net_evt_msg_t *out);
int32_t  LinkIsSupportedEvent(net_evt_msg_t *msg); /* VA 0x16590 */
uint32_t LinkReply(net_evt_msg_t *msg, uint32_t status, uint32_t unused); /* VA 0x16464 */
uint32_t LinkMsgSend(net_evt_msg_t *msg, int sock_idx);   /* VA 0x17128 */
void    *LinkBuildReplyMsg(net_evt_msg_t *out, uint32_t event, uint32_t type,
                            uint32_t sender, uint32_t tail);              /* VA 0x1769c */
void     LinkMsgLog(net_evt_msg_t *msg, int dir);         /* VA 0x14694 */
const char *LinkEventName(uint32_t event);                /* VA 0x144d4 */
const char *LinkErrStr(int32_t r);                        /* VA 0x143f4 */
uint32_t LinkTimeNow(void);                               /* VA 0x171f0 NOTE(推测) */
int32_t  LinkLock(int idx);                               /* VA 0x17c64 NOTE(推测) */
int32_t  LinkUnlock(int idx);                             /* VA 0x17bb8 NOTE(推测) */
void    *LinkDeviceCreate(int type, int mode);            /* VA 0x161e0 */
void    *LinkWlanLibCreate(int type);                     /* VA 0x18330 */
void    *LinkDevWlanNew(int size, int mode);              /* VA 0x1513c ctor */
void    *LinkDevNew(int size, int mode, void *ctor);      /* rt3070/rtl8821au ctor 桩 */
void    *LinkWpaslRespond(void);                          /* VA 0x17664 NOTE(推测) */
void    *LinkSendConvertedReply(net_evt_msg_t *m, int32_t r); /* VA 0x164dc NOTE(推测) */
void    *LinkSendApStatusReply(net_evt_msg_t *m, int32_t r); /* VA 0x16524 NOTE(推测) */
int32_t  LinkMakeSocket(const char *path);                /* VA 0x1b630 "make_clt_socket" */
void     PVC_NetEvt_sendFilter(void);                     /* libpvc 导入 */

/* 3 次重试回执（原文循环体等价封装） */
static void LinkReply3(net_evt_msg_t *m, uint32_t status)
{
    int32_t i;
    for (i = 3; i != 0; i--)
        if (LinkReply(m, status, 0) == 0)
            break;
}

/* ========================================================================== */
/* ===== 2. 主消息循环 —— VA 0x16674（全文重建）                              */
/* ========================================================================== */

void MainMessageLoop(void) /* VA 0x16674 */
{
    net_evt_msg_t msg;         /* 0x1e8B */
    net_evt_msg_t conv;        /* wpaslCallback 转换后的回送消息 */
    uint8_t arg[0x90];        /* NET_DATA_* 载荷 */
    uint32_t sender;
    int32_t r;

    if (LinkSocketInit() != 0)
        LINK_ASSERT("MainMessageLoop", 0x20);
    memset(g_status_cache, 0, 0x90);

    for (;;) {
        /* 收一条(失败即退出整个循环→进程结束)；白名单过滤掉无关事件 */
        do {
            if (LinkReceiveMsg(&msg) != 0)
                goto out;
        } while (!LinkIsSupportedEvent(&msg));

        LinkMsgLog(&msg, 0);   /* "NET_EVT_MSG Recv" 落日志 */

        switch (msg.event) {
        /* ---------- Wi-Fi STA ---------- */
        case NET_EVT_WIFI_SET_CONFIG:      /* 0x3000 特例：不执行，仅打印 */
            r = 0;
            puts("LINK:NET_EVT_WIFI_SET_CONFIG throw... replay");
            goto async_done;               /* 只登记 sender，不回执 */
        case NET_EVT_WIFI_STA_START:       /* 0x3001 异步：连接结果由 WPASL 回调送回 */
            r = LinkApiCore_startSta((net_data_sta_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_CANCEL:      /* 0x3002 */
            if ((r = LinkApiCore_startStaCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_START, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */       /* 合成 0x3001 终止回执 */
            }
            break;
        case NET_EVT_WIFI_STA_SCAN_AP:      /* 0x3003 异步 */
            r = LinkApiCore_scanAp((net_data_wifi_scan_arg_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_SCAN_AP_CANCEL:
            if ((r = LinkApiCore_scanApCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_SCAN_AP, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */
            }
            break;
        case NET_EVT_WIFI_STA_WPS_ALL_START: /* 0x3005 异步 */
            r = LinkApiCore_startStaWpsAll((net_data_wifi_wps_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_WPS_ALL_CANCEL:
            if ((r = LinkApiCore_startStaWpsAllCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_WPS_ALL_START, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */
            }
            break;
        case NET_EVT_WIFI_STA_SCAN_WPS_AP:  /* 0x3007 异步 */
            r = LinkApiCore_scanWpsAp((net_data_wifi_scan_arg_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_SCAN_WPS_AP_CANCEL:
            if ((r = LinkApiCore_scanWpsApCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_SCAN_WPS_AP, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */
            }
            break;
        case NET_EVT_WIFI_STA_GET_WPS_PIN:  /* 0x3009 同步回执(PIN 码在载荷) */
            r = LinkApiCore_getStaWpsPin((net_data_wifi_wps_info_t *)arg);
            break;
        case NET_EVT_WIFI_STA_START_WPS_PIN: /* 0x300a 异步 */
            r = LinkApiCore_startStaWpsPin((net_data_wifi_wps_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_CANCEL_WPS_PIN:
            if ((r = LinkApiCore_startStaWpsPinCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_START_WPS_PIN, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */
            }
            break;
        case NET_EVT_WIFI_STA_START_WPS_PBC: /* 0x300c 异步 */
            r = LinkApiCore_startStaWpsPbc((net_data_wifi_wps_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_STA_CANCEL_WPS_PBC:
            if ((r = LinkApiCore_startStaWpsPbcCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_STA_START_WPS_PBC, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);   /* 结果码表[6]=0x10(已取消) */
            }
            break;
        case NET_EVT_WIFI_STA_STOP:          /* 0x300e 同步 */
            r = LinkApiCore_stopSta();
            break;

        /* ---------- Wi-Fi 状态/AP ---------- */
        case NET_EVT_WIFI_GET_STATUS:        /* 0x300f 同步,0x90B 状态 */
            if (g_status_cached == 0) {
                memcpy(arg, g_status_cache, 0x90);
                r = 0;
            } else if ((r = LinkApiCore_getStatus((uint8_t *)arg)) == 0) {
                memcpy(g_status_cache, arg, 0x90);   /* 回填缓存 */
            }
            goto async_done;                 /* 0x300f 不回执(见 LinkReply 屏蔽表) */
        case NET_EVT_WIFI_AP_START:          /* 0x3010 异步 */
            r = LinkApiCore_startAp((net_data_ap_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_AP_STOP:           /* 0x3011 同步 */
            r = LinkApiCore_stopAp();
            break;
        case NET_EVT_WIFI_AP_START_WPS:      /* 0x3012 同步,登记 sender */
            if ((r = LinkApiCore_startApWps((net_data_wifi_ap_wps_info_t *)arg)) == 0)
                g_reply_sender = msg.sender;
            break;
        case NET_EVT_WIFI_AP_STOP_WPS:       /* 0x3013 同步 */
            r = LinkApiCore_startApWpsCancel();
            break;

        /* ---------- 无线电法(管制测试)/检查 ---------- */
        case NET_EVT_WIFI_RADIOLAW_TEST:     /* 0x3015 同步 */
            r = LinkApiCore_startRadioLawMode((net_data_radiolaw_test_info_t *)arg);
            break;
        case NET_EVT_WIFI_AP_CHECK:          /* 0x3016 异步 */
            r = LinkApiCore_apCheck((net_data_ap_check_info_t *)arg);
            goto async_done;
        case NET_EVT_WIFI_AP_CHECK_CANCEL:
            if ((r = LinkApiCore_apCheckCancel()) == 0) {
                LinkReply(&msg, 0, 0);
                LinkBuildReplyMsg(&conv, NET_EVT_WIFI_AP_CHECK, 1, g_reply_sender, 0x10);
                memcpy(&msg, &conv, 0x1e8);
                LinkReply3(&msg, 6);
            }
            break;
        case NET_EVT_WIFI_GET_UMOD_RSSI:     /* 0x301a 同步 */
            r = LinkApiCore_getUmodRssi((net_data_umod_rssi_info_t *)arg);
            break;

        /* ---------- 链路功能开关 ---------- */
        case NET_EVT_FNC_LINK_RESTART_GET_STATUS:  /* 0x301b 无回执 */
            g_status_cached = 1;
            r = 0;
            goto loop_next;
        case NET_EVT_FNC_LINK_STOP_GET_STATUS:      /* 0x301c 无回执 */
            g_status_cached = 0;
            r = 0;
            goto loop_next;
        case NET_EVT_FNC_LINK_ENABLE_MAC_FILTER:
            r = LinkApiCore_setMacFilter((net_data_link_macfilter_info_t *)arg, 1);
            break;
        case NET_EVT_FNC_LINK_DISABLE_MAC_FILTER:
            r = LinkApiCore_setMacFilter((net_data_link_macfilter_info_t *)arg, 0);
            break;
        case NET_EVT_WIFI_PING_TEST:        /* 0x301f 未实现 */
            LINK_ASSERT("MainMessageLoop", 399);
            r = 0;
            goto loop_next;

        /* ---------- 设备启停 ---------- */
        case NET_EVT_START_WIFI_DEVICE:     /* 0x5005 dev_type=local+0x8c==1?3:0 */
            r = LinkApiCore_startWifiDevice((net_data_wifi_config_t *)arg,
                                            *(uint32_t *)((uint8_t *)&msg + 0x8c) == 1 ? 3 : 0);
            break;
        case NET_EVT_START_MFG_DEVICE:      /* 0x5007 治具模式 */
            r = LinkApiCore_startWifiDevice((net_data_wifi_config_t *)arg, 1);
            break;
        case NET_EVT_STOP_WIFI_DEVICE:      /* 0x5006/0x5008 同一处理 */
        case NET_EVT_STOP_MFG_DEVICE:
            r = LinkApiCore_stopWifiDevice();
            break;

        /* ---------- 回调/驱动 ---------- */
        case NET_EVT_FNC_LINK_GET_DRIVER_ERROR:  /* 0x6033 同步 */
            r = LinkApiCore_getDriverError((uint8_t *)arg);
            break;
        case NET_EVT_FNC_LINK_PWL_CB_INFO:       /* 0x6019 旧路径:落断言(疑遗留) */
            LINK_ASSERT("MainMessageLoop", 0x128);
            goto loop_next;
        case NET_EVT_FNC_LINK_WPASL_CB_INFO: {   /* 0x6041 WPASL 回调→内部事件 */
            r = LinkApiCore_wpaslCallback((net_data_wpasl_cb_t *)arg, &conv);
            memcpy(&msg, &conv, 0x1e8);
            if (r != 9) {
                /* 转换后事件的回送路由(原文控制流保真):
                 *   e<=0x3011 / e==0x3012 / e==0x3018 / e==0x3019 → 直发(VA 0x164dc)
                 *   e==0x3014 → AP 状态专用直发(VA 0x16524)
                 *   其余(0x3013..0x3017,0x301a..) → 走下方 3 次重试回执 */
                if (conv.event <= NET_EVT_WIFI_AP_STOP ||
                    conv.event == NET_EVT_WIFI_AP_START_WPS ||
                    conv.event == NET_EVT_WIFI_STA_DISCONNECT ||
                    conv.event == NET_EVT_WIFI_STA_RECONNECT) {
                    LinkSendConvertedReply(&msg, r);       /* VA 0x164dc NOTE(推测语义) */
                    goto loop_next;
                }
                if (conv.event == NET_EVT_WIFI_UPDATE_AP_STATUS) {
                    LinkSendApStatusReply(&msg, r);         /* VA 0x16524 NOTE(推测语义) */
                    goto loop_next;
                }
                break;   /* 3 次重试回执 */
            }
            goto loop_next;
        }

        /* ---------- 以太网/LLDP ---------- */
        case NET_EVT_ETH_START_DEVICE:      /* 0x8001 同步 */
            r = LinkApiCore_startEthDevice((net_data_eth_config_t *)arg);
            break;
        case NET_EVT_ETH_STOP_DEVICE:       /* 0x8002 同步 */
            r = LinkApiCore_stopEthDevice();
            break;
        case NET_EVT_LLDP_START:            /* 0x8004 同步 */
            r = LinkApiCore_lldpStart(&msg);
            break;
        case NET_EVT_LLDP_NOTIFY_POWER_SUPLY: /* 0x8005 通知(type=2) */
            r = LinkApiCore_notifyLldpPowerState(&msg);
            break;
        case NET_EVT_ETH_LED:               /* 0x8006 同步 */
            r = LinkApiCore_setEthLed((net_data_onoff_value_t *)arg);
            break;
        default:
            r = 0;
            break;
        }

        /* 同步路径：最多 3 次尝试回执(结果码经 g_reply_code_table 映射) */
        LinkReply3(&msg, (uint32_t)r);
loop_next:
        continue;
async_done:
        /* 异步操作：成功只登记 sender 等回调最终回执；失败立即 3 次重试回执
         * （原文 LAB_0001674c 在此内联"再收一条"，本重建以循环续等价） */
        if (r == 0) {
            g_reply_sender = msg.sender;
            continue;
        }
        break;
    }
out:
    return;
}




/* ========================================================================== */
/* ===== 3. 消息基础设施                                                       */
/* ========================================================================== */

/* 套接字初始化：连接 4 个 /tmp UNIX 流端点；PVC_NetEvt_sendFilter() 注册事件过滤 */
int32_t LinkSocketInit(void) /* VA 0x16f84（尾部 0x16fcc 后的 FD_SET 序列未全量重建） */
{
    static const char *paths[] = {
        "/tmp/unix_sockstream_nwa",          /* idx0 → g_wlan_fds[0] 客户端 */
        "/tmp/unix_sockstream_nws_link",     /* idx1 → g_wlan_fds[1] 客户端 */
        NULL,                                /* idx2 → g_wlan_fds[2] 恒 0(保留) */
        "/tmp/unix_sockstream_pwlcallback",  /* idx3 → g_wlan_fds[3] accept 端(注) */
        "/tmp/unix_sockstream_link_lldpd",   /* idx4 → g_wlan_fds[4] */
        NULL,                                /* idx5 保留 */
    };
    int i, fd;
    for (i = 0; i < 6; i++) {
        if (paths[i] == NULL)
            continue;
        fd = LinkMakeSocket(paths[i]);        /* VA 0x1b630 "make_clt_socket" */
        if (fd < 0) {
            printf("make_clt_socket : error", 2);
            return 8;
        }
        g_wlan_fds[i] = fd;
        PVC_NetEvt_sendFilter();              /* libpvc:声明本守护订阅的事件 */
        if (fd > g_fd_max)
            g_fd_max = fd;
    }
    return 0;
}

/* 收消息：select 全部套接字；客户端套接字直接 recv 0x1e8；
 * g_wlan_fds[3](pwlcallback) 走 accept+recv。无任何可读 → 返回 8(退出循环)。 */
int32_t LinkReceiveMsg(net_evt_msg_t *out) /* VA 0x16db0 */
{
    struct sockaddr_un cli;
    socklen_t clilen;
    int fd, n;

    fd_set fds;
    memcpy(&fds, (void *)0x3e240, 0x80);   /* NOTE(预先构建的 fd_set 快照) */
    select(g_fd_max + 1, &fds, NULL, NULL, NULL);

    if (FD_ISSET(g_wlan_fds[0], &fds))
        return LinkRecvDirect(g_wlan_fds[0], out);
    if (FD_ISSET(g_wlan_fds[1], &fds))
        return LinkRecvDirect(g_wlan_fds[1], out);
    if (g_wlan_fds[2] > 0 && FD_ISSET(g_wlan_fds[2], &fds)) {
        clilen = 0x6e;
        fd = accept(g_wlan_fds[2], (struct sockaddr *)&cli, &clilen);
    } else if (FD_ISSET(g_wlan_fds[3], &fds)) {
        clilen = 0x6e;
        fd = accept(g_wlan_fds[3], (struct sockaddr *)&cli, &clilen);
    } else {
        return 8;
    }
    if (fd < 0)
        return 8;                                   /* accept 失败 */
    n = recv(fd, out, 0x1e8, 0x100 /*MSG_??? 原值 0x100*/);
    return (n == 0x1e8) ? 0 : 8;                    /* NOTE(原体 n 校验细节略) */
}

static int32_t LinkRecvDirect(int fd, net_evt_msg_t *out) /* VA 0x16ef8 NOTE(推测:直收分支) */
{
    return (recv(fd, out, 0x1e8, 0x100) == 0x1e8) ? 0 : 8;
}

/* 事件白名单（原文位运算控制流逐条保真，见函数头注释的推导） */
int32_t LinkIsSupportedEvent(net_evt_msg_t *msg) /* VA 0x16590 */
{
    uint32_t e = msg->event;
    if (msg->type == 2)
        return e == NET_EVT_LLDP_NOTIFY_POWER_SUPLY;   /* 通知只收 0x8005 */
    if (msg->type != 0)
        return 0;
    if (e < 0x5009) {
        if (e < 0x5005) {
            if (e < 0x3018) {
                if (e < 0x3015 && 0x13 < e - 0x3000)
                    return 0;                    /* 仅 0x3000..0x3013 */
            } else if (5 < e - 0x301a) {
                return 0;                       /* 仅 0x301a..0x301f */
            }
        }
    } else if (e < 0x8003) {
        if (e < 0x8001 && e != NET_EVT_FNC_LINK_GET_DRIVER_ERROR &&
            e != NET_EVT_FNC_LINK_WPASL_CB_INFO && e != NET_EVT_FNC_LINK_PWL_CB_INFO)
            return 0;                            /* 0x5005..0x5008 + 0x6019/33/41 */
    } else if (e != NET_EVT_LLDP_START && e != NET_EVT_ETH_LED) {
        return 0;                                /* 0x8004 / 0x8006 */
    }
    return 1;
}

/* 回执：type=1，结果码查表；0x301b/0x301c(及 type≠通知的 0x8005)不回执。
 * 注意原体第一个条件实际写反(>0x301a 且 <0x301d 才跳过,即只屏蔽 0x301b..0x301c
 * 与 0x8005)——此处按原文行为注释化保真。 */
uint32_t LinkReply(net_evt_msg_t *msg, uint32_t status, uint32_t unused) /* VA 0x16464 */
{
    uint32_t code;
    if (0x301a < msg->event && (msg->event < 0x301d || msg->event == NET_EVT_LLDP_NOTIFY_POWER_SUPLY))
        return 0;                                /* 0x301b/0x301c/0x8005 免回执 */
    msg->type = 1;
    code = (status < 0xb) ? g_reply_code_table[status] : 1;
    msg->result = code;
    return LinkMsgSend(msg, 1 /*sockidx 参数,原体经寄存器残留 NOTE(推测)*/);
    /* 成功后紧跟 LinkMsgLog(msg,1) —— "NET_EVT_MSG Send" */
}

/* 直发 0x1e8 消息到指定套接字表项 */
uint32_t LinkMsgSend(net_evt_msg_t *msg, int sock_idx) /* VA 0x17128 */
{
    if (g_wlan_fds[sock_idx] < 0)
        return 7;
    if (send(g_wlan_fds[sock_idx], msg, 0x1e8, 0) != 0x1e8)
        return 7;
    return 0;
}

/* 构造回执消息(0x1e8)：event/type/sender + 尾标记 param_5(=0x10) */
void *LinkBuildReplyMsg(net_evt_msg_t *out, uint32_t event, uint32_t type,
                        uint32_t sender, uint32_t tail) /* VA 0x1769c */
{
    memset((void *)0x3e2c8, 0, 0x1e8);
    *(uint32_t *)0x3e2d4 = tail;
    *(uint32_t *)0x3e2c8 = event;
    *(uint32_t *)0x3e2cc = type;
    *(uint32_t *)0x3e2d0 = sender;
    memcpy(out, (void *)0x3e2c8, 0x1e8);
    return out;
}

/* 消息日志：事件名/类型名/结果名查表打印；载荷按事件号展开
 * (0x3009 PIN、0x300f MAC/SSID、0x300a/0x300c WPS …)。 */
void LinkMsgLog(net_evt_msg_t *msg, int dir) /* VA 0x14694（节选，载荷展开段略） */
{
    uint32_t t;
    if (msg->event == NET_EVT_WIFI_GET_STATUS || msg->event == NET_EVT_FNC_LINK_GET_DRIVER_ERROR)
        return;                                   /* 高频事件不打日志 */
    if (dir == 0)
        printf("LINK:=== NET_EVT_MSG Recv(Time:%u) ===\n", LinkTimeNow());
    else if (dir == 1)
        printf("LINK:=== NET_EVT_MSG Send(Time:%u) ===\n", LinkTimeNow());
    printf("LINK: Event  : %s(%#X)\n", LinkEventName(msg->event), msg->event);
    printf("LINK: Type   : %s(%#X)\n", LinkMsgTypeName(msg->type), msg->type);
    if (msg->type - 1 < 2)
        printf("LINK: Result : %s(%#X)\n", LinkMsgResultName(msg->result), msg->result);
    if (msg->type == 1) {
        switch (msg->event) {                    /* 载荷节选 */
        case NET_EVT_WIFI_STA_GET_WPS_PIN:
            printf("LINK: WifiWpsInfo.PinCode[%s]\n", (char *)((uint32_t *)msg + 0x11));
            break;
        case NET_EVT_WIFI_GET_STATUS:
            printf("LINK: WifiStatus.MacAddress[%02X:%02X:%02X:%02X:%02X:%02X]\n",
                   msg->payload[4], msg->payload[5], msg->payload[6],
                   msg->payload[7], msg->payload[8], msg->payload[9]);
            break;
        default: break;
        }
    }
}

const char *LinkEventName(uint32_t event) /* VA 0x144d4 —— 48 项官方名称表 DAT_00025b28 */
{
    static const struct { uint32_t id; const char *name; } tbl[] = {
        {0x3001, "NET_EVT_WIFI_STA_START"}, {0x3002, "NET_EVT_WIFI_STA_CANCEL"},
        {0x3003, "NET_EVT_WIFI_STA_SCAN_AP"}, {0x3004, "NET_EVT_WIFI_STA_SCAN_AP_CANCEL"},
        {0x3005, "NET_EVT_WIFI_STA_WPS_ALL_START"}, {0x3006, "NET_EVT_WIFI_STA_WPS_ALL_CANCEL"},
        {0x3007, "NET_EVT_WIFI_STA_SCAN_WPS_AP"}, {0x3008, "NET_EVT_WIFI_STA_SCAN_WPS_AP_CANCEL"},
        {0x3009, "NET_EVT_WIFI_STA_GET_WPS_PIN"}, {0x300a, "NET_EVT_WIFI_STA_START_WPS_PIN"},
        {0x300b, "NET_EVT_WIFI_STA_CANCEL_WPS_PIN"}, {0x300c, "NET_EVT_WIFI_STA_START_WPS_PBC"},
        {0x300d, "NET_EVT_WIFI_STA_CANCEL_WPS_PBC"}, {0x300e, "NET_EVT_WIFI_STA_STOP"},
        {0x300f, "NET_EVT_WIFI_GET_STATUS"}, {0x3010, "NET_EVT_WIFI_AP_START"},
        {0x3011, "NET_EVT_WIFI_AP_STOP"}, {0x3012, "NET_EVT_WIFI_AP_START_WPS"},
        {0x3013, "NET_EVT_WIFI_AP_STOP_WPS"}, {0x3014, "NET_EVT_WIFI_UPDATE_AP_STATUS"},
        {0x3000, "NET_EVT_WIFI_SET_CONFIG"}, {0x5005, "NET_EVT_START_WIFI_DEVICE"},
        {0x5006, "NET_EVT_STOP_WIFI_DEVICE"}, {0x5007, "NET_EVT_START_MFG_DEVICE"},
        {0x5008, "NET_EVT_STOP_MFG_DEVICE"}, {0x3020, "NET_EVT_WIFI_STA_START_LINK"},
        {0x3022, "NET_EVT_WIFI_AP_START_LINK"}, {0x6019, "NET_EVT_FNC_LINK_PWL_CB_INFO"},
        {0x3015, "NET_EVT_WIFI_RADIOLAW_TEST"}, {0x301a, "NET_EVT_WIFI_GET_UMOD_RSSI"},
        {0x3016, "NET_EVT_WIFI_AP_CHECK"}, {0x3017, "NET_EVT_WIFI_AP_CHECK_CANCEL"},
        {0x3018, "NET_EVT_WIFI_STA_DISCONNECT"}, {0x3019, "NET_EVT_WIFI_STA_RECONNECT"},
        {0x301b, "NET_EVT_FNC_LINK_RESTART_GET_STATUS"}, {0x301c, "NET_EVT_FNC_LINK_STOP_GET_STATUS"},
        {0x8001, "NET_EVT_ETH_START_DEVICE"}, {0x8002, "NET_EVT_ETH_STOP_DEVICE"},
        {0x8004, "NET_EVT_LLDP_START"}, {0x8005, "NET_EVT_LLDP_NOTIFY_POWER_SUPLY"},
        {0x8003, "NET_EVT_ETH_NOTIFY_STATE_CHANGE"}, {0x6033, "NET_EVT_FNC_LINK_GET_DRIVER_ERROR"},
        {0x301d, "NET_EVT_FNC_LINK_ENABLE_MAC_FILTER"}, {0x301e, "NET_EVT_FNC_LINK_DISABLE_MAC_FILTER"},
        {0x301f, "NET_EVT_WIFI_PING_TEST"}, {0x6041, "NET_EVT_FNC_LINK_WPASL_CB_INFO"},
        {0x8006, "NET_EVT_ETH_LED"},
    };
    uint32_t i;
    for (i = 0; i < sizeof(tbl) / sizeof(tbl[0]); i++)
        if (tbl[i].id == event)
            return tbl[i].name;
    return "UnknownValue";
}

/* ========================================================================== */
/* ===== 4. LinkApiCore —— 设备/STA 生命周期（全文重建）                       */
/* ========================================================================== */

/* LinkWlanLib 抽象基类（对象 0x1a8B；WPASL 实现的 vtable 前几项已定位：
 *   +0x00=0x1acd8, +0x04=0x1ace8(dtors), +0x08=0x1841c(init),
 *   +0x0c=0x17f74(setDeviceConfig), +0x10=0x1a484, +0x14=0x1a4d4(setAppCfg),
 *   +0x18=0x17dc8(setCountryCore), +0x1c=0x18218(startDeviceCore)，
 *   另 +0x20=endDeviceCore, +0x38=?, +0x40=startSta, +0x90=setMode(1=STA)…）*/
typedef struct { uint32_t vt[0x6a]; } link_wlan_lib_t;   /* NOTE(推测:以槽址注释代字段) */

int32_t LinkApiCore_startWifiDevice(net_data_wifi_config_t *cfg, uint32_t dev_type) /* VA 0x1201c */
{
    link_wlan_lib_t *lib;
    link_device_t *dev;
    int32_t r;

    if (cfg == NULL) { LINK_ASSERT("startWifiDevice", 0x54); return 2; }
    if (g_lib != NULL) { LINK_ASSERT("startWifiDevice", 0x5d); return 3; }

    dev = LinkDeviceCreate(dev_type, 1);                 /* 工厂 */
    if (dev == NULL) { LINK_ASSERT("startWifiDevice", 0x62); return 7; }
    if (((uint32_t (*)(void *))dev->vt[0x44 / 4])(dev) == 0x7fffffff) { /* 设备探活 */
        ((void (*)(void *))dev->vt[4 / 4])(dev);         /* dtor */
        LINK_ASSERT("startWifiDevice", 0x69);
        return 7;
    }
    lib = LinkWlanLibCreate(((int32_t (*)(void *))dev->vt[0x38 / 4])(dev) != 0);
    if (lib == NULL) {
        ((void (*)(void *))dev->vt[4 / 4])(dev);
        LINK_ASSERT("startWifiDevice", 0x75);
        return 7;
    }
    g_lib = lib;
    ((void (*)(void *))lib->vt[8 / 4])(lib);            /* +0x08 init NOTE(原文无参调用) */
    r = ((int32_t (*)(void *, uint32_t))lib->vt[0xc / 4])(lib, cfg->type);
    if (r != 0) LINK_ASSERT("startWifiDevice", 0x7e);
    r = ((int32_t (*)(void *, void *))lib->vt[0x14 / 4])(lib, cfg->app_data);
    if (r != 0) LINK_ASSERT("startWifiDevice", 0x83);
    if (dev_type < 2) {                                  /* 仅常规 WLAN 设备设国家码 */
        r = ((int32_t (*)(void *, int, int))lib->vt[0x18 / 4])(lib, cfg->country[0], cfg->country[1]);
        if (r != 0) LINK_ASSERT("startWifiDevice", 0x89);
    }
    r = ((int32_t (*)(void *, void *))lib->vt[0x1c / 4])(lib, dev); /* startDeviceCore */
    if (r == 0)
        ((int32_t (*)(void *, void *))lib->vt[0x10 / 4])(lib, (void *)0x3d794);
    else
        LinkApiCore_stopWifiDevice();
    printf("LINK:%s : %s\n",
           "static LINK_ERR LinkApiCore::startWifiDevice(NET_DATA_WIFI_CONFIG*, LINK_DEVICE_TYPE)",
           LinkErrStr(r));
    return r;
}

int32_t LinkApiCore_stopWifiDevice(void) /* VA 0x11f8c */
{
    int32_t r;
    if (g_lib == NULL) { LINK_ASSERT("stopWifiDevice", 0xaf); return 3; }
    r = ((int32_t (*)(void *))((link_wlan_lib_t *)g_lib)->vt[0x20 / 4])(g_lib);  /* endDeviceCore */
    if (g_lib != NULL)
        ((void (*)(void *))((link_wlan_lib_t *)g_lib)->vt[4 / 4])(g_lib);       /* dtor */
    g_lib = NULL;
    printf("LINK:%s : %s\n", "static LINK_ERR LinkApiCore::stopWifiDevice()", LinkErrStr(r));
    return r;
}

/* STA 关联（异步）：成功后缓存 SSID/鉴权参数供状态查询用。
 * NET_DATA_STA_INFO 已验证布局：+0x54 SSID[33] +0x78 auth(dword) +0x7c(word)
 * +0x80 flag +0x81 flag2 +0x84 密钥[65] */
int32_t LinkApiCore_startSta(net_data_sta_info_t *info) /* VA 0x1238c */
{
    int32_t r;
    if (info == NULL) { LINK_ASSERT("startSta", 0xe5); return 2; }
    if (g_lib == NULL) { LINK_ASSERT("startSta", 0xe8); return 3; }
    if (LinkLock(2) != 0) { LINK_ASSERT("startSta", 0xea); return 3; }
    ((int32_t (*)(void *, int))((link_wlan_lib_t *)g_lib)->vt[0x90 / 4])(g_lib, 1); /* 模式=STA */
    r = ((int32_t (*)(void *, void *))((link_wlan_lib_t *)g_lib)->vt[0x40 / 4])(g_lib, info);
    if (r == 0) {
        LinkUnlock(2);
        strncpy(g_ssid_cur, info->ssid, 0x21);
        g_flag_3d7c4 = 0;
        *(uint32_t *)0x3d7c8 = info->auth;          /* +0x78 */
        *(uint16_t *)0x3d7cc = info->auth_word;      /* +0x7c */
        strncpy((char *)0x3d7d0, info->key, 0x41);   /* +0x84 */
        *(uint32_t *)0x3d810 = 0;
        *(uint32_t *)0x3d814 = info->flag2;          /* +0x81 */
        g_flag_3d798 = info->flag;                   /* +0x80 */
    }
    printf("LINK:%s : %s\n", "static LINK_ERR LinkApiCore::startSta(NET_DATA_STA_INFO*)", LinkErrStr(r));
    return r;
}

/* ========================================================================== */
/* ===== 5. WPASL 回调分发（全文重建）                                         */
/* ========================================================================== */

/* NET_DATA_WPASL_CB_INFO: [0]=kind [3]=需回送标志；
 * kind→处理函数映射（全部为 LinkApiCore::xxxCallbackWpasl） */
int32_t LinkApiCore_wpaslCallback(net_data_wpasl_cb_t *cb, net_evt_msg_t *reply) /* VA 0x13f80 */
{
    int32_t r;
    switch (cb->kind) {
    case 0:  r = LinkApiCore_connectCallbackWpasl(cb, reply);        break; /* STA 已连接 */
    case 1:  r = LinkApiCore_scanApCallbackWpasl(cb, reply);         break; /* 扫描结果(逐条) */
    case 2:  r = LinkApiCore_scanApExCallbackWpasl(cb, reply);       break; /* 扩展扫描结果 */
    case 4:  r = LinkApiCore_connectP2pWpsCallbackWpasl(cb, reply);  break; /* P2P(GO协商)WPS */
    case 5:  r = LinkApiCore_notifyStaWatchInfoWpasl(cb, reply);    break; /* STA 监视信息 */
    case 6:  r = LinkApiCore_createSoftApCallbackWpasl(cb, reply);   break; /* 软 AP 建立 */
    case 7:  r = LinkApiCore_notifyStaDisconnectWpasl(cb, reply);    break; /* STA 断开(→0x3018) */
    case 9:  r = LinkApiCore_scanApExSuperCallbackWpasl(cb, reply); break; /* 全量扫描结果 */
    case 10: r = LinkApiCore_disconnectCallbackWpasl(cb, reply);    break; /* 断开确认 */
    default:
        LINK_ASSERT("wpaslCallback", 0x3df);
        goto log;                                     /* 异常 kind：不写 sender */
    }
    reply->sender = g_reply_sender;                   /* 回执时带原请求方 */
log:
    if (cb->must_respond != 0)
        LinkWpaslRespond();                           /* VA 0x17664 NOTE(推测:回送 WPASL) */
    printf("LINK:%s : %s\n",
           "static LINK_ERR LinkApiCore::wpaslCallback(NET_DATA_WPASL_CB_INFO*, NET_EVT_MSG*)",
           LinkErrStr(r));
    return r;
}

/* ========================================================================== */
/* ===== 6. 工厂与 wpa_supplicant 控制通道（全文/要点重建）                    */
/* ========================================================================== */

/* 设备工厂 "creDevice"：type 0=内置 WLAN(type1=mfg)；type 3=SyEth，
 * 依赖 NETUTIL_GetWifiDongle() 报告的 USB 加密狗型号(rt3070 / rtl8821au)。 */
void *LinkDeviceCreate(int type, int mode) /* VA 0x161e0 */
{
    char dongle[36];
    printf("LINK:%s: Type=%d, Mode=%d \n", "creDevice", type, mode);
    if (type == 0)
        return LinkDevWlanNew(400, mode);             /* new(400)+ctor VA 0x1513c */
    if (type == 3 && NETUTIL_GetWifiDongle(dongle) != 0) {
        if (strcmp(dongle, "rt3070") == 0)
            return LinkDevNew(400, mode, (void *)0x15268);    /* rt3070 ctor */
        if (strcmp(dongle, "rtl8821au") == 0)
            return LinkDevNew(400, mode, (void *)0x1545c);    /* rtl8821au ctor */
    }
    LINK_ASSERT("creDevice", 0x73);
    return NULL;
}

/* 库工厂 "create"：type 0=PWL(旧私有 WLAN 库,断言不支持)；type 1=WPASL。 */
void *LinkWlanLibCreate(int type) /* VA 0x18330 */
{
    link_wlan_lib_t *lib;
    if (type == 0) {
        printf("LINK:%s: type=%s \n", "create", "PWL");
        goto bad;
    }
    printf("LINK:%s: type=%s \n", "create", " WPASL");
    if (type == 1) {
        lib = (link_wlan_lib_t *)malloc(0x1a8); /* 原文 operator new */
        lib->vt[0] = (uint32_t)0x27d90;              /* vtable 基址 PTR_LAB_00027d90 */
        lib->vt[4] = 1;                               /* NOTE(原体 *puVar1=… 直接写 vtable 基址?) */
        return lib;
    }
bad:
    LINK_ASSERT("create", 0x3e);
    return NULL;
}

/* 无线电法(电波法)测试：连指定测试 AP —— 松下产线/认证测试硬编码(定制点) */
int32_t LinkWlanLibWpasl_startRadioLawConnectAp(uint32_t a, uint8_t b, uint16_t c) /* VA 0x19edc */
{
    printf("LINKFNC:%s():%d\n",
           "virtual LINK_ERR LinkWlanLibWpasl::startRadioLawConnectAp(UW, UB, UH)", 0x3b0);
    system("/usr/pvc/bin/wpa_cli -iwlan0 remove_network all");
    system("/usr/pvc/bin/wpa_cli -iwlan0 add_network");
    system("/usr/pvc/bin/wpa_cli -iwlan0 set_network 0 ssid \\\"test_ap_movie\\\"");
    system("/usr/pvc/bin/wpa_cli -iwlan0 set_network 0 key_mgmt NONE");
    system("/usr/pvc/bin/wpa_cli -iwlan0 enable_network 0");
    system("ifconfig wlan0 192.168.0.2");
    return 0;
}

/* wpa_supplicant 控制接口（UNIX 数据报），自带精简 wpa_ctrl 实现：
 * 本地端点 /tmp/wpa_ctrl_<pid>-<n>；对端支持 "@abstract:" 抽象命名空间；
 * O_NONBLOCK；bind 失败(地址占用)重试一次。 */
typedef struct { int s; struct sockaddr_un local, dest; } wpa_ctrl_t; /* 0xe0B NOTE(布局推测) */

static uint32_t g_ctrl_counter; /* DAT_0003eedc */

wpa_ctrl_t *wpa_ctrl_open(const char *ctrl_path) /* VA 0x23e40 */
{
    wpa_ctrl_t *c;
    int r;

    if (ctrl_path == NULL || (c = malloc(0xe0)) == NULL)
        return NULL;
    c->s = socket(AF_UNIX, SOCK_DGRAM, 0);
    if (c->s < 0) { free(c); return NULL; }
    g_ctrl_counter++;                                       /* DAT_0003eedc */
    r = snprintf(c->local.sun_path, 0x6c, "/tmp/wpa_ctrl_%d-%d", getpid(), g_ctrl_counter);
    if (r > 0x6b) goto fail;
    if (bind(c->s, (struct sockaddr *)&c->local, 0x6e) < 0) {
        if (errno != EADDRINUSE) goto fail;
        /* NOTE(原体在此有一次重试逻辑,细节略) */
        goto fail;
    }
    if (strncmp(ctrl_path, "@abstract:", 10) == 0)
        strncpy(c->dest.sun_path + 1, ctrl_path + 10, 0x6b); /* 抽象命名空间 */
    else {
        if (strlen(ctrl_path) > 0x6b) goto fail_unlink;
        strcpy(c->dest.sun_path, ctrl_path);
    }
    if (connect(c->s, (struct sockaddr *)&c->dest, 0x6e) < 0)
        goto fail_unlink;
    fcntl(c->s, F_SETFL, fcntl(c->s, F_GETFL) | O_NONBLOCK);
    return c;
fail_unlink:
    unlink(c->local.sun_path);
fail:
    close(c->s);
    free(c);
    return NULL;
}

/* ========================================================================== */
/*
 * 其余 ~240 函数不在此重放：按层清点于 inventory_link.md
 *   —— LinkApiCore 其余 40 个事件处理(取消/扫描/WPS/以太网/LLDP)、
 *      LinkWlanLibWpasl 全部 virtual 实现(配置生成 hostapd.conf/
 *      wpa_supplicant.conf、execl 拉起、iperf/nrate 测试)、C++ STL、thunk。
 * 松下定制点速查：
 *   - /tmp/wpa_supplicant.conf、/tmp/hostapd.conf(/tmp/hostapd.accept) 动态生成
 *   - 5GHz/2.4GHz 默认配置分支、country_code、wmm_enable=TRUE、OPEN("OEPN" 原文拼写)
 *   - 无线电法测试硬编码(test_ap_movie / 192.168.0.2 / iperf / wlPacketEngine)
 *   - WPS: device_type=6-0050F204-1, os_version, config_methods=push_button keypad
 *   - 以太网: /lib/modules/3.18.18/extra/syeth.ko(伪以太网), LLDP 供电协商(0x8005)
 * ============================================================================
 */
