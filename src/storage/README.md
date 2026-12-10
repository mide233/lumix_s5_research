# storage/ —— SD 卡驱动读写链（侧载根基）

**一句话职责**：把 Ghidra 反编译的 V29 `program.bin` SD 驱动（SDD_*）读链合并清理成接近原 `sdd.c` 的可读 C，覆盖从顶层包装到 SDHCI 引擎的完整侧载读路径 + SD 更新文件探测链。

## 核心发现

1. **跨 build 零漂移延伸验证通过（本次核对）**：
   - hook 点 V29 VA `0x0647994c` 字节 = `f0b591b00d460446`，与装机实测原指令**逐字节一致**（VERIFIED_FACTS §3）——该点为音效播放包装（更新器区外）；
   - SDD_Read V29 `0x063c0504` prologue/ABI 与装机 `0x863C0505` 实证 `(ctx,&param,count,LBA)` 一致；SDD_Ioctl `0x063bfe16` 同；
   - 顶层包装池 `DAT_063ca654 = 0x08AB0774` == 装机全局 `0x88AB0774`（+0x28 open 标志、+0x30 card_info/ctx，VERIFIED_FACTS §4/§10）。
   → 此前仅证"更新器区两 build 零漂移"；本次证明 **SD 驱动区同样零漂移**。装机 hook/直调地址可直接减 0x80000000 映射到 V29 文件 VA 用于离线核对。
2. **错误路径全部安全返回，且历史实测一一对应**：err 9 = 单元表不匹配（轮1 误用 card_info 当 ctx 被安全拒绝的实测值）；err 0xA = SDMA 缓冲窗口非法（轮2 缓冲带 bit31 的根因，引擎 `FUN_063c259e` 序言双检后直接 return 0xA 不碰卡）；cmd8 ioctl 正常模式 0xA 疑为分发器 handler 空表项/状态门（遗留，见 sdd.c §5 注）。
3. **`__LINE__` 日志实锤单一源文件**：SDD_Ioctl 0x345..0x4cb、SDD_Open 0x519..0x601、Sdd_IocRead 0x563..0x59f、SDD_Read 0x63b..0x737、SDD_Write 0x779+、引擎 0xb91..0xe23 —— 行号单调不重叠 ⇒ 全部出自同一个约 3600+ 行的 `sdd.c`，函数顺序与本目录重建一致。
4. **SD 更新文件探测链破案（Ghidra 索引漏函数 0x063ca7a6）**：更新文件名 = **`a:\MC801e.upd`（先试）→ `a:\MC801.upd` → `b:` 备选**，`%s` 来自 body-ID 描述符（"DC-S5"/"S5___"/"MC801"，FUN_067ff130）；找到后构造参数结构 bl **更新器主函数 0x686749e**（容器名比较族 EXTF/RLXU/loader1..3/program/storage 在彼处消费，RE_PROGRAM §3）。版本门源 = u16@0x06F48EB8/0x06F48EBC（12 位），body 版本字段 @0x063B0000 —— 正是降级程序写 0x0200 的实证地址。
5. **ioctl 命令分发表 53 项全 dump**（0x06A17AD4）：cmd8=GetSectorSize（写回 card_info+0xC=0x200）、cmd0x1d=Sdd_IocRead、cmd0x1e=对应写、cmd6=速度档；拔卡（状态 2）白名单 {0,2,4,5,0xf,0x12,0x13,0x1f,0x20,0x21}。

## 与权威笔记的冲突声明

- 无内容级冲突。一处命名修正：RE_PROGRAM §3 把 `FUN_066c1ae8` 标为"开容器"——本目录经反汇编确认其为**地址窗口解析**（内部调 0x866808b6/0x866808c6 窗口表查找族，VERIFIED_FACTS §4 已证该族语义），更新器里它的作用同样是"把 flash/缓冲地址映射成可访问地址"，并非打开容器。已在 koutei/README 同步声明。

## 文件/函数清单

| 文件 | 函数 | VA (Thumb) | 身份 |
|---|---|---|---|
| sdd.c | `s5_sdd_read` | 0x063c0504 | SDD_Read 主入口（装机 ABI 实证对应 0x863C0505） |
| | `s5_sdd_write` | 0x063c09be | 同构写路径（行号 0x779+） |
| | `s5_sdd_rw_engine` | 0x063c259e | 读/写共用引擎：SDMA 窗口门/分块/重试/速度档恢复 |
| | `s5_sdd_ioctl` | 0x063bfe16 | 53 项命令分发（'SDD_Ioctl> uh_Cmd…' 串口实证） |
| | `s5_sdd_ioctl_get_sector_size` | 0x063c22f0 | cmd8：*arg=card_info+0xC=0x200（实测） |
| | `s5_sdd_ioc_read` | 0x063c2c16 | cmd 0x1d 请求结构体读（'Sdd_IocRead>'） |
| | `s5_sd_read_wrapper` | 0x063ca4be | 顶层读包装（装机 0x863CA4C0 附近，错误码 0x101/0x102/0x104） |
| | `s5_sd_read_wrapper2` | 0x063be0f0 | 第二卡实例同构包装（全局 0x08AB076C） |
| | `s5_sd_ensure_open` | 0x063ca2d6 | 开卡/上电 + 时钟表逐档尝试 |
| | `s5_sdd_open`（引用） | 0x063c0312 | DevID 打包开卡（'uw_DevID =%X…'，行号 0x519..0x601） |
| | `s5_sd_open_trigger` | 0x063ca74e | 轻量开卡触发 |
| | `s5_sd_update_probe_and_launch` | 0x063ca7a6 | **SD 更新文件探测→更新器 0x686749e 启动**（Ghidra 漏函数，手工重建） |
| | `s5_sdd_get_status`/`set_status` | 0x064bf958/0x064bfa02 | 卡状态字（低 6 位状态机） |
| | `s5_sdd_unit_busy` | 0x064a8f8c | 单元 busy 旗标（+0x90 bit8） |
| | `s5_sdd_enter/leave_exclusive` | 0x063bf878/0x063c13ac | 独占访问（io 区 +0x78/+0x88×0x120） |
| | `s5_sdd_log` | 0x066511e8 | 错误上报（**__LINE__** + 状态字合并） |

## 数据结构

- `sdd_rw_param_t { u32 buffer(VA，SDMA 域 bit31=0); u32 unit_flags(低字节=unit) }`（r1 实证 ABI）
- `sdd_ctx_t { u32 card_info; u8 unit }`（r0 实证 ABI；`[W]==card_info && [W+4]==1` 扫描判据的出处）
- `sdd_card_info_t`（0x08AF57C8 起实测锚点全对上）：+0x02 busy、+0x08 容量界、+0x0C 扇区大小、+0x1C/+0x20 错误、+0x9C/+0xA0 DMA 回绕窗、+0xAC DMA 缓冲、+0xD4 当前 LBA、+0xE8 速度档、+0xF8=0x0202(SDHC)、+0x318→io 区、+0x3E4 最后操作(1 读/2 写)、+0x3FC..+0x410 速度档现场、+0x3E8 访问中
- 单元表 0x08AF6018（2×8B RAM）；单元上下文表 0x06A17F14 {0x7C300000,0x7C302000}（+0xC0 寄存器窗、后缀 ASCII 'Sddr'/'_USH'）；ioctl 分发表 0x06A17AD4（53 项）；时钟表 0x06FB22B8；控制器全局配置 0x7C30AB08（0x00130F00 / +0x7C=0x0380081E）；中断控制器 0x7F080000（+0x1C=0x10000001）
- body-ID 描述符：`"DC-S5"@"S5___"…` + `"MC801"`@+0x20 + 版本 u16@0x063B0000/0x063B0002 + u32@0x063B000C

## 【自定义固件开发要点】

1. **侧载 payload 直调参数照抄**：`SDD_Read(phys 0x863C0505)`（Thumb|1），`(ctx,&{buf,1},count,LBA)`；ctx 服务模式取 `*(0x88AB0774+0x30)`、正常模式扫 `0x88AB0000..0x88AB1000` 找 `[W]==card_info&&[W+4]==1`（VERIFIED_FACTS §4，本目录代码给出其判据来源=单元表校验 err 9）。
2. **缓冲三条铁律（代码级解释）**：① bit31=0 否则引擎序言双检 return 0xA；② 4 对齐（FUN_064a9be0 校验）；③ LBA+count ≤ card_info+0x8 容量界，否则 err 0xA（行 0x6d9）。SDMA 窗口表 0x06FF11B0 只放行 [0,0x40000000)+[0x40000000,0x80000000)。
3. **错误码即诊断**：err 9=ctx 错、0xA=参数/窗口/越界、0xC/0xD=卡不在、0xB=状态异常、0x13=引擎装配失败、0x14=计数不符——全部安全返回，侧载实验可直接按码分支而无需重启。
4. **ioctl cmd8 = 扇区大小查询**（`handler(ctx,&out)` 形），用于载荷自检；cmd 0x1d（IocRead）是请求结构体形式的读，psm/菜单走它——模拟官方读卡行为时优先复刻。
5. **伪造官方更新包 / 通道 4 盲刷红线补充**：**⚠ 严禁使用 `MC801e.upd`！** `MC801e.upd`（`mode=3`）会跳过 Phase C 导致永久擦除 `eep_adj` 工厂校准分区，救砖一律只用 `a:\MC801.upd`（且槽 1 插卡时不回退槽 2）；探测→更新器入口 0x686749e 的参数结构含进度回调 0x063ca779；版本门对比 u16@0x06F48EB8/0x06F48EBC（12 位）与机身 0x063B0000 系。
6. **静态零调用者提示**：顶层包装（0x063ca4be/0x063be0f0）与探测函数（0x063ca7a6）无静态调用者 → hook 点选择应落在 SDD_Read/引擎本身（有真实调用流量），或驱动函数表（表驱动注册，需运行时再追）。
