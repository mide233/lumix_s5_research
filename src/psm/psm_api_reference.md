# psm 遥控 API 参考（面向自定义客户端开发）

> 对象：Panasonic LUMIX DC-S5 官方 V29 固件 `psm`（rootfs2/usr/pvc/bin/psm）+
> `cam.fcgi`（rootfs1/etc/www/cam.fcgi）。
> 逆向依据：`notes/RE_PSM_CGI.md`（权威）、`output/decompiled/{psm,cam_fcgi}/`，
> 本目录 `psm_protocol.c / cam_fcgi.c / psm_handlers.c`（全文重建）。
> 结论日期：2026-11-24。psm 的真实定位 = **238 类型全量遥控 API**（官方
> app 的 HTTP 后端），而非攻击面（notes §6 权威定性）。

---

## 1. 链路：客户端只需面对 HTTP

```
你的客户端 (curl / Python / 自研)
   │  HTTP GET/POST  /cam.cgi?mode=…&type=…&value=…
   ▼
lighttpd (rootfs1, 相机内置 web server)
   │  FCGI 环境变量 (QUERY_STRING / REMOTE_ADDR / CONTENT_*)
   ▼
cam.fcgi  ── 488B(0x1E8) 固定帧 ──▶  psm ── 内部 evtpack ──▶ 主控固件
   ▲                                              (AF_UNIX socket 池索引 0)
   └──────── 488B 应答帧 ◀──────── psm ◀──────── 主控应答回调
```

- **AF_UNIX 路径**: `/tmp/unix_sockstream_psm_cgi`（psm 启动时 `unlink` 旧文件
  再 `bind`，见 `psm_protocol.c §3`）。
- 488B 帧布局/字段语义：`psm_protocol.c §1`（客户端写 HTTP 时无需关心，
  但**侧载二进制想复用 lighttpd 暴露面时**必须精确遵守该帧协议）。
- 应答三形态（`resp_type` @+0x10）：`0` 内联数据 / `1` SysV shm（id@+0x18，
  cam.fcgi 读出后自动 `IPC_RMID`）/ `3` X-LIGHTTPD-send-file（文件名@+0x14，
  lighttpd 直接发文件）。**对 HTTP 客户端三者都透明**——你只会看到正常
  的 XML/文件响应体。

## 2. 快速上手

```bash
# 只读探测（第一步永远先跑这三个）
curl "http://<相机IP>/cam.cgi?mode=getstate"                 # 相机状态总览
curl "http://<相机IP>/cam.cgi?mode=getinfo&type=capability"   # 能力集
curl "http://<相机IP>/cam.cgi?mode=getsetting&type=iso"       # 读当前 ISO

# 设置（写操作，建议先 getstate 确认状态再动手）
curl "http://<相机IP>/cam.cgi?mode=setsetting&type=iso&value=800"
curl "http://<相机IP>/cam.cgi?mode=setsetting&type=whitebalance&value=daylight"

# 遥控快门（无需 type）
curl "http://<相机IP>/cam.cgi?mode=camcmd&value=capture"      # 拍照
curl "http://<相机IP>/cam.cgi?mode=camcmd&value=video_recstart"
curl "http://<相机IP>/cam.cgi?mode=camcmd&value=tele-normal"  # 变焦

# 直播流
curl "http://<相机IP>/cam.cgi?mode=startstream&value=<RTSP端口>"
curl "http://<相机IP>/cam.cgi?mode=getlvsrcport"             # 查询当前源端口
curl "http://<相机IP>/cam.cgi?mode=stopstream"
```

响应一律是 XML，最简形态：

```xml
Content-Type: text/xml

<?xml version="1.0" encoding="UTF-8"?>
<camrply><result>ok</result></camrply>
```

业务应答（getstate/getinfo/getsetting）在 `<camrply>` 内携带状态/设置节点，
由 psm 的 XML 生成器家族产出（`psm_handlers.c §2`）；错误时 `<result>` 为
错误词（见 §7）。

## 3. mode 矩阵（28 项，`psm_protocol.c §5` 分发器逐项对应）

| mode 码 | 名称 | 方法 | 关键参数 | 语义 |
|---|---|---|---|---|
| 0x00 | `getsetting` | GET | `type=<NetType 名>` | 读单项设置（通用；clock/pa/hm 专属） |
| 0x01 | `setsetting` | GET | `type` + `value`（部分 + `value2`） | 写单项设置（236 type 主消费面） |
| 0x02 | `startstream` | GET | `value=<端口 1..65535>` | 开直播（先 `getstate` 确认状态） |
| 0x03 | `stopstream` | GET | — | 停直播 |
| 0x04 | `getstate` | GET | `type=keep_alive` 可选 | 相机状态总览（轮询保活） |
| 0x05 | `getinfo` | GET | `type` ∈ 12 项 | 只读信息面（capability/curmenu/allmenu/lens/…） |
| 0x06 | `camcmd` | GET | `value=<动词>` | 快门/变焦/电源遥控（**无 type**） |
| 0x07 | `get_content_info` | GET | `value` | 内容信息 |
| 0x09 | `getprogress` | GET | `type` | 任务进度 |
| 0x0A | `startsenddata` | GET | `type` + `value=<尺寸>` | 内容上传任务开启 |
| 0x0B | `requestsenddata` | GET | — | 索取数据 |
| 0x0C | `endsenddata` | GET | — | 上传结束 |
| 0x0D | `abortsenddata` | GET | — | 上传中止 |
| 0x0E | `senddata` | POST | body=multipart | 数据分片主体（POST 链） |
| 0x0F | `playcmd` | GET | `type` + `value`(+`value2`) | 回放控制 |
| 0x10 | `editcmd` | GET | `type` + `value`(+`value2`) | 内容整理（protect/rating/deleteall…） |
| 0x11 | `speak` | GET | `type=start/stop` | 语音 |
| 0x12 | `exclusion` | GET | — | 新手机接管（踢旧会话，回 ok） |
| 0x13 | `pantiltcmd` | GET | `type` (+`value`) | 云台/预置位/巡航 |
| 0x14 | `anmastcmd` | GET | `type` 透传 | 动画/马达测试 |
| 0x15 | `camctrl` | GET | `type` + `value`(+`value2`) | 触屏/对焦遥控 |
| 0x16 | `wirelesstwin` | GET | `type=start/stop/maininfo` | 双机联动 |
| 0x17 | `accctrl` | GET | `type=req_acc` + `value=ID` + `value2=PASS` | **配对（未配对设备唯一可用 mode）** |
| 0x18 | `set_thumb_prefetch_info` | GET | `value` + `value2` | 缩略图预取配置 |
| 0x19 | `notify` | GET | `type=clock/transfer` | 时间/传输通知 |
| 0x1A | `delcmd` | GET | `type=delete` + `value=<1..99>` | 删除任务（POST 大缓冲特例 mode） |
| 0x1B | `getlvsrcport` | GET | — | 查 liveview 源端口 |
| 0x1C | `facteth` | GET | — | 产测以太网 |

> **mode 8 不存在**（表 0x6CD6C 28 项里直接跳过）。未知 mode → `err_param`。
> mode 0x0A..0x0E 的"上传五件套"+ 0x0F/0x10 构成内容管理链；
> POST（multipart）仅 `senddata`（mode 0x0E）链实际消费 body。

## 4. 两级 type 模型（写客户端最容易踩的坑）

psm 内部有**两张同名但数值无关的 type 表**：

| 表 | 地址 | 规模 | 键→值 | 用途 |
|---|---|---|---|---|
| **CGI type 表** | 0x6D4F4 | 236 项 | CGI 名 → CGI 码(0..0x11C) | `PsmCgi_GetType` 查询串 `type=` 的第一级（分发器 switch 用的就是它） |
| **NetType 表** | 0x62160 | 238 项 | NetType 名 → NetType 码(0..0xED) + 值词汇表 | `PsmCom_CgiQuery2NetType(Value)` 二级转换；mode=0/1 的设置项身份 + value 词表 |

- 多数名字两表都有但**码值不同**（例：`iso` CGI 码 0xCD，NetType 码 150；
  `whitebalance` 0x02 vs 3）。HTTP 客户端永远只写**名字**，无需关心数值。
- `mode=setsetting` 的兜底通道要求 type 名必须命中 NetType 表
  （`capability/curmenu/allmenu/lens/camsetting/start/stop…` 等动词型名字
  不在其中 → `err_param`，它们属于各自专属 mode）。
- 特例折叠：`type=hispeedrec` 在 NetType 侧折叠为 `videoquality`（码 0）；
  `current_sd`/`aspect_pictsize` 有值序号修正（`psm_protocol.c §6`）。
- 少数 type **同码多名**（0x4E=multiphoto/multiphotodata、0x5=aspect_pictsize
  在表里出现两次、0x11C=fw/lens_fw）——按第一个命中生效。

### 值词汇（value/value2 从哪查）

- `mode=camcmd` 及 g1 部分专属处理器的 `value`：194 项**value 表**(0x6CEA4)
  → `psm_api_reference` 附录 A 摘录。
- `value2`：311 项**value2 表**(0x6C370)；`on/off/play/pause/…` 起头。
- `mode=setsetting` 通用通道的 `value`：必须命中该 type 的 **NetType 值表**
  （如 iso 的 `auto/50/…/51200`、photostyle2 的 36 档、whitebalance 的
  `auto/daylight/cloudy/indoor1/indoor2/fluorescentlight/set…`）。
- **离线全量词表已 dump 在 `analysis/psm_type_table.json`** —— 注意其
  `idx` 与 NetType 码**反向**：`NetType 码 = 237 - idx`（本目录重建时实测
  对拍：idx 87=iso ↔ NetType 150；idx 237=videoquality ↔ NetType 0）。

## 5. GET 语义细节

- 查询串 `QUERY_STRING` **源串 ≤192B**（cam.fcgi 硬拒收超长，`cam_fcgi.c`
  `cam_fcgi_request_init`）；URL 编码在 cam.fcgi 侧解码：
  `+` → 空格；`%XY`（完整两位十六进制且 <0x100）→ 单字节；非法转义按字面 `%`。
- 参数原语 `psm_cgi_get_query_string`：`strstr` 定位 `<名>=`，复制到 `&`。
  `mode/type/value/value2` 四名固定；参数名大小写敏感、重复取首个命中。
- `REMOTE_ADDR` ≥16 字节直接拒绝（IPv6/超长地址进不来）。
- **超时**：cam.fcgi → psm socket 收发均为 5s；`mode=getstate` 特例 2s
  （轮询友好）。psm 侧多数 handler 是"发内部命令等应答"的异步模型，
  若主控不回，你会在 5s 后收到 `err_critical`（getstate 为 `err_busy`）。
- **静默分支**（quirk）：`mode=startstream` 在系统状态 4/5 时 psm **不回包**
  直接返回——客户端会等到超时。先 `getstate` 判断流状态可完全规避。

## 6. POST 语义（multipart 上传链）

POST 只有 `mode=senddata`（及 0x0A/0x1A 等配套）真正消费 body：

1. cam.fcgi 解析 `CONTENT_LENGTH` + `CONTENT_TYPE` 的 `boundary=`
   （带引号 ≤71B / 不带 ≤70B 原文），组 0x6000 帧；
2. 循环发 0x601e 帧向 psm 索取分片 shm：应答 `{+0x14=尺寸, +0x18=shm id}`，
   cam.fcgi 把 FCGI stdin 读进 shm（**上限由 psm 侧给出**，边界安全）；
   `mode=delcmd` 特例使用专用大 shm（key 0xD，61444B）；
3. body 读完后再发一次 0x6000 GET 帧 → psm 处理完整上传 → 最终应答回写。
- 分片泵全程持 `/tmp/camcgi{1,2}.lock` 串行锁；失败重试 ≤5 次×100ms，
  超限 cam.fcgi 直接退出（lighttpd 拉新实例）。
- psm 侧 multipart 解析器 = notes 待办（POST 链边界审计未闭环，本表不背书）。

## 7. 应答与错误词表

`<result>` 取值由 `psm_xml_get_param_str`（VA 0x338C8，0..0xF4 全表）产出，
客户端常用子集：

| 词 | 含义 | 词 | 含义 |
|---|---|---|---|
| `ok` | 成功 | `err_busy` | 忙（cam.fcgi 超时/状态拒绝） |
| `err_param` | 参数缺失/非法/超长 | `err_critical` | 内部失败（含配对拒绝） |
| `err_protected` | 写保护 | `err_reject` | 拒绝 |
| `err_already_connected` | **已有手机连接**（kick 语义） | `wait` | 排队中 |
| `err_media` / `err_no_data` / `err_noremain` | 媒体/数据类 | `err_fw*` | 固件类 |
| `err_battery` / `err_temperature` | 电量/温度 | `ok_no_need` | 幂等成功 |

CGI 层错误映射（`psm_protocol.c §7`）：mode 未知/参数坏 → `err_param`；
evtpack 创建失败 → `err_critical`；状态拒绝 → `err_busy`；
kick → `err_already_connected`；密码-less 拒绝 → `err_critical`。

## 8. 访问控制（连接前必读）

`PsmEvt_CgiRequest` 入口三道闸（notes §3.1 权威）：

1. `REMOTE_ADDR == 127.0.0.1` → **直通**（USB/本机侧调用的后门，配对状态无关）。
2. 相机处于 password-less 配网模式时（`PsmCmd_PwlessAccessDeny` 判定），
   **未配对设备**除 `mode=accctrl`（配对）外一律拒绝：
   `err_critical`（"Deny access beacuse the password-less mode"——原文拼写如此）。
3. **已配对**但非当前连接手机：除 `mode=exclusion`（接管）外被 kick：
   `err_already_connected`（旧会话被顶掉）。

配对流程：`mode=accctrl&type=req_acc&value=<ID>&value2=<PASS>`
（`psm_cmd_accctrl`，VA 0x2013C）；取消：`type=req_acc_can`。
接管：`mode=exclusion`（无参，回 `ok`）。

## 9. 探测纪律（自定义客户端开发约定）

1. **先只读**：`getstate` → `getinfo`（capability/lens/camsetting）→
   `getsetting`（逐 NetType 名）。三者全部走 488B 异步应答通路，可安全
   验证协议模型（notes §6.1）。
2. **再写安全项**：`setsetting` 的 `value` 全部经 `strcmp` 序号匹配，
   无内存写——结构上安全（notes 抽查 + 本目录重建确认）。
3. **后写危险项**：`camcmd`（capture/poweroff）、`editcmd`
   （format/deleteall）、`fw_update_mode` 属不可逆操作，务必确认环境。
4. POST/multipart 链在 psm 侧解析器未完成边界审计前**不要作为模糊测试面**。

## 10. 侧载二进制复用面（自定义固件开发专属）

- 你自己的进程可以**直接充当"第二个 cam.fcgi"**：AF_UNIX 连接
  `/tmp/unix_sockstream_psm_cgi`，488B 帧协议见 `psm_protocol.c §1`——
  `evt=0x6000 + ip(≤15B)+query(≤192B)` 即可驱动全部 238 类型 API，
  无需 lighttpd；也可以模仿 cam.fcgi 挂到 lighttpd 上复用其网络栈。
- 事件回配模型：psm 处理器把命令发往**内部 socket 池索引 0** 的通道并等
  应答；侧载进程若监听同款内部 socket（参考 psm 主循环模块表 0x92BB8 的
  `inside` 记录），即可伪装/旁路主控应答（需进一步验证对端协议，谨慎）。

---

### 附录 A：value 表摘录（camcmd 动词，全 194 项见 0x6CEA4 dump）

| value 码 | 名 | | value 码 | 名 |
|---|---|---|---|---|
| 0x3A..0x3E | tele-normal/tele-fast/wide-normal/wide-fast/zoomstop | | 0x42..0x44 | playmode/recmode/pictmode |
| 0x3F..0x41 | wideangle84/170/190 | | 0x45/0x46 | video_recstart/video_recstop |
| 0x47 | capture（拍照） | | 0x4C | poweroff |
| 0x48/0x49 | intermittentstart/stop | | 0x4E/0x4F | uif_lock/uif_unlock |
| 0x4A | onepushdeskew | | 0x153 | wbset |
| 0x4B | 3boxplaymode | | 0x15F | terminateapp |
| 0x16F..0x173 | 1fps/5fps/10fps/15fps/30fps | | 0x16..0x21 | 白平衡值（auto/daylight/…/set） |
| 0x14E/0x14F | home/broadcast（delapinfo 档） | | 0x1D..0x21 | 定时/间隔值（60sec…off） |

### 附录 B：NetType 值表示例（mode=1 通用通道的合法 value）

- `iso`（NetType 150，43 值）: `auto, i_iso, 50, 64, 80, 100, …, 51200`
- `photostyle2`（NetType 232，36 值）: `standard, vivid, bw, sepia, happy,
  natural, scenery, portrait, cinelike_d, cinelike_v, vlog_gamma, vlog,
  custom, l_bw, flat, …`
- `whitebalance`（NetType 3，31 值）: `auto, auto_cool, auto_warm, daylight,
  cloudy, indoor1, indoor2, fluorescentlight, set, …`
- `videoquality`（NetType 0，77 值）: `avchd_60p, avchd_ph, …, mp4_iframe, …`
- 完整词表：`analysis/psm_type_table.json`（注意 idx 反向，见 §4）。
