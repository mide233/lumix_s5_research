# src/psm/ — psm/cam.fcgi 遥控 API 协议面重建

> 对象：Panasonic LUMIX DC-S5 官方 V29 固件 `rootfs2/usr/pvc/bin/psm`
> （475844B stripped ELF，Ghidra 反编译 1059 函数）+
> `rootfs1/etc/www/cam.fcgi`（10616B，85 函数）。
> 权威输入：`notes/RE_PSM_CGI.md`（全链拓扑/边界审计/0x4EF50 判负翻案），
> `output/decompiled/{psm,cam_fcgi}/`，`analysis/psm_type_table.json`。
> 本目录为"接近原开发者源码"的注释重建，供后续自定义固件开发。

## 一句话职责

psm = 相机无线遥控的**全量后端**：把 lighttpd→cam.fcgi 送来的 488B AF_UNIX
消息（`/tmp/unix_sockstream_psm_cgi`）翻译成对主控固件的内部命令，再把
应答回写成 HTTP 客户端可见的 XML —— 238 类设置/遥控/内容 API 的总线。

## 核心发现

1. **238 类型全量遥控 API（主线价值）**：`mode` 28 项 + CGI `type` 236 项
   两级分发，覆盖设置读写（getsetting/setsetting）、状态/信息
   （getstate/getinfo 12 面）、快门变焦遥控（camcmd 194 动词）、云台、
   回放、内容上传（POST/shm 链）——官方 app 能做的，HTTP 客户端都能做。
2. **协议帧全解**：488B(0x1E8) 双向固定帧；请求 `evt=0x6000/0x601e` +
   `IP@+0x10 + boundary@+0x64 + CONTENT_LENGTH 指针@+0xB0 + 查询串@+0xB8`；
   应答 `resp_type@+0x10`（0 内联 <449B / 1 SysV shm / 3 X-LIGHTTPD-send-file）；
   响应体自带 `Content-Type: text/xml` FCGI 头。
3. **边界实测良好（notes 权威 + 本轮复检）**：解析原语 `PsmCgi_GetQueryString`
   "先写后查"、写满即停；唯一边角 = 值恰好写满不补 NUL，且
   `PsmCmd_SetupSetsettingClock` 在 `value+0x7F` 强制 NUL（设计者自觉防线）。
   g1 通用通道（~110 type）纯 strcmp 序号匹配、零内存写。cam.fcgi 全层
   PASS（REMOTE_ADDR<16B、QUERY<192B、boundary≤71B、分片上限由 psm 给出）。
4. **两张 type 表是两个命名空间**：CGI type 表(236 项@0x6D4F4，码≤0x11C)与
   NetType 表(238 项@0x62160，码≤0xED+值词表)同名不同码（iso: 0xCD vs 150）。
   ⚠ `analysis/psm_type_table.json` 的 `idx` 与 NetType 码**反向**（=237-码）。
5. **0x4EF50 判负确认**：内部菜单 XML 生成器，输入三重受控（硬编码 id/
   .data 常量/有界查表），非 HTTP 可达——旧"远程溢出"路线作废（notes §5）。
6. **异步应答模型**：CGI handler → 0x3E0 evtpack（packtype+参数+回调）→
   内部 socket 池索引 0 → 主控应答按（evt,流水号）回配 → 回调产 XML →
   488B 帧写回 CGI socket。POST 链 = 0x601e 逐片索取 shm（delcmd 用
   key 0xD/61444B 专用大缓冲），读完再发 0x6000 收最终应答。

## 文件 / 函数清单

| 文件 | 内容 | 关键函数（VA → 语义名） |
|---|---|---|
| `psm_protocol.c` | 488B 帧结构、三张权威表、epoll 服务端、0x6000/0x601e 双入口、mode 两级分发全文、参数解析原语、应答回写通路 | 0x3A3F4 `psm_evt_request`；0x6000 分支 `psm_evt_cgi_request`；0x601E 分支 `psm_evt_getshmid_cgi_request`；0x36C9C `psm_cgi_get_mode`；0x37304 `psm_cgi_get_type`；0x36B2C `psm_cgi_get_query_string`；0x3718C/0x37248 `…_get_value(2)_string`；0x3707C/0x36F28 `…_get_value(2)`；0x303C8 `psm_com_cgi_query2nettype`；0x30524 `…query2nettypevalue`；0x30348 `psm_nettype_value_get`；0x301EC `psm_com_cgi_send_error`；0x16B04/0x16BFC `psm_create/send_reply_msg_to_cgi`；0x44B70 `psm_req_sndqueue_add`；0x327E0 `psm_com_unix_socket_recv`；0x12B68 `psm_main` |
| `cam_fcgi.c` | 前端全链：FCGI 环境解析、URL 解码、488B 组帧、AF_UNIX 往返、POST shm 分片泵、应答三形态回写 | 0x10ABC `main`；0x11C74 `cam_fcgi_request_init`；0x11E78 `cam_fcgi_post_init`；0x11DB8 `cam_fcgi_parse_boundary`；0x119F4 `cam_fcgi_post_pump_chunk`；0x1197C `cam_fcgi_send_error_xml`；0x11518 `cam_fcgi_write_response`；0x11354 `cam_fcgi_socket_open` |
| `psm_handlers.c` | evtpack 异步基建 + get/set/遥控代表 handler 全文 + **236 type 全量清点表**（地址/语义名/type 值/一句话/边界状态） | 0x44ADC/0x44808/0x44750/0x44934 evtpack 四件套；0x1BEC0 `psm_cmd_getsetting`；0x1BA98 `…_reply`；0x1C5E8/0x1C6C8/0x1C3E0 `psm_cmd_getstate(_keepalive/_reply)`；0x286FC `psm_cmd_setsetting`；0x2961C `…_with_value2`；0x2BC50 `psm_cmd_setup_setsetting`；0x2C36C `…_setsetting_clock`；0x2B698 `…_wb_semipro`；0x2B518 `…_liveviewinfo`；0x134C0 `psm_cmd_camcmd`；0x2CB9C/0x2D0E0 start/stopstream；0x2CE24 `getlvsrcport`；0x2B38C `picmate_account` |
| `psm_api_reference.md` | 面向遥控客户端：mode 矩阵、两级 type 模型、GET/POST 语义、错误词表、访问控制、探测纪律、value/NetType 词表 | — |

> 1059 函数中仅 CGI 协议骨架/分发器/代表 handler 全文重建（策展规则）；
> 其余（DLNA/PTPIP/LiveView/Overnat 等内部事件面）不在本模块范围。

## 数据结构（重建定义，`psm_protocol.c §1/§2`）

- `psm_cgi_request_t`（488B）：`evt@0x00=0x6000/0x601e`、`type@0x04=0`、
  `req_id@0x08=0`、`remote_addr@0x10(≤15B+NUL)`、`boundary@0x64`、
  `content_len_ptr@0xB0`、`query@0xB8(源≤192B，psm 在 +0x1DA 强制 NUL)`。
- `psm_cgi_response_t`（同帧复用）：`type@0x04=1`、`result@0x0C`、
  `resp_type@0x10`、`len/filename@0x14`、`内联数据/shm_id@0x18`；
  内联阈值 0x1C1（<449B 内联，否则 shm）。
- `psm_name_code_t`：`{u32 value; const char *name}`——mode 表 28 项@0x6CD6C
  （**无 mode 8**）、CGI type 表 236 项@0x6D4F4、value 表 194 项@0x6CEA4、
  value2 表 311 项@0x6C370。
- `psm_nettype_desc_t`（12B）：`{name, vals, nvals}`×238@0x62160——
  NetType 命名空间 + 值词表（json idx 反向警告！）。
- `psm_evtpack_t`（0x3E0）：请求上下文 488B + 内部消息 488B
  （packtype@+0x1E8、流水号@+0x1F0、参数区@+0x1F8..0x3CC）+
  回调@+0x3D0/+0x3D4 + cgi_sock@+0x3D8 + 链表@+0x3DC。
- `psm_sock_module_t`（0x2C）×11@0x92BB8：psm 全部 AF_UNIX 服务/客户端
  （cgi/backlog 5 → epoll 收包回调 0x5BF88 → `PsmEvt_Request`）。

## 【自定义固件开发要点】

1. **可扩展面**：整条 238 类型 API 都可无 lighttpg 复用——侧载二进制直连
   `/tmp/unix_sockstream_psm_cgi`（AF_UNIX+SOCK_STREAM，connect 后
   488B 一发一收，帧布局照 `psm_protocol.c §1`；`ip="127.0.0.1"` 可越过
   配对闸）。也可仿 cam.fcgi 挂 FCGI 复用 lighttpd 网络栈（`cam_fcgi.c`
   即完整参考实现）。psm 侧 epoll 模块表 0x92BB8 表明新增同类 socket
   服务是官方原生扩展点。
2. **只读探测纪律（getinfo-getstate 优先）**：第一轮全部用
   `mode=getstate`（2s 超时、高频轮询安全）→ `mode=getinfo`
   （capability/lens/camsetting）→ `mode=getsetting&type=<名>`；
   验证协议模型后再碰 set/camcmd。g1 通用设置通道纯 strcmp 匹配无内存写，
   写坏也只回 `err_param`，是安全的协议训练场。
3. **0x4EF50 判负记录**：FUN_0004EF50 是内部菜单 XML `<item>` 生成器，
   第一层虽有对 .bss 的无界 sprintf/strcat，但输入三重受控（硬编码菜单
   id、.data 选项常量、FUN_00030348 有界查表）→ **内部状态驱动、非
   HTTP 输入可达**。不要再按旧 P1 路线投入；装机版对拍列为低优先待办。
4. **已知边界审计结论**：CGI 解析链实测良好（唯一边角=
   `PsmCgi_GetQueryString` return-2 不补 NUL，唯一已知防线=
   `SetupSetsettingClock +0x7F` 强制 NUL）；剩余未闭环项 =
   ① POST multipart 解析器（psm 侧，senddata 1200 行）② 未抽查的
   ~200 个专属 handler（模式统一：数值转换+定长包，未见字符串拼接，
   风险低）③ psm 侧 X-Sendfile 应答的生产点未逐行定位（消费端已核实）。
   fuzz 前先补 ①②③。
5. **开发顺序建议**：先用 curl 走通 §探测纪律（psm_api_reference.md §9），
   再写自定义客户端（照 psm_api_reference.md mode/type/value 矩阵），
   最后才考虑侧载通道复用（要点 1）——协议面已全部离线可验证。

## 附注

- 重建中推断性内容一律标 `NOTE(推测)`；`DAT_000285C0/0x2B984/0x1C544 等
  回调指针` Ghidra 未建函数，按同构推断为"读应答 result → ok/err XML"
  的薄回调。
- `analysis/psm_type_table.json`（238 项词表）与本目录二进制 dump 交叉
  对拍一致，唯 `idx` 方向反向（NetType 码 = 237 - idx）。
