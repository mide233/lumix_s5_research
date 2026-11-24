/*
 * ============================================================================
 *  psm_handlers.c — psm CGI 处理器实现重建 + 236 type 全量清点
 * ============================================================================
 *  对象: rootfs2/usr/pvc/bin/psm (V29)，output/decompiled/psm/ (1059 函数)
 *  权威笔记: notes/RE_PSM_CGI.md —— §3.4 类型处理器抽查(3/236 全部安全)、
 *  §6 主线意义(238 类型全量遥控 API / 未抽查 ~200 处理器模式统一、风险低)。
 *
 *  组织:
 *    §1 evtpack 异步基建（CGI 处理器 → 主控固件 → 回调 → 488B 应答）
 *    §2 get 链全文重建（getsetting/getstate/getinfo 系代表）
 *    §3 set 链全文重建（setsetting 家族 + 值数值转换器）
 *    §4 遥控动作链（camcmd / startstream / stopstream / getlvsrcport / picmate）
 *    §5 236 CGI type 全量清点表（地址|语义名|type 值|一句话+边界状态）
 *
 *  统一模式（notes 权威）: 值缓冲 → 数值转换器(0x7fffffff 失败哨兵) →
 *  0x3E0 evtpack(memset 清零) → psm_req_evtpack_send 提交内部 socket。
 *  未发现 sprintf/strcat/strcpy 二次拼接 —— 全部字符串操作都在
 *  psm_cgi_get_query_string(有界) 或固定 strncpy 内完成。
 * ============================================================================
 */

#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* ---- 由 psm_protocol.c 提供的原型 ---- */
typedef struct { uint8_t req[0x1E8]; uint32_t pack_type; uint32_t int_type;
                 uint32_t int_req_id; uint32_t int_result; uint32_t arg[0x76];
                 void *cb; void *cb_arg; int32_t cgi_sock; void *next; } psm_evtpack_t;
typedef int (*psm_evtpack_cb_t)(const uint32_t *, uint32_t *, void *, int);
extern int  psm_com_unix_socket_get(int idx);
extern void psm_send_reply_msg_to_cgi(uint32_t, uint32_t, int, const void *, int);
extern void psm_com_cgi_send_result(int, uint32_t, int);
extern const char *psm_nettype_enum_name(uint32_t);
extern int  psm_state_gate(void);

#define PSM_CGI_ERR_NONE     0
#define PSM_CGI_ERR_INTERNAL 1
#define PSM_CGI_ERR_PARAM    2
#define PSM_CGI_ERR_EVPACK   3
#define PSM_CGI_ERR_BUSY     5

/* ============================================================================
 * §1 evtpack 异步基建
 * ============================================================================
 * CGI 处理器不做实际相机操作——它们把命令打包发给主控侧（经 socket 池
 * 索引 0 的内部通道），主控应答回来后由 pack->cb 把结果格式化成
 * 488B 应答写回 CGI socket。活动表(.bss 0x94DC8)以 +0x3DC 串链。
 */

/* VA 0x44ADC (原 FUN_00044adc) —— 创建 evtpack（0x3E0 memset 清零）*/
static int psm_evtpack_create(psm_evtpack_t *pack, uint32_t pack_type,
                              const void *req488, int cgi_sock,
                              psm_evtpack_cb_t cb, void *cb_arg)
{
    if (!req488 || !pack) return 2;
    memset(pack, 0, 0x3E0);
    memcpy(pack->req, req488, 0x1E8);       /* 原 CGI 请求做上下文 */
    *(uint32_t *)((uint8_t *)pack + 0x3D8) = cgi_sock;
    *(uint32_t *)((uint8_t *)pack + 0x1EC) = 0;
    *(uint32_t *)((uint8_t *)pack + 0x1E8) = pack_type;
    *(uint32_t *)((uint8_t *)pack + 0x3D0) = (uint32_t)cb;
    *(uint32_t *)((uint8_t *)pack + 0x3D4) = (uint32_t)cb_arg;
    return 0;
}

/* VA 0x44808 (原 FUN_00044808)，日志名 PsmReq_EvtpackSend ——
 * 打流水号(0x94608 自增) → 内部消息送 sock → pack 入活动表。
 * 语义: pack+0x1F0 = 流水号 = 内部消息 +0x08，应答按它回配。*/
static int psm_req_evtpack_send(int sock, psm_evtpack_t *pack)
{
    if (!pack) { /* ASSERT "PsmReq_EvtpackSend" 0x26 */ return 1; }
    *(uint32_t *)((uint8_t *)pack + 0x1F0) = psm_com_next_req_id();
    psm_req_evt_send(sock, (uint32_t *)((uint8_t *)pack + 0x1E8)); /* VA 0x4465C */
    psm_req_active_evtpack_add(pack);       /* VA 0x44750（拷贝 0x3E0 再挂链）*/
    return 0;
}

/* VA 0x44750 (原 FUN_00044750)，日志名 PsmReq_ActiveEvtpackAdd ——
 * 重新分配 0x3E0 拷贝入活动链表（.bss 0x94DC8 头插/尾插，+0x3DC 为 next）。*/
static int psm_req_active_evtpack_add(const void *pack);

/* VA 0x44934 (原 FUN_00044934)，日志名 PsmReq_EvtRsv —— 主控应答回配。
 * 匹配键: (应答 evt == pack->pack_type) && (应答 +0x08 == pack->+0x1F0)。
 * 应答 type==1 → pack->cb(应答, pack+0x1E8, pack, pack->cgi_sock)，回调
 * 自行把 488B 应答写回 CGI socket；type==2 → pack->cb_arg。
 * 未命中 → ASSERT "Evtpack not found.(Evt[..], Type[..], Result, ReqId)"。*/
static int psm_req_evt_rsv(uint32_t reply[122])
{
    psm_evtpack_t *p;
    for (p = psm_active_list; p; p = p->next) {
        if (reply[0] == p->pack_type && reply[2] == p->int_req_id) {
            psm_evtpack_cb_t cb;
            if (reply[1] == 1) {
                cb = (psm_evtpack_cb_t)p->cb;  p->cb = NULL;
            } else if (reply[1] == 2) {
                cb = (psm_evtpack_cb_t)p->cb_arg; p->cb_arg = NULL;
            } else {
                /* ASSERT "PsmReq_EvtRsv"（无可用回调）*/
                psm_req_evtpack_remove(p);
                return 1;
            }
            if (cb) {
                int r = cb(reply, (uint32_t *)((uint8_t *)p + 0x1E8), p, p->cgi_sock);
                if (r != 1) { psm_req_evtpack_remove(p); return 0; }
                return 0;
            }
            /* ASSERT 0x100 */
            psm_req_evtpack_remove(p);
            return 1;
        }
    }
    /* ASSERT "PsmReq_EvtRsv" 0x6F "Evtpack not found" */
    return 0;
}

/* VA 0x44864 (原 FUN_00044864) —— 活动表摘除 */
static void psm_req_evtpack_remove(psm_evtpack_t *pack);

/* VA 0x44718 (原 FUN_00044718) —— 按 cgi_sock 找 pack（连接断开时吊销用）*/
static void *psm_req_evtpack_find_by_sock(int sock);

/* VA 0x446E0 (原 FUN_000446e0) —— 按 pack_type 找 pack */
static void *psm_req_evtpack_find_by_type(uint32_t pack_type);

/* ============================================================================
 * §2 get 链（客户端只读探测的首选面）
 * ============================================================================
 */

/* VA 0x1BEC0 (原 FUN_0001bec0)，日志名 PsmCmd_Getsetting —— 通用读取。
 * packtype=0（内部 getsetting 命令），NetType 放 pack+0x1F8(=msg+0x10)。
 * mode=getsetting&type=<NetType 名> 的主路径（clock/pa/hm 除外）。*/
static uint32_t psm_cmd_getsetting(const uint32_t pEvt[122], int sock, int nettype)
{
    psm_evtpack_t pack;

    if (!pEvt) { /* ASSERT "PsmCmd_Getsetting" 0x25 */ return 1; }
    if (psm_evtpack_create(&pack, 0 /*getsetting*/, pEvt, sock,
                           psm_cmd_getsetting_reply, NULL) != 0) {
        /* log "warning: could not create evtpack." */
        return 2;
    }
    *(int *)((uint8_t *)&pack + 0x1F8) = nettype;         /* msg+0x10 = NetType */
    /* log: "PsmCmd_Getsetting: NetType[%d(%s)]" */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x1BA98 (原 FUN_0001ba98)，日志名 PsmCmd_Getsetting_Reply —— 全文重建。
 * 应答布局: +0x0C result, +0x10 NetType, +0x14 NetValue, +0x30 NetValue2。
 * result!=0 → 错误 XML；否则按 NetType 挑 XML 生成器（这些 0x52xxx-0x55xxx
 * 是内部菜单 XML 生成器家族——0x4EF50 判负翻案指向的同族，全部由
 * .data 常量表驱动，输入受控，非 HTTP 直达，见 notes/RE_PSM_CGI.md §5）。*/
static int psm_cmd_getsetting_reply(const uint32_t reply[122], uint32_t *pack_msg,
                                    void *pack, int sock)
{
    const uint32_t req_id = ((psm_evtpack_t *)pack)->req[2];
    char *xml; int xml_len;
    int result, nettype, netvalue;

    xml = NULL; xml_len = 0;
    if (!pack || !reply) { /* ASSERT "PsmCmd_Getsetting_Reply" 0x45 */ return 0; }

    /* log "PsmCmd_Getsetting_Reply: Type[%d], Value[%lu], Value2[%lu], Result[%d]" */
    result = (int)reply[3];
    if (result != 0) {
        psm_com_cgi_send_result(result, req_id, sock);   /* → <result>err_*</result> */
        return 0;
    }

    nettype  = (int)reply[4];        /* 应答 +0x10 */
    netvalue = (int)reply[5];        /* 应答 +0x14 */
    /* 各 NetType 专属 XML 生成器（入参: pack 指针, 输出: xml 缓冲+长度）*/
    switch (nettype) {
    case 3:   /* whitebalance */
        if (psm_sys_mode_get() == 2 && netvalue == 9)
            netvalue = 11;                          /* PAL 区 wb 值修正 */
        /* fallthrough: 通用取值 XML */
        goto xml_generic;
    case 0x7A: /* 场景 guide 类 */
        if (netvalue == 3)
            psm_xml_scene3(reply, &xml, &xml_len);   /* VA 0x55808 */
        else
            psm_xml_setting(reply, &xml, &xml_len);   /* VA 0x5257C */
        break;
    case 0x78: case 0x79: /* 拍摄中形态相关 */
        if (psm_state_gate() == 0)
            psm_xml_setting(reply, &xml, &xml_len);   /* VA 0x5257C */
        else if (nettype == 0x78)
            psm_xml_wblock_78(reply, &xml, &xml_len); /* VA 0x52C1C */
        else
            psm_xml_wblock_79(reply, &xml, &xml_len); /* VA 0x52D24 */
        break;
    case 0x54:  psm_xml_54(reply, &xml, &xml_len);  break;   /* VA 0x52F84 */
    case 0x91:  psm_xml_91(reply, &xml, &xml_len);  break;   /* VA 0x53B18 */
    case 0x97:  psm_xml_97(reply, &xml, &xml_len);  break;   /* VA 0x533B4 */
    case 0x98:  psm_xml_98(reply, &xml, &xml_len);  break;   /* VA 0x535F4 */
    case 0x9B:  psm_xml_9b(reply, &xml, &xml_len);  break;   /* VA 0x551F8 */
    case 0xA3: case 0xE2: case 0xE3: case 0xE4:
                psm_xml_a3(reply, &xml, &xml_len);  break;   /* VA 0x526BC */
    case 0xA6:  psm_xml_a6(reply, &xml, &xml_len);  break;   /* VA 0x52E2C */
    case 0xAA: case 0xAB: case 0xAC: case 0xAD:
    case 0xAE: case 0xAF:
                psm_xml_aa(reply, &xml, &xml_len);  break;   /* VA 0x52908/0x52A04 */
    case 0xB2:  psm_xml_b2(reply, &xml, &xml_len);  break;   /* VA 0x55404 */
    case 0xDD:  psm_xml_dd(reply, &xml, &xml_len);  break;   /* VA 0x540D4 */
    case 0xE8:  psm_xml_e8(reply, &xml, &xml_len);  break;   /* VA 0x54794 */
    case 0xCE:
        psm_xml_ce(reply, &xml, &xml_len);         /* VA 0x53984 */
        break;
    default:
xml_generic:
        psm_xml_setting(reply, &xml, &xml_len);      /* VA 0x5257C 通用:
                                                       <camrply>…<type 名>
                                                       + 值串(NetType 值表)…*/
        break;
    }

    if (xml == NULL || xml_len == 0) {
        psm_com_cgi_send_result(1, req_id, sock);    /* 兜底 err_critical */
        return 0;
    }
    psm_send_reply_msg_to_cgi(0x6000, req_id, sock, xml, xml_len);
    return 0;
}

/* VA 0x1C5E8 (原 FUN_0001c5e8)，日志名 PsmCmd_Getstate —— 相机状态整体读。
 * 先登记轮询客户端(FUN_00044168(ip))，packtype=0xC，回调 0x1C3E0。
 * 客户端主探测入口: GET /cam.cgi?mode=getstate（2s 短超时即为此设计）。*/
static uint32_t psm_cmd_getstate(const uint32_t pEvt[122], int sock, const char *ip)
{
    psm_evtpack_t pack;

    if (!ip || !pEvt) { /* ASSERT "PsmCmd_Getstate" 0x1E */ return 1; }
    psm_polling_client_register(ip);                   /* VA 0x44168 */
    if (psm_evtpack_create(&pack, 0xC /*getstate*/, pEvt, sock,
                           psm_cmd_getstate_reply, NULL) != 0) {
        /* log "warning: could not create evtpack." */
        return 2;
    }
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x1C6C8 (原 FUN_0001c6c8)，日志名 PsmCmd_Getstate_KeepAlive ——
 * mode=getstate&type=keep_alive：保持轮询会话活性（packtype 同 0xC，
 * 回调 &DAT_0001C544，置 +0x1E8 后第一个 u32=1 语义位）。*/
static uint32_t psm_cmd_getstate_keepalive(const uint32_t pEvt[122], int sock,
                                           const char *ip)
{
    psm_evtpack_t pack;

    if (!ip || !pEvt) { /* ASSERT "PsmCmd_Getstate_KeepAlive" 0x39 */ return 1; }
    psm_polling_client_register(ip);
    if (psm_evtpack_create(&pack, 0xC, pEvt, sock,
                           (psm_evtpack_cb_t)&DAT_0001C544 /* NOTE: Ghidra 未建函数,
                           按同构推断=getstate_reply 变体 */, NULL) != 0)
        return 2;
    *(uint32_t *)((uint8_t *)&pack + 0x1E8 + 0) = 1;  /* keepalive 语义位 */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x1C3E0 (原 FUN_0001c3e0)，日志名 PsmCmd_Getstate_Reply ——
 * result!=0 → 错误 XML；否则 XML 生成器 VA 0x55C5C 产出状态体
 * （状态 XML 由主控侧数据驱动），内联或经 shm 回写。*/
static int psm_cmd_getstate_reply(const uint32_t reply[122], uint32_t *pack_msg,
                                  void *pack, int sock)
{
    const uint32_t req_id = ((psm_evtpack_t *)pack)->req[2];
    char *xml; int xml_len;
    int sub;                                   /* 主控侧随应答附带的子状态 */

    xml = NULL; xml_len = 0;
    if (!pack || !reply) { /* ASSERT "PsmCmd_Getstate_Reply" 0x56 */ return 0; }
    if (reply[3] != 0) {                       /* +0x0C result */
        psm_com_cgi_send_result(reply[3], req_id, sock);
        return 0;
    }
    if (psm_event_depth_get() == 0)             /* VA 0x49D88 */
        psm_xml_state(reply + 4, 0, &xml, &xml_len);       /* VA 0x55C5C */
    else
        psm_xml_state(reply + 4, sub, &xml, &xml_len);    /* 子状态版 */

    if (xml == NULL || xml_len == 0) {
        psm_com_cgi_send_result(1, req_id, sock);
        return 0;
    }
    psm_send_reply_msg_to_cgi(0x6000, req_id, sock, xml, xml_len);
    return 0;
}

/* VA 0x1B308 (原 FUN_0001b308)，日志名 PsmCmd_GetinfoMenulist_Reply ——
 * getinfo 菜单类(allmenu/curmenu)的应答：菜单 XML 由主控固件生成，
 * 经大端共享内存拷回（pvc_memcpy_from_be），拼上
 * "Content-Type: text/xml\r\n\r\n" 头后回写；≥0x1C1 自动走 shm。*/
static int psm_cmd_getinfo_menulist_reply(const uint32_t reply[122],
                                          uint32_t *pack_msg, void *pack, int sock)
{
    const uint32_t req_id = ((psm_evtpack_t *)pack)->req[2];
    char *xml; int xml_len, size;

    xml = NULL; xml_len = 0;
    if (!pack || !reply) { /* ASSERT "PsmCmd_GetinfoMenulist_Reply" 0x3A */ return 0; }
    if (reply[3] != 0) {
        psm_com_cgi_send_result(reply[3], req_id, sock);
        return 0;
    }
    if (reply[8] == 3) {                       /* +0x20 形态 3: 大端 shm 内容 */
        size   = (int)reply[10];               /* +0x28 长度 */
        xml    = psm_alloc(size + 0x1B);
        strncpy(xml, "Content-Type: text/xml\r\n\r\n", 0x1B);
        if (pvc_memcpy_from_be(xml + 0x1A, reply[9], size) == -1)  /* +0x24 源 */
            return 1;                          /* 主控共享内存拷贝失败 */
        xml[size + 0x1A] = '\0';
        psm_send_reply_msg_to_cgi(0x6000, req_id, sock, xml, size + 0x1A);
        return 0;
    }
    if (psm_xml_menulist(reply + 4, &xml, &xml_len) == 0) {   /* VA 0x4C6A8 */
        psm_send_reply_msg_to_cgi(0x6000, req_id, sock, xml, xml_len);
        return 0;
    }
    psm_com_cgi_send_result(1, req_id, sock);
    return 0;
}

/* VA 0x2B8E0 (原 FUN_0002b8e0)，日志名 PsmCmd_SetupGetsetting ——
 * mode=getsetting&type=pa: packtype 0x1C sub 3（setup 通道读取）。*/
static uint32_t psm_cmd_getsetting_setup(const uint32_t pEvt[122], int sock, int nettype)
{
    psm_evtpack_t pack;
    if (nettype != 0x68) { /* ASSERT "PsmCmd_SetupGetsetting" 0x1F */ return 2; }
    memset(&pack, 0, 0x3E0);
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002B76C;  /* 回调, NOTE: 未建函数 */
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x1C;                     /* packtype */
    *(uint32_t *)((uint8_t *)&pack + 0x1F8) = 3;                       /* sub=3 */
    *(uint32_t *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x1C37C (原 FUN_0001c37c) —— mode=getsetting&type=clock:
 * packtype 0x16，回调 &DAT_0001C21C（NOTE: Ghidra 未建函数，时钟读取应答）。*/
static uint32_t psm_cmd_getsetting_clock(const uint32_t pEvt[122], int sock)
{
    psm_evtpack_t pack;
    memset(&pack, 0, 0x3E0);
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0001C21C;
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x16;     /* packtype=get clock */
    *(uint32_t *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x1C184 (原 FUN_0001c184)，日志名 PsmCmd_GetsettingHomeMonID ——
 * mode=getsetting&type=hm: NetType 0x69，回调 &DAT_0001BFCC（未建函数）。*/
static uint32_t psm_cmd_getsetting_home_mon_id(const uint32_t pEvt[122], int sock)
{
    psm_evtpack_t pack;
    memset(&pack, 0, 0x3E0);
    *(int *)((uint8_t *)&pack + 0x1F8) = 0x69;          /* NetType hm */
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0001BFCC;
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0;        /* 通用 getsetting */
    *(uint32_t *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* ============================================================================
 * §3 set 链（setsetting 家族全文重建）
 * ============================================================================
 */

/* VA 0x286FC (原 FUN_000286fc)，日志名 PsmCmd_Setting（log 串 "PsmCmd_Setting"，
 * 函数体内打印名）—— 通用 NetType/NetValue 设置。
 * packtype=1；NetType → msg+0x10，NetValue → msg+0x14；
 * 回调 &DAT_000285C0（NOTE: Ghidra 未建函数，按同构推断: 读应答 result
 * → ok/err XML，与 0x1C3E0 同族的薄回调）。*/
static uint32_t psm_cmd_setsetting(const uint32_t pEvt[122], int sock,
                                   int nettype, int netvalue)
{
    psm_evtpack_t pack;

    if (psm_evtpack_create(&pack, 1 /*setsetting*/, pEvt, sock,
                           (psm_evtpack_cb_t)&DAT_000285C0, NULL) != 0) {
        /* log "warning: could not create evtpack." */
        return 2;
    }
    *(int *)((uint8_t *)&pack + 0x1F8) = nettype;
    *(int *)((uint8_t *)&pack + 0x1FC) = netvalue;
    /* log "PsmCmd_Setting: NetType[%d(%s)],NetValue[%d]" */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2961C (原 FUN_0002961c)，日志名 PsmCmd_Setsetting_WithValue2 ——
 * 三元组 (NetType, NetValue, NetValue2) 设置:
 * NetType → msg+0x10, NetValue → msg+0x14, NetValue2 → msg+0x2F8(=pack+0x4E0?
 * 不: pack+0x1F8+0x8=+0x200 处长整型区, 见原码 local_1f4/local_1d8)。
 * 注: 原码 local_1d8 = param_5 在 pack+0x218 —— NetValue2 落 msg+0x30。*/
static uint32_t psm_cmd_setsetting_with_value2(const uint32_t pEvt[122], int sock,
                                              int nettype, long netvalue,
                                              long netvalue2)
{
    psm_evtpack_t pack;

    if (!pEvt) { /* ASSERT "PsmCmd_Setsetting_WithValue2" 0x1FA */ return 1; }
    if (psm_evtpack_create(&pack, 1, pEvt, sock,
                           (psm_evtpack_cb_t)&DAT_000285C0, NULL) != 0)
        return 2;
    *(long  *)((uint8_t *)&pack + 0x218) = netvalue2;    /* msg+0x30 */
    *(int   *)((uint8_t *)&pack + 0x1F8) = nettype;      /* msg+0x10 */
    *(long  *)((uint8_t *)&pack + 0x1FC) = netvalue;     /* msg+0x14 */
    /* log "NetType[%d(%s)], NetValue[%lu], NetValue2[%lu]" */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2BC50 (原 FUN_0002bc50)，日志名 PsmCmd_SetupSetsetting ——
 * systemmenu/contentnum/connectpriority/delapinfo 的 setup 通道设置。
 * packtype=0x1C + sub(1/2/4/6)，全部数值字段，无字符串拷贝（notes 审计 PASS）。*/
static uint32_t psm_cmd_setup_setsetting(const uint32_t pEvt[122], int sock,
                                        int type, int value)
{
    psm_evtpack_t pack;
    int f1, f2, f3;

    /* log "PsmCmd_SetupSetsetting" 0x22 */
    memset(&pack, 0, 0x3E0);
    switch (type) {
    case 0x57:                                   /* systemmenu: 仅 value=reset */
        if (value != 0x13B) { /* ASSERT 0x28 */ return 2; }
        *(int *)((uint8_t *)&pack + 0x1F8) = 1;  /* sub=1, 无参数 */
        break;
    case 0x58:                                   /* contentnum: 同上 */
        if (value != 0x13B) { /* ASSERT 0x2E */ return 2; }
        *(int *)((uint8_t *)&pack + 0x1F8) = 1;
        break;
    case 0x59:                                   /* connectpriority: 三数值 */
        f1 = psm_conv_1st_priority(value);       /* VA 0x2BA34 */
        f2 = psm_conv_2nd_priority(value);       /* VA 0x2BAA4 */
        f3 = psm_conv_3rd_priority(value);       /* VA 0x2BB14 */
        if (f1 == 0x7FFFFFFF || f2 == 0x7FFFFFFF || f3 == 0x7FFFFFFF) {
            /* ASSERT 0x3D —— 三转换器任一失败哨兵 */
            return 2;
        }
        *(int *)((uint8_t *)&pack + 0x1F8) = 2;  /* sub=2 */
        *(int *)((uint8_t *)&pack + 0x1FC) = f1;
        *(int *)((uint8_t *)&pack + 0x200) = f2;
        *(int *)((uint8_t *)&pack + 0x204) = f3;
        break;
    case 0x5B:                                   /* delapinfo: 预映射后的档位 */
        f1 = psm_conv_delap_a(value);            /* VA 0x2BBF8 */
        f2 = psm_conv_delap_b(value);            /* VA 0x2BB84 */
        if (f1 == 0x7FFFFFFF || f2 == 0x7FFFFFFF) { /* ASSERT 0x4C */ return 2; }
        *(int *)((uint8_t *)&pack + 0x1F8) = 6;  /* sub=6 */
        *(int *)((uint8_t *)&pack + 0x1FC) = f1;
        *(int *)((uint8_t *)&pack + 0x200) = f2;
        break;
    default:
        /* ASSERT 0x53 —— 其余 type 不可达（分发器只送上述四种）*/
        return 3;
    }
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x1C;     /* packtype=setup */
    *(uint32_t *)((uint8_t *)&pack + 0x1EC) = 0;
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002B984; /* 回调, 未建函数 */
    *(uint32_t *)((uint8_t *)&pack + 0x3D4) = 0;
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2C36C (原 FUN_0002c36c)，日志名 PsmCmd_SetupSetsettingClock ——
 * mode=1&type=clock: value 串拆 9 个数值字段（时分秒/年月日/时区/夏令时…）。
 * 边界亮点（notes 权威）: *(u8*)(value+0x7F)=0 强制 NUL——设计者主动堵死
 * PsmCgi_GetQueryString return-2（值恰好写满 128B 不补 NUL）的唯一边角。*/
static uint32_t psm_cmd_setup_setsetting_clock(const uint32_t pEvt[122], int sock,
                                              char *value, int value2_code)
{
    psm_evtpack_t pack;

    memset(&pack, 0, 0x3E0);
    if (!value) { /* ASSERT "PsmCmd_SetupSetsettingClock" 0x2D */ return 3; }
    *(uint8_t *)(value + 0x7F) = 0;             /* ★ 强制 NUL 终止（防线）*/
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x1C;     /* packtype=setup */
    *(uint32_t *)((uint8_t *)&pack + 0x1F8) = 4;       /* sub=4: set clock */
    *(uint16_t *)((uint8_t *)&pack + 0x1FC) = psm_conv_clk_field0(value); /* VA 0x2BF30 */
    *(uint8_t  *)((uint8_t *)&pack + 0x1F8 + 8) = psm_conv_clk_field1(value); /* 0x2F9C… */
    /* … 共 9 个数值转换器: VA 0x2BF30/0x2BF9C/0x2C008/0x2C074/0x2C0E0/
       0x2C14C/0x2C1B8/0x2C248/0x2C2B4 —— 全部 strtol 型、0x7FFF 哨兵 … */
    if (psm_state_gate() == 0)
        *(int *)((uint8_t *)&pack + 0x218) = psm_conv_clk_zone(value2_code); /* VA 0x2C320 */
    else
        *(int *)((uint8_t *)&pack + 0x218) = 0;
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002BE80; /* 回调, 未建函数 */
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2B698 (原 FUN_0002b698)，日志名 PsmCmd_Setting_WbSemipro ——
 * wb_semipro: NetValue(色温档=3 时 value2 为 K 偏移-13)，packtype=1。*/
static uint32_t psm_cmd_setsetting_wb_semipro(const uint32_t pEvt[122], int sock,
                                             int nettype, int netvalue, int netvalue2)
{
    psm_evtpack_t pack;
    long kfix = (netvalue == 3) ? (long)(netvalue2 - 13) : 0x7FFFFFFF;

    memset(&pack, 0, 0x3E0);
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002B5E8;  /* 回调, 未建函数 */
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 1;        /* packtype=setsetting */
    *(int   *)((uint8_t *)&pack + 0x1F8) = nettype;
    *(int   *)((uint8_t *)&pack + 0x1FC) = netvalue;
    *(long  *)((uint8_t *)&pack + 0x218) = kfix;
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    /* log "PsmCmd_Setting_WbSemipro: NetType[%d(%s)],NetValue[%d],NetValue2[%lu]" */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2B518 (原 FUN_0002b518)，日志名 PsmCmd_Setting_LiveViewInfo ——
 * mode=1&type=liveviewinfo: value∈{1fps..30fps}=码 0x16F..0x173 → 内部
 * 1/5/10/15/30；value2==0x59（值表码）时置"对端为 rec 监看"位。
 * 边界: 纯 switch 映射 + FUN_00043EB8(内部通道, 无字符串)，notes 审计 PASS。*/
static uint32_t psm_cmd_setsetting_liveviewinfo(const uint32_t pEvt[122], int sock,
                                               int value_code, int value2_code)
{
    int fps;

    switch (value_code) {
    case 0x16F: fps = 1;  break;
    case 0x170: fps = 5;  break;
    case 0x171: fps = 10; break;
    case 0x172: fps = 15; break;
    case 0x173: fps = 30; break;
    default:
        psm_com_cgi_send_result(0x12, pEvt[2], sock);   /* err_others_requesting */
        return 2;
    }
    psm_liveview_fps_notify((uint32_t *)pEvt + 4 /*IP 区*/, fps,
                            value2_code == 0x59);       /* VA 0x43EB8 */
    {   /* 同步回 ok（这是少数不经 evtpack 的即时应答 handler）*/
        char *xml; int xml_len;
        psm_xml_get_result_body(0, &xml, &xml_len);      /* <result>ok</result> */
        psm_send_reply_msg_to_cgi(pEvt[0], pEvt[2], sock, xml, xml_len);
    }
    return 0;
}

/* VA 0x298E0 (原 FUN_000298e0)，日志名 PsmCmd_Setting_ColorMode —— 摘要重建
 * （237 行全函数，photostyle/colormode 的"七段逗号参数"高级形态）:
 *   value2 = "contrast,sharpness,saturation,NR,color,chroma_phase,style,grain"
 *   按 NetValue-2 索引两张范围表(0x609EC/0x60A58) 决定各字段合法区间；
 *   bw/l_bw/l_bw_d 类目自动吞掉一列；字段 strtol 全检 errno；
 *   输出 8 个数值进 pack 参数区; NetValue 本体(0x91 等)决定 photo style 档。
 *   边界: NETUTIL_DivideValue 固定 7 段 + 全 errno 检查 —— 安全。*/

/* ---- 值数值转换器（0x7FFFFFFF 失败哨兵，notes 审计 PASS）---- */

/* VA 0x2BA34 (原 FUN_0002ba34)，日志名 psmcmd_get1st_priority:
 * value ∈ 0x13C..0x141 (1_2_3..3_2_1) → 位图 → 第一优先级 1/2/3。*/
static int psm_conv_1st_priority(int value)
{
    if ((uint32_t)(value - 0x13C) < 6) {
        uint32_t bit = 1u << (value - 0x13C);
        if (bit & 0x3)  return 1;
        if (bit & 0x30) return 3;
        if (bit & 0xC)  return 2;
    }
    /* ASSERT "psmcmd_get1st_priority" 0x82 */
    return 0x7FFFFFFF;
}
/* VA 0x2BAA4/0x2BB14 同构: 第二/第三优先级（位图 0x0C/0x30/0xC0…）。
   VA 0x2BB84/0x2BBF8: delapinfo 两字段转换器同构。*/

/* ============================================================================
 * §4 遥控动作链
 * ============================================================================
 */

/* VA 0x134C0 (原 FUN_000134c0)，日志名 PsmCmd_Camcmd —— mode=camcmd 全文。
 * value 动词（0x3A..0x51 + 0x153..）→ (需就绪检查?, 内部 camcmd 序号)。
 * 这是 remote 快门/变焦/电源控制的总线（无需 type 参数）。*/
static uint32_t psm_cmd_camcmd(const uint32_t pEvt[122], int sock, int value)
{
    psm_evtpack_t pack;
    bool need_ready;                     /* true: zoom 类(先停再动)，false: 其它 */
    int  cmd_idx;

    if (!pEvt) { /* ASSERT "PsmCmd_Camcmd" 0x27 */ return 1; }
    if (psm_evtpack_create(&pack, 4 /*camcmd*/, pEvt, sock,
                           (psm_evtpack_cb_t)&DAT_000132F4 /* 回调, 未建函数 */,
                           NULL) != 0)
        return 2;

    switch (value) {
    case 0x3A: need_ready = true;  cmd_idx = 0;  break;  /* tele-normal    */
    case 0x3B: need_ready = true;  cmd_idx = 1;  break;  /* tele-fast      */
    case 0x3C: need_ready = true;  cmd_idx = 2;  break;  /* wide-normal    */
    case 0x3D: need_ready = true;  cmd_idx = 3;  break;  /* wide-fast       */
    case 0x3E: need_ready = true;  cmd_idx = 4;  break;  /* zoomstop        */
    case 0x3F: need_ready = false; cmd_idx = 5;  break;  /* wideangle84     */
    case 0x40: need_ready = false; cmd_idx = 6;  break;  /* wideangle170    */
    case 0x41: need_ready = false; cmd_idx = 7;  break;  /* wideangle190    */
    case 0x42: need_ready = false; cmd_idx = 8;  break;  /* playmode        */
    case 0x43: need_ready = false; cmd_idx = 9;  break;  /* recmode          */
    case 0x44: need_ready = false; cmd_idx = 10; break;  /* pictmode         */
    case 0x45: need_ready = false; cmd_idx = 11; break;  /* video_recstart  */
    case 0x46: need_ready = false; cmd_idx = 12; break;  /* video_recstop   */
    case 0x47: need_ready = false; cmd_idx = 13; break;  /* capture          */
    case 0x48: need_ready = false; cmd_idx = 14; break;  /* intermittentstart */
    case 0x49: need_ready = false; cmd_idx = 15; break;  /* intermittentstop */
    case 0x4A: need_ready = false; cmd_idx = 16; break;  /* onepushdeskew   */
    case 0x4B: need_ready = false; cmd_idx = 18; break;  /* 3boxplaymode    */
    case 0x4C: need_ready = false; cmd_idx = 17; break;  /* poweroff         */
    case 0x4D: need_ready = false; cmd_idx = 19; break;  /* highlightcancel */
    case 0x4E: need_ready = false; cmd_idx = 21; break;  /* uif_lock         */
    case 0x4F: need_ready = false; cmd_idx = 22; break;  /* uif_unlock       */
    case 0x50: need_ready = false; cmd_idx = 25; break;  /* balchkstart      */
    case 0x51: need_ready = false; cmd_idx = 26; break;  /* balchkstop       */
    default:
        if (value == 0x153) {                     /* wbset → 白平衡 set 档 */
            return psm_cmd_setsetting(pEvt, sock, 3 /*whitebalance*/, 0xB /*set*/);
        }
        if (value == 0x15F) {                     /* terminateapp 等 0x15F+ */
            need_ready = false; cmd_idx = 27;    /* NOTE(推测): 0x15F..0x1A2
                                                    同函数尾段映射，逐一枚举见原码 */
        } else {
            /* log "warning:unknown param value[%d]" */
            return 2;
        }
        break;
    }
    *(uint8_t *)((uint8_t *)&pack + 0x1F8) = (uint8_t)need_ready; /* msg+0x10 */
    *(int   *)((uint8_t *)&pack + 0x1FC) = cmd_idx;               /* msg+0x14 */
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2CB9C (原 FUN_0002cb9c)，日志名 PsmCmd_Startstream —— mode=startstream。
 * 三个前置门: 事件深度 0(0x483CC) + 客户端登记状态 0(0x4181C) +
 * (ip,port)==当前直播客户端(0x43FBC)。任一不满足 → 走"非法请求"分支:
 *   packtype 0x1000(强制停流)，回 5(err_busy)；
 * 若请求 (ip,port) 与现有客户端比对失败 → 同样强制停流路径。
 * 正常: packtype=5 + port(msg+0x10)，回调 &DAT_0002C814（未建函数）。*/
static uint32_t psm_cmd_startstream(const uint32_t pEvt[122], int sock,
                                   const char ip[16], uint16_t port)
{
    psm_evtpack_t pack;
    int cur_state;
    char cur_ip[16]; uint16_t cur_port;

    if (!ip) { /* ASSERT "PsmCmd_Startstream" 0x25 */ return 0; }
    if (psm_event_depth_get() == 0 &&                 /* VA 0x483CC */
        psm_lvclient_state_get(&cur_state) == 0 &&    /* VA 0x4181C: cur_state=0 */
        psm_lvclient_match(ip, port, 0) != 0) {       /* VA 0x43FBC */
        psm_lvclient_get_ip(cur_ip, &cur_port);       /* VA 0x44264: 16B+port */
        if (strncmp(ip, cur_ip, 16) == 0) {
            if (cur_port == port)
                ; /* log "known client..." */
            else
                ; /* log "startstream iligal port request, liveview forcestop!!!" */
            memset(&pack, 0, 0x3E0);
            memcpy(pack.req, pEvt, 0x1E8);
            *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x1000; /* 强制停流 */
            *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002CF94;
            *(int   *)((uint8_t *)&pack + 0x3D8) = -1;  /* NOTE: 原 local_20=-1 */
            psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
        }
        /* log "startstream iligal ip request, return busy xml" */
        return 5;                                       /* → err_busy */
    }
    memset(&pack, 0, 0x3E0);
    memcpy(pack.req, pEvt, 0x1E8);
    *(int   *)((uint8_t *)&pack + 0x1F8) = port;       /* msg+0x10 = 端口 */
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002C814;
    *(uint32_t *)((uint8_t *)&pack + 0x3D4) = (uint32_t)&LAB_0002CB4C; /* cb_arg */
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 5;       /* packtype=startstream */
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* VA 0x2D0E0 (原 FUN_0002d0e0)，日志名 PsmCmd_Stopstream —— mode=stopstream。
 * 无直播会话(0x46CA0==0) → packtype 0x1000(通知停流)；
 * 有会话 → 先 0x46B2C 摘客户端，packtype 0x602D 经 socket 索引 2 发出。*/
static uint32_t psm_cmd_stopstream(const uint32_t pEvt[122], int sock)
{
    psm_evtpack_t pack;

    if (psm_lv_active_get() == 0) {                    /* VA 0x46CA0 */
        memset(&pack, 0, 0x3E0);
        memcpy(pack.req, pEvt, 0x1E8);
        *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_0002CF94;
        *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x1000;
        *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
        psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
        return 0;
    }
    memset(&pack, 0, 0x3E0);
    psm_lvclient_clear();                              /* VA 0x46B2C */
    memcpy(pack.req, pEvt, 0x1E8);
    *(void  **)((uint8_t *)&pack + 0x3D0) = (void *)0x0002D1B4;  /* 回调（已命名函数）*/
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x602D;  /* packtype=lvdp 停流 */
    *(uint32_t *)((uint8_t *)&pack + 0x1EC) = 0;
    *(uint32_t *)((uint8_t *)&pack + 0x1F4) = 0;
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(2), &pack);   /* 走 lvdp 通道 */
    return 0;
}

/* VA 0x2CE24 (原 FUN_0002ce24)，日志名 PsmCmd_GetLvSrcPort —— mode=getlvsrcport:
 * 取本机 liveview 源端口（0x44264/0x44510），XML 生成器 0x5B918 产应答。*/
static uint32_t psm_cmd_getlvsrcport(const uint32_t pEvt[122], int sock)
{
    char cur_ip[16]; uint16_t cur_port;
    char *xml; int xml_len = 0, xml_size = 0;

    xml = NULL;
    if (!pEvt) { /* ASSERT "PsmCmd_GetLvSrcPort" 0x132 */ return 1; }
    if (psm_lvclient_get_ip(cur_ip, &cur_port) == 0) {
        int my_port = psm_lv_my_port_get();           /* VA 0x44510 */
        /* log "PsmCmd_GetLvSrcPort MyPort=%d" */
        if (my_port != 0) {
            psm_xml_lvsrcport(0, my_port, &xml, &xml_len);   /* VA 0x5B918 */
            if (xml_len == 0 || xml == NULL) {
                psm_com_cgi_send_result(1, pEvt[2], sock);
                return 0;
            }
            psm_send_reply_msg_to_cgi(pEvt[0], pEvt[2], sock, xml, xml_len);
            return 0;
        }
    }
    /* 未取到 → err_critical 或 err_busy（原码 1/5 分支）*/
    psm_xml_get_result_body(1, &xml, &xml_len);
    psm_send_reply_msg_to_cgi(pEvt[0], pEvt[2], sock, xml, xml_len);
    return 0;
}

/* VA 0x2B38C (原 FUN_0002b38c)，日志名(PicmateID/PicmatePass 打印) ——
 * mode=1&type=pa: value="<ID>/<PASS>" → strchr('/') 切开 → FUN_000309E0
 * 逐段解密 → ID 固定 strncpy 129B、PASS 17B → packtype 0x17。
 * 边界: 切割点置 NUL + 定长 strncpy —— 安全（无 sprintf 拼接）。*/
static uint32_t psm_cmd_picmate_account(const uint32_t pEvt[122], int sock,
                                        uint32_t type, char *value)
{
    psm_evtpack_t pack;
    char *slash, *id_plain = NULL, *pass_plain = NULL;

    memset(&pack, 0, 0x3E0);
    slash = strchr(value, '/');
    if (!slash) return 2;
    *slash = '\0';
    /* log "valuestr = %s , passptr = %s" */
    psm_decrypt_blob(value,  &id_plain);               /* VA 0x309E0 */
    psm_decrypt_blob(slash + 1, &pass_plain);
    memcpy(pack.req, pEvt, 0x1E8);
    *(uint32_t *)((uint8_t *)&pack + 0x1E8) = 0x17;   /* packtype=picmate */
    *(uint32_t *)((uint8_t *)&pack + 0x1EC) = 0;
    strncpy((char *)((uint8_t *)&pack + 0x1FC), id_plain, 0x81);   /* msg+0x14: ID ≤129B */
    strncpy((char *)((uint8_t *)&pack + 0x220), pass_plain, 0x11); /* msg+0x38: PASS ≤17B */
    /* log "PicmateID = %s , PicmatePass = %s" */
    psm_free(id_plain); psm_free(pass_plain);
    *(uint32_t *)((uint8_t *)&pack + 0x3D0) = (uint32_t)&DAT_000285C0;
    *(uint8_t *)((uint8_t *)&pack + 0x3D4) = 0;
    *(int   *)((uint8_t *)&pack + 0x3D8) = sock;
    psm_req_evtpack_send(psm_com_unix_socket_get(0), &pack);
    return 0;
}

/* ============================================================================
 * §5 236 CGI type 全量清点表
 * ============================================================================
 * 列: 码 | 名称 | 消费 mode | 处理器 VA(psm_ 语义名) | 一句话 | 边界/备注
 * 标注: [审]=notes 抽查 PASS；[通]=mode=1 通用 NetValue 通道(0x286FC，
 *       value 经 strcmp 序号匹配、无内存写 → 安全)；[透]=mode 不校验 type
 *       原样透传；[未]=未逐项审计(模式统一：值→数值转换，风险低)。
 * mode 缩写: g0=getsetting g1=setsetting g4=getstate g5=getinfo
 *            gA=startsenddata gF=playcmd g10=editcmd g11=speak
 *            g13=pantiltcmd g14=anmastcmd g15=camctrl g16=wirelesstwin
 *            g17=accctrl g19=notify g1A=delcmd
 * ============================================================================
 *
 * ---- 拍摄设置主簇（g0 读 / g1 写，全部走 NetType 表 0x62160）----
 * | 0x00 | recmode             | g0,g1 | 0x2961C/0x286FC | 录像模式(ia/manual/hispeed/normal/loop/4kphoto…) | [通] g1 动作簇校验 |
 * | 0x01 | pictmode            | g0,g1 | 0x286FC         | 图片/回放模式切换 | [通] |
 * | 0x02 | whitebalance        | g0,g1 | 0x29744/0x286FC | 白平衡(auto/daylight/cloudy/indoor/kelvin…) | [通] K 值走 value2 0x14..0x1D |
 * | 0x03 | selftimer           | g0,g1 | 0x286FC         | 自拍定时(12sec/10sec3shot/10sec/2sec/off) | [通] |
 * | 0x04 | hispeedrec          | g0,g1 | 0x286FC         | 高速摄录模式(77 值 avchd/mp4 档) | [通] NetType5→0 折叠特例 |
 * | 0x05 | aspect_pictsize      | g0,g1 | 0x286FC         | 画幅×像素(4:3_7.4m/3:2_8.0m/16:9_10.0m…) | [通] NetType99 槽位修正特例 |
 * | 0x06 | intervalshot        | g0,g1 | 0x286FC         | 间隔摄影定时(60/30/10/5/3/2/1sec/off) | [通] |
 * | 0x07 | deskew              | g0,g1 | 0x286FC         | 水平校正 on/off | [通] |
 * | 0x08 | correctcamshake      | g0,g1 | 0x286FC         | 防抖校正 on/off | [通] |
 * | 0x09 | blcompensation      | g0,g1 | 0x286FC         | 黑阶补偿 on/off | [通] |
 * | 0x0A | colornightrec       | g0,g1 | 0x286FC         | 暗光彩色记录 on/off | [通] |
 * | 0x0B | windreduction       | g0,g1 | 0x286FC         | 风噪抑制 on/off | [通] |
 * | 0x0C | ia                  | g0,g1 | 0x286FC         | iA 智能自动 on/off | [通] |
 * | 0x0D | media               | g0,g1 | 0x286FC         | 记录媒体(sd/mem/sd1/sd2) | [通] |
 * | 0x40 | rec-media           | g0,g1 | 0x286FC         | 录像媒体选择(同 media 词表) | [通] |
 * | 0x41 | pict-media          | g0,g1 | 0x286FC         | 静态媒体选择 | [通] |
 * | 0x42 | balanceshot        | g0,g1 | 0x286FC         | 均衡构图(off/standard/high) | [通] |
 * | 0x52 | angle               | g0,g1 | 0x286FC         | 显示角度(wide/standard) | [通] |
 * | 0x53 | ustmail            | g0,g1 | 0x286FC         | UST 邮件 on/off | [通] |
 * | 0x54 | ustcopy            | g0,g1 | 0x286FC         | UST 拷贝 on/off | [通] |
 * | 0x55 | ustsetting         | g0,g1 | 0x286FC         | UST 设置(auto/high/mid/low) | [通] |
 * | 0x56 | ecomode            | g0,g1 | 0x286FC         | 省电模式(5min/off) | [通] |
 * | 0x6C | motiondetect       | g0,g1 | 0x286FC         | 动作检测定时(60/30/10min/off) | [通] |
 * | 0x6D | motionlessdetect   | g0,g1 | 0x286FC         | 静止检测定时(12/6/3hour/off) | [通] |
 * | 0x6E | detectarea         | g0,g1 | 0x286FC         | 检测区域(wide/narrow) | [通] |
 * | 0x6F | autorec            | g0,g1 | 0x286FC         | 自动记录 on/off | [通] |
 * | 0x70 | monitoringmail     | g0,g1 | 0x286FC         | 监控邮件 on/off | [通] |
 * | 0x71 | speakvolume        | g0,g1 | 0x286FC         | 语音音量(loud/quiet/off) | [通] |
 * | 0x72 | recmode_pictsize   | g0,g1 | 0x286FC         | 录像像素档(24 值) | [通] |
 * | 0x76 | datestyle          | g0,g1 | 0x286FC         | 日期格式(ymd/mdy/dmy) | [通] |
 * | 0x77 | alertvolume        | g0,g1 | 0x286FC         | 提示音量(loud/quiet/off) | [通] |
 * | 0x78 | capturevolume      | g0,g1 | 0x286FC         | 快门音量(loud/quiet/off) | [通] |
 * | 0x79 | normalrecmode      | g0,g1 | 0x286FC         | 常规录像 on/off | [通] |
 * | 0x7A | hispeedrecmode     | g0,g1 | 0x286FC         | 高速录像 on/off | [通] |
 * | 0x81 | autoreviewunlock   | g0,g1 | 0x286FC         | 回放解锁动作 | [通] |
 * | 0x82 | dellastphoto       | g0,g1 | 0x286FC         | 删最后一张 | [通] |
 * | 0x83 | createproject      | g0,g1 | 0x286FC         | 建项目(UST) | [通] |
 * | 0x85 | microphone         | g0,g1 | 0x286FC         | 麦克风设置 | [通] |
 * | 0x86 | delayrec          | g0,g1 | 0x286FC         | 延迟记录 | [通] |
 * | 0x87 | nfcpoweron         | g0,g1 | 0x286FC         | NFC 唤醒 on/off | [通] |
 * | 0x88 | powersave         | g0,g1 | 0x286FC         | 省电定时 | [通] |
 * | 0x8A | twoslotfunc       | g0,g1 | 0x286FC         | 双卡功能 | [通] |
 * | 0x8B | iazoom             | g0,g1 | 0x286FC         | iA 变焦 on/off | [通] |
 * | 0x8C | hybridois         | g0,g1 | 0x286FC         | 混合防抖 | [通] |
 * | 0x8D | slowshutter       | g0,g1 | 0x286FC         | 慢速快门 | [通] |
 * | 0x8E | digitalzoom       | g0,g1 | 0x286FC         | 数字变焦 | [通] |
 * | 0x8F | colortemp         | g0,g1 | 0x286FC         | 色温 K 值 | [通] |
 * | 0x90 | agclimit          | g0,g1 | 0x286FC         | AGC 上限 | [通] |
 * | 0x91 | supergain         | g0,g1 | 0x286FC         | 增益 | [通] |
 * | 0x92 | gainctrl          | g0,g1 | 0x286FC         | 增益控制 | [通] |
 * | 0x93 | focusassist       | g0,g1 | 0x286FC         | 对焦辅助 | [通] |
 * | 0x96 | wblock            | g0,g1 | 0x286FC         | 白平衡锁 | [通] |
 * | 0x97 | focalauto         | g0,g1 | 0x286FC         | 焦距自动 | [通] |
 * | 0x98 | shtrspeedauto     | g0,g1 | 0x286FC         | 快门自动 | [通] |
 * | 0x99 | expandzoom        | g0,g1 | 0x286FC         | 扩展变焦 | [通] |
 * | 0x9A | pinpframecolor    | g0,g1 | 0x286FC         | 画中画边框色 | [通] |
 * | 0x9B | pinpzoom          | g0,g1 | 0x286FC         | 画中画变焦 | [通] |
 * | 0x9C | narration         | g0,g1 | 0x286FC         | 旁白麦克风 | [通] |
 * | 0xA8 | pinpbackup       | g0,g1 | 0x286FC         | 画中画备份 | [通] |
 * | 0xC5 | flash             | g0,g1 | 0x286FC         | 闪光灯 | [通] |
 * | 0xC6 | pictsize          | g0,g1 | 0x286FC         | 静态像素档 | [通] |
 * | 0xC7 | macromode         | g0,g1 | 0x286FC         | 微距 | [通] |
 * | 0xC8 | exposure          | g0,g1 | 0x286FC         | 曝光补偿 | [通] |
 * | 0xCA | liveviewsize      | g0,g1 | 0x286FC         | 直播尺寸(w1920h1080f30p/w640h360f30p) | [通] |
 * | 0xCB | autoreview        | g0,g1 | 0x286FC         | 照片回放时长 | [通] |
 * | 0xCC | quality           | g0,g1 | 0x286FC         | 画质(fine/standard/raw…) | [通] |
 * | 0xCD | iso                | g0,g1 | 0x286FC         | ISO(auto/50..51200, 43 值) | [通] NetType=150 |
 * | 0xD0 | lightmetering      | g0,g1 | 0x286FC         | 测光模式 | [通] |
 * | 0xD1 | focusmode2         | g0,g1 | 0x286FC         | 对焦模式 2 | [通] |
 * | 0xD3 | sceneguide        | g0,g1 | 0x286FC         | 场景向导 | [通] |
 * | 0xD4 | burst_speed       | g0,g1 | 0x286FC         | 连拍速度 | [通] |
 * | 0xD5 | auto_bracket      | g0,g1 | 0x286FC         | 自动包围 | [通] |
 * | 0xD6 | mf_asst(重名码)    | g0,g1 | 0x286FC         | MF 辅助 | [通] 与 0xB0 同名不同码 |
 * | 0xD7 | mf_asst_mag        | g0,g1 | 0x286FC         | MF 辅助倍率 | [通] |
 * | 0xDB | ex_tele_conv      | g0,g1 | 0x286FC         | 扩展远摄 | [通] |
 * | 0xDC | burst             | g0,g1 | 0x286FC         | 连拍 | [通] |
 * | 0xE0 | peaking           | g0,g1 | 0x286FC         | 峰值对焦 on/off | [通] |
 * | 0xE1 | play_sort_mode    | g0,g1 | 0x286FC         | 回放排序 | [通] |
 * | 0xE2 | sensitivity_db    | g0,g1 | 0x286FC         | 增益 dB | [通] |
 * | 0xE3 | shtrspeed_angle   | g0,g1 | 0x286FC         | 快门角度 | [通] |
 * | 0xE5 | 4k_photo          | g0,g1 | 0x286FC         | 4K 照片(13 值) | [通] |
 * | 0xE6 | 4k_photo_aspect   | g0,g1 | 0x286FC         | 4K 照片画幅 | [通] |
 * | 0xE7 | 4k_photo_loop_rec | g0,g1 | 0x286FC         | 4K 循环记录 | [通] |
 * | 0xE8 | photo_rec_mode    | g0,g1 | 0x286FC         | 拍摄模式转盘(18 值) | [通] |
 * | 0xE9 | lv_mode           | g0,g1 | 0x286FC         | 直播模式(photo/video) | [通] |
 * | 0xEA | expo_sim          | g0,g1 | 0x286FC         | 曝光模拟(5 值) | [通] |
 * | 0xEB | digital_tri       | g0,g1 | 0x286FC         | 数字三脚架(28/35/50/75) | [通] |
 * | 0xEC | photo_format      | g0,g1 | 0x286FC         | 文件格式(jpg/jpg_dng/dng) | [通] |
 * | 0xED | drivemode_flat    | g0,g1 | 0x286FC         | 驱动模式扁平(10 值) | [通] |
 * | 0xEE | bracket_frames    | g0,g1 | 0x286FC         | 包包围张数(3/5) | [通] |
 * | 0xEF | bracket_aperture  | g0,g1 | 0x286FC         | 光角包围步进 | [通] |
 * | 0xF0 | bracket_auto      | g0,g1 | 0x286FC         | 自动包围 on/off | [通] |
 * | 0xF1 | bracket_hdr       | g0,g1 | 0x286FC         | HDR 包围 on/off | [通] |
 * | 0xF2 | afsize            | g0,g1 | 0x286FC         | AF 区域(1point/field/zone) | [通] |
 * | 0xF3 | current_sd        | g0,g1 | 0x286FC         | 当前卡(sd/mem/sd1/sd2) | [通] NetType=0xC2 槽位修正 |
 * | 0xF4 | 4kcrop            | g0,g1 | 0x286FC         | 4K 裁切(off/20/40) | [通] |
 * | 0xF6 | raw_img_send      | g0,g1 | 0x286FC         | RAW 直传(disable/enable) | [通] |
 * | 0xF8 | group_del         | g0,g1 | 0x286FC         | 组删除 | [通] |
 * | 0xFD | hrs               | g0,g1 | 0x286FC         | HRS 高分辨率拍摄 | [通] |
 * | 0xFE | hrs_pictsize      | g0,g1 | 0x286FC         | HRS 像素(xl/ll) | [通] |
 * | 0xFF | hrs_quality       | g0,g1 | 0x286FC         | HRS 画质(fine/raw_fine/raw/auto) | [通] |
 * | 0x100| hrs_simul_rec     | g0,g1 | 0x286FC         | HRS 同步记录 on/off | [通] |
 * | 0x101| hrs_wait_time     | g0,g1 | 0x286FC         | HRS 等待(1/8..30min/off) | [通] |
 * | 0x102| hrs_synthesis     | g0,g1 | 0x286FC         | HRS 合成执行 | [通] |
 * | 0x103| raw_bit           | g0,g1 | 0x286FC         | RAW 位深(12/14) | [通] |
 * | 0x104| peaking_level     | g0,g1 | 0x286FC         | 峰值级别(-2..2) | [通] |
 * | 0x105| hlg               | g0,g1 | 0x286FC         | HLG(off/8k/full/4k) | [通] |
 * | 0x106| overlay           | g0,g1 | 0x286FC         | 叠加显示(off/high/low) | [通] |
 * | 0x109| hrs_is_mode       | g0,g1 | 0x286FC         | HRS 防抖(mode1/mode2) | [通] |
 * | 0x10A| qmenu_disp_style  | g0,g1 | 0x286FC         | 快捷菜单样式 | [通] |
 * | 0x10B| touch_af          | g0,g1 | 0x286FC         | 触控 AF on/off | [通] |
 * | 0x111| interval          | g0,g1 | 0x286FC         | 间隔总开关 | [通] |
 * | 0x113| liveview_zoom     | g0,g1 | 0x286FC         | LV 变焦(dot_by_dot/1/3/6) | [通] |
 * | 0x115| ntsc_pal          | g0,g1 | 0x286FC         | 制式(ntsc/pal) | [通] |
 * | 0x116| livecomp          | g0,g1 | 0x286FC         | 实时合成 | [通] |
 * | 0x117| lc_shut_delay     | g0,g1 | 0x286FC         | 合成快门延迟(off/1/2/4/8) | [通] |
 * | 0x118| hrs_handheld      | g0,g1 | 0x286FC         | HRS 手持(off/on) | [通] |
 * | 0x119| slow_quick        | g0,g1 | 0x286FC         | 慢快动作速率(1..180) | [通] |
 *
 * ---- g1 专属处理器簇（非通用通道）----
 * | 0x43 | pa               | g0,g1 | g0:0x2B8E0 / g1:0x2B38C | Picmate 凭据(value="ID/PASS")；g0 读取 | [审] 定长 strncpy+解密 |
 * | 0x57 | systemmenu       | g1    | 0x2BC50 sub1 | 系统菜单复位(value=reset) | [审] 数值无字符串 |
 * | 0x58 | contentnum       | g1    | 0x2BC50 sub1 | 内容数复位 | [审] |
 * | 0x59 | connectpriority  | g1    | 0x2BC50 sub2 | 连接优先级(1_2_3..3_2_1) | [审] 三转换器 0x7FFF 哨兵 |
 * | 0x5A | clock            | g0,g1,g19 | g1:0x2C36C / g0:0x1C37C / g19:0x1DD0C | 时钟设置/读取/通知 | [审] ★+0x7F 强制 NUL |
 * | 0x5B | delapinfo        | g1    | 0x2BC50 sub6 | 删除 AP 信息(home/broadcast/…) | [审] |
 * | 0x89 | wb_semipro       | g0,g1 | 0x2B698 | 白平衡半专业(K 偏移经 value2) | [未] 数值字段 |
 * | 0x94 | focal            | g1    | 0x286FC/0x29184 | 焦距(拍摄中走串型) | [未] |
 * | 0x95 | shtrspeed        | g1    | 0x286FC/0x293D0 | 快门速度(同上) | [未] |
 * | 0xAC | liveviewinfo     | g1    | 0x2B518 | LV 帧率(1fps..30fps) | [审] 纯 switch 映射 |
 * | 0xB7 | stop_motion      | g1,g15 | g1:0x28F34 / g15:0x15588 | 定格动画 on/off | [未]/[透] |
 * | 0xB9 | mot_conv         | g1    | 0x28C2C | 动作转换(串型) | [未] |
 * | 0xC9 | colormode        | g1    | 0x298E0 | 照片风格自定义参数(7 段逗号) | [未] NETUTIL_DivideValue 固定 7 段 |
 * | 0xCE | afmode           | g0,g1 | 0x2961C | AF 模式(24 值+value2 子域校验) | [未] |
 * | 0xCF | drivemode        | g0,g1 | 0x2961C/0x286FC | 驱动模式(13 值) | [未] |
 * | 0xD2 | creativectrl     | g1    | 0x2AE10 | 创意控制拨盘 | [未] |
 * | 0xE4 | filter_setting   | g1    | 0x2AE10 | 滤镜设置(24 值) | [未] |
 * | 0x112| videoquality_filter | g1 | 0x2B1A8 | 视频画质筛选(framerate/pictsize/…) | [未] value2 必填 |
 * | 0x107| photostyle      | g0,g1 | 0x29EDC | 照片风格(36 值) | [未] |
 * | 0x114| photostyle2     | g0,g1 | 0x2A554 | 照片风格 2(36 值) | [未] |
 * | 0xDA | videorectime     | g1    | 0x287F0 | 视频时长限制 | [未] |
 * | 0xDD | touch_type       | g1    | 0x287F0 | 触控类型 | [未] |
 * | 0xDE | grp_typ          | g1    | 0x287F0 | 组类型 | [未] |
 * | 0xDF | device_name      | g1    | 0x28AE4 | 设备名(串型) | [未] |
 * | 0xF5 | bracket_focus_shoot_num | g1 | 0x287F0 | 焦点包围张数 | [未] |
 * | 0x10D| interval_start_time    | g1 | 0x287F0 | 间隔起始时刻 | [未] |
 * | 0x10E| interval_shoot_num    | g1 | 0x287F0 | 间隔张数 | [未] |
 * | 0x10F| interval_shoot_interval | g1 | 0x287F0 | 间隔秒数 | [未] |
 *
 * ---- g5 getinfo（只读信息面，12 个有专属 handler）----
 * | 0x0E | capability   | g5 | 0x19F24 | 机器能力集 XML | [未] 只读 |
 * | 0x0F | curmenu      | g5 | 0x1B4D0 | 当前菜单 XML(应答 0x1B308) | [未] 主控 BE-shm 拷回 |
 * | 0x10 | allmenu      | g5 | 0x19660 | 全菜单 XML(同上) | [未] 大 XML 走 shm 应答 |
 * | 0x44 | curmode      | g5 | 0x1AA10 | 当前模式 | [未] 只读 |
 * | 0x45 | ddd          | g5 | 0x1ABA0 | DDD 信息 | [未] 只读 |
 * | 0x46 | connectioninfo | g5 | 0x1A814 | 连接信息 | [未] 只读 |
 * | 0x47 | deviceinfo   | g5 | 0x1AD4C | 设备信息 | [未] 只读 |
 * | 0x48 | highlightscene | g5 | 0x1AEDC | 高亮场景 | [未] 只读 |
 * | 0x4E | multiphoto   | g5 | 0x1B700 | 多重照片 | [未] 只读 |
 * | 0x73 | initialsetinfo | g5 | 0x1B06C | 初始设置信息 | [未] 只读 |
 * | 0xF9 | lens         | g5 | 0x1B248 | 镜头信息(NetType 无同名→g1 拒) | [未] 只读 |
 * | 0xFA | camsetting   | g5 | 0x199EC | 相机设置汇总(同上) | [未] 只读 |
 *
 * ---- 内容数据上传簇（gA=0x0A startsenddata / gE=0x0E senddata）----
 * | 0x49 | highlight     | gA[透] | 0x24B10 | 高亮内容任务 | [透] gA 不校验 type |
 * | 0x4B | splitdelete   | gA[透] | 0x24B10 | 分段删除任务 | [透] |
 * | 0x4C | highlightdata | gA[透] | 0x24B10 | 高亮数据上传 | [透] |
 * | 0x4D | connectiondata| gA[透] | 0x24B10 | 连接数据上传 | [透] |
 * | 0x4E#2| multiphotodata | gA[透] | 0x24B10 | 多重照片数据 | [透] 同码多名(multiphoto) |
 * | 0x4F | contentdata   | gA[透] | 0x24B10 | 内容数据上传 | [透] |
 * | 0x50 | pushnotifydata| gA[透] | 0x24B10 | 推送通知数据 | [透] |
 * | 0x51 | geodata       | gA    | 0x24B10 | GEO 数据(额外要 value2≤32B) | [透] |
 * | 0xA7 | rounddata     | gA[透] | 0x24B10 | 巡回数据 | [透] |
 *   （gA 输入: type+value=尺寸(strtol>0)；gE=senddata 用 value2 驱动分片，
 *    全链 multipart/shm 边界 = notes 待办项"POST multipart 解析器"未闭环）
 *
 * ---- gF playcmd（回放控制）----
 * | 0x5C | setplayscene    | gF | 0x1F550 | 指定场景起播(value=端口 value2=场景) | [未] 端口 1..65535 |
 * | 0x5D | start           | gF/g11/g16 | 0x1F628/0x2C6D4/0x2E4A0 | 起播/语音开始/联动开始 | [未] |
 * | 0x5E | resumestart     | gF | 0x1F718 | 恢复起播(value=msec value2) | [未] strtoul+errno |
 * | 0x5F | stop            | gF/g11/g16 | 0x1F85C/0x2C77C/0x2E61C | 停止族 | [未] |
 * | 0x60 | pause           | gF | 0x1F8F8 | 暂停 | [未] |
 * | 0x61 | restart         | gF | 0x1F994 | 重启播放(value=msec value2) | [未] |
 * | 0x62 | iskip           | gF | 0x1FAE0 | 跳帧(value=msec value2) | [未] |
 * | 0x63 | setplaysection  | gF | 0x1FBD8 | 播放区间(StartPTS/EndPTS) | [未] 双 strtoul |
 *
 * ---- g10 editcmd（内容整理）----
 * | 0x4A | format          | g10 | 0x17148 | 卡格式化(value 数值) | [未] 危险操作 |
 * | 0x64 | protecton       | g10 | 0x17274 | 加保护(value=内容号串) | [未] |
 * | 0x65 | protectoff      | g10 | 0x17274 | 解保护 | [未] |
 * | 0x66 | ratingon        | g10 | 0x173B8 | 评分 on | [未] |
 * | 0x67 | ratingoff       | g10 | 0x173B8 | 评分 off | [未] |
 * | 0x68 | rating          | g10 | 0x173B8 | 评分值(value2 数字<6) | [未] |
 * | 0x69 | splitdeletecheck| g10 | 0x17660 | 分段删除检查(value+PTS) | [未] |
 * | 0x6A | frontside_delete| g10 | 0x17514 | 前段删除(value+PTS) | [未] |
 * | 0x6B | backside_delete | g10 | 0x17514 | 后段删除 | [未] |
 * | 0x74 | deleteall       | g10 | 0x17758 | 全删(value/value2 数值) | [未] 危险操作 |
 * | 0x75 | deletecancel    | g10 | 0x178E8 | 取消删除 | [未] |
 *
 * ---- g13 pantiltcmd（云台控制）----
 * | 0x7B | autostart   | g13 | 0x1E2C0 | 自动巡航开始 | [未] |
 * | 0x7C | autopause   | g13 | 0x1E330 | 自动巡航暂停 | [未] |
 * | 0x7D | pantiltstart| g13 | 0x1E3A0 | 云台步进(value 数值) | [未] |
 * | 0x7E | pantiltstop | g13 | 0x1E424 | 云台停止(value 数值) | [未] |
 * | 0x7F | checkstart  | g13 | 0x1E4A8 | 校验开始 | [未] |
 * | 0x80 | checkstop   | g13 | 0x1E518 | 校验停止 | [未] |
 * | 0x9D | setposition | g13 | 0x1E67C | 预置位设置(value) | [未] |
 * | 0x9E | delposition | g13 | 0x1E67C | 预置位删除 | [未] |
 * | 0x9F | getposinfo  | g13 | 0x1E588 | 读预置位 | [未] |
 * | 0xA0 | getroundinfo| g13 | 0x1E588 | 读巡航信息 | [未] |
 * | 0xA1 | presetstart | g13 | 0x1E67C | 预置位调用 | [未] |
 * | 0xA2 | presetstop  | g13 | 0x1E588 | 预置停止 | [未] |
 * | 0xA3 | roundstart  | g13 | 0x1E588 | 巡航开始 | [未] |
 * | 0xA4 | roundstop   | g13 | 0x1E588 | 巡航停止 | [未] |
 * | 0xA5 | roundpause  | g13 | 0x1E588 | 巡航暂停 | [未] |
 * | 0xA6 | delrounddata| g13 | 0x1E588 | 巡航数据删除 | [未] |
 *
 * ---- g15 camctrl（触屏/对焦遥控；未列 type 走通用 0x1485C）----
 * | 0xAD | touchaf          | g15 | 0x14D64 | 触控 AF(value 坐标串) | [未] |
 * | 0xAE | af_ae_lock       | g15 | 0x1485C | AF/AE 锁(通用) | [透] |
 * | 0xAF | focus            | g15 | 0x14BBC | 对焦动作(value 数值) | [未] |
 * | 0xB0 | mf_asst          | g15 | 0x150AC | MF 辅助(value 串) | [未] 与 0xD6 同名 |
 * | 0xB1 | touchaf_chg_area | g15 | 0x1485C | 触控 AF 区域(通用) | [透] |
 * | 0xB2 | touchaf_chg_pos  | g15 | 0x14F08 | 触控 AF 位置(value 串) | [未] |
 * | 0xB3 | program_shift    | g15 | 0x1485C | 程序偏移(通用) | [透] |
 * | 0xB8 | touch            | g15 | 0x15CA0 | 触控(value 串+value2) | [未] |
 * | 0xBA | touchae_ctrl     | g15 | 0x1485C | 触控 AE | [透] |
 * | 0xBB | touchcapt_ctrl   | g15 | 0x1485C | 触控拍摄 | [透] |
 * | 0xBC | asst_disp        | g15 | 0x15F10 | 辅助显示(value 数值) | [未] |
 * | 0xBD | change_disp_mag  | g15 | 0x153F4 | 显示倍率(value 串) | [未] |
 * | 0xBE | pinch            | g15 | 0x161F0 | 双指缩放(value+value2 数值) | [未] |
 * | 0xBF | touch_trace      | g15 | 0x15A74 | 触控追踪(value 数值) | [未] |
 * | 0xC0 | add_location_data | g15 | 0x1485C | 位置数据附加 | [透] |
 * | 0xC1 | mult_del         | g15 | 0x1485C | 多选删除 | [透] |
 * | 0xC2 | shtrspeed_syncro | g15 | 0x15898 | 快门同步(value 数值) | [未] |
 * | 0xC3 | double_tap       | g15 | 0x15250 | 双击(value 串) | [未] |
 * | 0xC4 | frame_ctrl       | g15 | 0x1485C | 帧控制 | [透] |
 * | 0x11A| fw_update_mode   | g15 | 0x165C0 | 固件更新模式(value 串) | [未] 危险操作 |
 * | 0x11B| lens_fw_update_mode | g15 | 0x165C0 | 镜头固件更新模式 | [未] 危险操作 |
 * | 0x11C| fw / lens_fw     | g15 | 0x1485C | 固件更新值(通用) | [透] 同码两名 |
 *
 * ---- 其余 mode 的窄簇 ----
 * | 0xF7 | keep_alive | g4  | 0x1C6C8 | getstate 轮询保活 | [未] |
 * | 0xA9 | maininfo   | g16 | 0x2EF34 | 双机主信息(value=msec) | [未] |
 * | 0xAA | req_acc     | g17 | 0x2013C | 配对请求(value=ID value2=PASS) | [未] ★
 *             ——唯一对未配对设备开放的入口(mode=accctrl)          |
 * | 0xAB | req_acc_can | g17 | 0x2028C | 取消配对(value) | [未] |
 * | 0x5A | clock(通知) | g19 | 0x1DD0C | 时间通知(value 串) | [未] |
 * | 0x108| transfer   | g19 | 0x1DE60 | 传输通知(value 数值+value2 串) | [未] |
 * | 0xFB | delete     | g1A | 0x16D30 | 删除任务(value 1..99) | [未] |
 * | 0xFC | cancel     | g1A | 0x16E94 | 取消删除任务 | [未] |
 *
 * ---- 无 type 参数的 mode（value 直接驱动，列此存档）----
 * | mode=2 startstream | 0x2CB9C | value=端口(1..65535)；状态 3/4/5 特殊分支 |
 * | mode=3 stopstream  | 0x2D0E0 | 无参数 |
 * | mode=6 camcmd      | 0x134C0 | value=动词(tele-normal…capture/poweroff, 194 项值表) |
 * | mode=7 get_content_info | 0x194C0 | value=内容标识(≤32B) |
 * | mode=9 getprogress | 0x1B8E4 | type 原样透传（进度种类） |
 * | mode=0xB/0xC/0xD   | 0x24E84/0x24F6C/0x25AF0 | senddata 链控制（无 type 校验） |
 * | mode=0xE senddata  | 0x25D68 | value2=分片参数（POST 主体，1200 行，multipart 边界未闭环） |
 * | mode=0x12 exclusion| 0x2CDA4+0x43A54+0x302F0 | 踢掉旧会话并回 ok（新手机接管） |
 * | mode=0x14 anmastcmd| 0x130D4 | type 原样透传（动画/马达测试） |
 * | mode=0x18 set_thumb_prefetch_info | 0x283CC | value+value2(≤128B 各) |
 * | mode=0x1B getlvsrcport | 0x2CE24 | 无参数 |
 * | mode=0x1C facteth   | 0x17BA0 | type 未用（产测以太网） |
 * ============================================================================
 * 清点结论:
 *  1. 236 项中 ~110 项走 g1 通用 NetValue 通道(0x286FC)——该通道 value 仅做
 *     strcmp 序号匹配，无内存写操作，结构性安全。
 *  2. 专属处理器全部遵循"数值转换器(0x7FFFFFFF 哨兵)→定长 evtpack"模式，
 *     notes 抽查 3 个全部 PASS；未抽查项无反例特征。
 *  3. psm_cgi_get_query_string 的 return-2 不补 NUL 边角是唯一系统性风险点，
 *     已知防线 = SetupSetsettingClock 的 +0x7F 强制 NUL（设计者自觉修补）。
 * ============================================================================
 */
