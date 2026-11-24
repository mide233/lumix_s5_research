# transfer/ —— 网络传输守护重建（ptpip + lvdp）

> 来源：`output/decompiled/ptpip/`（202 函数）与 `output/decompiled/lvdp/`（242 函数），
> 原始二进制 `output/decrypted_extracted/rootfs2/usr/pvc/bin/{ptpip,lvdp}`（V29）。
> 重建产物：`ptpip.c`（协议骨架+代表 handler+清点表）、`lvdp.c`（同规格）。
> 每个 FUN_ 重命名均有二进制内嵌调试字符串、.symtab 残留符号或 psm 侧权威类型名表支撑；
> 推断处一律标 NOTE(推测)。

## 一句话职责

- **ptpip**：对 App/PC 监听 **TCP 15740** 跑松下方言版 PTP/IP（图片传输/连线拍摄协商），
  对内经 `/tmp/unix_sockstream_ptpip` 与 psm 交换 0x1e8 定长消息，大块数据走 libpvc 共享内存。
- **lvdp**：**LiveView Data Path** —— 把机身 liveview MJPEG/音频按 PTS 节拍以 UDP 自定义
  分片协议推给 App，反向收 App 的 PTS 同步/探活/选帧包，管理 /dev/mem 物理环形缓冲。

## 核心发现

### ptpip
1. **端口与三 socket 模型**：TCP 15740（IANA PTP/IP 标准端口）；客户端三次连接按
   Init 包类型分化为命令/事件/数据 socket（`gPtpipConMng[0]=命令连接、[1]=事件连接`，
   每项 0x184B，符号表 size 残缺仅 388，与 grComBuf 符号地址重叠，以代码行为准）。
2. **松下包类型方言**（gPtpFuncTable 实测，与标准差异显著）：
   入站 1=InitCmdReq、3=InitEvtReq、**6=OperationReq**（标准7）、9=数据开始、10=数据分片、
   11=事务中止、**12=数据末片**（标准13）、**13=ProbeReq**（标准14）、14=ProbeRes；
   出站 2=InitCmdAck、4=InitEvtAck、**5=InitData（相机→客户端！）**、**7=OperationRes**、
   **8=Event**（标准9）、9=StartData、10=Data、12=EndData、13=ProbeReq(相机主动探活)、
   14=ProbeRes。
3. **GUID 协商松下差异**：InitCmdReq 包尾多 4 字节版本字段（+0x68，须 <0x10000）；
   GUID 仅"占位成功即接受"，无唯一性校验；InitEvtReq 只比对 GUID 首字与命令连接一致。
   事件订阅 = InitEvtReq 处理尾部 rcvCond 握手 + `gPtpipStatusByPTP=4`。
4. **对 psm 的 13 API + 12 RPC**：ptpip→psm 0x0c..0x18 十三个等长函数
   （session_req/operation_req/…/newwork_fail，函数名内嵌字符串实证）；
   psm→ptpip 0x00..0x0b+0x19（[API]Start_Req/Stop_Req/Send_Session_Res/Send_Res/
   Send_Data/Send_Event/Send_Probe_Req/Recv_Req/Recv_Data/Stop_Compulsorily/
   Del_Resource/重连通知）。
5. **线程模型**：main（select 路由）+ funccall 线程（RPC 分发，pairA）+
   ptpip_recv_task（TCP 收）+ ptpip_send_task（TX 类分发，gPtpFuncTable[类号+0xf]）；
   同步通道 0/1/2 由 ptpip_alloc_cbsockid 分配（2 号为"忙时退化"通道）。

### lvdp
1. **身份判定**：`/mq_jpeg`、`/mq_audio`、"/dev/mem"、RingBuf/Wp/Rp/PTS 字符串 +
   psm 侧 0x60xx 官方类型名表（psm FUN_00030d48）联合实证 = liveview 推流守护。
2. **消息类型全表**（psm 权威名）：0x6012 CIRCUIT_OPEN、0x6013 CIRCUIT_CLOSE、
   0x6014 NOTIFY_JPG、0x6015 NOTIFY_AUD、0x6016 JPEG_INFO、0x6017 AUDIO_INFO、
   0x6018 CLEAR_AV_INFO、0x601f START_SPEAKS、0x6020 STOP_SPEAKS、0x6021 SEND_KEEPALIVE、
   0x6027 NETRCV_INFO、0x6029 MISSING_KEEPALIVE、0x602d ABORT_SPEAK、0x6031 NETRCV_FREE、
   0x6042 NOTIFY_MYPORT。
3. **六通道表**（.data 0x2a250+，0x20B/项）：active 字节、App 视频端口、App ip[16]、
   App 音频端口、本地 fd；1..3=媒体 UDP、4/5=探活 UDP；0x6021 每 5s 发 2 字节探活，
   60s 无应答 → 0x6029 MISSING_KEEPALIVE。
4. **推流协议**：MJPEG 0x30B 头（MAC+PTS+seq+媒体参数，大端）、AV/音频 0x38B 头
   （0x61 类型 + 0x6016 电路参数）；单包 payload 上限 0xffe3；PTS 步进 900（90kHz 单位）。
   App 反向包：PTS 同步（首包建基准）、停止（0x38B）、`'!'` 选帧请求（按 PTS 区间回看）。
5. **三线程**：audio_streamer（mq_audio 消费→分片直发）、keepalive_monitor（5s 周期）、
   wp_notify（300ms 周期把环形缓冲 Wp 以 0xf006 直报 psm，退出打印
   "LvdpThd_WpNotify End!!!!!!!"）。工作线程→main 走
   `/tmp/unix_sockstream_lvdp_inside`（一包一连接）。

## 文件/函数清单

### ptpip.c（代表函数，全表见文末清点表）
| 重建名 | VA | 语义 |
|---|---|---|
| ptpip_main | 0x11094 | unix 连 psm + socketpair×3 + select 路由 |
| ptpip_funccall_thread | 0x125a0 | psm→ptpip RPC 分发（类型 0..0xb,0x19） |
| ptpip_recv_task | 0x169ac | TCP 15740 accept + gPtpFuncTable RX 分发 |
| ptpip_send_task | 0x18368 | TX 类分发 gPtpFuncTable[类号+0xf] |
| rx_init_cmd_req | 0x16dc8 | GUID+名称+版本协商（松下差异点） |
| rx_init_evt_req | 0x16f64 | 事件 socket 登记 + 订阅握手 |
| rx_operation_req | 0x171a0 | {opcode,tid,params≤5} → psm operation_req |
| rx_data_chunk / rx_data_end | 0x17544/0x17a0c | 入站数据分片写入 pvc 缓冲+流控握手 |
| stage_packet | 0x1420c | conMng 待发包暂存（类 1/3/5/7/9/0xf） |
| ptpip_notify_psm | 0x149bc | 事件码→gPtpipCBFunc 桥接 |
| ptpip_set_netevt | 0x11a68 | 出站消息打包（含共享地址→物理翻译） |

### lvdp.c（代表函数，全表见文末清点表）
| 重建名 | VA | 语义 |
|---|---|---|
| lvdp_main | 0x113b8 | psm+inside+6 通道 select 路由 |
| dispatcher | 0x13dc0 | 0x60xx 全类型 RPC 分发 |
| circuit_open | 0x1372c | 0x6012 建 UDP 通道/探活线程 |
| audio_streamer | 0x140b0 | mq_audio 消费 + 0x38B 头分片直发 |
| keepalive_monitor | 0x18ff0 | 5s/60s 探活监测 |
| wp_notify_thread | 0x1920c | 300ms Wp 推进 + 0xf006 上报 |
| ring_attach / ring_step_notify | 0x120dc/0x124e4 | /dev/mem 环形映射 / Wp 节拍上报 |
| app_ctrl_recv | 0x12248 | App PTS 同步/停止包状态机 |
| app_frame_request_recv | 0x189d8 | `'!'` 选帧请求 → 0x10000 通知 |
| mjpeg_header_build / av_header_build | 0x18020/0x1818c | 0x30B/0x38B 出站头 |
| udp_two_part_send | 0x13318 | 头+payload 两段 send（含 MYPORT 上报） |

## 数据结构

- `ptpip_msg_t`（0x1e8，ptpip 族）：+0x00=0x39 头、+0x04 应答标志、+0x08 通道号、
  **+0x10 类型**、+0x14.. 参数区。
- `lvdp_msg_t`（0x1e8，lvdp 族）：**+0x00 类型**、+0x04 kind、+0x08 id、+0x0c result、
  +0x10 通道/media_id、+0x14 端口/长度。
- `ptpip_conmng_t`（0x184×2）：cmd_fd/evt_fd/session_id/state/双 tid/待发类/探活状态/
  会话副本(0xd0)/OperationRes 参数(0x14c)/数据相位(0x16c)。
- `lvdp_channel_t`（0x20×6）：active、video_port、ip[16]、audio_port、fd。
- `lvdp_ring_t`（0x50）：state、buf 顶/大小、devmem_fd、锁、start_pts(+0x34)、
  timeout_pts(+0x38)、last_wp(+0x3c)、last_notify_wp(+0x44)、rcv_start_offset(+0x48)。
- `reply_node_t`（0x1f8，ptpip/lvdp/linuxutil 三处同款）：dst_fd、0x1e8 副本、next@+0x1f0。

## 【自定义固件开发要点】

1. **替换 ptpip 即可私有化 PTP/IP 服务端**：15740 端口协商无鉴权，且 GUID 不校验唯一性；
   自定义客户端只需按上表方言发 type1（含 +0x68 版本字段）→ type3 → type6 操作包。
   想让 S5 变成"被控像机"，模拟 psm 的 12 个 RPC（0x00..0x0b）即完全接管 ptpip。
2. **liveview 流可被第三方消费**：lvdp 的 UDP 分片协议完全无加密；知道 App ip:port
   （0x6012 登记进通道表）即可复用 0x6014/0x6015 推流路径；反之在环形缓冲上挂钩
   `/dev/mem` 映射点（ring_attach 传入的物理地址）就能拿到无水印 MJPEG 帧序列。
3. **视频侧载通道**：ptpip 的入站数据分片（type 10/12）写入 psm 登记的 pvc 缓冲
   （Recv_Data RPC）—— 这是 SendObject 上传的完整通路，可用来做"往相机送文件"的自定义协议。
4. **杀线程不影响系统**：ptpip 的 Del_Resource / lvdp 的 CIRCUIT_CLOSE 都会干净拆线程、
   关 socket、销锁；net 父进程无 watchdog，替换守护后不会被拉起。
5. **复用现成基建**：0x1f8 回执链表、0x1e8 消息、select 路由骨架在 ptpip/lvdp/linuxutil
   三处同构——写自定义守护直接抄这套形态即可与 psm 生态互通。
6. **注意两族消息布局差异**：ptpip 类型在 +0x10、lvdp/linuxutil 类型在 +0x00——
   混用会静默走 default 分支（返回 1 不处理）。
