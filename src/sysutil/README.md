# sysutil/ —— 系统工具守护重建（net + linuxutil）

> 来源：`output/decompiled/net/`（33 函数，实际业务函数 6 个）与
> `output/decompiled/linuxutil/`（105 函数，实际业务函数 26 个），
> 原始二进制 `output/decrypted_extracted/rootfs2/usr/pvc/bin/{net,linuxutil}`（V29）。
> 两个目标体量小、逻辑闭合，均为**接近全量重建**。

## 一句话职责

- **net**：网络侧守护"总启动器"—— fork 出 7 个子守护
  （picm/link/psm/lvdp/nws/bt/linuxutil）后睡死；只收尸、不管理。
- **linuxutil**：连 nwa 总管的 `/tmp/unix_sockstream_nwa`，做 AES-256-CBC/PBKDF2
  加解密代工（数据在 /dev/mem 物理缓冲间搬运）。

## 核心发现

### net
1. **7 个子进程表**（.data 0x208a8 实证）：`picm, link, psm, lvdp, nws, bt, linuxutil`
   —— psm 是 root 权限进程这一既有结论（notes/CANDIDATE_PATHS_CHECKLIST.md）在
   代码层闭环：psm 只是 net 的第 3 个 fork。
2. **无 watchdog**：父进程 `sleep(10000)` 死循环；SIGCHLD handler 仅批量 waitpid 回收，
   不重启、不看退出码 —— 子进程可安全替换/终止，不会被拉起。
3. sigaction flags = `0x10000001`（SA_RESTART|SA_NOCLDSTOP）。

### linuxutil
1. **身份与协议**：0x1e8 定长消息，**类型在 +0x00**；`0x13000`=解密、`0x13001`=加密；
   `+0x04` 必须为 0。`PVC_NetEvt_sendFilter(fd, 6)` 向 nwa 注册 6 号过滤器。
2. **加解密算法**：AES-256-CBC；`PKCS5_PBKDF2_HMAC(密码, 2048 轮, SHA256)` 一次性
   派生 32B key + 16B iv（key+iv 共 48B 一次派生再切分）。
3. **"密钥材料"每消息随机**：加密请求时 `srand(time(NULL))` + `rand()` 填充
   password blob（长度 = 消息 u16@+0x1c + 0x10，消息 +0x18 的 4 字节拼到 blob+0x10），
   加密完成后把 blob 前 16 字节附在密文尾 —— 解密方把这 16 字节当 PBKDF2 输入。
   NOTE(推测)：+0x18 的 4 字节是调用方传入的种子/盐；机密性完全依赖它，
   否则这是"每消息随机会话密钥"式封装混淆（对取证/自定义固件 = 明文等价）。
4. **/dev/mem 直通**：源/目的/长度字全部按消息里给的物理地址 mmap（0x101002 打开
   标志、按页对齐扩展），无任何地址合法性校验 —— 传任意物理地址即读写全机内存。
5. **回执队列**：与 ptpip/lvdp 同款 0x1f8 节点链表（{dst_fd, 0x1e8 副本, next@+0x1f0}），
   main select 可写时发回 nwa 后摘链释放。

## 文件/函数清单

### net.c（全量 6 函数）
| 重建名 | VA | 语义 |
|---|---|---|
| net_main | 0x1044c | 注册 SIGCHLD → fork×7 execl 子守护 → sleep 死循环 |
| sigchld_reaper | 0x10654 | waitpid(WNOHANG) 批量收尸 |
| entry | 0x1051c | __libc_start_main 入口 |
| fini_walker | 0x1067c | .fini_array（0x20768，1 项）遍历 |
| gmon_stub / empty_fini_0 | 0x10558/0x1057c | 链接器桩 |

### linuxutil.c（全量 26 函数）
| 重建名 | VA | 语义 |
|---|---|---|
| linuxutil_main | 0x10c5c | 连 nwa（3ms 重试）→ 注册过滤器 6 → select 主循环 |
| handle_nwa_request | 0x11524 | 0x13000/0x13001 分发（两套物理地址布局） |
| aes256cbc_decrypt | 0x10fb4 | PBKDF2(2048)+EVP 解密 |
| aes256cbc_encrypt | 0x11168 | 同上加密 + 密文尾附 16B 密码材料 |
| password_blob_build | 0x10f54 | rand 填充 + 种子拼 +0x10 |
| mem_map / mem_unmap | 0x113d8/0x11498 | /dev/mem 物理缓冲映射对 |
| reply_channel_register | 0x114e0 | 回执节点尾插（0x1f8） |
| reply_channel_find / remove | 0x1189c/0x118d4 | 节点查找 / 摘链释放 |
| reply_stage_init | 0x11750 | 静态暂存结构 {type,1,id,result} |
| reply_list_init | 0x117f4 | 链表头清零 |
| unix_socket_create / connect | 0x1195c/0x119fc | AF_UNIX 原语 |
| recv_msg / send_msg | 0x11a9c/0x11b08 | 0x1e8 定长收发 |
| sock_close | 0x11b38 | close 包装 |
| get_time_ms | 0x116e8 | gettimeofday→ms（本构建未被调用，保留） |
| mem_free | 0x11744 | free 包装 |
| entry / fini_walker | 0x10e1c/0x11b48 | 入口 / .fini_array(0x21ffc) 遍历 |
| gmon_stub / empty_fini_0 | 0x10e58/0x10e7c | 链接器桩 |

## 数据结构

- `nwa_req_msg_t`（0x1e8）：+0x00 类型（0x13000/0x13001）、+0x04 状态（须 0）、
  +0x10 源物理地址、+0x14 源长度、+0x18 4 字节种子、+0x1c u16 密码长度、
  +0x20/+0x24 加密路径目的地址/长度字、+0x2c u16 解密路径密码长度、
  +0x30/+0x34 解密路径目的地址/长度字。
- `reply_node_t`（0x1f8）：dst_fd、0x1e8 数据副本、next@+0x1f0（三守护同款）。

## 【自定义固件开发要点】

1. **net 是"替换守护"的天然切入点**：把自制二进制改名为 picm/psm/lvdp/… 任一，
   net 只按文件名 execl —— 无校验、无重启、无版本检查。
2. **linuxutil = 任意物理内存读写原语**：消息里直接给 /dev/mem 物理地址，无校验。
   自定义 payload 想从用户态读相机主内存（如音效表 0x86E35100 一带），不必自己开
   /dev/mem —— 冒充 nwa 给 linuxutil 发一条 0x13000 即可（明文等价，见上）。
3. **AES 调用形态可直接复用**：想给自定义协议加"与官方同款"混淆层，抄
   aes256cbc_encrypt/decrypt 即可 —— 注意松下 5 轮 AES 只用在固件容器（program 更新器），
   用户态这里是标准 OpenSSL 全轮实现。
4. **过滤器号 6 的意义**：PVC_NetEvt_sendFilter(fd, 6) 说明 nwa 以过滤器号分发事件给
   linuxutil；自定义守护若要收同类事件需向 psm/nwa 申请自己的过滤器号
   （lvdp/ptpip 的号段可从对应模块观察）。
5. **net 的 7 子进程名单是"最小可用网络栈"清单**：砍掉 picm（云）/bt（蓝牙）不影响
   psm/lvdp/ptpip 主链路 —— 自定义固件瘦身可从这里下手。
