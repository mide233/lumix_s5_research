# link 全函数清点表（自动生成：`_gen_inventory.py`）

> 证据列说明：`文件:`=函数内 __FILE__ 日志串直接给出原始源文件；`串:`=内联字符串；`DAT:`=DAT_ 引用解析出的 .rodata 字符串；`调:`=特征 libc/NETUTIL 调用。
> 语义名均为本轮精读验证；未命名项保留 FUN_ 编号。✅ = 已在 link.c 中全文重建。
> 「层」列：凡无 `文件:` 证据者按地址带粗分，标 (推测) 者不可作定位依据，请回证据列核对。

## 导入符号（PLT，117 个）

```
open, daemon, fileno, unsetenv, mmap, NETUTIL_SetWiFiPower, abort, connect
random, srand, localtime, memcmp, pthread_attr_setdetachstate, __libc_start_main, clock_gettime, epoll_create
operator.delete, vsprintf, strncpy, fclose, fgets, recv, system, strchr
putchar, pclose, listen, fopen, mktime, memset, pthread_cond_timedwait, __cxa_end_cleanup
perror, wait, usleep, free, read, gettimeofday, fseek, accept
NETUTIL_GetCharConfig, pthread_mutex_unlock, socket, execl, fflush, ioctl, epoll_wait, pthread_mutex_lock
strlen, unlink, pthread_create, execv, memcpy, pthread_cond_signal, ftell, strtol
strcpy, waitpid, pvc_convaddr_be2nw, pthread_cond_destroy, NETUTIL_GetEtherDeviceType, pthread_mutex_destroy, printf, pthread_mutex_init
bind, operator.new, strstr, select, close, fwrite, pthread_attr_setstacksize, time
fprintf, malloc, PVC_NetEvt_sendFilter, pthread_attr_init, strnlen, strtok, getcwd, NETUTIL_SetEtherDevType
sleep, send, popen, NETUTIL_GetString_mfgdevstart, puts, getpid, fcntl, fork
rand, munmap, NETUTIL_GetString_wifidevstart, snprintf, fread, pthread_cond_init, strncmp, gmtime
kill, __gxx_personality_v0, epoll_ctl, pipe, __strdup, setenv, strcmp, exit
NETUTIL_GetWifiDongle, __errno_location, pthread_cancel, sprintf, pthread_join, _FINI_0, _INIT_0, __aeabi_unwind_cpp_pr0
__gmon_start__, calloc, fsync, dup2, __aeabi_unwind_cpp_pr1
```

## C++ thunk（10 个，vtable 转发桩）

```
thunk_FUN_000229d8@0x1fcdc, thunk_FUN_00021c00@0x1fce0, thunk_FUN_00021d78@0x1fce4, thunk_FUN_00022020@0x1fce8, thunk_FUN_00023724@0x1feb0, thunk_FUN_000237f8@0x1feb4, thunk_FUN_0002398c@0x20028, thunk_FUN_00023e40@0x201e8, thunk_FUN_00023ffc@0x201ec, thunk_FUN_0002402c@0x201f0
```

## 函数清单（FUN_ 293 个）

> 索引中 0x2e4xxx 起的同名条目为 ELF 尾部镜像伪条目，已剔除。

| VA | 大小 | 层 | 语义名 | 证据/一句话 |
|---|---|---|---|---|
| **入口** | | | | |
| 0x011dc0 | 136 | 入口 | ✅ main | 串:LinkProcessStart.；串:LinkProcessEnd. |
| **入口/全局** | | | | |
| 0x011e48 | 36 | 入口/全局 | — | — |
| 0x011e6c | 216 | 入口/全局 | — | — |
| 0x011f44 | 72 | 入口/全局 | ✅ LinkGlobalsInit | — |
| 0x011f8c | 144 | 入口/全局 | ✅ LinkApiCore_stopWifiDevice | 串:stopWifiDevice；串:LINK:%s : %s |
| 0x01201c | 568 | 入口/全局 | ✅ LinkApiCore_startWifiDevice | 串:startWifiDevice；串:startWifiDevice |
| **LinkApiCore-事件处理** | | | | |
| 0x012254 | 312 | LinkApiCore-事件处理 | ✅ LinkApiCore_setConfig | 串:setConfig；串:setConfig |
| 0x01238c | 316 | LinkApiCore-事件处理 | ✅ LinkApiCore_startSta | 串:startSta；串:startSta |
| 0x0124c8 | 172 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaCancel | 串:startStaCancel；串:startStaCancel |
| 0x012574 | 224 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanAp | 串:scanAp；串:scanAp |
| 0x012654 | 124 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanApCancel | 串:scanApCancel；串:LINK:%s : %s |
| 0x0126d0 | 124 | LinkApiCore-事件处理 | ✅ LinkApiCore_stopSta | 串:stopSta；串:LINK:%s : %s |
| 0x01274c | 268 | LinkApiCore-事件处理 | ✅ LinkApiCore_getStatus | 串:getStatus；串:getStatus |
| 0x012858 | 304 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsAll | 串:startStaWpsAll；串:startStaWpsAll |
| 0x012988 | 172 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsAllCancel | 串:startStaWpsAllCancel；串:startStaWpsAllCancel |
| 0x012a34 | 184 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanWpsAp | 串:scanWpsAp；串:scanWpsAp |
| 0x012aec | 124 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanWpsApCancel | 串:scanWpsApCancel；串:LINK:%s : %s |
| 0x012b68 | 132 | LinkApiCore-事件处理 | ✅ LinkApiCore_getStaWpsPin | 串:getStaWpsPin；串:LINK:%s : %s |
| 0x012bec | 292 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsPin | 串:startStaWpsPin；串:startStaWpsPin |
| 0x012d10 | 172 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsPinCancel | 串:startStaWpsPinCancel；串:startStaWpsPinCancel |
| 0x012dbc | 212 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsPbc | 串:startStaWpsPbc；串:startStaWpsPbc |
| 0x012e90 | 172 | LinkApiCore-事件处理 | ✅ LinkApiCore_startStaWpsPbcCancel | 串:startStaWpsPbcCancel；串:startStaWpsPbcCancel |
| 0x012f3c | 484 | LinkApiCore-事件处理 | ✅ LinkApiCore_startRadioLawMode | 串:startRadioLawMode；串:startRadioLawMode |
| 0x013120 | 196 | LinkApiCore-事件处理 | ✅ LinkApiCore_getUmodRssi | 串:getUmodRssi；串:getUmodRssi |
| 0x0131e4 | 340 | LinkApiCore-事件处理 | ✅ LinkApiCore_startAp | 串:startAp；串:startAp |
| 0x013338 | 260 | LinkApiCore-事件处理 | ✅ LinkApiCore_stopAp | 串:stopAp；串:stopAp |
| 0x01343c | 116 | LinkApiCore-事件处理 | ✅ LinkApiCore_startApWps | 串:startApWps；串:LINK:%s : %s |
| 0x0134b0 | 108 | LinkApiCore-事件处理 | ✅ LinkApiCore_startApWpsCancel | 串:startApWpsCancel；串:LINK:%s : %s |
| 0x01351c | 120 | LinkApiCore-事件处理 | ✅ LinkApiCore_setMacFilter | 串:setMacFilter；串:LINK:%s : %s |
| 0x013594 | 220 | LinkApiCore-事件处理 | ✅ LinkApiCore_apCheck | 串:apCheck；串:apCheck |
| 0x013670 | 124 | LinkApiCore-事件处理 | ✅ LinkApiCore_apCheckCancel | 串:apCheckCancel；串:LINK:%s : %s |
| 0x0136ec | 328 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanApCallbackWpasl | 串:LINKFNC:%s():%d；串:scanApCallbackWpasl |
| 0x013834 | 368 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanApExCallbackWpasl | 串:LINKFNC:%s():%d；串:scanApExCallbackWpasl |
| 0x0139a4 | 380 | LinkApiCore-事件处理 | ✅ LinkApiCore_scanApExSuperCallbackWpasl | 串:LINKFNC:%s():%d；串:scanApExSuperCallbackWpasl |
| 0x013b20 | 428 | LinkApiCore-事件处理 | ✅ LinkApiCore_createSoftApCallbackWpasl | 串:LINKFNC:%s():%d；串:createSoftApCallbackWpasl |
| 0x013ccc | 268 | LinkApiCore-事件处理 | ✅ LinkApiCore_connectCallbackWpasl | 串:LINKFNC:%s():%d；串:connectCallbackWpasl |
| 0x013dd8 | 92 | LinkApiCore-事件处理 | ✅ LinkApiCore_disconnectCallbackWpasl | 串:LINKFNC:%s():%d |
| 0x013e34 | 112 | LinkApiCore-事件处理 | ✅ LinkApiCore_connectP2pWpsCallbackWpasl | 串:LINKFNC:%s():%d |
| 0x013ea4 | 124 | LinkApiCore-事件处理 | ✅ LinkApiCore_notifyStaWatchInfoWpasl | 串:LINKFNC:%s():%d |
| 0x013f20 | 96 | LinkApiCore-事件处理 | ✅ LinkApiCore_notifyStaDisconnectWpasl | 串:LINKFNC:%s():%d |
| 0x013f80 | 252 | LinkApiCore-事件处理 | ✅ LinkApiCore_wpaslCallback | 串:wpaslCallback；串:LINK:%s : %s |
| 0x01407c | 112 | LinkApiCore-事件处理 | ✅ LinkApiCore_startEthDevice | 串:LINKFNC:%s():%d |
| 0x0140ec | 72 | LinkApiCore-事件处理 | ✅ LinkApiCore_stopEthDevice | 串:LINKFNC:%s():%d；串:static LINK_ERR LinkApiCore::stopEthDevice() |
| 0x014134 | 88 | LinkApiCore-事件处理 | ✅ LinkApiCore_notifyLinkStatus | 串:LINKFNC:%s():%d；串:static LINK_ERR LinkApiCore::notifyLinkStatu |
| 0x01418c | 276 | LinkApiCore-事件处理 | ✅ LinkApiCore_lldpStart | 串:lldpStart；串:lldpStart；调:execl,fork |
| 0x0142a0 | 128 | LinkApiCore-事件处理 | ✅ LinkApiCore_notifyLldpPowerState | 串:notifyLldpPowerState；串:LINKFNC:%s():%d |
| 0x014320 | 108 | LinkApiCore-事件处理 | ✅ LinkApiCore_getDriverError | — |
| 0x01438c | 104 | LinkApiCore-事件处理 | ✅ LinkApiCore_setEthLed | 串:LINKFNC:%s():%d；串:static LINK_ERR LinkApiCore::setEthLed(NET_D |
| 0x0143f4 | 224 | LinkApiCore-事件处理 | ✅ LinkErrStr | 串:UnknownValue |
| **消息日志/名称表** | | | | |
| 0x0144d4 | 104 | 消息日志/名称表 | ✅ LinkEventName | 串:UnknownValue |
| 0x01453c | 116 | 消息日志/名称表 | ✅ LinkMsgTypeName | 串:NET_EVT_TYPE_REPLY；串:UnknownValue |
| 0x0145b0 | 100 | 消息日志/名称表 | ✅ LinkMsgResultName | 串:UnknownValue |
| 0x014614 | 128 | 消息日志/名称表 | — | 串:UnknownValue |
| 0x014694 | 2084 | 消息日志/名称表 | ✅ LinkMsgLog | 串:LINK:=== NET_EVT_MSG Recv(Time:%u) ===；串:LINK:=== NET_EVT_MSG Send(Time:%u) === |
| **C++-STL/工具** | | | | |
| 0x014eb8 | 80 | C++-STL/工具 | — | 调:system |
| 0x014f08 | 128 | C++-STL/工具 | — | 调:system |
| 0x014f88 | 156 | C++-STL/工具 | — | 串:wl0.1 |
| 0x015024 | 156 | C++-STL/工具 | — | — |
| 0x0150c0 | 52 | C++-STL/工具 | — | 调:system |
| 0x0150f4 | 72 | C++-STL/工具 | — | 调:system |
| 0x01513c | 196 | C++-STL/工具 | — | 串:wlan0；串:wlan_gen3 |
| 0x015200 | 52 | C++-STL/工具 | — | 串:/etc/init.d/wifidonglestart %s；串:rtnet3070sta；调:system |
| 0x015234 | 52 | C++-STL/工具 | — | 串:/etc/init.d/wifidonglestop %s；串:rtnet3070sta；调:system |
| 0x015268 | 188 | C++-STL/工具 | — | 串:rtnet3070sta；串:/lib/modules/2.6.32-ts-armv5l/extra/rtnet307 |
| 0x015324 | 52 | C++-STL/工具 | — | 串:/etc/init.d/wifidonglestart %s；串:8821au；调:system |
| 0x015358 | 260 | C++-STL/工具 | — | 串:/etc/init.d/wifidonglestop %s；串:8821au；调:system |
| 0x01545c | 128 | C++-STL/工具 | — | 串:rtl871xdrv；串:wlan1 |
| 0x0154dc | 812 | C++-STL/工具 | — | 串:/proc/net/rtl8821au/wlan1/best_channel；串:countAps；调:fopen |
| 0x015808 | 168 | C++-STL/工具 | — | 调:ioctl |
| 0x0158b0 | 136 | C++-STL/工具 | — | — |
| 0x015938 | 344 | C++-STL/工具 | — | 串:echo %d > /tmp/drv_none；串:echo %d > /tmp/drv_minor；调:system,ioctl |
| 0x015a90 | 48 | C++-STL/工具 | — | — |
| 0x015ac0 | 104 | C++-STL/工具 | — | 串:/etc/init.d/network stop；调:system |
| 0x015b28 | 116 | C++-STL/工具 | — | — |
| 0x015b9c | 136 | C++-STL/工具 | — | 串:syeth；串:/lib/modules/3.18.18/extra/syeth.ko |
| 0x015c24 | 348 | C++-STL/工具 | — | 串:setIfHwAddr；调:ioctl |
| 0x015d80 | 72 | C++-STL/工具 | — | — |
| 0x015dc8 | 316 | C++-STL/工具 | — | 串:[LINK]loadModule；串:/etc/init.d/network start；调:system |
| 0x015f04 | 72 | C++-STL/工具 | — | — |
| 0x015f4c | 80 | C++-STL/工具 | — | — |
| 0x015f9c | 60 | C++-STL/工具 | — | — |
| 0x015fd8 | 72 | C++-STL/工具 | — | — |
| 0x016020 | 152 | C++-STL/工具 | — | 串:/sys/class/net/%s/carrier |
| 0x0160b8 | 220 | C++-STL/工具 | — | — |
| 0x016194 | 76 | C++-STL/工具 | — | — |
| 0x0161e0 | 268 | C++-STL/工具 | ✅ LinkDeviceCreate | 串:LINK:%s: Type=%d, Mode=%d；串:creDevice；调:NETUTIL_GetWifiDongle |
| **设备工厂** | | | | |
| 0x0162ec | 76 | 设备工厂 | — | 调:socket |
| 0x016338 | 80 | 设备工厂 | — | 调:ioctl |
| 0x016388 | 84 | 设备工厂 | — | 调:ioctl |
| 0x0163dc | 44 | 设备工厂 | — | 串:insmod %s；调:system |
| 0x016408 | 92 | 设备工厂 | — | 串:rmmod %s；调:system |
| 0x016464 | 120 | 设备工厂 | ✅ LinkReply | — |
| 0x0164dc | 72 | 设备工厂 | — | — |
| 0x016524 | 108 | 设备工厂 | — | — |
| 0x016590 | 228 | 设备工厂 | ✅ LinkIsSupportedEvent | — |
| **消息循环基础设施** | | | | |
| 0x016674 | 1828 | 消息循环基础设施 | ✅ MainMessageLoop | 串:MainMessageLoop；串:LINK:NET_EVT_WIFI_SET_CONFIG throw... replay |
| 0x016d98 | 24 | 消息循环基础设施 | — | — |
| 0x016db0 | 468 | 消息循环基础设施 | ✅ LinkReceiveMsg | 调:select,accept,recv |
| 0x016f84 | 420 | 消息循环基础设施 | ✅ LinkSocketInit | 串:/tmp/unix_sockstream_nwa；串:/tmp/unix_sockstream_nws_link；调:PVC_NetEvt_sendFilter |
| 0x017128 | 68 | 消息循环基础设施 | ✅ LinkMsgSend | 调:send |
| 0x01716c | 60 | 消息循环基础设施 | — | — |
| 0x0171a8 | 36 | 消息循环基础设施 | — | — |
| 0x0171cc | 36 | 消息循环基础设施 | — | — |
| 0x0171f0 | 80 | 消息循环基础设施 | — | — |
| 0x017240 | 128 | 消息循环基础设施 | — | 串:getAlignment |
| 0x0172c0 | 248 | 消息循环基础设施 | — | 串:memDevMap；串:/dev/mem |
| 0x0173b8 | 192 | 消息循环基础设施 | — | 串:memDevUnMap；串:memDevUnMap |
| 0x017478 | 216 | 消息循环基础设施 | — | 串:memCopyPysAddr；串:LINKFNC:%s():%d |
| 0x017550 | 220 | 消息循环基础设施 | — | 串:memGetPysAddr；串:LINKFNC:%s():%d |
| 0x01762c | 56 | 消息循环基础设施 | — | 串:memMalloc |
| 0x017664 | 56 | 消息循环基础设施 | — | 串:memFree |
| 0x01769c | 96 | 消息循环基础设施 | ✅ LinkBuildReplyMsg | — |
| 0x0176fc | 344 | 消息循环基础设施 | — | 串:createThread；串:LINK:pthread_attr_init errno=%d；调:pthread_create |
| **WlanLib工厂/工具** | | | | |
| 0x017854 | 836 | WlanLib工厂/工具 | — | 串:cancelWatchStaThread；串:LINK:pthread_cancel return [%d] |
| 0x017b98 | 16 | WlanLib工厂/工具 | — | — |
| 0x017ba8 | 16 | WlanLib工厂/工具 | — | — |
| 0x017bb8 | 48 | WlanLib工厂/工具 | — | 串:LINK:updateConnectState m_LinkConnectState[% |
| 0x017be8 | 124 | WlanLib工厂/工具 | — | 串:updateScanState；串:LINK:m_LinkScanState[%d], ScanState[%d] |
| 0x017c64 | 200 | WlanLib工厂/工具 | — | 串:checkConnectState；串:LINK:m_LinkConnectState[%d], LINK_API_TYPE C |
| 0x017d2c | 428 | WlanLib工厂/工具 | — | 串:checkScanState；串:LINK:m_LinkScanState[%d], ScanState[%d] |
| 0x017ed8 | 20 | WlanLib工厂/工具 | — | — |
| 0x017eec | 136 | WlanLib工厂/工具 | — | — |
| 0x017f74 | 340 | WlanLib工厂/工具 | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLib::setCountry(NET |
| 0x0180c8 | 116 | WlanLib工厂/工具 | — | 串:endP2pDevice |
| 0x01813c | 108 | WlanLib工厂/工具 | — | 串:getEtherName；串:%s Name:%s |
| 0x0181a8 | 112 | WlanLib工厂/工具 | — | 串:getP2PEtherName；串:%s Name:%s |
| 0x018218 | 124 | WlanLib工厂/工具 | — | 串:startDevice；串:startDevice |
| 0x018294 | 156 | WlanLib工厂/工具 | — | 串:endDevice |
| 0x018330 | 236 | WlanLib工厂/工具 | ✅ LinkWlanLibCreate | 串:LINK:%s: type=%s；串:create |
| **LinkWlanLibWpasl(推测)** | | | | |
| 0x01841c | 3036 | LinkWlanLibWpasl(推测) | — | — |
| 0x018ff8 | 132 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d |
| 0x01907c | 340 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startStaC |
| 0x0191d0 | 60 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::scanApCan |
| 0x01920c | 920 | LinkWlanLibWpasl(推测) | — | 串:LINK:%s : start；串:virtual LINK_ERR LinkWlanLibWpasl::apCheck() |
| 0x0195a4 | 48 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startStaW |
| 0x0195d4 | 428 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startStaW |
| 0x019780 | 84 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::stopSta() |
| 0x0197d4 | 116 | LinkWlanLibWpasl(推测) | — | — |
| 0x019848 | 316 | LinkWlanLibWpasl(推测) | — | — |
| 0x019984 | 744 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:startP2pDeviceCore |
| 0x019c6c | 84 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d |
| 0x019cc0 | 168 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d |
| 0x019d68 | 72 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startApWp |
| 0x019db0 | 72 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::stopAp() |
| 0x019df8 | 72 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::endP2pDev |
| 0x019e40 | 100 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d |
| 0x019ea4 | 56 | LinkWlanLibWpasl(推测) | — | 串:LINK:convPwl2NetErr( LINK_ERR[%d] -> NET_ER[ |
| 0x019edc | 108 | LinkWlanLibWpasl(推测) | ✅ LinkWlanLibWpasl_startRadioLawConnectAp | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startRadi；调:system |
| 0x019f48 | 116 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::stopRadio；调:system |
| 0x019fbc | 444 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startRadi；调:system |
| 0x01a178 | 516 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startRadi；调:system |
| 0x01a37c | 128 | LinkWlanLibWpasl(推测) | — | 串:preRadioLaw；串:preRadioLaw |
| 0x01a3fc | 136 | LinkWlanLibWpasl(推测) | — | 串:disableRadioLaw；串:disableRadioLaw |
| 0x01a484 | 80 | LinkWlanLibWpasl(推测) | — | 串:getCountry |
| 0x01a4d4 | 268 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:setModelName |
| 0x01a5e0 | 760 | LinkWlanLibWpasl(推测) | — | 串:checkExistenceAp |
| 0x01a8d8 | 444 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:setMacFilter |
| 0x01aa94 | 132 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:LINK_ERR LinkWlanLibWpasl::stopIperf()；调:system |
| 0x01ab18 | 200 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startRadi；调:execl,fork |
| 0x01abe0 | 296 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:virtual LINK_ERR LinkWlanLibWpasl::startRadi；调:execl,fork |
| 0x01ad08 | 104 | LinkWlanLibWpasl(推测) | — | 串:pwllib_radiolvl_pwl2net |
| 0x01ad70 | 24 | LinkWlanLibWpasl(推测) | — | 串:PwlLib_Malloc |
| 0x01ad88 | 356 | LinkWlanLibWpasl(推测) | — | 串:PwlLib_SendToLinkMain；串:/tmp/unix_sockstream_pwlcallback；调:socket,connect,send |
| 0x01aeec | 92 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_ConnectCallbackFunction(int, Pwl |
| 0x01af48 | 84 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_DisconnectCallbackFunction(int) |
| 0x01af9c | 192 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_ReConnectCallbackFunction(int, P |
| 0x01b05c | 664 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_ScanApCallbackFunction(int, PwlA |
| 0x01b2f4 | 188 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_ScanApExCallbackFunction(int, Pw |
| 0x01b3b0 | 192 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_ScanApExSuperCallbackFunction(in |
| 0x01b470 | 196 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d |
| 0x01b534 | 100 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_P2pConnectLinkCallbackFunction(i |
| 0x01b598 | 152 | LinkWlanLibWpasl(推测) | — | 串:LINKFNC:%s():%d；串:void PwlLib_P2pCreateSoftApCallbackFunction( |
| 0x01b630 | 140 | LinkWlanLibWpasl(推测) | — | 串:socket failed；调:socket,connect |
| 0x01b6bc | 196 | LinkWlanLibWpasl(推测) | — | 串:socket failed；串:listen；调:socket,bind,listen,unlink |
| 0x01b780 | 508 | LinkWlanLibWpasl(推测) | — | — |
| 0x01b97c | 504 | LinkWlanLibWpasl(推测) | — | 串:WpaslLib_SendToLinkMain；串:/tmp/unix_sockstream_pwlcallback；调:socket,connect,send |
| 0x01bb74 | 112 | LinkWlanLibWpasl(推测) | — | — |
| 0x01bbe4 | 1692 | LinkWlanLibWpasl(推测) | — | 串:WpaslLib_Freq2Band；串:LINK:### %s(%d), cnt=%d |
| 0x01c280 | 476 | LinkWlanLibWpasl(推测) | — | 串:WpaslLib_Freq2Band |
| 0x01c45c | 356 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ------< %s START >-------；串:wpaslap_createSoftApThread |
| 0x01c5c0 | 496 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ------< %s START >-------；串:wpaslap_acptLinkThread |
| 0x01c7b0 | 92 | LinkWlanLibWpasl(推测) | — | 串:wpaslap_createSoftAPThread_Notify |
| 0x01c80c | 288 | LinkWlanLibWpasl(推测) | — | 串:wpaslap_acptLinkThread_Notify |
| 0x01c92c | 304 | LinkWlanLibWpasl(推测) | — | 串:/tmp/hostapd.accept；串:wpaslap_add_accept_mac_list；调:fopen |
| 0x01ca5c | 168 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_Initialize |
| 0x01cb04 | 712 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_StartDevice；调:NETUTIL_SetWiFiPower |
| 0x01cdcc | 492 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_EndDevice；调:system,NETUTIL_SetWiFiPower |
| 0x01cfb8 | 248 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_CreateSoftAP |
| 0x01d0b0 | 104 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_DeleteSoftAP |
| 0x01d118 | 100 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_RegisterUpdateStaNotificaton |
| 0x01d17c | 188 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_GetPeerInfo |
| 0x01d238 | 288 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_AcceptLink |
| 0x01d358 | 152 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_CancelAcceptLink |
| 0x01d3f0 | 188 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_Disconnect |
| 0x01d4ac | 108 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_SetAcceptMac |
| 0x01d518 | 112 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:WPASL_AP_SetAccessCtrl |
| 0x01d588 | 408 | LinkWlanLibWpasl(推测) | — | 串:wpaslap_hapd_event_callback；串:WPASL:%08u wpaslap_hapd_event_callback: evt= |
| 0x01d720 | 412 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ------< %s START >-------；串:wpaslap_hapd_status_thread；调:execl,fork |
| 0x01d8bc | 348 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_open |
| 0x01da18 | 160 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_close |
| 0x01dab8 | 160 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_register_notif_callback |
| 0x01db58 | 2476 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_start |
| 0x01e504 | 304 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_stop |
| 0x01e634 | 12 | LinkWlanLibWpasl(推测) | — | — |
| 0x01e640 | 320 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_get_peer_list |
| 0x01e780 | 180 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_wps_pin |
| 0x01e834 | 160 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_wps_pbc |
| 0x01e8d4 | 168 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_is_link_complete |
| 0x01e97c | 160 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_wps_cancel |
| 0x01ea1c | 172 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_disconnect |
| 0x01eac8 | 532 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_access_ctrl；调:fopen |
| 0x01ecdc | 164 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_accept_list |
| 0x01ed80 | 148 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_capability |
| 0x01ee14 | 248 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_linkconfig |
| 0x01ef0c | 168 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_wps_devinfo |
| 0x01efb4 | 148 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u [IN]  %s --->；串:wpaslap_hapd_set_country_code |
| 0x01f048 | 180 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u wpaslap_hapdcli_reciever: %s |
| 0x01f0fc | 296 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p,；串:wpaslap_hapdcli_request |
| 0x01f224 | 44 | LinkWlanLibWpasl(推测) | — | — |
| 0x01f250 | 48 | LinkWlanLibWpasl(推测) | — | — |
| 0x01f280 | 284 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p,；串:wpaslap_hapdcli_get_sta |
| 0x01f39c | 132 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p)；串:wpaslap_hapdcli_wps_pbc |
| 0x01f420 | 200 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p,；串:wpaslap_hapdcli_wps_pin |
| 0x01f4e8 | 140 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p)；串:wpaslap_hapdcli_wps_cancel |
| 0x01f574 | 360 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p,；串:wpaslap_hapdcli_wps_get_status |
| 0x01f6dc | 200 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p,；串:wpaslap_hapdcli_disconnect |
| 0x01f7a4 | 252 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u %s(%d):Invalid Argument(##arg=%p)；串:wpaslap_hapdcli_set_macfilter |
| 0x01f8a0 | 360 | LinkWlanLibWpasl(推测) | — | 串:/tmp/wpa_supplicant.conf；串:WPASL:%08u ### %s(%d),；调:system,fopen |
| 0x01fa08 | 360 | LinkWlanLibWpasl(推测) | — | 串:WPASL_Init；串:WPASL:%08u ### %s(%d),；调:system |
| 0x01fb70 | 352 | LinkWlanLibWpasl(推测) | — | 串:WPASL_Term；串:WPASL:%08u ### %s(%d), er=%d；调:system |
| 0x01fcd0 | 28 | LinkWlanLibWpasl(推测) | — | — |
| 0x01fcec | 460 | LinkWlanLibWpasl(推测) | — | 串:WPASL_GetStatus；串:STATUS |
| 0x01feb8 | 372 | LinkWlanLibWpasl(推测) | — | 串:WPASL_GetWpsPinCode；串:WPASL_GetWpsPinCode |
| 0x02002c | 456 | LinkWlanLibWpasl(推测) | — | 串:wpasl_ctrl_create_reciever_thread；串:wpasl_ctrl_create_reciever_thread；调:epoll_create |
| 0x0201f4 | 128 | LinkWlanLibWpasl(推测) | — | — |
| 0x020274 | 236 | LinkWlanLibWpasl(推测) | — | 串:wpasl_ctrl_delete_reciever；串:wpasl_ctrl_delete_reciever |
| 0x020360 | 64 | LinkWlanLibWpasl(推测) | — | — |
| 0x0203a0 | 48 | LinkWlanLibWpasl(推测) | — | — |
| 0x0203d0 | 48 | LinkWlanLibWpasl(推测) | — | — |
| 0x020400 | 236 | LinkWlanLibWpasl(推测) | — | 串:wpasl_SearchEvt；串:WPASL:%08u ### %s(%d), rcv=%s |
| 0x0204ec | 244 | LinkWlanLibWpasl(推测) | — | 串:RSSI=；串:Wpasl_SignalPoll |
| 0x0205e0 | 316 | LinkWlanLibWpasl(推测) | — | 串:Wpasl_MacAddraton |
| 0x02071c | 1156 | LinkWlanLibWpasl(推测) | — | 串:Wpasl_GetScanResults；串:00:00:00:00:00:00 |
| 0x020ba0 | 328 | LinkWlanLibWpasl(推测) | — | 串:wpa_state=；串:COMPLETED |
| 0x020ce8 | 196 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d), buf=%s；串:Wpasl_EvtConnectGetBssid |
| 0x020dac | 72 | LinkWlanLibWpasl(推测) | — | — |
| 0x020df4 | 216 | LinkWlanLibWpasl(推测) | — | 串:[CURRENT] |
| 0x020ecc | 112 | LinkWlanLibWpasl(推测) | — | 串:WPA-PSK；串:WPA2-PSK |
| 0x020f3c | 148 | LinkWlanLibWpasl(推测) | — | 串:CCMP TKIP |
| 0x020fd0 | 308 | LinkWlanLibWpasl(推测) | — | 串:Wpasl_CommonRequest；串:WPASL:%08u ### %s(%d), cmd=%s, ret=%d |
| 0x021104 | 252 | LinkWlanLibWpasl(推测) | — | 串:REMOVE_NETWORK all；串:wpasl_ClearAp |
| 0x021200 | 2560 | LinkWlanLibWpasl(推测) | — | 串:wpasl_ConnectApThread；串:wpasl_ConnectApThread |
| 0x021c00 | 168 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_ConnectAp |
| 0x021ca8 | 112 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_NotifyConnected |
| 0x021d18 | 96 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_NotifyWrongKey |
| 0x021d78 | 176 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_CancelConnectAp |
| 0x021e28 | 504 | LinkWlanLibWpasl(推测) | — | 串:wpasl_DisconnectApThread；串:REMOVE_NETWORK all |
| 0x022020 | 548 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_DisconnectAp |
| 0x022244 | 108 | LinkWlanLibWpasl(推测) | — | 串:%s/%s；串:/var/run/wpa_supplicant |
| 0x0222b0 | 36 | LinkWlanLibWpasl(推测) | — | — |
| 0x0222d4 | 1508 | LinkWlanLibWpasl(推测) | — | 串:wpasl_ScanThread；串:BSS_FLUSH 0 |
| 0x0228b8 | 288 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_Scan |
| 0x0229d8 | 236 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_CancelScan |
| 0x022ac4 | 808 | LinkWlanLibWpasl(推测) | — | 串:SET uuid %02x%02x%02x%02x-%02x%02x-%02x%02x-；串:WPASL:%08u ### %s(%d), er=%d |
| 0x022dec | 1348 | LinkWlanLibWpasl(推测) | — | 串:STATUS；串:WPASL:%08u ### %s(%d), ret=%d |
| 0x023330 | 1012 | LinkWlanLibWpasl(推测) | — | 串:wpasl_WpsThread；串:WPS_PBC |
| 0x023724 | 212 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_StartWpsPbc |
| 0x0237f8 | 404 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_StartWpsPin |
| 0x02398c | 300 | LinkWlanLibWpasl(推测) | — | 串:WPASL:%08u ### %s(%d),；串:Wpasl_CancelWps |
| 0x023ab8 | 372 | LinkWlanLibWpasl(推测) | — | 串:WpaslUtil_CreateThread；串:pthread_create；调:pthread_create |
| 0x023c2c | 288 | LinkWlanLibWpasl(推测) | — | 串:WpaslUtil_CreateThreadNonDetached；串:pthread_create；调:pthread_create |
| 0x023d4c | 48 | LinkWlanLibWpasl(推测) | — | — |
| 0x023d7c | 52 | LinkWlanLibWpasl(推测) | — | 调:fopen |
| 0x023db0 | 144 | LinkWlanLibWpasl(推测) | — | 调:fopen |
| 0x023e40 | 444 | LinkWlanLibWpasl(推测) | ✅ wpa_ctrl_open | 串:/tmp/wpa_ctrl_%d-%d；串:fcntl(ctrl->s, O_NONBLOCK)；调:socket,bind,connect,unlink |
| 0x023ffc | 48 | LinkWlanLibWpasl(推测) | — | 调:unlink |
| **wpa_supplicant控制接口** | | | | |
| 0x02402c | 652 | wpa_supplicant控制接口 | — | 调:select,send,recv |
| 0x0242b8 | 8 | wpa_supplicant控制接口 | — | 串:ATTACH |
| 0x0242c0 | 8 | wpa_supplicant控制接口 | — | 串:DETACH |
| 0x0242c8 | 40 | wpa_supplicant控制接口 | — | 调:recv |
| 0x0242f0 | 212 | wpa_supplicant控制接口 | — | 调:select |
| 0x0243c4 | 8 | wpa_supplicant控制接口 | — | — |
| 0x0243cc | 52 | wpa_supplicant控制接口 | — | — |
| 0x024400 | 40 | wpa_supplicant控制接口 | — | — |
| 0x024428 | 404 | wpa_supplicant控制接口 | — | — |
| 0x0245bc | 116 | wpa_supplicant控制接口 | — | — |
| 0x024630 | 496 | wpa_supplicant控制接口 | — | 串:daemon；调:daemon,fopen |
| 0x024820 | 252 | wpa_supplicant控制接口 | — | 调:fopen |
| 0x02491c | 44 | wpa_supplicant控制接口 | — | — |
| 0x024948 | 12 | wpa_supplicant控制接口 | — | — |
| 0x024954 | 168 | wpa_supplicant控制接口 | — | — |
| 0x0249fc | 304 | wpa_supplicant控制接口 | — | 串:execv；调:fork |
| 0x024b2c | 0 | wpa_supplicant控制接口 | — | — |
