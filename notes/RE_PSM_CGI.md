# psm CGI 协议逆向（RE_PSM_CGI）

> 对象：官方 V29 `rootfs2/usr/pvc/bin/psm`（475844B stripped ELF）+ `rootfs1/etc/www/cam.fcgi`（10616B）。
> 反编译产物：`output/decompiled/{psm,cam_fcgi}/`（Ghidra 12.2，JDK25，1059/85 函数）。
> 结论日期：2026-11-24。旧"psm 菜单溢出 @0x4ef50"P1 路线语义修正：0x4ef50 是内部 XML 生成器非攻击面；psm CGI 层实测边界良好，其主线价值 = **238 类型全量遥控 API（功能增强调用面）**。

---

## 1. 全链拓扑

```
smartphone/browser
  → Wi-Fi AP / LAN
    → lighttpd (rootfs1)
      → cam.fcgi (FCGI, /cam.cgi)
        → AF_UNIX /tmp/unix_sockstream_psm_cgi
          → psm PsmEvt_Request (FUN_0003a3f4, 4339 行主分发器)
            → 0x6000 PsmEvt_CgiRequest (GET)
            → 0x601e PsmEvt_GetShmid_CgiRequest (POST)
```

- 消息固定 **488B(0x1e8) 双向**：send 0x1e8 / recv 必须收满 0x1e8。
- 请求布局：`+0x00` 命令码（GET=0x6000 / POST=0x601e）、`+0x10` REMOTE_ADDR（≤15B）、`+0x64` boundary（POST）、`+0xB0` CONTENT_LENGTH 指针、`+0xB8` URL 解码后 QUERY_STRING。
- 响应布局：`+0x10` type（**0=内联数据 / 1=SysV shm id@+0x18 / 3=X-LIGHTTPD-send-file 下载**）、`+0x14` len、`+0x18` data/shm_id。
- GET `mode=getstate` 特例：socket 超时 2s（其余 5s）。

## 2. cam_fcgi 层（薄转发器，边界审计 PASS）

| 函数 | 职责 | 边界 |
|---|---|---|
| FUN_00010abc | FCGI 主循环（Accept→GET/POST→QUERY 解析→socket 488B 双向→type 0/1/3 响应） | — |
| FUN_00011c74 | GET/POST 共用初始化 | REMOTE_ADDR strlen<0x10；QUERY strlen<0xc0(192B) 才 URL 解码（%XX 只会变短）→ 安全 |
| FUN_00011e78 | POST 初始化 | CONTENT_LENGTH→strtol；boundary strcpy 进消息 +0x64 |
| FUN_00011db8 | boundary 解析 | 带引号 ≤0x48 / 不带 ≤0x47 → 76B 栈缓冲安全 |
| FUN_000119f4 | POST chunk 泵 | 锁文件 flock(EX) 串行化；chunk=min(剩余长度, psm 给的缓冲)（psm 侧控制）；读满为止 |

**终判：cam_fcgi 自身无溢出**；真实处理在 psm 侧。

## 3. psm 分发链（GET）

### 3.1 入口 PsmEvt_CgiRequest
- 访问控制：IP=="127.0.0.1" 直通；非本机 → FUN_0001ff5c(ip) 配对检查 → 未配对且 `mode!=0x17` → `"Deny access because the password-less mode"`；已配对且 mode!=0x12 → kick smartphone。
- 处理前有 FUN_00048408() 状态门控。

### 3.2 三级解析器（全部有界）

| 函数 | 名字 | 机制 | 边界 |
|---|---|---|---|
| FUN_00036c9c | PsmCgi_GetMode | "mode=" → 28 项名称表 @0x6cd6c/0x6cd70（值 u32+名指针×8B） | 24B 栈缓冲（0x18 上限） |
| FUN_00037304 | PsmCgi_GetType | "type=" → **236 项类型表 @0x6d4f4/0x6d4f8**（即 psm_type_table.json 全集入口） | 31B（0x1f 上限） |
| FUN_00036b2c | PsmCgi_GetQueryString（参数读取原语） | strstr 参数名→'='→复制到 '&' | **先写后查，写满 param_4 即 return 2 不再写**；自然结束补 NUL；值长==param_4 时 return 2 且**不补 NUL**（唯一边角：缓冲未终止） |
| FUN_0003718c/37248 | PsmCgi_GetValueString/2 | 读 "value"/"value2" → 调 FUN_00036b2c | 长度由调用者传（CgiRequest 层 0x80=128B） |

### 3.3 mode 分支
- **mode 0**：FUN_000303c8 → 0x67/0x68/0x69/默认 四分支（FUN_0002b8e0 / FUN_0001c37c / FUN_0001c184 / FUN_0001bec0）。
- **mode 1（getstate/setstate 主体）**：FUN_00037304 类型码 → switch 分派（0xd2/0xda/0xe4/0x107/0x10c..0x112/0x114/0xb9/0xc9/0xb7/0x43/0x5a/0x5b/0x57..0x59/0x89/0xac/0xdf/0x2/0x3/0x0 → FUN_0002bc50/2b38c/2b518/2b698/2c36c 等）。
- 值查找 FUN_00030348 有界：`param_2 < max[表@0x62168+param_1*0xc]` 才查表，越界/type>0xed → 空串。

### 3.4 类型处理器抽查（3/236，全部安全）

| 处理器 | 类型码 | 值用法 | 判定 |
|---|---|---|---|
| FUN_0002bc50 PsmCmd_SetupSetsetting | 0x57/0x58/0x59/0x5b | FUN_0002ba34/2baa4/2bb14 值→数值转换（0x7fffffff 失败哨兵）→定长消息结构 FUN_00044808 发送 | 安全（无字符串拼接） |
| FUN_0002b518 | 0x16f..0x173 | switch 数值映射（1/5/10/15/30）→FUN_00043eb8 | 安全 |
| FUN_0002c36c PsmCmd_SetupSetsettingClock | 时钟类 | **`*(u8*)(buf+0x7f)=0` 强制 NUL 终止**（设计者防 FUN_00036b2c return-2 边角）→9 个数值转换器 | 安全 |

模式统一：值缓冲 → FUN_0002bxxx/2cxxx 数值转换器 → 488B 栈消息（memset 0x3e0 清零）→ FUN_00044808 提交。**未发现 sprintf/strcat/strcpy 二次拼接**。

## 4. POST 链
- PsmEvt_GetShmid_CgiRequest：query 无 → 拒；`mode==0x1a` 特例响应 0xf014；否则取/建 SysV shm → 响应（shm id+尺寸）给 cam_fcgi。
- body 进 shm 后由 psm 侧 multipart 解析器消费（boundary ≤71B 传入）——**待深挖（本表之外）**。

## 5. 0x4ef50 判定修正（旧 P1 路线翻案）
- FUN_0004ef50 = 菜单 XML item 生成器（`<item id="menu_item_id_%s" enable="%s" value="%s"/>`）：第一层无界 sprintf/strcat 到 .bss 静态缓冲（DAT_0009d024/0x9d824），**但输入三重受控**：id=硬编码菜单字符串、选项表=.data 常量、值=FUN_00030348 有界查表返回。→ **内部状态驱动，非 HTTP 输入可达**。
- 旧"psm 菜单溢出 @0x4ef50 远程可达"判定作废；psm 真正的远程面 = 本文档 §3 分发链（实测边界良好）。

## 6. 主线意义
1. **psm = 238 类型全量遥控 API**：mode=1 getstate/setstate 覆盖相机设置全谱（类型表 analysis/psm_type_table.json）；自定义客户端无需官方 app，直接 HTTP GET `/cam.cgi?mode=1&type=X&value=Y`（需配对或 127.0.0.1/USB 侧）。
2. **侧载二进制的网络通道**：psm 协议理解完整后，用户二进制可复用同款 socket 协议接入 lighttpd 暴露面。
3. **DOOM/增强功能**：相机状态（getstate 类型簇）+ 遥控（setstate）+ POST 上传（shm 链）均可程序化驱动。
4. 溢出路线降级：可见链边界良好；剩余候选 = 未抽查的 ~200 类型处理器（模式统一的数值转换，风险低）、POST multipart 解析器、0x4ef50 字节级对拍（装机版是否同版，待 rootfs2 RAM dump 对拍）。

## 7. 待办
- [ ] POST multipart 解析器（psm 侧）边界审计
- [ ] 装机 psm（output/s5_rootfs2_ram.bin）vs 官方 V29 psm 字节对拍（0x4ef50 及分发链是否同版）
- [ ] 236 类型处理器全量 grep（sprintf/strcat/strcpy 在值缓冲上的使用）——离线可跑
- [ ] 类型表 236 项名称 dump（DAT_0006d4f8 指针串）→ 补全 psm_type_table.json
- [ ] mode 表 28 项名称 dump（DAT_0006cd70）
