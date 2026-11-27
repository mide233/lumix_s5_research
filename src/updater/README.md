# S5 更新器 + 加密家族（program.bin V29）—— 逆向重建

> 一句话职责：**官方 V29 `program.bin` 内的完整固件更新器**（入口 VA 0x0686749E，Thumb）——
> 打开 SD/USB 固件容器 → AES-128-CBC(5 轮) 就地解密 → ECDSA-P256 + 逐条目 SHA 验签 →
> EEPROM 家族"保设备数据"改写 → 三步 NAND 编程（loader 块 / program / 其余条目扇区连写）。

来源：`output/decompiled/program_seed/0686749e_entry_686749e.c`（主函数 417 行 seed）+
`output/decompiled/program/`（可用函数）+ `program.bin` 直读（字面量池 u32 解析、
capstone Thumb 反汇编复核全部缺失函数）。`_tools/` 为本次分析脚本（pool_dump.py、thumb_dis.py）。

---

## 1. 核心发现

1. **主函数四阶段**（`updater_main.c`，0x686749E，与装机 build 0x8686749E 同地址零漂移）：
   ①装配：ctx（栈 0x164B）→ 容器窗（缺省映射 0x0FC00000+0x703E0000）→ 源（USB 文件 / 内存窗）→
   `068c6a16` 解析 `UPD\0` 头 → `06867cc4` 模型/版本/类型准入门 → set-key(**slot88** 0x08AB4E88) →
   set-pubkey(0x06F53764) → `068c72aa` 验签分发；②48 表分类扫描（五项位 + 总字节数 + storage 基址）；
   ③逐项应用（EEPROM 家族影子改写 + flags=2 六模板）；④三步 flash 编程 + 收尾。
2. **验签跳过开关 = u16@0x06318000+0x1A**（读点 0x68c7048，`ldrh`）。
   ==1 时**同时跳过 ECDSA 和全部逐条目 SHA**（verify_enabled 清零）。
   ⚠️ 修正声明：RE_PROGRAM §3 把 `*0x6867748`（即字节 0x08AA700C）当"V29 版开关"是误判——
   0x08AA700C 是"严格/USB 标志"（由控制块 +0x1E 泵入 0x08AA700C，见 `update_control.c`），
   它只影响 `06867cc4` 的块尺寸门和 ctx+0x68"允许无签名容器"的极性；
   VERIFIED_FACTS §10"有且只有一个开关 0x86318000+0x1a"与反汇编完全互证。
3. **阶段③名字族修正**：0x6867b8c/b98/ba4 池串实为 **`eep_ow_a`/`eep_ow_b`/`eep_adj`**
   （program.bin 全文无 EXTF/RLXU 字符串；RE_PROGRAM §3 的"EXTF/RLXU/INT"不成立）。
   `068c351c` 是 eep_ow_a/b 的**实时影子刷新**（0x062A0000+reg\*0x200 寄存器页脚本），
   `memcpy(data,0x062E0000,0x20000)` 是 eep_adj 的活校准覆盖 —— 全族都是"写 flash 前
   用相机实时数据替换容器镜像"，保护设备唯一数据。
4. **五项集齐门精确语义**（修正"缺一即中止"）：门仅在 `hdr+0x20` **bit17** 置位、或
   （storage 基址非缺省 **且** bit16 置位）时生效；**storage 基址=缺省 0x92（<<0x11=0x1240000）
   时免门直通**。V29 官方容器 bit17=0、storage@0x1240000 → 实际走免门路径（五项恰好齐全而已）。
   另外 **storage 条目必须 size==0**（非空即 0x80000064，0x68676d4 实证）——它只是分区基址声明。
5. **AES/验签链全实证**（`crypto.c`）：大 worker `068c6dfa`（hdr+8≥0x200）：签名=文件 0x220
   （RAM=payload+0x20）、被签区=0x2A0..0x142C（payload+0xA0，长 0x4C+92N）、N=payload+0xE8、
   条目=payload+0xEC+92i；逐条目 flags bit0 → set_IV(entry+0x3C)→rekey→0x40000 块就地解密→
   SHA-256 vs entry+0x1C；头自校验 = SHA-256(payload) vs hdr+0x40 + 头副本前 0x40B 一致性。
   小容器（hdr+8<0x200）走 `068c6b14`（IV=hdr+0x80，24B 表）。🔑 key/轮数/IV 见 VERIFIED_FACTS §0.1。
6. **flash 寻址双约定**（`flash_program.c`）：模板/usbcharge 用 `0x40000000+NAND 偏移`
   （窗口 [0x40000000,0x46AC0000)，例 history=0x40E60000=0x40000000+(0x20A0000-0x1240000)）；
   三步编程用"storage 分区基址+扇区号"（第三片目标=(flash_off−0x1240000)>>9）。
   驱动就绪门 u16@0x08AB4766==1；NAND 命令层 0x064075xx 族自初始化于 0x08AAA7C0。
7. **驱动更新器**（0x68c73d0，控制块 +0x00==1 放行）：同装配链但 **key=slot98(0x08AB4E98)**、
   **公钥对象=0x06F53800**（第二公钥区），状态半字@0x062B5C5C（0x1000 系错误码）。
8. **0x06318000 控制块全图 + 七消费者**（`update_control.c`，含对 RE_PROGRAM §2 表的 5 处
   池归属修正——全部经 pc 相对 ldr 回扫实证，见文件头）。

---

## 2. 文件 / 函数清单

| 文件 | 函数（语义名 ← 原 VA） | 说明 |
|---|---|---|
| `updater_main.c` | `s5_upd_main` ← 0x0686749e | 主函数四阶段全文（含共享类型定义）|
| | `s5_upd_progress_forward` ← 0x06867477 | 验签 cfg 进度回调（线性缩放转发）|
| `container.c` | `s5_upd_entry_count` ← 0x068c72f6 | 表项总数（门 ctx+0x10）|
| | `s5_upd_get_entry` ← 0x068c7306 | 取 24B 描述符（stride 0x5C/0x18 自适应）|
| | `s5_upd_name_cmp` ← 0x066bdd24 | NUL 终止比较（对齐优化版）|
| | `s5_upd_usbcharge_check` ← 0x0686740e | USBCHARGE 状态/版本/修订号门 |
| | `s5_upd_usbcharge_apply` ← 0x06867b4e | 读当前区→判定→068608d0 写 |
| | `s5_upd_result_check` ← 0x06867da4 | 全表 usbcharge 终检（阶段④前置）|
| | `s5_eep_ow_apply` ← 0x068c351c；`s5_eep_ow_copy_page` ← 0x068c3504 | eep_ow_a/b 影子页脚本（0x062A0000 区）|
| | `s5_eep_act_apply` ← 0x068c37ce | eep_act_a/b ← 0x06320000（flags\*0x80）|
| | `s5_eep_fix_copy_page` ← 0x06867e0a | eep_fix 页恢复 ← 0x06300000+page\*0x200 |
| | `s5_tpl_history/lens_hist/fileinfo/ninsho_db/wifi_info/menu_save` ← 0x068c37dc/3802/3826/384a/386e/3892 | 六模板（保留掩码 + 固定 NAND 目标）|
| | `s5_memcpy` ← 0x066c22b4；`s5_memset0` ← 0x066c261c；`s5_strncmp` ← 0x068f905c | libc shim |
| `crypto.c` | `s5_upd_ctx_reset` ← 0x068c697c | ctx 前 0x6C 清零 |
| | `s5_upd_set_container_window` ← 0x068c69ce | 容器窗（缺省 0x0FC00000+0x703E0000）|
| | `s5_upd_set_source_window` ← 0x068c69b6 / `s5_upd_set_source_file` ← 0x068c698c | 双源设置 |
| | `s5_upd_set_mode_byte` ← 0x068c69c8 | 头取反标志（caller[1]）|
| | `s5_upd_container_open` ← 0x068c6a16 | UPD 头解析（双源布局 + 取反变体）|
| | `s5_upd_set_key` ← 0x068c69ec | **set-key（slot88←ctx+0x34）** |
| | `s5_upd_set_pubkey` ← 0x068c72de | 公钥对象 → ctx+0x64 |
| | `s5_upd_verify` ← 0x068c72aa | 验签分发（大/小容器）|
| | `s5_upd_verify_full` ← 0x068c6dfa | 大 worker：ECDSA+解密+SHA 全循环 |
| | `s5_upd_verify_small` ← 0x068c6b14 | 小容器 worker（IV=hdr+0x80）|
| `flash_program.c` | `s5_flash_begin/end` ← 0x06860964/0x06860990 | 临界区（信号量 8+计数 0x08AB4766）|
| | `s5_flash_loader_erase_check` ← 0x068096da | bit17 前置擦除/校验 |
| | `s5_flash_loader_block` ← 0x06860a52 | 第一片：loader1+2+3 连写（0x30B 命令）|
| | `s5_flash_select_data_part` ← 0x0680970a | 第二片前置（storage_unit−4）|
| | `s5_flash_write_program` ← 0x0680972e | 第二片：program 整段 |
| | `s5_flash_write_sectors` ← 0x06809758 | 第三片：逐条目扇区连写 |
| | `s5_flash_engine` ← 0x068608d0 | 异步写引擎（usbcharge）|
| | `s5_flash_write_at` ← 0x068099b6 / `s5_flash_rw_at` ← 0x06809992 / `s5_flash_rw_at_ex` ← 0x068098b2 | 0x40xxxxxx 地址层（保护区表+读改写）|
| `update_control.c` | `s5_drv_update_gate` ← 0x068c74fe | 控制块 +0x00==1 → 驱动更新 |
| | `s5_drv_update_run` ← 0x068c73d0 | 驱动更新器（slot98 + 0x06F53800）|
| | `s5_menu_save_stream` ← 0x068c75c4 | menu_save 增量写（0x428A0000+used）|
| `_tools/pool_dump.py`、`_tools/thumb_dis.py` | — | 池解析/Thumb 反汇编分析脚本 |

---

## 3. 数据结构

**更新器 ctx（0x164B，栈上）**：+0x00 文件源对象 / +0x04·08 内存窗基·偏移 / +0x0C 头取反模式 /
+0x0D 源类型(0 文件,1 窗口) / +0x0E 窗已设 / +0x0F 已解析 / **+0x10 已验签** /
+0x14·18 容器窗基·偏移 / **+0x2C 数据基址** / +0x30 数据长 / **+0x34 AES key(16B)** /
+0x54 key 长 / **+0x58 头指针** / **+0x5C 表指针** / +0x64 ECDSA 公钥对象 / +0x68 允许无签名 /
+0x69 key 已设 / +0x6A 公钥已设 / +0x88 strict 副本。

**24B 条目描述符**：`{char name[12]; u32 data(RAM=payload+tag32); u32 size; u32 flash_off}`。

**loader 写命令（0x30B）**：`{mode(回调槽&~0xFF), -, src(loader1 RAM), -, 0x1000, -,
src+0x1000, 进位, 块长−0x1000, −1, storage 单位(u16), -}` → `06407758`。

**AES-CBC 对象**（WORKLOG §4.4 权威）：+0x160 IV / +0x170 key / +0x190 mode；vtable
+0x08 set_IV、+0x0C set_key、+0x1C rekey、+0x24 decrypt_inplace。**容器实现为 5 轮**。

**更新控制块 0x06318000**：+0x00 u16 模式(1=驱动更新放行) / +0x08 u16 USBCHARGE 状态 /
+0x0A u16 修订号 / +0x18 u8 六数据保留掩码 / **+0x1A u16 验签跳过开关** /
+0x1C u16 更新锁定 / +0x1E u16 严格标志泵（→0x08AA700C）。

**容器头关键位**：+0x0C 模型串 / +0x1C u16 包版本（须严格大于装机 caller+0x10）/
+0x20 类型（低 nibble==0 → 跳版本门；bit16/bit17 见五项门；低 nibble==4 → 收尾跳过
0x0642c112 复位）/ +0x2C 哈希类型 / +0x34 AES 类型 / +0x3C 数据尾标签 / +0x40 整体 SHA。
**条目（92B）**：name[12] / +0x0C tag32 / +0x10 size / +0x14 flash_off / +0x18 flags(bit0=加密)
/ +0x1C SHA-256(明文) / +0x3C IV(16B)。

---

## 4. 【自定义固件开发要点】

### 4.1 【伪造容器最小充分结构】——五项集齐门的最终结论
- **最小充分结构**（想走完整更新器路径、且不改头类型位）：
  `loader1 + loader2 + loader3 + program` 四个实条目 + **storage 空占位条目（size 必须为 0，
  flash_off=0x1240000 或缺省）** + 其余 43 项任意子集（含 0 个）。
- **更小的合法结构**：把 `hdr+0x20` **bit17 清零**（V29 官方即是 0）且不带 storage 条目
  （或 storage 基址=缺省）→ **五项门完全不生效**：仅 `program` 一个条目（flags=2 明文）即可
  走完装配→验签→应用→编程全程；阶段④各写步按"发现即写"独立门控
  （loader 块=三项齐、program=有该项、其余=逐条目）。
- 硬约束清单：①`UPD\0` 魔数、块大小 hdr+4/+8 ≤ 0x200；②hdr 副本前 0x40B 与首头一致；
  ③`hdr+0x3C` 数据尾标签 = 0x200+Σ(尺寸)；④ECDSA（0x2A0..0x142C）+ 逐条目 SHA 双绑定
  （除非开关置 1）；⑤storage 条目 size==0；⑥EEPROM 家族/eep_*/六模板条目会被机身影子
  **改写后再落盘**（明文 SHA 在改写前已验过，改写不影响校验但决定最终字节）；
  ⑦头 `+0x20 低 nibble==4` → 收尾跳过 `0642c112` 复位（官方包行为）。

### 4.2 ECDSA 授权墙现状
- 表被改动 → P-256 签名失效且**私钥不可得**（公钥 0x06F53722 在明文 program 内可换，
  但"换公钥"本身需要先把自制 program 刷进去 → 鸡生蛋）。官方流程内改表无解
  （无 key 混合重打包路线不可行，均已在 `VERIFIED_FACTS.md` 证伪）。
- 现存三条翻墙路：①**开关 0x06318000+0x1A=1**（跳 ECDSA+跳全部分区 SHA，flags=2 明文直过）；
  ②服务模式代码执行**主动调用** `0x686749e`（O3 路线，caller 契约见 `updater_main.c`
  的 `S5_CALL_*` 注释，key/进度/模式字全部在栈上可构造）；③硬件。
- key 与 5 轮 AES 在手（slot88 = `194364775255595d04e48de2b15e5c2c`），
  伪造**加密**条目也已可行（KEY_ASSESSMENT：内容加密解决，授权仍靠上面三条）。

### 4.3 签名跳过开关与跨 build 铁律
- **本 build（V29 官方 program.bin）**：开关 = `u16@0x06318000+0x1A`（0x68c7048 读点）。
  RE_PROGRAM §3 记的 `*0x6867748`（=0x08AA700C）实为"严格/USB 标志"（控制块 +0x1E 泵入，
  0x681ee9c 写、0x68674ac 读）——**不可混用**。
- **装机 build（0x868…）**：开关 = `u16@0x8631801A`（VERIFIED_FACTS §10 实证）。
  两个 build 的控制块同名同址但周边字段语义有漂移（装机 +0x1A 语义已被用户实锤），
  **跨 build 不可套用本文件字段表**——一切以各自 build 的反汇编为准。
- 跳签副作用：开关==1 同时关闭逐条目 SHA（verify_enabled=0），即"免验签"是全链免验，
  不是只免 ECDSA。

### 4.4 其他实操要点
- 错误码速查：0x80000001 参数/偏移 | 0x80000002 源无效 | 0x80000005 未验签即取表 |
  0x80000006 哈希/类型/块尺寸 | 0x80000007 有签名但未配公钥 | 0x8000000B
  (0x80000064−0x59) USBCHARGE 读/判定失败 | 0x8000000C
  (0x80000064−0x58) 通用/flash 失败 | 0x8000000E 版本查询失败 | 0x80000015 修订号失配 |
  0x80000064 魔数/五项门/存储条目非空 | 0x80000065 无签名容器被拒 | 0x80000066
  ECDSA 或逐条目 SHA 不匹配 | 驱动族成功值=5（0x6860a52/068608d0/06449314 通用）。
- `hdr+8<0x200` 的小容器走 `068c6b14`（IV=头+0x80），是 EPROM/镜头数据文件格式，
  与 V29 主容器（块 0x200）不同路。
- 模式 `caller[2]==3`：阶段③全部条目跳过应用（只做验签+按表编程）。
- `caller[3]!=0`：收尾进特殊链 `0683918e/0685fcca/06878f74`（服务/工程模式相关，未展开）。
