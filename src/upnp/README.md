# src/upnp —— dlna(DLNA/UPnP 守护) 与 link(Wi-Fi 链路管理) 重建

## 上游 lineage 结论（最前）

**两个二进制均无开源上游，为松下 100% 自研代码。**

| 项 | dlna | link |
|---|---|---|
| 路径 | `/usr/pvc/bin/dlna` (1.07MB) | `/usr/pvc/bin/link` (125KB) |
| ELF | ARM32 LSB 动态 stripped prelinked，入口 0x127f8→main 0x11f98 | ARM32 LSB 动态 stripped，入口 0x11e0c→main 0x11dc0 |
| 判定依据 | `USER-AGENT: Panasonic-UPnPSDK/1.00 DLNADOC/1.50`；函数内 `__FILE__` 断言串直接给出自研源文件名：`nce_upnp_{d,c}_{ssdp,soap,http,gena,data,if}.c`、`nce_upnp_{mem,mem_header,timer,util,recv,func,if}.c`、`kdm_prc*.c`(5 个)、`upp_av_xml_*.c`(4 个) | 日志内嵌完整 C++ 签名：`static/virtual LINK_ERR LinkApiCore::…`、`LinkWlanLibWpasl::…`、`LinkDevWlan/Syeth`、`WPASL:` 前缀自研 wpa_supplicant 适配层 |
| 排除项 | 非 Platinum UPnP、非 libupnp(pupnp)、非 miniupnpd、非 CyberGarage；无任何 GPL/版权头 | 非 NetworkManager/wpa_cli 封装库；自带精简 `wpa_ctrl_open`(VA 0x23e40) |
| 版本 | UPnPSDK 1.00 / DLNADOC 1.50 / M-DMS-1.50 / UPS-1.00(`upsVersion.pxni.panasonic.com`) | wpa_supplicant v2.5-devel 由宿主 rootfs 提供，非 link 本体 |
| 依赖 | libpthread librt **libcrypto.so.1.0.0** libnetutil.so(松下) libpvc.so(松下) libc | libstdc++ libpthread libm libgcc libnetutil.so libpvc.so libc |

**因此不存在"上游真源码"捷径；全部语义只能来自反编译重建。**（两文件的 129/117 个导入符号清单见 inventory_*.md。）

## 一句话职责

- **dlna**：由 psm fork+execl 拉起的 UPnP/DLNA 守护——把相机暴露为 DLNA DMS(M-DMS-1.50)+可选 MediaRenderer/DPSPrinter/WANConnectionDevice，含松下自研 NCE UPnP 栈（设备侧+控制点侧）与 KDM 业务层，SOAP 动作经 SysV 消息队列(key 0x27750101)转发给内容子系统。
- **link**：C++ Wi-Fi/以太网链路管理守护——监听 `/tmp/unix_sockstream_{nwa,nws_link,pwlcallback,link_lldpd}` 四个 UNIX 流套接字，按 NET_EVT_MSG(0x1e8B) 事件驱动 STA/AP/WPS/无线电法测试/以太网/LLDP，底层 execl wpa_supplicant/hostapd 并用 wpa_cli/wpa_ctrl 操控。

## 核心发现

1. **dlna 进程模型**：psm 以 `execl(dlna, mode串, 6个配置串, option串, …, param串, NULL)` 拉起（argv[0] 即模式号）；main 把 29 槽回调表+friendlyName+日志级打成 0xCCB 配置交 `NceStart`；工作线程建 127.0.0.1:55300/55301 UDP 命令套接字与 SysV 队列，等"放行"信号量后进入 30 项环形队列事件循环，0x15 事件关机。**Ghidra 没有给 main 建函数**（标成 DAT_00011f98），本仓从反汇编手工重建（dlna.c §1）。
2. **dlna 协议栈分层**（源文件级）：`nce_upnp_d_*` 设备侧 SSDP/SOAP/HTTP/GENA ↔ `nce_upnp_c_*` 控制点侧（两套 0x149024B 句柄表）；KDM 层 SOAP 动作按 `action_id & 0xf0000000` 分服务（0x1=ContentDirectory / 0x3=ConnectionManager / 0x5=AVTransport / 0xe=WANIPConnection / 0xf=CIPA DPS），ContentDirectory 动作号是**位标志**（Browse=0x10000008…）。
3. **dlna 松下定制点**：描述 XML 带 `xmlns:pana` 扩展（X_FirmVersion/X_ProtocolVersion/X_CamCategory/X_AdditionalFunction/**X_PTPPortNo=15740**）；CD 扩展动作 X_GetStartingIndex/X_XGetStartingIndex/X_GetDLNAUploadProfiles/X_p87GetWebAlbumInfo；**Browse 的 RequestedCount 硬上限 0x32**；自定义控制面 `/cgi-bin/upnp/control/bbrcontrol1`；对端 IP 源校验（SOAP 只服务注册 IP）。
4. **link 消息协议**：0x1e8B NET_EVT_MSG（[0]=事件 [4]=类型 [8]=发送方 [c]=结果 [0x10..]=载荷）；事件名表（0x25b28，48 项）已全文恢复为 `NET_EVT_*`；回执结果码表 11 项 `{0,2,1,3,4,5,0x10,1,1,1,0x39}`；cancel 类事件成功时会**合成一条被取消操作的终止回执**（结果码 6→0x10）。
5. **link 硬件链**：`LinkDeviceCreate` type0=内置 WLAN、type3=SyEth（依赖 NETUTIL_GetWifiDongle 判别 rt3070/**rtl8821au** USB 加密狗）；库实现只有 WPASL（`LinkWlanLibCreate` type1，旧 PWL 断言弃用）；动态生成 `/tmp/wpa_supplicant.conf`、`/tmp/hostapd.conf` 后 execl `/usr/pvc/bin/{wpa_supplicant,hostapd}`；以太网走 `syeth.ko` 伪以太网+LLDP 供电协商(0x8005)；**无线电法测试硬编码 `test_ap_movie`/192.168.0.2/iperf**（产线测试残留，可直接改）。
6. **交叉验证**：psm 侧 `execl("/usr/pvc/bin/dlna",…)`（output/decompiled/psm/00039f20）与 dlna main 的 argv 解析逐参数吻合；notes/ 的"psm_dlna unix socket 全家桶"与 PsmSocketsConnect(0x12e34) 吻合。

## 文件/函数清单表

| 文件 | 内容 |
|---|---|
| `dlna.c` | dlna 主入口/协议骨架/定制点全文重建（main 手工反汇编重建 + NCE 启停链 + KDM SOAP/CD/CM 分发 + 设备描述/设备侧 SOAP 骨架） |
| `link.c` | link 主入口/MainMessageLoop 全文重建 + 消息基础设施 + startWifiDevice/startSta/wpaslCallback/工厂/wpa_ctrl_open |
| `inventory_dlna.md` | dlna 全函数清点（1670 FUN_ 逐条：VA|大小|层|语义名|证据），另 PLT 129 个 |
| `inventory_link.md` | link 全函数清点（293 FUN_ 逐条），另 PLT 117 个 + thunk 10 个 |
| `_gen_inventory.py` | 清点表生成器（可复跑，证据列自动提取） |

### dlna.c 内重建函数（✅ 全文）

| VA | 函数 | 一句话 |
|---|---|---|
| 0x11f98 | `main` | 解析 psm argv(mode/6串/option/param)→回调表→NceStart；失败经 psm 套接字上报 0xa000（Ghidra 未建函数，手工重建） |
| 0x12dd0 | `PsmNotifySend` | 经 /tmp/unix_sockstream_psm_dlna 上报 0x1e8B 消息 |
| 0x12e34 | `PsmSocketsConnect` | 连 3 个 psm_dlna 流套接字（无限重试） |
| 0x13c90 | `EventSocketpairInit` | socketpair 事件对 |
| 0x168dc | `NceLogLevelSet` | 日志级别（仅允许 0/1） |
| 0x169a8/0x16b74 | `NceCmdSocketsInit/Close` | 127.0.0.1:55300/55301 UDP 内部命令套接字 |
| 0x2938c | `NceHandleTablesAlloc` | 设备/CP 两张 0x149024B 句柄表 |
| 0x29608 | `NceStart` | 校验回调表→信号量→拉工作线程(栈0x25800)→存配置 |
| 0x29114 | `NceMainThread` | 命令套接字+KdmAppInit→等放行→事件循环至 0x15 |
| 0x2ab04 | `NceStop` | SSDP byebye→KDM 停→清回调表→投 0x15 |
| 0x2815c | `NceEventDispatch` | 内部事件 0x0..0x1b → 29 槽应用回调（骨架+case 表） |
| 0x3a82c | `NceQueueGet` | 30×0xa0B 环形队列取消息 |
| 0x3cfe0 | `KdmSoapActionExecute` | 服务级动作分发(高 4 位)+SysV 队列转发+等完成 |
| 0x3ec2c | `KdmContentDirectoryActionDispatch` | CD 18 个标准动作+2 松下扩展（动作号=位标志） |
| 0x40a14 | `KdmConnectionManagerActionDispatch` | GetCurrentConnectionIDs/Info/GetProtocolInfo |
| 0x3f0a4 | `KdmCd_Browse` | Browse 参数抽取与组装（RequestedCount<0x33 硬限制） |
| 0x40c94 | `KdmCm_GetProtocolInfo` | 结果块清空，协议表由内容子系统填充 |
| 0x6d440 | `KdmActionResultClear` | 0x102e0B 动作结果块清零 |
| 0xd46c0 | `NceDeviceDescriptionSend` | 设备描述 XML（pana 扩展 18 参模板+服务表循环） |
| 0xf6f90 | `NceDSoapRequestHandler` | 设备侧 SOAP：HTTP 解析→URL/服务匹配→源 IP 校验→devinfo+0x15c 回调 |
| 0x94a90 | `NceGetLocalIp` | NETUTIL_GetEtherDevName 接口的 IP/掩码 ioctl |

### link.c 内重建函数（✅ 全文）

| VA | 函数 | 一句话 |
|---|---|---|
| 0x11dc0 | `main` | LinkProcessStart→LinkGlobalsInit→MainMessageLoop |
| 0x11f44 | `LinkGlobalsInit` | 0x3a4B 全局区清零+超时参数 |
| 0x16674 | `MainMessageLoop` | 全事件分发（含 cancel 合成回执与 wpaslCallback 转换路由） |
| 0x16f84 | `LinkSocketInit` | 连 nwa/nws_link/pwlcallback/link_lldpd 四端点+事件过滤注册 |
| 0x16db0 | `LinkReceiveMsg` | select+accept/recv 0x1e8B |
| 0x16590 | `LinkIsSupportedEvent` | 事件白名单（位运算控制流保真） |
| 0x16464 | `LinkReply` | type=1 回执，结果码查表，0x301b/0x301c/0x8005 免回执 |
| 0x17128 | `LinkMsgSend` | 0x1e8B 直发 |
| 0x1769c | `LinkBuildReplyMsg` | 合成回执消息 |
| 0x14694 | `LinkMsgLog` | Recv/Send 日志+载荷展开（节选） |
| 0x144d4 | `LinkEventName` | 48 项官方 NET_EVT_* 名称表 |
| 0x1201c | `LinkApiCore_startWifiDevice` | 设备工厂→库工厂→vtable 配置序列→startDeviceCore |
| 0x11f8c | `LinkApiCore_stopWifiDevice` | endDeviceCore+dtor+清单例 |
| 0x1238c | `LinkApiCore_startSta` | vtable 模式=STA→startSta→缓存 SSID/鉴权/密钥 |
| 0x13f80 | `LinkApiCore_wpaslCallback` | WPASL 回调 9 种 kind 分发 |
| 0x161e0 | `LinkDeviceCreate` | type0=WLAN / type3=SyEth(rt3070,rtl8821au) |
| 0x18330 | `LinkWlanLibCreate` | type1=WPASL（vtable 0x27d90），PWL 弃用 |
| 0x19edc | `LinkWlanLibWpasl_startRadioLawConnectAp` | 无线电法测试硬编码（test_ap_movie/192.168.0.2） |
| 0x23e40 | `wpa_ctrl_open` | UNIX 数据报 wpa_ctrl（/tmp/wpa_ctrl_pid-n，@abstract: 支持） |

其余函数：`inventory_dlna.md`（1670）/`inventory_link.md`（293），含逐条证据。

## 数据结构

- **`app_start_config_t`（dlna，0xCCB）**：`evt_ids[13]={10..22}`｜`cb[29]` 应用回调表（物理地址 0x14c918+slot*4）｜`friendly_name[32]`=argv[3]｜`log_level=(option&4)?1:0`。
- **`dlna_args_t`（.data 0x120396c）**：mode=argv[0]、option=argv[4]（bit1 变体选择，bit2 调试日志）、param=argv[8]。
- **`net_evt_msg_t`（link，0x1e8B，nwa/nws 全家统一）**：event｜type(0 请求/1 应答/2 通知)｜sender｜result｜payload[0x1d8]。
- **`net_data_sta_info_t`（link）**：+0x54 ssid[33]、+0x78 auth(dword)、+0x7c(word)、+0x80/0x81 标志、+0x84 key[65]。
- **`net_data_wifi_config_t`（link）**：+0x00 形态字、+0x06/+0x07 国家码两字符、+0x08 起应用配置。
- **dlna 设备信息块**（NceDeviceDescriptionSend 消费）：+0x3ff deviceType、+0x23a friendlyName、+0x11c0 modelDescription、+0x1200/0x1220/0x1228/0x1298 pana 扩展四串、+0x12a0 服务数、+0x12a2+i*0x394 服务项（0x668 类型/0x6fc 控制 URL，项长 0x1e4）。
- **dlna 事件队列**：30×0xa0B 环形，基址 0x17a3d4+qid*0xa0，头尾 +0/+4，互斥锁 +8。
- **link 回执结果码表**（0x27664）：`{0,2,1,3,4,5,0x10,1,1,1,0x39}`（status<0xb 时查表）。

## 【自定义固件开发要点】

1. **改 DLNA 设备身份**：入口在 `NceDeviceDescriptionSend`(0xd46c0)——friendlyName 来自 psm 传入的 argv[3]（在 psm 侧消息 +0x0f 处）；UDN/modelURL 等在设备信息块；`pana:X_PTPPortNo` 固定 15740（与 ptpip 守护耦合，改动需同步）。想加自定义 pana 扩展标签，仿照 `X_CamCategory` 在 `DAT_001cf944==0` 分支追加 sprintf 即可。
2. **放大浏览分页**：`KdmCd_Browse` 中 `RequestedCount >= 0x33 → KDM_E_RANGE`（VA 0x3f0a4+0x…），改常量 0x33 即可放宽 DLNA 浏览每页上限；ContentDirectory 扩展动作只需在 `KdmContentDirectoryActionDispatch`(0x3ec2c) 的 switch 增加新位标志分支。
3. **dlna 与外部全部经 4 个钩子点**：3×`/tmp/unix_sockstream_psm_dlna`（PsmNotifySend 上报 psm，错误码 0xa000 会触发 psm 重启逻辑——自定义逻辑别误发）；UDP 127.0.0.1:55300/55301（内部命令注入）；SysV 队列 key 0x27750101（KDM 内容子系统）；SOAP 回调表 29 槽（0x14c918 起裸指针，可运行时替换实现动作劫持）。
4. **Wi-Fi 行为定制**（link）：SSID/密钥/国家码全在 `NET_DATA_*` 载荷里由 nwa 下发；link 本体不写死任何 SSID，**唯一硬编码是无电线法产线测试**（`startRadioLawConnectAp` 的 test_ap_movie/192.168.0.2，以及 `startRadioLawIperf/ContinuousWave/WlPacketEngine` 系列）——自定义固件应改掉或禁用 0x3015 事件以免产线后门；hostapd/wpa_supplicant 配置由 `LinkWlanLibWpasl` 各 virtual 动态生成（5GHz/2.4GHz 默认段、`wmm_enable=TRUE`、country_code、"OEPN"[原文拼写]安全模式）。
5. **事件协议扩展**：给 link 加新事件=改三处——`LinkIsSupportedEvent`(0x16590) 白名单、`MainMessageLoop`(0x16674) switch、事件名表(0x25b28+新条目)；发送方只需向 `/tmp/unix_sockstream_nws_link` 或 `nwa` 写 0x1e8B 消息。注意 `0x8005` 是唯一允许 type=2 的通知事件、`0x301b/0x301c` 永不回执。
6. **重建可信度边界**：dlna.c 中带 `NOTE(推测)` 的名字（NceAdvertiseInit、KdmWaitCompletion、queue_msg_t 完整布局等）是单点证据推断，二次开发前请回原函数体核对；两文件其余 1900+ 函数未重放，定位用 inventory_*.md 的证据列（`文件:` 列=原始源文件名，是最可靠的寻址索引）。
