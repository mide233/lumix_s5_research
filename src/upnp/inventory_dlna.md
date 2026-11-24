# dlna 全函数清点表（自动生成：`_gen_inventory.py`）

> 证据列说明：`文件:`=函数内 __FILE__ 日志串直接给出原始源文件；`串:`=内联字符串；`DAT:`=DAT_ 引用解析出的 .rodata 字符串；`调:`=特征 libc/NETUTIL 调用。
> 语义名均为本轮精读验证；未命名项保留 FUN_ 编号。✅ = 已在 dlna.c 中全文重建。
> 「层」列：凡无 `文件:` 证据者按地址带粗分，标 (推测) 者不可作定位依据，请回证据列核对。

## 导入符号（PLT，129 个）

```
open, inet_ntop, mmap, abort, connect, getsockname, srand, NETUTIL_GetConfigModelInfo
memcmp, pthread_attr_setdetachstate, pthread_exit, clock_gettime, __libc_start_main, inet_ntoa, signal, msgget
NETUTIL_GetEtherDevName, __isoc99_sscanf, inet_addr, vsprintf, socketpair, strncpy, recv, strtod
strchr, semop, strcasecmp, msgctl, listen, calloc, sem_init, sendto
stpcpy, htons, shmat, memset, perror, strtoll, ntohl, shmdt
usleep, msgsnd, strtoull, NETUTIL_GetConfigVersionStr, free, read, gettimeofday, accept
pthread_mutex_unlock, socket, inet_aton, ioctl, ntohs, pthread_mutex_lock, strlen, unlink
strtoul, pthread_create, memcpy, strtol, strcpy, sem_post, pvc_convaddr_be2nw, strncat
pthread_mutex_destroy, printf, raise, atoi, pthread_mutex_init, bind, strstr, select
close, pthread_attr_setstacksize, strncasecmp, semctl, time, __ctype_b_loc, malloc, sem_timedwait
pthread_attr_init, strnlen, strtok, strtok_r, sleep, send, strcat, memmove
puts, getpid, fcntl, bzero, htonl, pthread_attr_destroy, rand, strspn
pvc_escape_xml, snprintf, strcspn, strncmp, msgrcv, gmtime, getpeername, pthread_detach
realloc, recvfrom, getsockopt, syscall, setsockopt, strpbrk, sem_wait, strcmp
exit, pthread_setcanceltype, __errno_location, pthread_cancel, sprintf, pthread_join, semget, shmget
_FINI_0, _INIT_0, strcasestr, swprintf, wcstok, SHA1_Transform, SHA1_Init, SHA1_Update
SHA1_Final
```

## 函数清单（FUN_ 1670 个）

> **注意**：真正的 `main`（VA `0x11f98`，.text 起点）Ghidra 未建函数（标为 `DAT_00011f98`），故不在下表；已从反汇编手工重建，见 dlna.c。另：索引中 0x2e4xxx 起的 `__libc_start_main/sprintf/...` 条目为 ELF 尾部 .dynstr 镜像伪条目，已剔除。

| VA | 大小 | 层 | 语义名 | 证据/一句话 |
|---|---|---|---|---|
| **入口/胶水/psm** | | | | |
| 0x012834 | 36 | 入口/胶水/psm | — | — |
| 0x012858 | 220 | 入口/胶水/psm | — | — |
| 0x012934 | 16 | 入口/胶水/psm | — | — |
| 0x012944 | 32 | 入口/胶水/psm | — | — |
| 0x012964 | 452 | 入口/胶水/psm | — | — |
| 0x012b28 | 8 | 入口/胶水/psm | — | — |
| 0x012b30 | 64 | 入口/胶水/psm | — | — |
| 0x012b70 | 120 | 入口/胶水/psm | — | — |
| 0x012be8 | 36 | 入口/胶水/psm | — | — |
| 0x012c0c | 132 | 入口/胶水/psm | — | — |
| 0x012c90 | 112 | 入口/胶水/psm | — | — |
| 0x012d00 | 32 | 入口/胶水/psm | — | 调:send |
| 0x012d20 | 176 | 入口/胶水/psm | — | 调:send,recv |
| 0x012dd0 | 100 | 入口/胶水/psm | ✅ PsmNotifySend | 调:send |
| 0x012e34 | 176 | 入口/胶水/psm | ✅ PsmSocketsConnect | 串:ream_psm_dlna；串:connect；调:socket,connect |
| 0x012ee4 | 24 | 入口/胶水/psm | ✅ PsmSockGet | — |
| 0x012efc | 44 | 入口/胶水/psm | — | — |
| 0x012f28 | 592 | 入口/胶水/psm | — | — |
| 0x013178 | 2796 | 入口/胶水/psm | — | 串:/dev/mem；串:shmget；调:shmget,shmat |
| 0x013c64 | 44 | 入口/胶水/psm | — | 调:send |
| 0x013c90 | 80 | 入口/胶水/psm | ✅ EventSocketpairInit | — |
| 0x013ce0 | 76 | 入口/胶水/psm | — | 调:recv |
| 0x013d2c | 16 | 入口/胶水/psm | — | — |
| 0x013d3c | 164 | 入口/胶水/psm | — | — |
| 0x013de0 | 1344 | 入口/胶水/psm | — | 串:/dev/mem；串:LumixLink；调:recv |
| 0x014320 | 96 | 入口/胶水/psm | — | 调:recv |
| 0x014380 | 476 | 入口/胶水/psm | — | — |
| 0x01455c | 492 | 入口/胶水/psm | — | — |
| 0x014748 | 396 | 入口/胶水/psm | — | 串:CPRemoteView；串:PTPRemoteView |
| 0x0148d4 | 384 | 入口/胶水/psm | — | — |
| 0x014a54 | 180 | 入口/胶水/psm | — | — |
| 0x014b08 | 156 | 入口/胶水/psm | — | — |
| 0x014ba4 | 256 | 入口/胶水/psm | — | — |
| 0x014ca4 | 152 | 入口/胶水/psm | — | — |
| 0x014d3c | 92 | 入口/胶水/psm | — | — |
| 0x014d98 | 656 | 入口/胶水/psm | — | 串:/dev/mem |
| 0x015028 | 360 | 入口/胶水/psm | — | 调:recv |
| 0x015190 | 276 | 入口/胶水/psm | — | 调:recv |
| 0x0152a4 | 160 | 入口/胶水/psm | — | — |
| 0x015344 | 1768 | 入口/胶水/psm | — | — |
| 0x015a2c | 672 | 入口/胶水/psm | — | — |
| 0x015ccc | 200 | 入口/胶水/psm | — | — |
| 0x015d94 | 36 | 入口/胶水/psm | — | — |
| 0x015db8 | 320 | 入口/胶水/psm | — | — |
| 0x015ef8 | 32 | 入口/胶水/psm | ✅ PsmNotifyLockInit | — |
| 0x015f18 | 320 | 入口/胶水/psm | — | 调:pthread_create,send |
| 0x016058 | 104 | 入口/胶水/psm | — | — |
| 0x0160c0 | 384 | 入口/胶水/psm | — | 调:select,recv |
| 0x016240 | 112 | 入口/胶水/psm | — | — |
| 0x0162b0 | 772 | 入口/胶水/psm | — | 串:/dev/mem；调:recv |
| 0x0165b4 | 260 | 入口/胶水/psm | — | — |
| 0x0166b8 | 548 | 入口/胶水/psm | — | 调:recv |
| 0x0168dc | 44 | 入口/胶水/psm | ✅ NceLogLevelSet | — |
| 0x016908 | 36 | 入口/胶水/psm | — | — |
| 0x01692c | 124 | 入口/胶水/psm | — | — |
| 0x0169a8 | 460 | 入口/胶水/psm | ✅ NceCmdSocketsInit | 串:127.0.0.1；串:127.0.0.1；调:socket,bind,inet_addr |
| 0x016b74 | 52 | 入口/胶水/psm | ✅ NceCmdSocketsClose | — |
| 0x016ba8 | 236 | 入口/胶水/psm | — | 串:127.0.0.1；调:sendto,inet_addr |
| 0x016c94 | 180 | 入口/胶水/psm | — | 调:recv |
| 0x016d48 | 588 | 入口/胶水/psm | — | 调:select |
| 0x016f94 | 532 | 入口/胶水/psm | — | 调:select |
| **NCE-事件数据/队列(推测)** | | | | |
| 0x0171a8 | 548 | NCE-事件数据/队列(推测) | — | — |
| 0x0173cc | 108 | NCE-事件数据/队列(推测) | — | — |
| 0x017438 | 272 | NCE-事件数据/队列(推测) | — | — |
| 0x017548 | 156 | NCE-事件数据/队列(推测) | — | — |
| 0x0175e4 | 152 | NCE-事件数据/队列(推测) | — | — |
| 0x01767c | 428 | NCE-事件数据/队列(推测) | — | — |
| 0x017828 | 148 | NCE-事件数据/队列(推测) | — | — |
| 0x0178bc | 640 | NCE-事件数据/队列(推测) | — | 串:AVC_TS_HD_60_AC3_T；串:AVC_TS_HD_50_AC3_T |
| 0x017b3c | 2812 | NCE-事件数据/队列(推测) | — | 串:image-upload；串:av-upload |
| 0x018638 | 704 | NCE-事件数据/队列(推测) | — | 串:http://；串:http:// |
| 0x0188f8 | 3472 | NCE-事件数据/队列(推测) | — | 串:JPEG_SM；串:JPEG_MED |
| 0x019688 | 1796 | NCE-事件数据/队列(推测) | — | 串:JPEG_SM；串:JPEG_MED |
| 0x019d8c | 2508 | NCE-事件数据/队列(推测) | — | — |
| 0x01a758 | 716 | NCE-事件数据/队列(推测) | — | — |
| 0x01aa24 | 4452 | NCE-事件数据/队列(推测) | — | 串:DLNA.ORG_AnyContainer；串:%dx%d |
| 0x01bb88 | 3084 | NCE-事件数据/队列(推测) | — | 串:DLNA.ORG_PN=%s；串:JPEG_SM |
| 0x01c794 | 544 | NCE-事件数据/队列(推测) | — | — |
| 0x01c9b4 | 704 | NCE-事件数据/队列(推测) | — | — |
| 0x01cc74 | 636 | NCE-事件数据/队列(推测) | — | — |
| 0x01cef0 | 636 | NCE-事件数据/队列(推测) | — | — |
| 0x01d16c | 728 | NCE-事件数据/队列(推测) | — | — |
| 0x01d444 | 692 | NCE-事件数据/队列(推测) | — | — |
| 0x01d6f8 | 604 | NCE-事件数据/队列(推测) | — | — |
| 0x01d954 | 636 | NCE-事件数据/队列(推测) | — | — |
| 0x01dbd0 | 640 | NCE-事件数据/队列(推测) | — | — |
| 0x01de50 | 640 | NCE-事件数据/队列(推测) | — | — |
| 0x01e0d0 | 1688 | NCE-事件数据/队列(推测) | — | — |
| 0x01e768 | 244 | NCE-事件数据/队列(推测) | — | — |
| 0x01e85c | 1628 | NCE-事件数据/队列(推测) | — | 串:http://%s:%d%s；串:%s%s%s%s%s%s |
| 0x01eeb8 | 648 | NCE-事件数据/队列(推测) | — | — |
| 0x01f140 | 864 | NCE-事件数据/队列(推测) | — | — |
| 0x01f4a0 | 832 | NCE-事件数据/队列(推测) | — | — |
| 0x01f7e0 | 840 | NCE-事件数据/队列(推测) | — | — |
| 0x01fb28 | 716 | NCE-事件数据/队列(推测) | — | — |
| 0x01fdf4 | 612 | NCE-事件数据/队列(推测) | — | — |
| 0x020058 | 60 | NCE-事件数据/队列(推测) | — | — |
| 0x020094 | 180 | NCE-事件数据/队列(推测) | — | — |
| 0x020148 | 96 | NCE-事件数据/队列(推测) | — | — |
| 0x0201a8 | 916 | NCE-事件数据/队列(推测) | — | — |
| 0x02053c | 56 | NCE-事件数据/队列(推测) | — | — |
| 0x020574 | 100 | NCE-事件数据/队列(推测) | — | — |
| 0x0205d8 | 480 | NCE-事件数据/队列(推测) | — | — |
| 0x0207b8 | 460 | NCE-事件数据/队列(推测) | — | 串:DLNA.ORG_FLAGS=01100000000000000000000000000；串:DLNA.ORG_FLAGS=01500000000000000000000000000 |
| 0x020984 | 564 | NCE-事件数据/队列(推测) | — | — |
| 0x020bb8 | 156 | NCE-事件数据/队列(推测) | — | — |
| 0x020c54 | 10004 | NCE-事件数据/队列(推测) | — | — |
| 0x023368 | 476 | NCE-事件数据/队列(推测) | — | 串:StopMotion；串:Interval |
| 0x023544 | 456 | NCE-事件数据/队列(推测) | — | 串:4Kphoto；串:4Kburst |
| 0x02370c | 300 | NCE-事件数据/队列(推测) | — | — |
| 0x023838 | 8980 | NCE-事件数据/队列(推测) | — | 串:upnp:writeStatus；串:http://%s:%d%s |
| 0x025b4c | 864 | NCE-事件数据/队列(推测) | — | — |
| 0x025eac | 552 | NCE-事件数据/队列(推测) | — | 串:upnp:writeStatus |
| 0x0260d4 | 2456 | NCE-事件数据/队列(推测) | — | 串:StopMotion；串:Interval |
| 0x026a6c | 1044 | NCE-事件数据/队列(推测) | — | 串:relative；串:absolute |
| 0x026e80 | 692 | NCE-事件数据/队列(推测) | — | 串:type=；串:rating |
| 0x027134 | 712 | NCE-事件数据/队列(推测) | — | 串:file_no；串:ascend |
| 0x0273fc | 288 | NCE-事件数据/队列(推测) | — | — |
| 0x02751c | 380 | NCE-事件数据/队列(推测) | — | — |
| 0x027698 | 288 | NCE-事件数据/队列(推测) | — | — |
| 0x0277b8 | 212 | NCE-事件数据/队列(推测) | — | — |
| 0x02788c | 428 | NCE-事件数据/队列(推测) | — | — |
| 0x027a38 | 172 | NCE-事件数据/队列(推测) | — | — |
| 0x027ae4 | 504 | NCE-事件数据/队列(推测) | — | — |
| 0x027cdc | 444 | NCE-事件数据/队列(推测) | — | — |
| 0x027e98 | 708 | NCE-事件数据/队列(推测) | — | 调:select |
| 0x02815c | 4024 | NCE-事件数据/队列(推测) | ✅ NceEventDispatch | 调:pthread_create |
| 0x029114 | 468 | NCE-事件数据/队列(推测) | ✅ NceMainThread | — |
| 0x0292e8 | 84 | NCE-事件数据/队列(推测) | — | — |
| 0x02933c | 80 | NCE-事件数据/队列(推测) | — | — |
| 0x02938c | 172 | NCE-事件数据/队列(推测) | ✅ NceHandleTablesAlloc | — |
| 0x029438 | 128 | NCE-事件数据/队列(推测) | — | — |
| 0x0294b8 | 336 | NCE-事件数据/队列(推测) | ✅ NceQueuePostShutdown | — |
| **NCE-核心启停** | | | | |
| 0x029608 | 1064 | NCE-核心启停 | ✅ NceStart | 调:pthread_create |
| 0x029a30 | 380 | NCE-核心启停 | — | — |
| 0x029bac | 528 | NCE-核心启停 | — | — |
| 0x029dbc | 380 | NCE-核心启停 | — | — |
| 0x029f38 | 268 | NCE-核心启停 | — | — |
| 0x02a044 | 180 | NCE-核心启停 | — | — |
| 0x02a0f8 | 248 | NCE-核心启停 | — | — |
| 0x02a1f0 | 1536 | NCE-核心启停 | — | — |
| 0x02a7f0 | 296 | NCE-核心启停 | — | — |
| 0x02a918 | 80 | NCE-核心启停 | — | — |
| 0x02a968 | 412 | NCE-核心启停 | — | — |
| 0x02ab04 | 508 | NCE-核心启停 | ✅ NceStop | — |
| 0x02ad00 | 272 | NCE-核心启停 | — | — |
| 0x02ae10 | 236 | NCE-核心启停 | — | — |
| 0x02aefc | 180 | NCE-核心启停 | — | — |
| 0x02afb0 | 84 | NCE-核心启停 | — | — |
| 0x02b004 | 100 | NCE-核心启停 | — | — |
| 0x02b068 | 100 | NCE-核心启停 | — | — |
| 0x02b0cc | 84 | NCE-核心启停 | — | — |
| 0x02b120 | 132 | NCE-核心启停 | — | — |
| 0x02b1a4 | 1388 | NCE-核心启停 | — | — |
| **KDM-进程层** | | | | |
| 0x02b710 | 288 | KDM-进程层 | — | — |
| 0x02b830 | 244 | KDM-进程层 | — | — |
| 0x02b924 | 176 | KDM-进程层 | — | — |
| 0x02b9d4 | 176 | KDM-进程层 | — | — |
| 0x02ba84 | 160 | KDM-进程层 | — | — |
| 0x02bb24 | 160 | KDM-进程层 | — | — |
| 0x02bbc4 | 172 | KDM-进程层 | — | — |
| 0x02bc70 | 232 | KDM-进程层 | — | — |
| 0x02bd58 | 160 | KDM-进程层 | — | — |
| 0x02bdf8 | 160 | KDM-进程层 | — | — |
| 0x02be98 | 248 | KDM-进程层 | — | — |
| 0x02bf90 | 196 | KDM-进程层 | — | — |
| 0x02c054 | 268 | KDM-进程层 | — | — |
| 0x02c160 | 384 | KDM-进程层 | — | — |
| 0x02c2e0 | 168 | KDM-进程层 | — | — |
| 0x02c388 | 380 | KDM-进程层 | — | — |
| 0x02c504 | 248 | KDM-进程层 | — | — |
| 0x02c5fc | 180 | KDM-进程层 | — | — |
| 0x02c6b0 | 296 | KDM-进程层 | — | — |
| 0x02c7d8 | 312 | KDM-进程层 | — | — |
| 0x02c910 | 652 | KDM-进程层 | — | — |
| 0x02cb9c | 88 | KDM-进程层 | — | — |
| 0x02cbf4 | 380 | KDM-进程层 | — | — |
| 0x02cd70 | 428 | KDM-进程层 | — | — |
| 0x02cf1c | 296 | KDM-进程层 | — | — |
| 0x02d044 | 172 | KDM-进程层 | — | — |
| 0x02d0f0 | 268 | KDM-进程层 | — | — |
| 0x02d1fc | 336 | KDM-进程层 | — | — |
| 0x02d34c | 268 | KDM-进程层 | — | — |
| 0x02d458 | 160 | KDM-进程层 | — | — |
| 0x02d4f8 | 84 | KDM-进程层 | ✅ NceSemInit | 串:sem_init error |
| 0x02d54c | 76 | KDM-进程层 | ✅ NceSemPostFlag | — |
| 0x02d598 | 40 | KDM-进程层 | ✅ NceSemWait | — |
| 0x02d5c0 | 152 | KDM-进程层 | — | 串:clock_gettime；串:sem_timedwait error |
| 0x02d658 | 84 | KDM-进程层 | ✅ NceSemInitMain | 串:sem_init error |
| 0x02d6ac | 76 | KDM-进程层 | — | — |
| 0x02d6f8 | 84 | KDM-进程层 | — | — |
| 0x02d74c | 44 | KDM-进程层 | — | — |
| 0x02d778 | 356 | KDM-进程层 | ✅ NceWorkerThreadCreate | 调:pthread_create |
| 0x02d8dc | 372 | KDM-进程层 | — | — |
| 0x02da50 | 172 | KDM-进程层 | — | — |
| 0x02dafc | 832 | KDM-进程层 | — | — |
| 0x02de3c | 208 | KDM-进程层 | — | — |
| 0x02df0c | 1488 | KDM-进程层 | — | 串:video/mp4；串:application/octet-stream |
| 0x02e4dc | 5212 | KDM-进程层 | — | — |
| 0x02f938 | 104 | KDM-进程层 | — | — |
| 0x02f9a0 | 5356 | KDM-进程层 | — | 串:DLNA.ORG_OP=01%s；串:DLNA.ORG_OP=01%s |
| 0x030e8c | 32 | KDM-进程层 | — | — |
| 0x030eac | 356 | KDM-进程层 | — | — |
| 0x031010 | 140 | KDM-进程层 | — | — |
| 0x03109c | 420 | KDM-进程层 | — | — |
| 0x031240 | 148 | KDM-进程层 | — | — |
| 0x0312d4 | 112 | KDM-进程层 | — | — |
| 0x031344 | 440 | KDM-进程层 | — | — |
| 0x0314fc | 300 | KDM-进程层 | — | — |
| 0x031628 | 572 | KDM-进程层 | — | — |
| 0x031864 | 224 | KDM-进程层 | — | — |
| 0x031944 | 220 | KDM-进程层 | — | — |
| 0x031a20 | 236 | KDM-进程层 | — | — |
| 0x031b0c | 1036 | KDM-进程层 | — | — |
| 0x031f18 | 304 | KDM-进程层 | — | — |
| 0x032048 | 340 | KDM-进程层 | — | — |
| 0x03219c | 324 | KDM-进程层 | — | — |
| 0x0322e0 | 536 | KDM-进程层 | — | — |
| 0x0324f8 | 240 | KDM-进程层 | — | — |
| 0x0325e8 | 624 | KDM-进程层 | — | — |
| 0x032858 | 228 | KDM-进程层 | — | — |
| 0x03293c | 228 | KDM-进程层 | — | — |
| 0x032a20 | 112 | KDM-进程层 | — | — |
| 0x032a90 | 176 | KDM-进程层 | — | — |
| 0x032b40 | 744 | KDM-进程层 | — | — |
| 0x032e28 | 124 | KDM-进程层 | — | — |
| 0x032ea4 | 32 | KDM-进程层 | — | — |
| **KDM-进程** | | | | |
| 0x032ec4 | 108 | KDM-进程 | — | 文件:kdm_prc.c；串:kdm_prc.c；串:kdm_prc.c |
| **KDM-进程层** | | | | |
| 0x032f30 | 104 | KDM-进程层 | — | — |
| 0x032f98 | 1204 | KDM-进程层 | — | — |
| 0x03344c | 184 | KDM-进程层 | — | — |
| 0x033504 | 136 | KDM-进程层 | — | — |
| **KDM-进程** | | | | |
| 0x03358c | 448 | KDM-进程 | — | 文件:kdm_prc.c；串:kdm_prc.c；串:kdm_prc.c |
| **KDM-进程层** | | | | |
| 0x03374c | 152 | KDM-进程层 | — | — |
| 0x0337e4 | 220 | KDM-进程层 | — | — |
| 0x0338c0 | 356 | KDM-进程层 | — | — |
| 0x033a24 | 132 | KDM-进程层 | — | — |
| **KDM-进程** | | | | |
| 0x033aa8 | 176 | KDM-进程 | — | 文件:kdm_prc.c；串:kdm_prc.c |
| 0x033b58 | 300 | KDM-进程 | — | 文件:kdm_prc.c；串:kdm_prc.c |
| 0x033c84 | 936 | KDM-进程 | — | 文件:kdm_prc.c；串:kdm_prc.c；串:kdm_prc.c |
| **KDM-进程层** | | | | |
| 0x03402c | 192 | KDM-进程层 | — | — |
| 0x0340ec | 444 | KDM-进程层 | — | — |
| 0x0342a8 | 328 | KDM-进程层 | — | 调:pthread_create |
| 0x0343f0 | 172 | KDM-进程层 | — | — |
| 0x03449c | 164 | KDM-进程层 | — | — |
| 0x034540 | 236 | KDM-进程层 | — | — |
| 0x03462c | 192 | KDM-进程层 | — | — |
| 0x0346ec | 76 | KDM-进程层 | — | — |
| 0x034738 | 92 | KDM-进程层 | — | — |
| 0x034794 | 436 | KDM-进程层 | — | — |
| 0x034948 | 504 | KDM-进程层 | — | — |
| 0x034b40 | 168 | KDM-进程层 | — | — |
| 0x034be8 | 140 | KDM-进程层 | — | — |
| 0x034c74 | 36 | KDM-进程层 | — | — |
| 0x034c98 | 36 | KDM-进程层 | — | — |
| 0x034cbc | 36 | KDM-进程层 | — | — |
| **KDM-客户端图像** | | | | |
| 0x034ce0 | 1792 | KDM-客户端图像 | — | 文件:kdm_prc_cl_image.c；串:kdm_prc_cl_image.c；串:kdm_prc_cl_image.c |
| **KDM-进程层** | | | | |
| 0x0353e0 | 520 | KDM-进程层 | — | — |
| 0x0355e8 | 308 | KDM-进程层 | — | — |
| 0x03571c | 564 | KDM-进程层 | — | — |
| 0x035950 | 568 | KDM-进程层 | — | 串:%s:%d |
| 0x035b88 | 152 | KDM-进程层 | — | — |
| 0x035c20 | 828 | KDM-进程层 | — | 串:IMAGE UPLOAD |
| 0x035f5c | 176 | KDM-进程层 | — | — |
| **KDM-客户端** | | | | |
| 0x03600c | 292 | KDM-客户端 | — | 文件:kdm_prc_client.c；串:kdm_prc_client.c |
| **KDM-进程层** | | | | |
| 0x036130 | 124 | KDM-进程层 | — | — |
| **KDM-客户端** | | | | |
| 0x0361ac | 164 | KDM-客户端 | — | 文件:kdm_prc_client.c；串:kdm_prc_client.c |
| **KDM-服务端** | | | | |
| 0x036250 | 480 | KDM-服务端 | — | 文件:kdm_prc_server.c；串:kdm_prc_server.c |
| **KDM-进程层** | | | | |
| 0x036430 | 68 | KDM-进程层 | — | — |
| 0x036474 | 124 | KDM-进程层 | — | — |
| 0x0364f0 | 140 | KDM-进程层 | — | — |
| 0x03657c | 36 | KDM-进程层 | — | — |
| 0x0365a0 | 36 | KDM-进程层 | — | — |
| 0x0365c4 | 36 | KDM-进程层 | — | — |
| 0x0365e8 | 236 | KDM-进程层 | — | — |
| **KDM-服务端影片** | | | | |
| 0x0366d4 | 768 | KDM-服务端影片 | — | 文件:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c |
| **KDM-进程层** | | | | |
| 0x0369d4 | 160 | KDM-进程层 | — | — |
| **KDM-服务端影片** | | | | |
| 0x036a74 | 2240 | KDM-服务端影片 | — | 文件:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c |
| **KDM-进程层** | | | | |
| 0x037334 | 416 | KDM-进程层 | — | — |
| **KDM-服务端影片** | | | | |
| 0x0374d4 | 640 | KDM-服务端影片 | — | 文件:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c；串:kdm_prc_sv_movie.c |
| **KDM-进程层** | | | | |
| 0x037754 | 184 | KDM-进程层 | — | — |
| 0x03780c | 576 | KDM-进程层 | — | — |
| 0x037a4c | 212 | KDM-进程层 | — | — |
| 0x037b20 | 800 | KDM-进程层 | — | 串:MOVIE STEAM |
| 0x037e40 | 176 | KDM-进程层 | — | — |
| 0x037ef0 | 40 | KDM-进程层 | — | — |
| 0x037f18 | 76 | KDM-进程层 | — | — |
| 0x037f64 | 104 | KDM-进程层 | — | — |
| 0x037fcc | 44 | KDM-进程层 | — | — |
| 0x037ff8 | 120 | KDM-进程层 | — | — |
| 0x038070 | 256 | KDM-进程层 | — | 串:127.0.0.1；调:socket,bind,inet_addr |
| 0x038170 | 268 | KDM-进程层 | — | 串:127.0.0.1；调:socket,sendto,inet_addr |
| 0x03827c | 164 | KDM-进程层 | — | 调:recv |
| 0x038320 | 420 | KDM-进程层 | — | 调:send |
| 0x0384c4 | 260 | KDM-进程层 | — | 调:recv |
| 0x0385c8 | 236 | KDM-进程层 | — | 调:select |
| 0x0386b4 | 264 | KDM-进程层 | — | 调:socket,bind,listen |
| 0x0387bc | 784 | KDM-进程层 | — | 调:select,socket,connect,inet_addr |
| 0x038acc | 132 | KDM-进程层 | — | 调:accept |
| 0x038b50 | 36 | KDM-进程层 | — | — |
| 0x038b74 | 148 | KDM-进程层 | — | — |
| 0x038c08 | 64 | KDM-进程层 | — | — |
| 0x038c48 | 72 | KDM-进程层 | — | — |
| 0x038c90 | 72 | KDM-进程层 | — | — |
| 0x038cd8 | 60 | KDM-进程层 | — | — |
| 0x038d14 | 48 | KDM-进程层 | — | — |
| 0x038d44 | 48 | KDM-进程层 | — | — |
| 0x038d74 | 48 | KDM-进程层 | — | — |
| 0x038da4 | 56 | KDM-进程层 | — | — |
| 0x038ddc | 116 | KDM-进程层 | — | — |
| 0x038e50 | 116 | KDM-进程层 | — | — |
| 0x038ec4 | 120 | KDM-进程层 | — | — |
| 0x038f3c | 340 | KDM-进程层 | — | — |
| 0x039090 | 304 | KDM-进程层 | — | — |
| 0x0391c0 | 936 | KDM-进程层 | — | — |
| 0x039568 | 1396 | KDM-进程层 | — | — |
| 0x039adc | 1136 | KDM-进程层 | — | — |
| 0x039f4c | 1060 | KDM-进程层 | — | — |
| **KDM-SOAP/服务分发** | | | | |
| 0x03a370 | 320 | KDM-SOAP/服务分发 | — | 串:9223372036854775807；串:4294967296 |
| 0x03a4b0 | 284 | KDM-SOAP/服务分发 | — | — |
| 0x03a5cc | 60 | KDM-SOAP/服务分发 | — | — |
| 0x03a608 | 48 | KDM-SOAP/服务分发 | — | — |
| 0x03a638 | 32 | KDM-SOAP/服务分发 | — | — |
| 0x03a658 | 108 | KDM-SOAP/服务分发 | — | — |
| 0x03a6c4 | 360 | KDM-SOAP/服务分发 | — | — |
| 0x03a82c | 464 | KDM-SOAP/服务分发 | ✅ NceQueueGet | — |
| 0x03a9fc | 76 | KDM-SOAP/服务分发 | ✅ NceQueueLock | — |
| 0x03aa48 | 76 | KDM-SOAP/服务分发 | ✅ NceQueueUnlock | — |
| 0x03aa94 | 52 | KDM-SOAP/服务分发 | ✅ NceMsleep | — |
| 0x03aac8 | 188 | KDM-SOAP/服务分发 | — | 调:pthread_create |
| 0x03ab84 | 116 | KDM-SOAP/服务分发 | — | — |
| 0x03abf8 | 396 | KDM-SOAP/服务分发 | — | 串:/proc/uptime；串:/proc/uptime |
| 0x03ad84 | 52 | KDM-SOAP/服务分发 | — | — |
| 0x03adb8 | 100 | KDM-SOAP/服务分发 | — | — |
| 0x03ae1c | 664 | KDM-SOAP/服务分发 | ✅ KdmAppInit | 调:msgget,pthread_create |
| 0x03b0b4 | 460 | KDM-SOAP/服务分发 | ✅ KdmAppStop | 调:msgctl |
| 0x03b280 | 2744 | KDM-SOAP/服务分发 | ✅ KdmDeviceRegister | 串:urn:schemas-upnp-org:device:MediaServer:1；串:urn:schemas-upnp-org:device:MediaRenderer:1 |
| 0x03bd38 | 472 | KDM-SOAP/服务分发 | — | — |
| 0x03bf10 | 256 | KDM-SOAP/服务分发 | — | — |
| 0x03c010 | 288 | KDM-SOAP/服务分发 | — | — |
| 0x03c130 | 3760 | KDM-SOAP/服务分发 | — | 串:upnp:rootdevice；串:urn:schemas-upnp-org:device:MediaServer: |
| 0x03cfe0 | 912 | KDM-SOAP/服务分发 | ✅ KdmSoapActionExecute | 串:urn:schemas-upnp-org:service:AVTransport:1；串:urn:schemas-upnp-org:service:ContentDirector |
| 0x03d370 | 900 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:urn:schemas-upnp-org:service:ConnectionManag |
| 0x03d6f4 | 712 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:urn:schemas-upnp-org:service:ConnectionManag |
| 0x03d9bc | 256 | KDM-SOAP/服务分发 | — | — |
| 0x03dabc | 96 | KDM-SOAP/服务分发 | — | — |
| 0x03db1c | 164 | KDM-SOAP/服务分发 | — | — |
| 0x03dbc0 | 684 | KDM-SOAP/服务分发 | ✅ KdmAvTransportActionDispatch | 串:GetTransportInfo；串:SetAVTransportURI |
| 0x03de6c | 212 | KDM-SOAP/服务分发 | — | — |
| 0x03df40 | 212 | KDM-SOAP/服务分发 | — | — |
| 0x03e014 | 144 | KDM-SOAP/服务分发 | — | — |
| 0x03e0a4 | 144 | KDM-SOAP/服务分发 | — | — |
| 0x03e134 | 212 | KDM-SOAP/服务分发 | — | — |
| 0x03e208 | 484 | KDM-SOAP/服务分发 | — | 串:-1/%u；串:Speed |
| 0x03e3ec | 748 | KDM-SOAP/服务分发 | — | 串:%02d:%02d:%02d；串:Target |
| 0x03e6d8 | 584 | KDM-SOAP/服务分发 | — | 串:CurrentURI；串:CurrentURIMetaData |
| 0x03e920 | 568 | KDM-SOAP/服务分发 | — | 串:NewPlayMode |
| 0x03eb58 | 212 | KDM-SOAP/服务分发 | — | — |
| 0x03ec2c | 1144 | KDM-SOAP/服务分发 | ✅ KdmContentDirectoryActionDispatch | 串:ImportResource；串:Browse |
| 0x03f0a4 | 1496 | KDM-SOAP/服务分发 | ✅ KdmCd_Browse | 串:ObjectID；串:BrowseMetadata |
| 0x03f67c | 528 | KDM-SOAP/服务分发 | ✅ KdmCd_CreateObject | 串:ContainerID；串:Elements |
| 0x03f88c | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_CreateReference | — |
| 0x03f8ec | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_DeleteResource | — |
| 0x03f94c | 316 | KDM-SOAP/服务分发 | ✅ KdmCd_DestroyObject | 串:ObjectID |
| 0x03fa88 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_ExportResource | — |
| 0x03fae8 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetFeatureList | — |
| 0x03fb48 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetSearchCapabilities | — |
| 0x03fba8 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetServiceResetToken | — |
| 0x03fc08 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetSortCapabilities | — |
| 0x03fc68 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetSystemUpdateID | — |
| 0x03fcc8 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_GetTransferProgress | — |
| 0x03fd28 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_ImportResource | — |
| 0x03fd88 | 1520 | KDM-SOAP/服务分发 | ✅ KdmCd_Search | 串:ContainerID；串:SearchCriteria |
| 0x040378 | 96 | KDM-SOAP/服务分发 | ✅ KdmCd_StopTransferResource | — |
| 0x0403d8 | 984 | KDM-SOAP/服务分发 | ✅ KdmCd_UpdateObject | 串:ObjectID；串:CurrentTagValue |
| 0x0407b0 | 340 | KDM-SOAP/服务分发 | ✅ KdmCd_X_GetDLNAUploadProfiles | 串:UploadProfiles |
| 0x040904 | 272 | KDM-SOAP/服务分发 | ✅ KdmCd_X_p87GetWebAlbumInfo | — |
| 0x040a14 | 332 | KDM-SOAP/服务分发 | ✅ KdmConnectionManagerActionDispatch | 串:GetCurrentConnectionIDs；串:GetCurrentConnectionInfo |
| 0x040b60 | 96 | KDM-SOAP/服务分发 | ✅ KdmCm_GetCurrentConnectionIDs | — |
| 0x040bc0 | 212 | KDM-SOAP/服务分发 | ✅ KdmCm_GetCurrentConnectionInfo | — |
| 0x040c94 | 96 | KDM-SOAP/服务分发 | ✅ KdmCm_GetProtocolInfo | — |
| 0x040cf4 | 220 | KDM-SOAP/服务分发 | ✅ KdmDpsConnectionManagerActionDispatch | 串:ConnectionRequest |
| 0x040dd0 | 200 | KDM-SOAP/服务分发 | — | 串:PTPResponderIPAddress |
| 0x040e98 | 420 | KDM-SOAP/服务分发 | ✅ KdmWanIpConnectionActionDispatch | 串:GetGenericPortMappingEntry；串:GetSpecificPortMappingEntry |
| 0x04103c | 1316 | KDM-SOAP/服务分发 | — | 串:NewRemoteHost；串:NewRemoteHost |
| 0x041560 | 644 | KDM-SOAP/服务分发 | — | 串:NewRemoteHost；串:NewRemoteHost |
| 0x0417e4 | 96 | KDM-SOAP/服务分发 | — | — |
| 0x041844 | 212 | KDM-SOAP/服务分发 | — | — |
| 0x041918 | 644 | KDM-SOAP/服务分发 | — | 串:NewRemoteHost；串:NewRemoteHost |
| 0x041b9c | 292 | KDM-SOAP/服务分发 | — | — |
| 0x041cc0 | 356 | KDM-SOAP/服务分发 | — | — |
| 0x041e24 | 264 | KDM-SOAP/服务分发 | — | — |
| 0x041f2c | 288 | KDM-SOAP/服务分发 | — | — |
| 0x04204c | 412 | KDM-SOAP/服务分发 | — | — |
| 0x0421e8 | 584 | KDM-SOAP/服务分发 | — | — |
| 0x042430 | 568 | KDM-SOAP/服务分发 | — | — |
| 0x042668 | 1076 | KDM-SOAP/服务分发 | — | — |
| 0x042a9c | 372 | KDM-SOAP/服务分发 | — | — |
| 0x042c10 | 296 | KDM-SOAP/服务分发 | — | — |
| 0x042d38 | 168 | KDM-SOAP/服务分发 | — | — |
| 0x042de0 | 236 | KDM-SOAP/服务分发 | — | — |
| 0x042ecc | 468 | KDM-SOAP/服务分发 | — | — |
| 0x0430a0 | 468 | KDM-SOAP/服务分发 | — | — |
| 0x043274 | 588 | KDM-SOAP/服务分发 | — | — |
| 0x0434c0 | 524 | KDM-SOAP/服务分发 | — | — |
| 0x0436cc | 588 | KDM-SOAP/服务分发 | — | — |
| 0x043918 | 564 | KDM-SOAP/服务分发 | — | — |
| 0x043b4c | 544 | KDM-SOAP/服务分发 | — | — |
| 0x043d6c | 332 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:urn:schemas-upnp-org:service:ConnectionManag |
| 0x043eb8 | 6840 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:device:MediaServer:1；串:aServer:1 |
| 0x045970 | 5164 | KDM-SOAP/服务分发 | — | — |
| 0x046d9c | 2204 | KDM-SOAP/服务分发 | — | — |
| 0x047638 | 888 | KDM-SOAP/服务分发 | — | — |
| 0x0479b0 | 216 | KDM-SOAP/服务分发 | — | — |
| 0x047a88 | 48 | KDM-SOAP/服务分发 | — | — |
| 0x047ab8 | 48 | KDM-SOAP/服务分发 | — | — |
| 0x047ae8 | 1036 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:Result |
| 0x047ef4 | 1224 | KDM-SOAP/服务分发 | — | 串:Result；串:DUMMY |
| 0x0483bc | 640 | KDM-SOAP/服务分发 | — | 串:ObjectID；串:Result |
| 0x04863c | 48 | KDM-SOAP/服务分发 | — | — |
| 0x04866c | 48 | KDM-SOAP/服务分发 | — | — |
| 0x04869c | 152 | KDM-SOAP/服务分发 | — | — |
| 0x048734 | 48 | KDM-SOAP/服务分发 | — | — |
| 0x048764 | 380 | KDM-SOAP/服务分发 | — | 串:FeatureList；串:DUMMY |
| 0x0488e0 | 428 | KDM-SOAP/服务分发 | — | 串:SearchCaps |
| 0x048a8c | 344 | KDM-SOAP/服务分发 | — | 串:ResetToken |
| 0x048be4 | 420 | KDM-SOAP/服务分发 | — | 串:SortCaps |
| 0x048d88 | 404 | KDM-SOAP/服务分发 | — | — |
| 0x048f1c | 48 | KDM-SOAP/服务分发 | — | — |
| 0x048f4c | 48 | KDM-SOAP/服务分发 | — | — |
| 0x048f7c | 744 | KDM-SOAP/服务分发 | — | 串:Result；串:DUMMY |
| 0x049264 | 48 | KDM-SOAP/服务分发 | — | — |
| 0x049294 | 152 | KDM-SOAP/服务分发 | — | — |
| 0x04932c | 392 | KDM-SOAP/服务分发 | — | 串:urn:schemas-upnp-org:service:ConnectionManag |
| 0x0494b4 | 1380 | KDM-SOAP/服务分发 | — | 串:ConnectionIDs |
| 0x049a18 | 1912 | KDM-SOAP/服务分发 | — | 串:ProtocolInfo；串:PeerConnectionManager |
| 0x04a190 | 1120 | KDM-SOAP/服务分发 | — | 串:Source |
| 0x04a5f0 | 368 | KDM-SOAP/服务分发 | — | — |
| 0x04a760 | 1188 | KDM-SOAP/服务分发 | — | — |
| 0x04ac04 | 256 | KDM-SOAP/服务分发 | — | — |
| 0x04ad04 | 276 | KDM-SOAP/服务分发 | — | — |
| 0x04ae18 | 464 | KDM-SOAP/服务分发 | — | — |
| 0x04afe8 | 516 | KDM-SOAP/服务分发 | — | — |
| 0x04b1ec | 832 | KDM-SOAP/服务分发 | — | — |
| 0x04b52c | 140 | KDM-SOAP/服务分发 | — | — |
| 0x04b5b8 | 264 | KDM-SOAP/服务分发 | — | — |
| 0x04b6c0 | 552 | KDM-SOAP/服务分发 | — | — |
| 0x04b8e8 | 220 | KDM-SOAP/服务分发 | — | — |
| 0x04b9c4 | 876 | KDM-SOAP/服务分发 | — | 串:Action Failed |
| 0x04bd30 | 536 | KDM-SOAP/服务分发 | — | — |
| 0x04bf48 | 244 | KDM-SOAP/服务分发 | — | — |
| 0x04c03c | 292 | KDM-SOAP/服务分发 | — | — |
| 0x04c160 | 1020 | KDM-SOAP/服务分发 | — | — |
| 0x04c55c | 372 | KDM-SOAP/服务分发 | — | — |
| 0x04c6d0 | 300 | KDM-SOAP/服务分发 | — | — |
| 0x04c7fc | 432 | KDM-SOAP/服务分发 | — | — |
| 0x04c9ac | 1276 | KDM-SOAP/服务分发 | — | — |
| 0x04cea8 | 180 | KDM-SOAP/服务分发 | — | — |
| 0x04cf5c | 84 | KDM-SOAP/服务分发 | — | — |
| 0x04cfb0 | 36 | KDM-SOAP/服务分发 | — | — |
| 0x04cfd4 | 140 | KDM-SOAP/服务分发 | — | — |
| 0x04d060 | 748 | KDM-SOAP/服务分发 | — | — |
| 0x04d34c | 788 | KDM-SOAP/服务分发 | — | — |
| 0x04d660 | 2204 | KDM-SOAP/服务分发 | — | — |
| 0x04defc | 580 | KDM-SOAP/服务分发 | — | — |
| 0x04e140 | 732 | KDM-SOAP/服务分发 | — | — |
| 0x04e41c | 32 | KDM-SOAP/服务分发 | — | — |
| 0x04e43c | 756 | KDM-SOAP/服务分发 | — | — |
| 0x04e730 | 664 | KDM-SOAP/服务分发 | ✅ KdmSoapValueCopy | — |
| 0x04e9c8 | 412 | KDM-SOAP/服务分发 | — | — |
| 0x04eb64 | 304 | KDM-SOAP/服务分发 | — | — |
| 0x04ec94 | 720 | KDM-SOAP/服务分发 | — | — |
| 0x04ef64 | 188 | KDM-SOAP/服务分发 | — | — |
| 0x04f020 | 776 | KDM-SOAP/服务分发 | — | — |
| 0x04f328 | 196 | KDM-SOAP/服务分发 | — | — |
| 0x04f3ec | 200 | KDM-SOAP/服务分发 | — | — |
| 0x04f4b4 | 340 | KDM-SOAP/服务分发 | — | — |
| 0x04f608 | 496 | KDM-SOAP/服务分发 | — | — |
| 0x04f7f8 | 480 | KDM-SOAP/服务分发 | — | — |
| 0x04f9d8 | 196 | KDM-SOAP/服务分发 | — | — |
| 0x04fa9c | 468 | KDM-SOAP/服务分发 | — | — |
| 0x04fc70 | 204 | KDM-SOAP/服务分发 | — | — |
| 0x04fd3c | 68 | KDM-SOAP/服务分发 | — | — |
| 0x04fd80 | 404 | KDM-SOAP/服务分发 | — | — |
| 0x04ff14 | 392 | KDM-SOAP/服务分发 | — | — |
| **KDM-IPC/UPP-AVXML** | | | | |
| 0x05009c | 1276 | KDM-IPC/UPP-AVXML | — | — |
| 0x050598 | 1380 | KDM-IPC/UPP-AVXML | — | — |
| 0x050afc | 1004 | KDM-IPC/UPP-AVXML | — | — |
| 0x050ee8 | 292 | KDM-IPC/UPP-AVXML | — | — |
| 0x05100c | 200 | KDM-IPC/UPP-AVXML | — | — |
| 0x0510d4 | 276 | KDM-IPC/UPP-AVXML | — | — |
| 0x0511e8 | 144 | KDM-IPC/UPP-AVXML | — | — |
| 0x051278 | 204 | KDM-IPC/UPP-AVXML | — | — |
| 0x051344 | 204 | KDM-IPC/UPP-AVXML | — | — |
| 0x051410 | 828 | KDM-IPC/UPP-AVXML | — | — |
| 0x05174c | 300 | KDM-IPC/UPP-AVXML | — | — |
| 0x051878 | 44 | KDM-IPC/UPP-AVXML | — | — |
| 0x0518a4 | 144 | KDM-IPC/UPP-AVXML | — | — |
| 0x051934 | 44 | KDM-IPC/UPP-AVXML | — | — |
| 0x051960 | 148 | KDM-IPC/UPP-AVXML | — | — |
| 0x0519f4 | 52 | KDM-IPC/UPP-AVXML | — | — |
| 0x051a28 | 664 | KDM-IPC/UPP-AVXML | — | — |
| 0x051cc0 | 336 | KDM-IPC/UPP-AVXML | — | — |
| 0x051e10 | 132 | KDM-IPC/UPP-AVXML | — | — |
| 0x051e94 | 304 | KDM-IPC/UPP-AVXML | — | — |
| 0x051fc4 | 428 | KDM-IPC/UPP-AVXML | — | — |
| 0x052170 | 840 | KDM-IPC/UPP-AVXML | — | — |
| 0x0524b8 | 320 | KDM-IPC/UPP-AVXML | — | — |
| 0x0525f8 | 188 | KDM-IPC/UPP-AVXML | — | — |
| 0x0526b4 | 40 | KDM-IPC/UPP-AVXML | — | — |
| 0x0526dc | 472 | KDM-IPC/UPP-AVXML | — | — |
| 0x0528b4 | 1448 | KDM-IPC/UPP-AVXML | — | — |
| 0x052e5c | 608 | KDM-IPC/UPP-AVXML | — | — |
| 0x0530bc | 476 | KDM-IPC/UPP-AVXML | — | — |
| 0x053298 | 136 | KDM-IPC/UPP-AVXML | — | — |
| 0x053320 | 196 | KDM-IPC/UPP-AVXML | — | — |
| 0x0533e4 | 636 | KDM-IPC/UPP-AVXML | — | — |
| 0x053660 | 460 | KDM-IPC/UPP-AVXML | — | — |
| 0x05382c | 2188 | KDM-IPC/UPP-AVXML | — | — |
| 0x0540b8 | 392 | KDM-IPC/UPP-AVXML | — | — |
| 0x054240 | 132 | KDM-IPC/UPP-AVXML | — | — |
| 0x0542c4 | 152 | KDM-IPC/UPP-AVXML | — | — |
| 0x05435c | 188 | KDM-IPC/UPP-AVXML | — | — |
| 0x054418 | 188 | KDM-IPC/UPP-AVXML | — | — |
| 0x0544d4 | 980 | KDM-IPC/UPP-AVXML | — | — |
| 0x0548a8 | 100 | KDM-IPC/UPP-AVXML | — | — |
| 0x05490c | 340 | KDM-IPC/UPP-AVXML | — | — |
| 0x054a60 | 1304 | KDM-IPC/UPP-AVXML | — | — |
| 0x054f78 | 196 | KDM-IPC/UPP-AVXML | — | — |
| 0x05503c | 340 | KDM-IPC/UPP-AVXML | — | 串:DLNA.ORG_CI=1 |
| 0x055190 | 372 | KDM-IPC/UPP-AVXML | — | 串:DLNA.ORG_CI=1 |
| 0x055304 | 960 | KDM-IPC/UPP-AVXML | — | — |
| 0x0556c4 | 236 | KDM-IPC/UPP-AVXML | — | 串:ANALOG；串:DIGITAL |
| 0x0557b0 | 2080 | KDM-IPC/UPP-AVXML | — | 串:protocolInfo；串:upnp:channelID |
| 0x055fd0 | 2172 | KDM-IPC/UPP-AVXML | — | 串:upnp:class；串:upnp:writeStatus |
| 0x05684c | 52 | KDM-IPC/UPP-AVXML | — | — |
| 0x056880 | 32 | KDM-IPC/UPP-AVXML | — | — |
| 0x0568a0 | 116 | KDM-IPC/UPP-AVXML | — | — |
| 0x056914 | 96 | KDM-IPC/UPP-AVXML | — | — |
| 0x056974 | 76 | KDM-IPC/UPP-AVXML | — | — |
| 0x0569c0 | 36 | KDM-IPC/UPP-AVXML | — | — |
| 0x0569e4 | 148 | KDM-IPC/UPP-AVXML | ✅ KdmSoapParamCheck | — |
| 0x056a78 | 220 | KDM-IPC/UPP-AVXML | ✅ KdmSoapReqValidate | — |
| 0x056b54 | 256 | KDM-IPC/UPP-AVXML | — | — |
| 0x056c54 | 204 | KDM-IPC/UPP-AVXML | — | — |
| 0x056d20 | 152 | KDM-IPC/UPP-AVXML | — | — |
| 0x056db8 | 248 | KDM-IPC/UPP-AVXML | — | 调:ioctl,socket,NETUTIL_GetEtherDevName |
| 0x056eb0 | 220 | KDM-IPC/UPP-AVXML | — | 串:%s-%02X00-1000-8000-%02X%02X%02X%02X%02X%02X；串:4D454930 |
| 0x056f8c | 220 | KDM-IPC/UPP-AVXML | — | 调:msgrcv |
| 0x057068 | 344 | KDM-IPC/UPP-AVXML | — | — |
| 0x0571c0 | 300 | KDM-IPC/UPP-AVXML | — | — |
| 0x0572ec | 400 | KDM-IPC/UPP-AVXML | — | — |
| 0x05747c | 400 | KDM-IPC/UPP-AVXML | — | — |
| 0x05760c | 492 | KDM-IPC/UPP-AVXML | — | — |
| 0x0577f8 | 1096 | KDM-IPC/UPP-AVXML | — | — |
| 0x057c40 | 1080 | KDM-IPC/UPP-AVXML | — | — |
| 0x058078 | 1120 | KDM-IPC/UPP-AVXML | — | — |
| 0x0584d8 | 780 | KDM-IPC/UPP-AVXML | — | — |
| 0x0587e4 | 1116 | KDM-IPC/UPP-AVXML | — | 串:didl-lite |
| 0x058c40 | 688 | KDM-IPC/UPP-AVXML | — | — |
| 0x058ef0 | 640 | KDM-IPC/UPP-AVXML | — | — |
| 0x059170 | 400 | KDM-IPC/UPP-AVXML | ✅ KdmSoapParamExtract | — |
| 0x059300 | 188 | KDM-IPC/UPP-AVXML | — | — |
| 0x0593bc | 1060 | KDM-IPC/UPP-AVXML | — | — |
| 0x0597e0 | 448 | KDM-IPC/UPP-AVXML | — | — |
| 0x0599a0 | 204 | KDM-IPC/UPP-AVXML | — | — |
| 0x059a6c | 232 | KDM-IPC/UPP-AVXML | — | — |
| 0x059b54 | 232 | KDM-IPC/UPP-AVXML | — | — |
| 0x059c3c | 516 | KDM-IPC/UPP-AVXML | — | — |
| 0x059e40 | 200 | KDM-IPC/UPP-AVXML | — | — |
| 0x059f08 | 272 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a018 | 244 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a10c | 272 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a21c | 208 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a2ec | 320 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a42c | 364 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a598 | 396 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a724 | 384 | KDM-IPC/UPP-AVXML | — | — |
| 0x05a8a4 | 364 | KDM-IPC/UPP-AVXML | — | — |
| 0x05aa10 | 440 | KDM-IPC/UPP-AVXML | — | — |
| 0x05abc8 | 1164 | KDM-IPC/UPP-AVXML | — | — |
| 0x05b054 | 1080 | KDM-IPC/UPP-AVXML | — | — |
| 0x05b48c | 364 | KDM-IPC/UPP-AVXML | — | — |
| 0x05b5f8 | 2372 | KDM-IPC/UPP-AVXML | — | 串:INFINITY；串:MON-FRI |
| 0x05bf3c | 348 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c098 | 404 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c22c | 232 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c314 | 252 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c410 | 128 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c490 | 128 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c510 | 128 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c590 | 284 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c6ac | 436 | KDM-IPC/UPP-AVXML | — | — |
| 0x05c860 | 1120 | KDM-IPC/UPP-AVXML | — | — |
| 0x05ccc0 | 1016 | KDM-IPC/UPP-AVXML | — | — |
| 0x05d0b8 | 860 | KDM-IPC/UPP-AVXML | — | — |
| 0x05d414 | 256 | KDM-IPC/UPP-AVXML | — | — |
| 0x05d514 | 1572 | KDM-IPC/UPP-AVXML | — | — |
| 0x05db38 | 1636 | KDM-IPC/UPP-AVXML | — | — |
| 0x05e19c | 868 | KDM-IPC/UPP-AVXML | — | — |
| 0x05e500 | 976 | KDM-IPC/UPP-AVXML | — | — |
| **UPP-AVXML** | | | | |
| 0x05e8d0 | 716 | UPP-AVXML | — | 文件:upp_av_xml_if.c；串:[av_xml]；串:upp_av_xml_if.c |
| 0x05eb9c | 804 | UPP-AVXML | — | 文件:upp_av_xml_if.c；串:[av_xml]；串:upp_av_xml_if.c |
| **KDM-IPC/UPP-AVXML** | | | | |
| 0x05eec0 | 304 | KDM-IPC/UPP-AVXML | — | — |
| 0x05eff0 | 216 | KDM-IPC/UPP-AVXML | — | — |
| **KDM-IPC/内容数据** | | | | |
| 0x05f0c8 | 728 | KDM-IPC/内容数据 | — | — |
| 0x05f3a0 | 580 | KDM-IPC/内容数据 | — | — |
| 0x05f5e4 | 400 | KDM-IPC/内容数据 | — | — |
| 0x05f774 | 648 | KDM-IPC/内容数据 | — | — |
| 0x05f9fc | 1008 | KDM-IPC/内容数据 | — | — |
| 0x05fdec | 1156 | KDM-IPC/内容数据 | — | — |
| 0x060270 | 296 | KDM-IPC/内容数据 | — | — |
| 0x060398 | 84 | KDM-IPC/内容数据 | — | — |
| 0x0603ec | 84 | KDM-IPC/内容数据 | — | — |
| 0x060440 | 168 | KDM-IPC/内容数据 | — | — |
| 0x0604e8 | 308 | KDM-IPC/内容数据 | — | — |
| 0x06061c | 388 | KDM-IPC/内容数据 | ✅ KdmRequestForward | — |
| 0x0607a0 | 384 | KDM-IPC/内容数据 | — | — |
| 0x060920 | 380 | KDM-IPC/内容数据 | — | — |
| 0x060a9c | 492 | KDM-IPC/内容数据 | — | — |
| 0x060c88 | 424 | KDM-IPC/内容数据 | — | — |
| 0x060e30 | 196 | KDM-IPC/内容数据 | — | — |
| 0x060ef4 | 24 | KDM-IPC/内容数据 | — | — |
| 0x060f0c | 52 | KDM-IPC/内容数据 | — | — |
| 0x060f40 | 92 | KDM-IPC/内容数据 | — | — |
| 0x060f9c | 36 | KDM-IPC/内容数据 | — | — |
| 0x060fc0 | 164 | KDM-IPC/内容数据 | — | — |
| 0x061064 | 144 | KDM-IPC/内容数据 | — | — |
| 0x0610f4 | 168 | KDM-IPC/内容数据 | — | — |
| 0x06119c | 280 | KDM-IPC/内容数据 | — | — |
| 0x0612b4 | 280 | KDM-IPC/内容数据 | — | — |
| 0x0613cc | 200 | KDM-IPC/内容数据 | — | — |
| 0x061494 | 148 | KDM-IPC/内容数据 | — | — |
| 0x061528 | 32 | KDM-IPC/内容数据 | — | — |
| 0x061548 | 540 | KDM-IPC/内容数据 | — | — |
| 0x061764 | 304 | KDM-IPC/内容数据 | — | — |
| 0x061894 | 260 | KDM-IPC/内容数据 | — | — |
| 0x061998 | 256 | KDM-IPC/内容数据 | — | — |
| 0x061a98 | 48 | KDM-IPC/内容数据 | — | — |
| 0x061ac8 | 872 | KDM-IPC/内容数据 | — | — |
| 0x061e30 | 388 | KDM-IPC/内容数据 | — | — |
| 0x061fb4 | 348 | KDM-IPC/内容数据 | — | — |
| 0x062110 | 272 | KDM-IPC/内容数据 | — | — |
| 0x062220 | 248 | KDM-IPC/内容数据 | — | — |
| 0x062318 | 284 | KDM-IPC/内容数据 | — | — |
| 0x062434 | 524 | KDM-IPC/内容数据 | — | — |
| 0x062640 | 336 | KDM-IPC/内容数据 | — | — |
| 0x062790 | 428 | KDM-IPC/内容数据 | — | — |
| 0x06293c | 388 | KDM-IPC/内容数据 | — | — |
| 0x062ac0 | 396 | KDM-IPC/内容数据 | — | — |
| 0x062c4c | 204 | KDM-IPC/内容数据 | — | 串:%sResponse |
| 0x062d18 | 192 | KDM-IPC/内容数据 | — | — |
| 0x062dd8 | 5856 | KDM-IPC/内容数据 | — | 串:PTPRemoteView；串:PTPRemote |
| 0x0644b8 | 292 | KDM-IPC/内容数据 | — | — |
| 0x0645dc | 84 | KDM-IPC/内容数据 | — | — |
| 0x064630 | 84 | KDM-IPC/内容数据 | — | — |
| 0x064684 | 216 | KDM-IPC/内容数据 | — | — |
| 0x06475c | 216 | KDM-IPC/内容数据 | — | — |
| 0x064834 | 180 | KDM-IPC/内容数据 | — | — |
| 0x0648e8 | 48 | KDM-IPC/内容数据 | — | — |
| 0x064918 | 48 | KDM-IPC/内容数据 | — | — |
| 0x064948 | 48 | KDM-IPC/内容数据 | — | — |
| 0x064978 | 48 | KDM-IPC/内容数据 | — | — |
| 0x0649a8 | 200 | KDM-IPC/内容数据 | — | 调:inet_ntop |
| 0x064a70 | 36 | KDM-IPC/内容数据 | — | — |
| 0x064a94 | 180 | KDM-IPC/内容数据 | — | — |
| 0x064b48 | 256 | KDM-IPC/内容数据 | — | — |
| 0x064c48 | 184 | KDM-IPC/内容数据 | — | — |
| 0x064d00 | 300 | KDM-IPC/内容数据 | ✅ KdmDevInfoRefer | — |
| 0x064e2c | 172 | KDM-IPC/内容数据 | — | — |
| 0x064ed8 | 160 | KDM-IPC/内容数据 | — | — |
| 0x064f78 | 160 | KDM-IPC/内容数据 | — | — |
| 0x065018 | 172 | KDM-IPC/内容数据 | — | — |
| 0x0650c4 | 160 | KDM-IPC/内容数据 | — | — |
| 0x065164 | 160 | KDM-IPC/内容数据 | — | — |
| 0x065204 | 44 | KDM-IPC/内容数据 | — | — |
| 0x065230 | 860 | KDM-IPC/内容数据 | — | — |
| 0x06558c | 300 | KDM-IPC/内容数据 | — | — |
| 0x0656b8 | 684 | KDM-IPC/内容数据 | — | — |
| 0x065964 | 372 | KDM-IPC/内容数据 | — | — |
| 0x065ad8 | 336 | KDM-IPC/内容数据 | — | — |
| 0x065c28 | 432 | KDM-IPC/内容数据 | — | — |
| 0x065dd8 | 360 | KDM-IPC/内容数据 | — | — |
| 0x065f40 | 552 | KDM-IPC/内容数据 | — | — |
| 0x066168 | 32 | KDM-IPC/内容数据 | — | — |
| 0x066188 | 472 | KDM-IPC/内容数据 | — | — |
| 0x066360 | 248 | KDM-IPC/内容数据 | — | — |
| 0x066458 | 260 | KDM-IPC/内容数据 | — | — |
| 0x06655c | 268 | KDM-IPC/内容数据 | — | — |
| 0x066668 | 232 | KDM-IPC/内容数据 | — | — |
| 0x066750 | 280 | KDM-IPC/内容数据 | — | — |
| 0x066868 | 236 | KDM-IPC/内容数据 | — | — |
| 0x066954 | 196 | KDM-IPC/内容数据 | — | — |
| 0x066a18 | 52 | KDM-IPC/内容数据 | — | — |
| 0x066a4c | 156 | KDM-IPC/内容数据 | — | — |
| 0x066ae8 | 264 | KDM-IPC/内容数据 | — | — |
| 0x066bf0 | 260 | KDM-IPC/内容数据 | — | — |
| 0x066cf4 | 652 | KDM-IPC/内容数据 | — | — |
| 0x066f80 | 784 | KDM-IPC/内容数据 | — | — |
| 0x067290 | 1504 | KDM-IPC/内容数据 | — | 串:Panasonic/1.0 UPnP/1.0 Panasonic-UPnP-MW/1.0 |
| 0x067870 | 32 | KDM-IPC/内容数据 | — | — |
| 0x067890 | 436 | KDM-IPC/内容数据 | — | — |
| 0x067a44 | 532 | KDM-IPC/内容数据 | — | — |
| 0x067c58 | 172 | KDM-IPC/内容数据 | — | — |
| 0x067d04 | 136 | KDM-IPC/内容数据 | — | — |
| 0x067d8c | 136 | KDM-IPC/内容数据 | — | — |
| 0x067e14 | 116 | KDM-IPC/内容数据 | — | — |
| 0x067e88 | 728 | KDM-IPC/内容数据 | — | — |
| 0x068160 | 820 | KDM-IPC/内容数据 | — | — |
| 0x068494 | 800 | KDM-IPC/内容数据 | — | — |
| 0x0687b4 | 676 | KDM-IPC/内容数据 | — | — |
| 0x068a58 | 596 | KDM-IPC/内容数据 | — | — |
| 0x068cac | 744 | KDM-IPC/内容数据 | — | — |
| 0x068f94 | 556 | KDM-IPC/内容数据 | — | — |
| 0x0691c0 | 1044 | KDM-IPC/内容数据 | — | — |
| 0x0695d4 | 908 | KDM-IPC/内容数据 | — | — |
| 0x069960 | 908 | KDM-IPC/内容数据 | — | — |
| 0x069cec | 832 | KDM-IPC/内容数据 | — | — |
| 0x06a02c | 764 | KDM-IPC/内容数据 | — | — |
| 0x06a328 | 572 | KDM-IPC/内容数据 | — | — |
| 0x06a564 | 692 | KDM-IPC/内容数据 | — | — |
| 0x06a818 | 224 | KDM-IPC/内容数据 | — | — |
| 0x06a8f8 | 252 | KDM-IPC/内容数据 | — | — |
| 0x06a9f4 | 28 | KDM-IPC/内容数据 | — | — |
| 0x06aa10 | 456 | KDM-IPC/内容数据 | — | — |
| 0x06abd8 | 28 | KDM-IPC/内容数据 | — | — |
| 0x06abf4 | 128 | KDM-IPC/内容数据 | — | — |
| 0x06ac74 | 32 | KDM-IPC/内容数据 | — | — |
| 0x06ac94 | 324 | KDM-IPC/内容数据 | — | — |
| 0x06add8 | 368 | KDM-IPC/内容数据 | — | — |
| 0x06af48 | 216 | KDM-IPC/内容数据 | — | — |
| 0x06b020 | 220 | KDM-IPC/内容数据 | — | — |
| 0x06b0fc | 296 | KDM-IPC/内容数据 | — | — |
| 0x06b224 | 228 | KDM-IPC/内容数据 | — | — |
| 0x06b308 | 292 | KDM-IPC/内容数据 | — | — |
| 0x06b42c | 224 | KDM-IPC/内容数据 | — | — |
| 0x06b50c | 204 | KDM-IPC/内容数据 | — | — |
| 0x06b5d8 | 292 | KDM-IPC/内容数据 | — | — |
| 0x06b6fc | 208 | KDM-IPC/内容数据 | — | — |
| 0x06b7cc | 120 | KDM-IPC/内容数据 | — | — |
| 0x06b844 | 120 | KDM-IPC/内容数据 | — | — |
| 0x06b8bc | 464 | KDM-IPC/内容数据 | — | — |
| 0x06ba8c | 464 | KDM-IPC/内容数据 | — | — |
| 0x06bc5c | 408 | KDM-IPC/内容数据 | — | — |
| 0x06bdf4 | 408 | KDM-IPC/内容数据 | — | — |
| 0x06bf8c | 408 | KDM-IPC/内容数据 | — | — |
| 0x06c124 | 336 | KDM-IPC/内容数据 | — | — |
| 0x06c274 | 384 | KDM-IPC/内容数据 | — | — |
| 0x06c3f4 | 296 | KDM-IPC/内容数据 | — | — |
| 0x06c51c | 440 | KDM-IPC/内容数据 | — | — |
| 0x06c6d4 | 404 | KDM-IPC/内容数据 | — | — |
| 0x06c868 | 404 | KDM-IPC/内容数据 | — | — |
| 0x06c9fc | 364 | KDM-IPC/内容数据 | — | — |
| 0x06cb68 | 344 | KDM-IPC/内容数据 | — | — |
| 0x06ccc0 | 392 | KDM-IPC/内容数据 | — | — |
| 0x06ce48 | 392 | KDM-IPC/内容数据 | — | — |
| 0x06cfd0 | 600 | KDM-IPC/内容数据 | — | — |
| 0x06d228 | 344 | KDM-IPC/内容数据 | — | — |
| 0x06d380 | 192 | KDM-IPC/内容数据 | — | — |
| 0x06d440 | 76 | KDM-IPC/内容数据 | ✅ KdmActionResultClear | — |
| 0x06d48c | 76 | KDM-IPC/内容数据 | — | — |
| 0x06d4d8 | 72 | KDM-IPC/内容数据 | — | — |
| 0x06d520 | 620 | KDM-IPC/内容数据 | ✅ KdmSoapParamSet | — |
| 0x06d78c | 624 | KDM-IPC/内容数据 | — | — |
| 0x06d9fc | 72 | KDM-IPC/内容数据 | — | — |
| 0x06da44 | 628 | KDM-IPC/内容数据 | — | — |
| 0x06dcb8 | 540 | KDM-IPC/内容数据 | — | — |
| 0x06ded4 | 192 | KDM-IPC/内容数据 | — | — |
| 0x06df94 | 228 | KDM-IPC/内容数据 | — | 串:uuid: |
| 0x06e078 | 1288 | KDM-IPC/内容数据 | — | — |
| 0x06e580 | 496 | KDM-IPC/内容数据 | — | — |
| 0x06e770 | 436 | KDM-IPC/内容数据 | — | — |
| 0x06e924 | 212 | KDM-IPC/内容数据 | — | — |
| 0x06e9f8 | 344 | KDM-IPC/内容数据 | — | — |
| 0x06eb50 | 228 | KDM-IPC/内容数据 | — | — |
| 0x06ec34 | 192 | KDM-IPC/内容数据 | — | 串:%d.%d.%d.%d |
| 0x06ecf4 | 344 | KDM-IPC/内容数据 | — | 串:uuid:%s-%02X00-1000-8000-%02X%02X%02X%02X%02；串:4D454930 |
| 0x06ee4c | 124 | KDM-IPC/内容数据 | — | — |
| 0x06eec8 | 396 | KDM-IPC/内容数据 | — | — |
| 0x06f054 | 288 | KDM-IPC/内容数据 | — | — |
| 0x06f174 | 124 | KDM-IPC/内容数据 | — | — |
| 0x06f1f0 | 892 | KDM-IPC/内容数据 | — | 串:service_num=%d；串:service[0] |
| 0x06f56c | 1536 | KDM-IPC/内容数据 | — | 串:state_variable[%d].sendEvents=%d (0:off/1:on |
| 0x06fb6c | 1536 | KDM-IPC/内容数据 | — | 串:state_variable[%d].sendEvents=%d (0:off/1:on |
| 0x07016c | 300 | KDM-IPC/内容数据 | — | — |
| 0x070298 | 484 | KDM-IPC/内容数据 | — | — |
| 0x07047c | 4248 | KDM-IPC/内容数据 | — | — |
| 0x071514 | 632 | KDM-IPC/内容数据 | — | — |
| 0x07178c | 132 | KDM-IPC/内容数据 | — | — |
| 0x071810 | 196 | KDM-IPC/内容数据 | — | — |
| 0x0718d4 | 192 | KDM-IPC/内容数据 | — | — |
| 0x071994 | 508 | KDM-IPC/内容数据 | — | — |
| 0x071b90 | 84 | KDM-IPC/内容数据 | — | — |
| 0x071be4 | 1100 | KDM-IPC/内容数据 | — | — |
| 0x072030 | 180 | KDM-IPC/内容数据 | — | 串:xml=http://www.w3.org/XML/1998/namespace |
| 0x0720e4 | 120 | KDM-IPC/内容数据 | — | — |
| 0x07215c | 784 | KDM-IPC/内容数据 | — | — |
| 0x07246c | 88 | KDM-IPC/内容数据 | — | — |
| 0x0724c4 | 416 | KDM-IPC/内容数据 | — | — |
| 0x072664 | 100 | KDM-IPC/内容数据 | — | — |
| 0x0726c8 | 240 | KDM-IPC/内容数据 | — | — |
| 0x0727b8 | 60 | KDM-IPC/内容数据 | — | — |
| 0x0727f4 | 876 | KDM-IPC/内容数据 | — | — |
| 0x072b60 | 1008 | KDM-IPC/内容数据 | — | — |
| 0x072f50 | 312 | KDM-IPC/内容数据 | — | — |
| 0x073088 | 792 | KDM-IPC/内容数据 | — | — |
| 0x0733a0 | 120 | KDM-IPC/内容数据 | — | — |
| 0x073418 | 116 | KDM-IPC/内容数据 | — | — |
| 0x07348c | 212 | KDM-IPC/内容数据 | — | — |
| 0x073560 | 88 | KDM-IPC/内容数据 | — | — |
| 0x0735b8 | 112 | KDM-IPC/内容数据 | — | — |
| 0x073628 | 272 | KDM-IPC/内容数据 | — | — |
| 0x073738 | 352 | KDM-IPC/内容数据 | — | — |
| 0x073898 | 88 | KDM-IPC/内容数据 | — | — |
| 0x0738f0 | 5220 | KDM-IPC/内容数据 | — | — |
| 0x074d54 | 3560 | KDM-IPC/内容数据 | — | — |
| 0x075b3c | 688 | KDM-IPC/内容数据 | — | — |
| 0x075dec | 148 | KDM-IPC/内容数据 | — | — |
| 0x075e80 | 1012 | KDM-IPC/内容数据 | — | — |
| 0x076274 | 116 | KDM-IPC/内容数据 | — | — |
| 0x0762e8 | 516 | KDM-IPC/内容数据 | — | — |
| 0x0764ec | 420 | KDM-IPC/内容数据 | — | — |
| 0x076690 | 112 | KDM-IPC/内容数据 | — | — |
| 0x076700 | 140 | KDM-IPC/内容数据 | — | — |
| 0x07678c | 4464 | KDM-IPC/内容数据 | — | — |
| 0x0778fc | 696 | KDM-IPC/内容数据 | — | — |
| 0x077bb4 | 288 | KDM-IPC/内容数据 | — | — |
| 0x077cd4 | 1648 | KDM-IPC/内容数据 | — | — |
| 0x078344 | 796 | KDM-IPC/内容数据 | — | — |
| 0x078660 | 236 | KDM-IPC/内容数据 | — | — |
| 0x07874c | 380 | KDM-IPC/内容数据 | — | — |
| 0x0788c8 | 256 | KDM-IPC/内容数据 | — | — |
| 0x0789c8 | 312 | KDM-IPC/内容数据 | — | — |
| 0x078b00 | 564 | KDM-IPC/内容数据 | — | — |
| 0x078d34 | 488 | KDM-IPC/内容数据 | — | — |
| 0x078f1c | 1024 | KDM-IPC/内容数据 | — | — |
| 0x07931c | 1560 | KDM-IPC/内容数据 | — | — |
| 0x079934 | 1164 | KDM-IPC/内容数据 | — | — |
| 0x079dc0 | 256 | KDM-IPC/内容数据 | — | — |
| 0x079ec0 | 156 | KDM-IPC/内容数据 | — | — |
| 0x079f5c | 196 | KDM-IPC/内容数据 | — | — |
| 0x07a020 | 1576 | KDM-IPC/内容数据 | — | — |
| 0x07a648 | 560 | KDM-IPC/内容数据 | — | — |
| 0x07a878 | 116 | KDM-IPC/内容数据 | — | — |
| 0x07a8ec | 104 | KDM-IPC/内容数据 | — | — |
| 0x07a954 | 1044 | KDM-IPC/内容数据 | — | — |
| 0x07ad68 | 148 | KDM-IPC/内容数据 | — | — |
| 0x07adfc | 76 | KDM-IPC/内容数据 | — | — |
| 0x07ae48 | 80 | KDM-IPC/内容数据 | — | — |
| 0x07ae98 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07af08 | 88 | KDM-IPC/内容数据 | — | — |
| 0x07af60 | 188 | KDM-IPC/内容数据 | — | — |
| 0x07b01c | 196 | KDM-IPC/内容数据 | — | — |
| 0x07b0e0 | 196 | KDM-IPC/内容数据 | — | — |
| 0x07b1a4 | 192 | KDM-IPC/内容数据 | — | — |
| 0x07b264 | 256 | KDM-IPC/内容数据 | — | — |
| 0x07b364 | 168 | KDM-IPC/内容数据 | — | — |
| 0x07b40c | 1032 | KDM-IPC/内容数据 | — | — |
| 0x07b814 | 364 | KDM-IPC/内容数据 | — | 串:DOCTYPE |
| 0x07b980 | 284 | KDM-IPC/内容数据 | — | 串:DOCTYPE |
| 0x07ba9c | 192 | KDM-IPC/内容数据 | — | — |
| 0x07bb5c | 116 | KDM-IPC/内容数据 | — | — |
| 0x07bbd0 | 316 | KDM-IPC/内容数据 | — | 串:SYSTEM；串:PUBLIC |
| 0x07bd0c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07bd7c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07bdec | 140 | KDM-IPC/内容数据 | — | — |
| 0x07be78 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07bee8 | 552 | KDM-IPC/内容数据 | — | 串:ENTITY；串:ATTLIST |
| 0x07c110 | 140 | KDM-IPC/内容数据 | — | — |
| 0x07c19c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c20c | 256 | KDM-IPC/内容数据 | — | 串:SYSTEM；串:PUBLIC |
| 0x07c30c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c37c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c3ec | 188 | KDM-IPC/内容数据 | — | 串:NDATA |
| 0x07c4a8 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c518 | 256 | KDM-IPC/内容数据 | — | 串:SYSTEM；串:PUBLIC |
| 0x07c618 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c688 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c6f8 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c768 | 228 | KDM-IPC/内容数据 | — | 串:SYSTEM；串:PUBLIC |
| 0x07c84c | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c8bc | 112 | KDM-IPC/内容数据 | — | — |
| 0x07c92c | 140 | KDM-IPC/内容数据 | — | — |
| 0x07c9b8 | 116 | KDM-IPC/内容数据 | — | — |
| 0x07ca2c | 240 | KDM-IPC/内容数据 | — | — |
| 0x07cb1c | 304 | KDM-IPC/内容数据 | — | 串:NOTATION |
| 0x07cc4c | 216 | KDM-IPC/内容数据 | — | — |
| 0x07cd24 | 140 | KDM-IPC/内容数据 | — | — |
| 0x07cdb0 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07ce20 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07ce90 | 140 | KDM-IPC/内容数据 | — | — |
| 0x07cf1c | 372 | KDM-IPC/内容数据 | — | 串:IMPLIED；串:REQUIRED |
| 0x07d090 | 112 | KDM-IPC/内容数据 | — | — |
| 0x07d100 | 116 | KDM-IPC/内容数据 | — | — |
| 0x07d174 | 268 | KDM-IPC/内容数据 | — | 串:EMPTY |
| 0x07d280 | 412 | KDM-IPC/内容数据 | — | 串:PCDATA |
| 0x07d41c | 220 | KDM-IPC/内容数据 | — | — |
| 0x07d4f8 | 116 | KDM-IPC/内容数据 | — | — |
| 0x07d56c | 140 | KDM-IPC/内容数据 | — | — |
| 0x07d5f8 | 316 | KDM-IPC/内容数据 | — | — |
| 0x07d734 | 468 | KDM-IPC/内容数据 | — | — |
| 0x07d908 | 160 | KDM-IPC/内容数据 | — | — |
| 0x07d9a8 | 56 | KDM-IPC/内容数据 | — | — |
| 0x07d9e0 | 1044 | KDM-IPC/内容数据 | — | — |
| 0x07ddf4 | 760 | KDM-IPC/内容数据 | — | — |
| 0x07e0ec | 644 | KDM-IPC/内容数据 | — | — |
| 0x07e370 | 308 | KDM-IPC/内容数据 | — | — |
| 0x07e4a4 | 1812 | KDM-IPC/内容数据 | — | — |
| 0x07ebb8 | 192 | KDM-IPC/内容数据 | — | 串:CDATA[ |
| 0x07ec78 | 1180 | KDM-IPC/内容数据 | — | — |
| 0x07f114 | 1296 | KDM-IPC/内容数据 | — | — |
| 0x07f624 | 284 | KDM-IPC/内容数据 | — | — |
| 0x07f740 | 320 | KDM-IPC/内容数据 | — | — |
| 0x07f880 | 1132 | KDM-IPC/内容数据 | — | — |
| 0x07fcec | 2296 | KDM-IPC/内容数据 | — | — |
| 0x0805e4 | 2024 | KDM-IPC/内容数据 | — | — |
| 0x080dcc | 1384 | KDM-IPC/内容数据 | — | — |
| 0x081334 | 1120 | KDM-IPC/内容数据 | — | — |
| 0x081794 | 1120 | KDM-IPC/内容数据 | — | — |
| 0x081bf4 | 716 | KDM-IPC/内容数据 | — | — |
| 0x081ec0 | 2756 | KDM-IPC/内容数据 | — | — |
| 0x082984 | 656 | KDM-IPC/内容数据 | — | — |
| 0x082c14 | 2408 | KDM-IPC/内容数据 | — | — |
| 0x08357c | 2260 | KDM-IPC/内容数据 | — | — |
| 0x083e50 | 1896 | KDM-IPC/内容数据 | — | — |
| 0x0845b8 | 2928 | KDM-IPC/内容数据 | — | — |
| 0x085128 | 724 | KDM-IPC/内容数据 | — | — |
| 0x0853fc | 828 | KDM-IPC/内容数据 | — | — |
| 0x085738 | 392 | KDM-IPC/内容数据 | — | — |
| 0x0858c0 | 1780 | KDM-IPC/内容数据 | — | — |
| 0x085fb4 | 212 | KDM-IPC/内容数据 | — | 串:CDATA[ |
| 0x086088 | 1256 | KDM-IPC/内容数据 | — | — |
| 0x086570 | 1380 | KDM-IPC/内容数据 | — | — |
| 0x086ad4 | 400 | KDM-IPC/内容数据 | — | — |
| 0x086c64 | 460 | KDM-IPC/内容数据 | — | — |
| 0x086e30 | 1156 | KDM-IPC/内容数据 | — | — |
| 0x0872b4 | 2388 | KDM-IPC/内容数据 | — | — |
| 0x087c08 | 2140 | KDM-IPC/内容数据 | — | — |
| 0x088464 | 1500 | KDM-IPC/内容数据 | — | — |
| 0x088a40 | 1144 | KDM-IPC/内容数据 | — | — |
| 0x088eb8 | 1144 | KDM-IPC/内容数据 | — | — |
| 0x089330 | 680 | KDM-IPC/内容数据 | — | — |
| 0x0895d8 | 3032 | KDM-IPC/内容数据 | — | — |
| 0x08a1b0 | 808 | KDM-IPC/内容数据 | — | — |
| 0x08a4d8 | 832 | KDM-IPC/内容数据 | — | — |
| 0x08a818 | 504 | KDM-IPC/内容数据 | — | — |
| 0x08aa10 | 1496 | KDM-IPC/内容数据 | — | — |
| 0x08afe8 | 1448 | KDM-IPC/内容数据 | — | — |
| 0x08b590 | 956 | KDM-IPC/内容数据 | — | — |
| 0x08b94c | 332 | KDM-IPC/内容数据 | — | — |
| 0x08ba98 | 172 | KDM-IPC/内容数据 | — | — |
| 0x08bb44 | 528 | KDM-IPC/内容数据 | — | — |
| 0x08bd54 | 724 | KDM-IPC/内容数据 | — | — |
| 0x08c028 | 828 | KDM-IPC/内容数据 | — | — |
| 0x08c364 | 392 | KDM-IPC/内容数据 | — | — |
| 0x08c4ec | 1788 | KDM-IPC/内容数据 | — | — |
| 0x08cbe8 | 212 | KDM-IPC/内容数据 | — | 串:CDATA[ |
| 0x08ccbc | 1256 | KDM-IPC/内容数据 | — | — |
| 0x08d1a4 | 1388 | KDM-IPC/内容数据 | — | — |
| 0x08d710 | 400 | KDM-IPC/内容数据 | — | — |
| 0x08d8a0 | 460 | KDM-IPC/内容数据 | — | — |
| 0x08da6c | 1164 | KDM-IPC/内容数据 | — | — |
| 0x08def8 | 2396 | KDM-IPC/内容数据 | — | — |
| 0x08e854 | 2152 | KDM-IPC/内容数据 | — | — |
| 0x08f0bc | 1500 | KDM-IPC/内容数据 | — | — |
| 0x08f698 | 1152 | KDM-IPC/内容数据 | — | — |
| 0x08fb18 | 1152 | KDM-IPC/内容数据 | — | — |
| 0x08ff98 | 680 | KDM-IPC/内容数据 | — | — |
| 0x090240 | 3044 | KDM-IPC/内容数据 | — | — |
| 0x090e24 | 808 | KDM-IPC/内容数据 | — | — |
| 0x09114c | 832 | KDM-IPC/内容数据 | — | — |
| 0x09148c | 504 | KDM-IPC/内容数据 | — | — |
| 0x091684 | 1496 | KDM-IPC/内容数据 | — | — |
| 0x091c5c | 1448 | KDM-IPC/内容数据 | — | — |
| 0x092204 | 956 | KDM-IPC/内容数据 | — | — |
| 0x0925c0 | 332 | KDM-IPC/内容数据 | — | — |
| 0x09270c | 172 | KDM-IPC/内容数据 | — | — |
| 0x0927b8 | 528 | KDM-IPC/内容数据 | — | — |
| 0x0929c8 | 200 | KDM-IPC/内容数据 | — | — |
| 0x092a90 | 60 | KDM-IPC/内容数据 | — | — |
| 0x092acc | 116 | KDM-IPC/内容数据 | — | — |
| 0x092b40 | 160 | KDM-IPC/内容数据 | — | — |
| 0x092be0 | 928 | KDM-IPC/内容数据 | — | — |
| 0x092f80 | 1188 | KDM-IPC/内容数据 | — | 串:version；串:encoding |
| 0x093424 | 184 | KDM-IPC/内容数据 | — | — |
| 0x0934dc | 732 | KDM-IPC/内容数据 | — | — |
| 0x0937b8 | 28 | KDM-IPC/内容数据 | — | — |
| 0x0937d4 | 164 | KDM-IPC/内容数据 | — | — |
| 0x093878 | 164 | KDM-IPC/内容数据 | — | — |
| 0x09391c | 116 | KDM-IPC/内容数据 | — | — |
| 0x093990 | 412 | KDM-IPC/内容数据 | — | — |
| 0x093b2c | 292 | KDM-IPC/内容数据 | — | — |
| 0x093c50 | 1684 | KDM-IPC/内容数据 | — | — |
| 0x0942e4 | 136 | KDM-IPC/内容数据 | — | — |
| 0x09436c | 1048 | KDM-IPC/内容数据 | — | — |
| 0x094784 | 104 | KDM-IPC/内容数据 | — | — |
| 0x0947ec | 84 | KDM-IPC/内容数据 | — | — |
| 0x094840 | 84 | KDM-IPC/内容数据 | — | — |
| 0x094894 | 160 | KDM-IPC/内容数据 | — | — |
| 0x094934 | 232 | KDM-IPC/内容数据 | — | 串:UTF-16 |
| 0x094a1c | 116 | KDM-IPC/内容数据 | — | — |
| 0x094a90 | 340 | KDM-IPC/内容数据 | ✅ NceGetLocalIp | 串:ioctl；调:ioctl,socket,NETUTIL_GetEtherDevName |
| 0x094be4 | 252 | KDM-IPC/内容数据 | — | 调:ioctl,socket,NETUTIL_GetEtherDevName |
| 0x094ce0 | 16 | KDM-IPC/内容数据 | — | — |
| 0x094cf0 | 36 | KDM-IPC/内容数据 | — | — |
| 0x094d14 | 148 | KDM-IPC/内容数据 | — | 调:ioctl,socket,NETUTIL_GetEtherDevName |
| 0x094da8 | 28 | KDM-IPC/内容数据 | — | — |
| 0x094dc4 | 28 | KDM-IPC/内容数据 | — | — |
| 0x094de0 | 188 | KDM-IPC/内容数据 | — | — |
| 0x094e9c | 240 | KDM-IPC/内容数据 | — | — |
| 0x094f8c | 136 | KDM-IPC/内容数据 | — | — |
| 0x095014 | 188 | KDM-IPC/内容数据 | — | — |
| 0x0950d0 | 168 | KDM-IPC/内容数据 | — | — |
| 0x095178 | 76 | KDM-IPC/内容数据 | — | — |
| 0x0951c4 | 64 | KDM-IPC/内容数据 | — | — |
| 0x095204 | 196 | KDM-IPC/内容数据 | — | — |
| 0x0952c8 | 168 | KDM-IPC/内容数据 | — | — |
| 0x095370 | 288 | KDM-IPC/内容数据 | — | — |
| 0x095490 | 260 | KDM-IPC/内容数据 | — | — |
| 0x095594 | 100 | KDM-IPC/内容数据 | — | — |
| 0x0955f8 | 120 | KDM-IPC/内容数据 | — | — |
| 0x095670 | 92 | KDM-IPC/内容数据 | — | — |
| 0x0956cc | 92 | KDM-IPC/内容数据 | — | — |
| 0x095728 | 96 | KDM-IPC/内容数据 | — | — |
| 0x095788 | 168 | KDM-IPC/内容数据 | — | — |
| 0x095830 | 336 | KDM-IPC/内容数据 | — | — |
| 0x095980 | 332 | KDM-IPC/内容数据 | — | — |
| 0x095acc | 164 | KDM-IPC/内容数据 | — | — |
| 0x095b70 | 136 | KDM-IPC/内容数据 | — | — |
| 0x095bf8 | 376 | KDM-IPC/内容数据 | — | — |
| 0x095d70 | 124 | KDM-IPC/内容数据 | — | — |
| 0x095dec | 320 | KDM-IPC/内容数据 | — | — |
| 0x095f2c | 540 | KDM-IPC/内容数据 | — | 串:http:// |
| 0x096148 | 328 | KDM-IPC/内容数据 | — | — |
| 0x096290 | 528 | KDM-IPC/内容数据 | — | — |
| 0x0964a0 | 544 | KDM-IPC/内容数据 | — | 串:HTTP/ |
| 0x0966c0 | 204 | KDM-IPC/内容数据 | — | — |
| 0x09678c | 200 | KDM-IPC/内容数据 | — | — |
| 0x096854 | 444 | KDM-IPC/内容数据 | — | — |
| 0x096a10 | 508 | KDM-IPC/内容数据 | — | — |
| 0x096c0c | 216 | KDM-IPC/内容数据 | — | — |
| 0x096ce4 | 232 | KDM-IPC/内容数据 | — | — |
| 0x096dcc | 332 | KDM-IPC/内容数据 | — | — |
| 0x096f18 | 296 | KDM-IPC/内容数据 | — | — |
| 0x097040 | 492 | KDM-IPC/内容数据 | — | — |
| 0x09722c | 368 | KDM-IPC/内容数据 | — | — |
| 0x09739c | 192 | KDM-IPC/内容数据 | — | — |
| 0x09745c | 296 | KDM-IPC/内容数据 | — | — |
| 0x097584 | 724 | KDM-IPC/内容数据 | — | — |
| 0x097858 | 176 | KDM-IPC/内容数据 | — | — |
| 0x097908 | 124 | KDM-IPC/内容数据 | — | — |
| 0x097984 | 1144 | KDM-IPC/内容数据 | — | 串:Content-Range: bytes；串:TimeSeekRange.dlna.org: npt= |
| 0x097dfc | 272 | KDM-IPC/内容数据 | — | 串:video/mp4；串:video/vnd.dlna.mpeg-tts |
| 0x097f0c | 188 | KDM-IPC/内容数据 | — | — |
| 0x097fc8 | 36 | KDM-IPC/内容数据 | — | — |
| 0x097fec | 932 | KDM-IPC/内容数据 | — | 串:Content-Type:；串:contentFeatures.dlna.org: |
| 0x098390 | 736 | KDM-IPC/内容数据 | — | 串:HTTP/1.1；串:HTTP/1.0 |
| 0x098670 | 1396 | KDM-IPC/内容数据 | — | 串:HTTP/1.1；串:Host: |
| 0x098be4 | 348 | KDM-IPC/内容数据 | — | — |
| 0x098d40 | 168 | KDM-IPC/内容数据 | — | — |
| 0x098de8 | 96 | KDM-IPC/内容数据 | — | — |
| 0x098e48 | 48 | KDM-IPC/内容数据 | — | — |
| 0x098e78 | 460 | KDM-IPC/内容数据 | — | 串:Panasonic |
| 0x099044 | 136 | KDM-IPC/内容数据 | — | — |
| 0x0990cc | 296 | KDM-IPC/内容数据 | — | 串:0123456789 |
| 0x0991f4 | 172 | KDM-IPC/内容数据 | — | — |
| 0x0992a0 | 232 | KDM-IPC/内容数据 | — | — |
| 0x099388 | 40 | KDM-IPC/内容数据 | — | — |
| 0x0993b0 | 232 | KDM-IPC/内容数据 | — | 串:0123456789 |
| 0x099498 | 168 | KDM-IPC/内容数据 | — | — |
| 0x099540 | 240 | KDM-IPC/内容数据 | — | 串:0123456789；串:0123456789ABCDEFabcdef |
| 0x099630 | 700 | KDM-IPC/内容数据 | — | 串:0123456789.: |
| 0x0998ec | 280 | KDM-IPC/内容数据 | — | — |
| 0x099a04 | 188 | KDM-IPC/内容数据 | — | — |
| **NCE-CP侧API** | | | | |
| 0x099ac0 | 564 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:239.255.255.250 |
| 0x099cf4 | 1064 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09a11c | 2480 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09aacc | 1476 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09b090 | 2728 | NCE-CP侧API | ✅ NceCpSoapPost | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09bb38 | 264 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09bc40 | 1696 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09c2e0 | 1552 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| 0x09c8f0 | 532 | NCE-CP侧API | — | 文件:nce_upnp_c_if.c；串:nce_upnp_c_if.c；串:nce_upnp_c_if.c |
| **NCE-CP侧SSDP** | | | | |
| 0x09cb04 | 2084 | NCE-CP侧SSDP | — | 文件:nce_upnp_c_ssdp.c；串:LOCATION:；串:CACHE-CONTROL: |
| 0x09d328 | 1184 | NCE-CP侧SSDP | — | 文件:nce_upnp_c_ssdp.c；串:HOST:；串:nce_upnp_c_ssdp.c |
| 0x09d7c8 | 1872 | NCE-CP侧SSDP | — | 文件:nce_upnp_c_ssdp.c；串:LOCATION:；串:CACHE-CONTROL: |
| 0x09df18 | 172 | NCE-CP侧SSDP | — | 文件:nce_upnp_c_ssdp.c；串:nce_upnp_c_ssdp.c |
| **NCE-设备侧API** | | | | |
| 0x09dfc4 | 1556 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:239.255.255.250 |
| 0x09e5d8 | 1020 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| 0x09e9d4 | 2416 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| 0x09f344 | 1496 | NCE-设备侧API | ✅ NceHttpRespondSend | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| 0x09f91c | 3216 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| 0x0a05ac | 1000 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| 0x0a0994 | 256 | NCE-设备侧API | — | 文件:nce_upnp_d_if.c；串:nce_upnp_d_if.c；串:nce_upnp_d_if.c |
| **NCE-CP/设备 接口层(推测)** | | | | |
| 0x0a0a94 | 100 | NCE-CP/设备 接口层(推测) | — | — |
| **NCE-设备侧SSDP** | | | | |
| 0x0a0af8 | 692 | NCE-设备侧SSDP | — | 文件:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c |
| 0x0a0dac | 1884 | NCE-设备侧SSDP | — | 文件:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c；串:alive message |
| 0x0a1508 | 1716 | NCE-设备侧SSDP | — | 文件:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c；串:byebye message |
| 0x0a1bbc | 2704 | NCE-设备侧SSDP | — | 文件:nce_upnp_d_ssdp.c；串:HOST:；串:HTTP/ |
| 0x0a264c | 2936 | NCE-设备侧SSDP | — | 文件:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c；串:nce_upnp_d_ssdp.c |
| **NCE-CP/设备 接口层(推测)** | | | | |
| 0x0a31c4 | 128 | NCE-CP/设备 接口层(推测) | ✅ NceLog | — |
| 0x0a3244 | 52 | NCE-CP/设备 接口层(推测) | — | — |
| **NCE-公开API** | | | | |
| 0x0a3278 | 768 | NCE-公开API | — | 文件:nce_upnp_if.c；串:nce_upnp_if.c；串:nce_upnp_if.c |
| 0x0a3578 | 140 | NCE-公开API | — | 文件:nce_upnp_if.c；串:nce_upnp_if.c |
| 0x0a3604 | 408 | NCE-公开API | — | 文件:nce_upnp_if.c；串:nce_upnp_if.c；串:nce_upnp_if.c |
| **NCE-CP/设备 接口层(推测)** | | | | |
| 0x0a379c | 36 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a37c0 | 344 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a3918 | 400 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a3aa8 | 132 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a3b2c | 128 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a3bac | 240 | NCE-CP/设备 接口层(推测) | — | — |
| 0x0a3c9c | 64 | NCE-CP/设备 接口层(推测) | — | — |
| **NCE-内存** | | | | |
| 0x0a3cdc | 732 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| **NCE-CP/设备 接口层(推测)** | | | | |
| 0x0a3fb8 | 108 | NCE-CP/设备 接口层(推测) | — | — |
| **NCE-内存** | | | | |
| 0x0a4024 | 684 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a42d0 | 1120 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4730 | 404 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a48c4 | 452 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4a88 | 448 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4c48 | 292 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4d6c | 180 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4e20 | 164 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a4ec4 | 1104 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a5314 | 456 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a54dc | 324 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a5620 | 644 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a58a4 | 368 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a5a14 | 576 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a5c54 | 588 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a5ea0 | 748 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| 0x0a618c | 612 | NCE-内存 | — | 文件:nce_upnp_mem.c；串:nce_upnp_mem.c；串:nce_upnp_mem.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0a63f0 | 196 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a64b4 | 180 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6568 | 156 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6604 | 148 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6698 | 256 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6798 | 184 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6850 | 424 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a69f8 | 416 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6b98 | 148 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a6c2c | 432 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-内存/头部** | | | | |
| 0x0a6ddc | 1256 | NCE-内存/头部 | — | 文件:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c；串:HTTP Header Error(%s) |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0a72c4 | 496 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-内存/头部** | | | | |
| 0x0a74b4 | 172 | NCE-内存/头部 | — | 文件:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c |
| 0x0a7560 | 132 | NCE-内存/头部 | — | 文件:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c |
| 0x0a75e4 | 104 | NCE-内存/头部 | — | 文件:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c |
| 0x0a764c | 1924 | NCE-内存/头部 | — | 文件:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c；串:nce_upnp_mem_header.c |
| **NCE-接收** | | | | |
| 0x0a7dd0 | 104 | NCE-接收 | — | 文件:nce_upnp_recv.c；串:nce_upnp_recv.c；串:(%d,%d) SID=%d(0x%08X) |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0a7e38 | 96 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a7e98 | 52 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a7ecc | 176 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a7f7c | 472 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a8154 | 180 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a8208 | 360 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a8370 | 764 | NCE-HTTP/描述生成(推测) | — | 调:socket,bind |
| 0x0a866c | 184 | NCE-HTTP/描述生成(推测) | — | 调:recv |
| 0x0a8724 | 608 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a8984 | 652 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a8c10 | 72 | NCE-HTTP/描述生成(推测) | — | 调:send |
| 0x0a8c58 | 616 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-接收** | | | | |
| 0x0a8ec0 | 1272 | NCE-接收 | — | 文件:nce_upnp_recv.c；串:nce_upnp_recv.c；串:Request Header Size > 5kB |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0a93b8 | 596 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-接收** | | | | |
| 0x0a960c | 1424 | NCE-接收 | — | 文件:nce_upnp_recv.c；串:nce_upnp_recv.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0a9b9c | 676 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a9e40 | 356 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0a9fa4 | 120 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aa01c | 212 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aa0f0 | 248 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aa1e8 | 236 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aa2d4 | 508 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aa4d0 | 1456 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aaa80 | 184 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aab38 | 444 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aacf4 | 1652 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0ab368 | 2816 | NCE-HTTP/描述生成(推测) | — | 串:%s%d%s |
| 0x0abe68 | 320 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0abfa8 | 1116 | NCE-HTTP/描述生成(推测) | — | 串:%s %ld |
| 0x0ac404 | 1084 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0ac840 | 740 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0acb24 | 2896 | NCE-HTTP/描述生成(推测) | — | 调:send |
| 0x0ad674 | 580 | NCE-HTTP/描述生成(推测) | — | 调:accept |
| 0x0ad8b8 | 1252 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0add9c | 228 | NCE-HTTP/描述生成(推测) | — | 调:recv |
| 0x0ade80 | 1896 | NCE-HTTP/描述生成(推测) | — | 调:select |
| 0x0ae5e8 | 1860 | NCE-HTTP/描述生成(推测) | — | 串:/tmp/nce_socks；调:pthread_create,socket,bind,connect,unlink |
| 0x0aed2c | 500 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0aef20 | 2040 | NCE-HTTP/描述生成(推测) | — | 调:socket,bind,listen |
| 0x0af718 | 904 | NCE-HTTP/描述生成(推测) | — | 调:select,connect |
| 0x0afaa0 | 1220 | NCE-HTTP/描述生成(推测) | — | 调:socket,connect |
| 0x0aff64 | 240 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b0054 | 484 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b0238 | 1136 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b06a8 | 636 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b0924 | 796 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b0c40 | 88 | NCE-HTTP/描述生成(推测) | ✅ NceSessionToSock | — |
| **NCE-定时器** | | | | |
| 0x0b0c98 | 908 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:error at nce_thread_attr_init() |
| 0x0b1024 | 420 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:nce_upnp_timer.c |
| 0x0b11c8 | 780 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:nce_upnp_timer.c |
| 0x0b14d4 | 600 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:error at time() |
| 0x0b172c | 308 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:nce_upnp_timer.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0b1860 | 292 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b1984 | 100 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b19e8 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b1a2c | 156 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-定时器** | | | | |
| 0x0b1ac8 | 312 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:/proc/uptime；串:nce_upnp_timer.c |
| 0x0b1c00 | 428 | NCE-定时器 | — | 文件:nce_upnp_timer.c；串:nce_upnp_timer.c；串:t is NULL |
| **NCE-工具** | | | | |
| 0x0b1dac | 420 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b1f50 | 148 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；调:msgctl |
| 0x0b1fe4 | 224 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b20c4 | 368 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2234 | 232 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b231c | 116 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2390 | 244 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:%d %d |
| 0x0b2484 | 228 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:%d %d |
| 0x0b2568 | 132 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；调:semget |
| 0x0b25ec | 196 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b26b0 | 104 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2718 | 172 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b27c4 | 452 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2988 | 148 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2a1c | 212 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2af0 | 208 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2bc0 | 300 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2cec | 268 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b2df8 | 188 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0b2eb4 | 96 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-工具** | | | | |
| 0x0b2f14 | 1136 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b3384 | 1020 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:%s header not found |
| 0x0b3780 | 580 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b39c4 | 204 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| 0x0b3a90 | 360 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0b3bf8 | 72 | NCE-HTTP/描述生成(推测) | ✅ NceHttpErrorSend | — |
| **NCE-工具** | | | | |
| 0x0b3c40 | 452 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；调:ioctl,socket,inet_addr,NETUTIL_GetEtherDevName |
| 0x0b3e04 | 424 | NCE-工具 | — | 文件:nce_upnp_util.c；串:nce_upnp_util.c；串:nce_upnp_util.c |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0b3fac | 252 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b40a8 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b40d4 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4100 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b412c | 252 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b4228 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4254 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4280 | 44 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b42ac | 732 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b4588 | 52 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b45bc | 52 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b45f0 | 52 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4624 | 804 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b4948 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4988 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b49c8 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4a08 | 60 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4a44 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4a84 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4ac4 | 64 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4b04 | 404 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b4c98 | 72 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4ce0 | 72 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4d28 | 72 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4d70 | 348 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b4ecc | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4f10 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4f54 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b4f98 | 348 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b50f4 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5138 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b517c | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b51c0 | 252 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b52bc | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5300 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5344 | 68 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5388 | 192 | NCE-HTTP/描述生成(推测) | ✅ KdmCdExtActionDispatch | — |
| 0x0b5448 | 96 | NCE-HTTP/描述生成(推测) | ✅ KdmCmExtActionDispatch | 串:ExtendedAction |
| 0x0b54a8 | 192 | NCE-HTTP/描述生成(推测) | — | 串:X_GetStartingIndexResponse；串:X_XGetStartingIndexResponse |
| 0x0b5568 | 72 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b55b0 | 140 | NCE-HTTP/描述生成(推测) | — | 串:X_GetStartingIndex；串:X_XGetStartingIndex |
| 0x0b563c | 56 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5674 | 496 | NCE-HTTP/描述生成(推测) | — | 串:StartingIndex |
| 0x0b5864 | 496 | NCE-HTTP/描述生成(推测) | — | 串:StartingIndex |
| 0x0b5a54 | 452 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5c18 | 244 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5d0c | 404 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b5ea0 | 632 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b6118 | 1732 | NCE-HTTP/描述生成(推测) | — | 串:GetSearchCapabilities；串:GetSortCapabilities |
| 0x0b67dc | 640 | NCE-HTTP/描述生成(推测) | — | 串:GetProtocolInfo；串:PrepareForConnection |
| 0x0b6a5c | 108 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b6ac8 | 108 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b6b34 | 1648 | NCE-HTTP/描述生成(推测) | — | 串:BrowseRecordTasks；串:CreateRecordSchedule |
| 0x0b71a4 | 316 | NCE-HTTP/描述生成(推测) | — | 串:ConnectionRequest |
| 0x0b72e0 | 544 | NCE-HTTP/描述生成(推测) | ✅ KdmCd_X_GetStartingIndex | 串:ObjectID；串:SortCriteria |
| 0x0b7500 | 664 | NCE-HTTP/描述生成(推测) | ✅ KdmCd_X_XGetStartingIndex | 串:ParentObjectID；串:SortCriteria |
| 0x0b7798 | 396 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b7924 | 488 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b7b0c | 108 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b7b78 | 320 | NCE-HTTP/描述生成(推测) | — | 调:msgsnd |
| 0x0b7cb8 | 80 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b7d08 | 364 | NCE-HTTP/描述生成(推测) | — | 串:urn:schemas-upnp-org:service:ContentDirector |
| 0x0b7e74 | 480 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0b8054 | 17220 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bc398 | 3352 | NCE-HTTP/描述生成(推测) | — | 串:SourceProtocolInfo；串:SinkProtocolInfo |
| 0x0bd0b0 | 396 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bd23c | 8032 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bf19c | 100 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bf200 | 92 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bf25c | 80 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bf2ac | 72 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bf2f4 | 2068 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bfb08 | 252 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0bfc04 | 1140 | NCE-HTTP/描述生成(推测) | — | 串:urn:schemas-upnp-org:service:ConnectionManag；串:urn:schemas-upnp-org:service:ContentDirector |
| **UPP-AVXML/特性表** | | | | |
| 0x0c0078 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c00e0 | 3232 | UPP-AVXML/特性表 | — | — |
| 0x0c0d80 | 408 | UPP-AVXML/特性表 | — | — |
| 0x0c0f18 | 268 | UPP-AVXML/特性表 | — | — |
| 0x0c1024 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c108c | 148 | UPP-AVXML/特性表 | — | — |
| 0x0c1120 | 348 | UPP-AVXML/特性表 | — | — |
| 0x0c127c | 108 | UPP-AVXML/特性表 | — | — |
| 0x0c12e8 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c1350 | 1144 | UPP-AVXML/特性表 | — | — |
| 0x0c17c8 | 340 | UPP-AVXML/特性表 | — | — |
| 0x0c191c | 224 | UPP-AVXML/特性表 | — | — |
| 0x0c19fc | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c1a64 | 1308 | UPP-AVXML/特性表 | — | — |
| 0x0c1f80 | 300 | UPP-AVXML/特性表 | — | — |
| 0x0c20ac | 356 | UPP-AVXML/特性表 | — | — |
| 0x0c2210 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c2278 | 1196 | UPP-AVXML/特性表 | — | — |
| 0x0c2724 | 300 | UPP-AVXML/特性表 | — | — |
| 0x0c2850 | 236 | UPP-AVXML/特性表 | — | — |
| 0x0c293c | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c29a4 | 980 | UPP-AVXML/特性表 | — | — |
| 0x0c2d78 | 300 | UPP-AVXML/特性表 | — | — |
| 0x0c2ea4 | 208 | UPP-AVXML/特性表 | — | — |
| 0x0c2f74 | 120 | UPP-AVXML/特性表 | — | — |
| 0x0c2fec | 76 | UPP-AVXML/特性表 | — | — |
| 0x0c3038 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c30a0 | 3664 | UPP-AVXML/特性表 | — | — |
| 0x0c3ef0 | 9552 | UPP-AVXML/特性表 | — | — |
| 0x0c6440 | 376 | UPP-AVXML/特性表 | — | — |
| 0x0c65b8 | 536 | UPP-AVXML/特性表 | — | — |
| 0x0c67d0 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c6838 | 1740 | UPP-AVXML/特性表 | — | — |
| 0x0c6f04 | 300 | UPP-AVXML/特性表 | — | — |
| 0x0c7030 | 592 | UPP-AVXML/特性表 | — | — |
| 0x0c7280 | 1340 | UPP-AVXML/特性表 | — | — |
| 0x0c77bc | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c7824 | 272 | UPP-AVXML/特性表 | — | — |
| 0x0c7934 | 304 | UPP-AVXML/特性表 | — | — |
| 0x0c7a64 | 156 | UPP-AVXML/特性表 | — | — |
| 0x0c7b00 | 272 | UPP-AVXML/特性表 | — | — |
| 0x0c7c10 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c7c78 | 1852 | UPP-AVXML/特性表 | — | — |
| 0x0c83b4 | 356 | UPP-AVXML/特性表 | — | — |
| 0x0c8518 | 1356 | UPP-AVXML/特性表 | — | — |
| 0x0c8a64 | 1256 | UPP-AVXML/特性表 | — | — |
| 0x0c8f4c | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c8fb4 | 640 | UPP-AVXML/特性表 | — | — |
| 0x0c9234 | 288 | UPP-AVXML/特性表 | — | — |
| 0x0c9354 | 180 | UPP-AVXML/特性表 | — | — |
| 0x0c9408 | 432 | UPP-AVXML/特性表 | — | — |
| 0x0c95b8 | 104 | UPP-AVXML/特性表 | — | — |
| 0x0c9620 | 1448 | UPP-AVXML/特性表 | — | — |
| 0x0c9bc8 | 288 | UPP-AVXML/特性表 | — | — |
| 0x0c9ce8 | 236 | UPP-AVXML/特性表 | — | — |
| 0x0c9dd4 | 1024 | UPP-AVXML/特性表 | — | — |
| 0x0ca1d4 | 344 | UPP-AVXML/特性表 | — | — |
| 0x0ca32c | 332 | UPP-AVXML/特性表 | — | — |
| 0x0ca478 | 1560 | UPP-AVXML/特性表 | — | — |
| 0x0caa90 | 1128 | UPP-AVXML/特性表 | — | — |
| 0x0caef8 | 1304 | UPP-AVXML/特性表 | — | — |
| 0x0cb410 | 1788 | UPP-AVXML/特性表 | — | — |
| **UPP-AVXML** | | | | |
| 0x0cbb0c | 368 | UPP-AVXML | — | 文件:upp_av_xml_featurelist_c.c；串:upp_av_xml_featurelist_c.c；串:[av_xml] ERROR(%s:%u) |
| 0x0cbc7c | 1064 | UPP-AVXML | — | 文件:upp_av_xml_featurelist_d.c；串:upp_av_xml_featurelist_d.c；串:[av_xml] ERROR(%s:%u) |
| **UPP-AVXML/特性表** | | | | |
| 0x0cc0a4 | 96 | UPP-AVXML/特性表 | — | — |
| 0x0cc104 | 96 | UPP-AVXML/特性表 | — | — |
| 0x0cc164 | 96 | UPP-AVXML/特性表 | — | — |
| 0x0cc1c4 | 112 | UPP-AVXML/特性表 | — | — |
| 0x0cc234 | 112 | UPP-AVXML/特性表 | — | — |
| 0x0cc2a4 | 192 | UPP-AVXML/特性表 | — | — |
| 0x0cc364 | 112 | UPP-AVXML/特性表 | — | — |
| 0x0cc3d4 | 112 | UPP-AVXML/特性表 | — | — |
| 0x0cc444 | 396 | UPP-AVXML/特性表 | — | — |
| 0x0cc5d0 | 692 | UPP-AVXML/特性表 | — | — |
| 0x0cc884 | 304 | UPP-AVXML/特性表 | — | — |
| 0x0cc9b4 | 1776 | UPP-AVXML/特性表 | — | — |
| 0x0cd0a4 | 296 | UPP-AVXML/特性表 | — | — |
| 0x0cd1cc | 1296 | UPP-AVXML/特性表 | — | — |
| 0x0cd6dc | 980 | UPP-AVXML/特性表 | — | 串:http:// |
| 0x0cdab0 | 1192 | UPP-AVXML/特性表 | — | — |
| 0x0cdf58 | 752 | UPP-AVXML/特性表 | — | — |
| 0x0ce248 | 136 | UPP-AVXML/特性表 | — | — |
| 0x0ce2d0 | 108 | UPP-AVXML/特性表 | — | — |
| 0x0ce33c | 172 | UPP-AVXML/特性表 | — | — |
| 0x0ce3e8 | 2156 | UPP-AVXML/特性表 | — | — |
| 0x0cec54 | 300 | UPP-AVXML/特性表 | — | — |
| 0x0ced80 | 548 | UPP-AVXML/特性表 | — | — |
| 0x0cefa4 | 308 | UPP-AVXML/特性表 | — | — |
| 0x0cf0d8 | 172 | UPP-AVXML/特性表 | — | — |
| 0x0cf184 | 64 | UPP-AVXML/特性表 | — | — |
| 0x0cf1c4 | 1624 | UPP-AVXML/特性表 | — | — |
| 0x0cf81c | 200 | UPP-AVXML/特性表 | — | — |
| 0x0cf8e4 | 372 | UPP-AVXML/特性表 | — | — |
| 0x0cfa58 | 296 | UPP-AVXML/特性表 | — | — |
| 0x0cfb80 | 568 | UPP-AVXML/特性表 | — | — |
| 0x0cfdb8 | 320 | UPP-AVXML/特性表 | — | — |
| 0x0cfef8 | 260 | UPP-AVXML/特性表 | — | — |
| 0x0cfffc | 276 | UPP-AVXML/特性表 | — | — |
| **NCE-HTTP/描述生成(推测)** | | | | |
| 0x0d0110 | 332 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d025c | 288 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d037c | 696 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0634 | 384 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d07b4 | 392 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d093c | 256 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0a3c | 236 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0b28 | 204 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0bf4 | 396 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0d80 | 368 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d0ef0 | 404 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d1084 | 276 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d1198 | 240 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d1288 | 884 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d15fc | 696 | NCE-HTTP/描述生成(推测) | — | 串:urn:schemas-upnp-org:control-1-0；串:QueryStateVariable |
| 0x0d18b4 | 764 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d1bb0 | 952 | NCE-HTTP/描述生成(推测) | — | 串:http://%s:%d%s |
| 0x0d1f68 | 840 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d22b0 | 560 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d24e0 | 604 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d273c | 128 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d27bc | 296 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d28e4 | 208 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d29b4 | 188 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d2a70 | 224 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d2b50 | 176 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d2c00 | 288 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d2d20 | 572 | NCE-HTTP/描述生成(推测) | — | 串:http:// |
| 0x0d2f5c | 632 | NCE-HTTP/描述生成(推测) | — | 串:QueryStateVariable |
| 0x0d31d4 | 872 | NCE-HTTP/描述生成(推测) | — | 串:http:// |
| 0x0d353c | 644 | NCE-HTTP/描述生成(推测) | — | 串:http:// |
| 0x0d37c0 | 188 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d387c | 1704 | NCE-HTTP/描述生成(推测) | — | 串:<http://；串:<HTTP:// |
| 0x0d3f24 | 76 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d3f70 | 76 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d3fbc | 1796 | NCE-HTTP/描述生成(推测) | — | 串:X_Panasonic_Cam_VRec；串:X_Panasonic_Cam_PictBrst |
| 0x0d46c0 | 1596 | NCE-HTTP/描述生成(推测) | ✅ NceDeviceDescriptionSend | 串:<pana:X_AdditionalFunction>%s</pana:X_Additi；串:<pana:X_FirmVersion>%s</pana:X_FirmVersion> |
| 0x0d4cfc | 1680 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d538c | 144 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d541c | 268 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d5528 | 84 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d557c | 644 | NCE-HTTP/描述生成(推测) | — | 串:Response |
| 0x0d5800 | 328 | NCE-HTTP/描述生成(推测) | — | 串:return；串:QueryStateVariableResponse |
| 0x0d5948 | 728 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d5c20 | 120 | NCE-HTTP/描述生成(推测) | — | 串:serviceType |
| 0x0d5c98 | 180 | NCE-HTTP/描述生成(推测) | — | 串:serviceType |
| 0x0d5d4c | 244 | NCE-HTTP/描述生成(推测) | — | 串:serviceType |
| 0x0d5e40 | 1636 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d64a4 | 1364 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d69f8 | 84 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d6a4c | 76 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d6a98 | 840 | NCE-HTTP/描述生成(推测) | — | 串:<errorCode；串:</errorCode |
| 0x0d6de0 | 524 | NCE-HTTP/描述生成(推测) | — | 串:varName；串:varName |
| 0x0d6fec | 636 | NCE-HTTP/描述生成(推测) | — | 串:return；串:return |
| 0x0d7268 | 1288 | NCE-HTTP/描述生成(推测) | — | 串:property；串:property |
| 0x0d7770 | 600 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d79c8 | 584 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d7c10 | 220 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d7cec | 300 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d7e18 | 2852 | NCE-HTTP/描述生成(推测) | — | 串:xmlns: |
| 0x0d893c | 144 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d89cc | 352 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d8b2c | 388 | NCE-HTTP/描述生成(推测) | — | 串:bytes= |
| 0x0d8cb0 | 192 | NCE-HTTP/描述生成(推测) | — | 串:close |
| 0x0d8d70 | 176 | NCE-HTTP/描述生成(推测) | — | 串:getIfoFileURI.dlna.org |
| 0x0d8e20 | 344 | NCE-HTTP/描述生成(推测) | — | 串:chunked；串:identity |
| 0x0d8f78 | 220 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9054 | 172 | NCE-HTTP/描述生成(推测) | — | 串:100-continue |
| 0x0d9100 | 152 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9198 | 128 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9218 | 112 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9288 | 256 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9388 | 240 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9478 | 260 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d957c | 396 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9708 | 136 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9790 | 296 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d98b8 | 156 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0d9954 | 1752 | NCE-HTTP/描述生成(推测) | — | 串:Streaming；串:Interactive |
| 0x0da02c | 128 | NCE-HTTP/描述生成(推测) | — | — |
| 0x0da0ac | 176 | NCE-HTTP/描述生成(推测) | — | 串:MediumSize；串:SmallSize |
| 0x0da15c | 56 | NCE-HTTP/描述生成(推测) | — | — |
| **NCE-CP侧数据** | | | | |
| 0x0da194 | 352 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0da2f4 | 280 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0da40c | 1564 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0daa28 | 356 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| **NCE-数据/功能** | | | | |
| 0x0dab8c | 232 | NCE-数据/功能 | — | — |
| 0x0dac74 | 188 | NCE-数据/功能 | — | — |
| **NCE-CP侧数据** | | | | |
| 0x0dad30 | 932 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0db0d4 | 636 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0db350 | 728 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0db628 | 636 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| **NCE-数据/功能** | | | | |
| 0x0db8a4 | 28 | NCE-数据/功能 | — | — |
| 0x0db8c0 | 140 | NCE-数据/功能 | — | — |
| 0x0db94c | 28 | NCE-数据/功能 | — | — |
| **NCE-CP侧数据** | | | | |
| 0x0db968 | 648 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0dbbf0 | 580 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0dbe34 | 588 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0dc080 | 504 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| 0x0dc278 | 472 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| **NCE-数据/功能** | | | | |
| 0x0dc450 | 136 | NCE-数据/功能 | — | — |
| 0x0dc4d8 | 112 | NCE-数据/功能 | — | — |
| **NCE-CP侧数据** | | | | |
| 0x0dc548 | 868 | NCE-CP侧数据 | — | 文件:nce_upnp_c_data.c；串:nce_upnp_c_data.c；串:nce_upnp_c_data.c |
| **NCE-设备侧数据** | | | | |
| 0x0dc8ac | 348 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0dca08 | 568 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0dcc40 | 276 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0dcd54 | 3868 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0ddc70 | 416 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| **NCE-数据/功能** | | | | |
| 0x0dde10 | 144 | NCE-数据/功能 | ✅ NceDevInfoRefer | — |
| **NCE-设备侧数据** | | | | |
| 0x0ddea0 | 148 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:Limit Over |
| **NCE-数据/功能** | | | | |
| 0x0ddf34 | 212 | NCE-数据/功能 | — | — |
| **NCE-设备侧数据** | | | | |
| 0x0de008 | 1976 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0de7c0 | 860 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0deb1c | 1012 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0def10 | 908 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| **NCE-数据/功能** | | | | |
| 0x0df29c | 28 | NCE-数据/功能 | — | — |
| **NCE-设备侧数据** | | | | |
| 0x0df2b8 | 568 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| 0x0df4f0 | 468 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| **NCE-数据/功能** | | | | |
| 0x0df6c4 | 116 | NCE-数据/功能 | — | — |
| 0x0df738 | 92 | NCE-数据/功能 | — | — |
| **NCE-设备侧数据** | | | | |
| 0x0df794 | 1108 | NCE-设备侧数据 | — | 文件:nce_upnp_d_data.c；串:nce_upnp_d_data.c；串:nce_upnp_d_data.c |
| **NCE-功能** | | | | |
| 0x0dfbe8 | 784 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c；串:nce_upnp_func.c |
| 0x0dfef8 | 540 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c；串:nce_upnp_que_send ret[%d] |
| 0x0e0114 | 2392 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c；串:nce_upnp_func.c |
| 0x0e0a6c | 1052 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c |
| 0x0e0e88 | 616 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c；串:239.255.255.250 |
| **NCE-数据/功能** | | | | |
| 0x0e10f0 | 108 | NCE-数据/功能 | — | — |
| **NCE-功能** | | | | |
| 0x0e115c | 696 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c；串:nce_upnp_func.c |
| 0x0e1414 | 792 | NCE-功能 | — | 文件:nce_upnp_func.c；串:nce_upnp_func.c |
| **NCE-数据/功能** | | | | |
| 0x0e172c | 1152 | NCE-数据/功能 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:urn:schemas-upnp-org:service:ContentDirector |
| 0x0e1bac | 684 | NCE-数据/功能 | — | 串:PlayResponse；串:StopResponse |
| 0x0e1e58 | 84 | NCE-数据/功能 | — | — |
| 0x0e1eac | 84 | NCE-数据/功能 | — | — |
| 0x0e1f00 | 2208 | NCE-数据/功能 | — | 串:Track；串:TrackDuration |
| 0x0e27a0 | 1396 | NCE-数据/功能 | — | 串:CurrentTransportState；串:STOPPED |
| 0x0e2d14 | 84 | NCE-数据/功能 | — | — |
| 0x0e2d68 | 84 | NCE-数据/功能 | — | — |
| 0x0e2dbc | 108 | NCE-数据/功能 | — | — |
| 0x0e2e28 | 84 | NCE-数据/功能 | — | — |
| 0x0e2e7c | 84 | NCE-数据/功能 | — | — |
| 0x0e2ed0 | 84 | NCE-数据/功能 | — | — |
| 0x0e2f24 | 1172 | NCE-数据/功能 | — | 串:GetSearchCapabilitiesResponse；串:GetSortCapabilitiesResponse |
| 0x0e33b8 | 1484 | NCE-数据/功能 | — | 串:Result；串:NumberReturned |
| 0x0e3984 | 736 | NCE-数据/功能 | — | 串:ObjectID；串:Result |
| 0x0e3c64 | 72 | NCE-数据/功能 | — | — |
| 0x0e3cac | 72 | NCE-数据/功能 | — | — |
| 0x0e3cf4 | 96 | NCE-数据/功能 | — | — |
| 0x0e3d54 | 72 | NCE-数据/功能 | — | — |
| 0x0e3d9c | 300 | NCE-数据/功能 | — | 串:FeatureList |
| 0x0e3ec8 | 264 | NCE-数据/功能 | — | 串:SearchCaps |
| 0x0e3fd0 | 300 | NCE-数据/功能 | — | 串:ResetToken |
| 0x0e40fc | 264 | NCE-数据/功能 | — | 串:SortCaps |
| 0x0e4204 | 224 | NCE-数据/功能 | — | — |
| 0x0e42e4 | 72 | NCE-数据/功能 | — | — |
| 0x0e432c | 72 | NCE-数据/功能 | — | — |
| 0x0e4374 | 1416 | NCE-数据/功能 | — | 串:Result；串:NumberReturned |
| 0x0e48fc | 72 | NCE-数据/功能 | — | — |
| 0x0e4944 | 96 | NCE-数据/功能 | — | — |
| 0x0e49a4 | 324 | NCE-数据/功能 | — | 串:SupportedUploadProfiles |
| 0x0e4ae8 | 184 | NCE-数据/功能 | — | — |
| 0x0e4ba0 | 2932 | NCE-数据/功能 | — | 串:X_p87WebAlbumNumber；串:X_p87WebAlbumInfoCommon |
| 0x0e5714 | 272 | NCE-数据/功能 | — | 串:GetProtocolInfoResponse；串:GetCurrentConnectionIDsResponse |
| 0x0e5824 | 240 | NCE-数据/功能 | — | 串:ConnectionIDs |
| 0x0e5914 | 2528 | NCE-数据/功能 | — | 串:RcsID；串:AVTransportID |
| 0x0e62f4 | 808 | NCE-数据/功能 | — | 串:Source |
| 0x0e661c | 700 | NCE-数据/功能 | — | 串:=JPEG_SM；串:=JPEG_MED |
| 0x0e68d8 | 144 | NCE-数据/功能 | — | 串:ConnectionRequestResponse |
| 0x0e6968 | 644 | NCE-数据/功能 | — | 串:RequestResult；串:ACCEPT |
| 0x0e6bec | 968 | NCE-数据/功能 | — | — |
| 0x0e6fb4 | 464 | NCE-数据/功能 | — | — |
| 0x0e7184 | 460 | NCE-数据/功能 | — | — |
| 0x0e7350 | 168 | NCE-数据/功能 | — | 串:TransferIDs；串:SystemUpdateID |
| 0x0e73f8 | 160 | NCE-数据/功能 | — | 串:SourceProtocolInfo；串:SinkProtocolInfo |
| 0x0e7498 | 124 | NCE-数据/功能 | — | — |
| 0x0e7514 | 260 | NCE-数据/功能 | — | — |
| 0x0e7618 | 240 | NCE-数据/功能 | — | — |
| 0x0e7708 | 140 | NCE-数据/功能 | — | — |
| 0x0e7794 | 384 | NCE-数据/功能 | — | 串:GetGenericPortMappingEntryResponse；串:GetSpecificPortMappingEntryResponse |
| 0x0e7914 | 84 | NCE-数据/功能 | — | — |
| 0x0e7968 | 84 | NCE-数据/功能 | — | — |
| 0x0e79bc | 404 | NCE-数据/功能 | — | 串:NewExternalIPAddress |
| 0x0e7b50 | 2304 | NCE-数据/功能 | — | 串:[UPnP] Upp_Av_cp_rcv_igd_getgenericportmappi；串:[UPnP] Upp_Av_cp_rcv_igd_getgenericportmappi |
| 0x0e8450 | 1580 | NCE-数据/功能 | — | 串:[UPnP] Upp_Av_cp_rcv_igd_getspecificportmapp；串:[UPnP] Upp_Av_cp_rcv_igd_getspecificportmapp |
| 0x0e8a7c | 1304 | NCE-数据/功能 | — | 串:urn:schemas-upnp-org:service:ContentDirector；串:urn:schemas-upnp-org:service:ConnectionManag |
| 0x0e8f94 | 40 | NCE-数据/功能 | — | — |
| 0x0e8fbc | 1980 | NCE-数据/功能 | — | 串:GetSearchCapabilities；串:GetSortCapabilities |
| 0x0e9778 | 3640 | NCE-数据/功能 | — | 串:ObjectID；串:BrowseFlag |
| 0x0ea5b0 | 1084 | NCE-数据/功能 | — | 串:ContainerID；串:Elements |
| 0x0ea9ec | 40 | NCE-数据/功能 | — | — |
| 0x0eaa14 | 40 | NCE-数据/功能 | — | — |
| 0x0eaa3c | 308 | NCE-数据/功能 | — | 串:ObjectID |
| 0x0eab70 | 40 | NCE-数据/功能 | — | — |
| 0x0eab98 | 120 | NCE-数据/功能 | — | — |
| 0x0eac10 | 120 | NCE-数据/功能 | — | — |
| 0x0eac88 | 120 | NCE-数据/功能 | — | — |
| 0x0ead00 | 120 | NCE-数据/功能 | — | — |
| 0x0ead78 | 120 | NCE-数据/功能 | — | — |
| 0x0eadf0 | 40 | NCE-数据/功能 | — | — |
| 0x0eae18 | 40 | NCE-数据/功能 | — | — |
| 0x0eae40 | 1996 | NCE-数据/功能 | — | 串:ContainerID；串:SearchCriteria |
| 0x0eb60c | 40 | NCE-数据/功能 | — | — |
| 0x0eb634 | 1140 | NCE-数据/功能 | — | 串:ObjectID；串:CurrentTagValue |
| 0x0ebaa8 | 640 | NCE-数据/功能 | — | 串:GetProtocolInfo；串:GetCurrentConnectionIDs |
| 0x0ebd28 | 120 | NCE-数据/功能 | — | — |
| 0x0ebda0 | 352 | NCE-数据/功能 | — | 串:ConnectionID |
| 0x0ebf00 | 120 | NCE-数据/功能 | — | — |
| **UPP-AVXML** | | | | |
| 0x0ebf78 | 248 | UPP-AVXML | — | 文件:upp_av_xml_common.c；串:[av_xml] ERROR(%s:%u)；串:upp_av_xml_common.c |
| 0x0ec070 | 604 | UPP-AVXML | — | 文件:upp_av_xml_common.c；串:upp_av_xml_common.c；串:[av_xml] ERROR(%s:%u) |
| **UPP-AVXML/工具** | | | | |
| 0x0ec2cc | 192 | UPP-AVXML/工具 | — | — |
| 0x0ec38c | 516 | UPP-AVXML/工具 | — | — |
| 0x0ec590 | 264 | UPP-AVXML/工具 | — | — |
| 0x0ec698 | 472 | UPP-AVXML/工具 | — | — |
| 0x0ec870 | 1400 | UPP-AVXML/工具 | — | 串:%02u-%02u；串:%04u-%02u-%02u |
| 0x0ecde8 | 308 | UPP-AVXML/工具 | — | — |
| 0x0ecf1c | 2236 | UPP-AVXML/工具 | — | — |
| 0x0ed7d8 | 668 | UPP-AVXML/工具 | — | 串:%s=%s |
| 0x0eda74 | 2700 | UPP-AVXML/工具 | — | 串:</%s>；串:%s/%s%s |
| 0x0ee500 | 128 | UPP-AVXML/工具 | — | — |
| 0x0ee580 | 168 | UPP-AVXML/工具 | — | — |
| 0x0ee628 | 1148 | UPP-AVXML/工具 | — | — |
| 0x0eeaa4 | 700 | UPP-AVXML/工具 | — | 串:ersion |
| 0x0eed60 | 164 | UPP-AVXML/工具 | — | — |
| **NCE-CP侧GENA** | | | | |
| 0x0eee04 | 2564 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:CONTENT-TYPE:；串:HOST: |
| 0x0ef808 | 3460 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:TIMEOUT:；串:SERVER: |
| 0x0f058c | 3284 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:TIMEOUT:；串:nce_upnp_c_gena.c |
| 0x0f1260 | 1164 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c |
| 0x0f16ec | 1596 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c |
| 0x0f1d28 | 448 | NCE-CP侧GENA | — | 文件:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c；串:nce_upnp_c_gena.c |
| **NCE-CP侧HTTP** | | | | |
| 0x0f1ee8 | 608 | NCE-CP侧HTTP | — | 文件:nce_upnp_c_http.c；串:CONTENT-LANGUAGE:；串:X-PANASONIC-Registration: |
| **NCE-CP侧SOAP** | | | | |
| 0x0f2148 | 664 | NCE-CP侧SOAP | — | 文件:nce_upnp_c_soap.c；串:SERVER:；串:CONTENT-TYPE: |
| **NCE-设备侧GENA** | | | | |
| 0x0f23e0 | 320 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:nce_upnp_d_gena.c；串:nce_upnp_d_gena.c |
| 0x0f2520 | 176 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:nce_upnp_d_gena.c；串:uuid:4D454931-%04x-1000-8000-%s |
| **NCE-CP/设备侧** | | | | |
| 0x0f25d0 | 68 | NCE-CP/设备侧 | — | — |
| **NCE-设备侧GENA** | | | | |
| 0x0f2614 | 304 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:nce_upnp_d_gena.c；串:nce_upnp_d_gena.c |
| 0x0f2744 | 10060 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:CALLBACK:；串:TIMEOUT: |
| 0x0f4e90 | 4208 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:TIMEOUT:；串:HOST: |
| 0x0f5f00 | 2908 | NCE-设备侧GENA | — | 文件:nce_upnp_d_gena.c；串:HOST:；串:CALLBACK: |
| **NCE-设备侧HTTP** | | | | |
| 0x0f6a5c | 1332 | NCE-设备侧HTTP | — | 文件:nce_upnp_d_http.c；串:ACCEPT-LANGUAGE:；串:HOST: |
| **NCE-设备侧SOAP** | | | | |
| 0x0f6f90 | 3448 | NCE-设备侧SOAP | ✅ NceDSoapRequestHandler | 文件:nce_upnp_d_soap.c；串:SOAPACTION:；串:CONTENT-TYPE: |
| **NCE-CP/设备侧** | | | | |
| 0x0f7d08 | 188 | NCE-CP/设备侧 | — | — |
| 0x0f7dc4 | 980 | NCE-CP/设备侧 | — | — |
| 0x0f8198 | 292 | NCE-CP/设备侧 | — | — |
| 0x0f82bc | 280 | NCE-CP/设备侧 | — | — |
| 0x0f83d4 | 696 | NCE-CP/设备侧 | — | — |
| 0x0f868c | 12964 | NCE-CP/设备侧 | — | — |
| 0x0fb930 | 480 | NCE-CP/设备侧 | — | — |
| 0x0fbb10 | 140 | NCE-CP/设备侧 | — | — |
| 0x0fbb9c | 404 | NCE-CP/设备侧 | — | — |
| 0x0fbd30 | 128 | NCE-CP/设备侧 | — | — |
| 0x0fbdb0 | 136 | NCE-CP/设备侧 | — | — |
| 0x0fbe38 | 28 | NCE-CP/设备侧 | — | — |
| 0x0fbe54 | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbe68 | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbe7c | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbe90 | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbea4 | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbeb8 | 20 | NCE-CP/设备侧 | — | — |
| 0x0fbecc | 84 | NCE-CP/设备侧 | — | — |
| 0x0fbf20 | 76 | NCE-CP/设备侧 | — | — |
| 0x0fbf6c | 60 | NCE-CP/设备侧 | — | — |
| 0x0fbfa8 | 60 | NCE-CP/设备侧 | — | — |
| 0x0fbfe4 | 880 | NCE-CP/设备侧 | — | — |
| 0x0fc354 | 784 | NCE-CP/设备侧 | — | — |
| 0x0fc664 | 0 | NCE-CP/设备侧 | — | — |
