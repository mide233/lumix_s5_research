# S5 主固件 program 逆向工程记录（RE_PROGRAM）

> 对象：官方 V29 `output/decrypted/program.bin`（16,674,816B，VA 基址 0x06280000，Thumb/ARM 混合 ThreadX）。
> 反编译产物：`output/decompiled/program/`（24,163 函数 .c + _index.csv）。
> 本文 = P0 阶段成果：字面量池消费链 + 更新器主循环破案 + 音效/koutei 链入口。
> 结论日期：2026-11-24。

---

## 1. Ghidra 伪代码引用规律（方法论）

- **`ldr literal` 引用在反编译里呈现为 `DAT_<字面量池地址>`，值不内联**——直接 grep 目标值（如 `0x6318000`）零命中 ≠ 零引用。
- 正确流程：① Python 扫 program.bin 找目标值的字面量池位置（file off + 0x06280000 = 池 VA）→ ② grep `DAT_<池VA>` 找引用函数。
- **movw/movt 拼接型引用是反例**：值不出现在池里，但会以立即数出现在反编译文本中（如 koutei 缓冲 `0xf00140` 直接出现在 `FUN_06771864.c:192`）。两种模式都要查。
- 反编译文件名 = `<8位入口VA>_FUN_*.c`；`_index.csv` = name,address,body_file 共 24,163 行。

## 2. 字面量池命中总表（Python u32 全扫）

| 目标值 | 池 VA | 引用函数 | 身份 |
|---|---|---|---|
| 0x06318000 更新控制 | 0x644925c | FUN_0644912e | 更新器周边初始化族 |
| 0x06318000 | 0x681eb7c | FUN_0681e6ba | 消费者 |
| 0x06318000 | 0x681efb0 | FUN_0681ef40 | 消费者 |
| **0x06318000** | **0x6867740** | **FUN_0686740e** | **USBCHARGE 表项判定（更新器）** |
| 0x06318000 | 0x68c38d0 | FUN_068c347c | 消费者 |
| 0x06318000 | 0x68c71cc | FUN_068c69ec | **set-key（更新器 ctx 初始化）** |
| 0x06318000 | 0x68c75bc | thunk@068c73cc | 消费者 |
| **0x08AB4E88 slot88 key** | **0x6867750** | 更新器主循环 0x686749e | **容器 AES key 槽** |
| 0x08AB4E00 UART 表 | 0x644dcb4 | FUN_0644dc94 | UART 驱动指针表+状态机（非 ThreadX 区） |
| 0x06E35100 音效表 | 0x6479eec | FUN_06479e5e | 音效表读取函数 |
| 0x00F00140 koutei buf | （池零命中） | FUN_06771864:192 | movw/movt 型，koutei 解析器 |
| 0x06F10040 按键表 | （池零命中） | 表驱动/movw 型 | 待追 |
| 0x070D57AD 模板区头 | 0x06caecfc | （Ghidra 未识别区） | **key 模板搬运者候选，待 seed** |

## 3. 🔥 V29 官方更新器主循环破案（0x686749E）

**主函数入口 = 0x686749E**（`push.w {r0,r1,r4-r8,sb,sl,fp,lr}`）——与装机版 full updater **0x8686749E 同地址零漂移**：官方 V29 program 与装机 build 更新器代码字节级一致（VA==PA-0x80000000）。

### 解密/验签现场（capstone Thumb 线扫 0x6867400..0x6867c00）

```asm
0x6867570 bl 0x6867cc4            ; 前置（疑 SHA/读）
0x6867578 ldr r1,[pc,#0x1d4]      → r1=0x08AB4E88 slot88 key 指针
0x686757a movs r2,#0x10           ; key 长度 16
0x686757c mov r0,sp               ; ctx（栈上）
0x686757e bl 0x68c69ec           ; 【set-key(ctx, slot88_ptr, 16)】
0x6867582 ldr r1,[pc,#0x1d0]      → r1=0x06f53764 ECDSA 公钥 VA
0x6867586 bl 0x68c72de           ; 【ECDSA 公钥设置(ctx, pubkey)】
0x686758a ldr r0,[sp,#0x168]      ; 条目加密位（flags&1）
0x686758c cbz r0,0x68675aa       ; 明文条目跳过 set-IV
0x6867592 ldr r1,[pc,#0x1c4]      → 0x06867477
0x68675ac mov r0,sp; bl 0x68c72aa ; 【AES 完整初始化（含 IV sp+0xbc 装配）】
0x68675cc bl 0x6867d8c           ; 条目应用（r1=1, r3=0x32）
0x68675d8 bl 0x68604fe           ; 日志/进度
```

→ 与 DECRYPTION_WORKLOG §4/§5 的 AES 对象 vtable 语义（+0x08=IV / +0x0C=key）及 slot88 key 破案完全自洽。**更新器从 RAM 槽 0x08AB4E88 读 key、从 program 内 0x06F53764 读 ECDSA 公钥**（公钥在明文 program 里，与 KEY_AND_UPDATE_ASSESSMENT §O4 记录一致）。

### 池区 0x6867724..0x6867790（更新器数据段）

- 字符串族：`EXTF / RLXU / INT / USBCHARGE / loader1 / loader2 / loader3 / program / storage`（48 表项名比较族）。
- 指针族：**0x06318000 更新控制**、0x062a9000、0x08aa700c、0x703e0000、**0x08ab4e88 slot88**、**0x06f53764 ECDSA 公钥**、0x06867477。

### 辅助函数族

| 地址 | 身份 |
|---|---|
| 0x6867310 | push.w r4-r8,sb,lr（包装） |
| **0x686740e** | **USBCHARGE 表项判定**：FUN_068f905c(entry,"USBCHARGE",0xb) + 0x06318000+8/+10 状态与版本门 + DAT_06867744+0x288 比较 |
| 0x6867476 | push {r4,lr}（小包装） |
| **0x6867b4e** | **表项应用分发器**：读 blob 0x20000 → FUN_0686740e → `FUN_068608d0(DAT_06867c1c+0x10)` flash 编程，0x20001 尺寸门 |
| 0x68c69ec | set-key（ctx+0x34 ← slot88） |
| 0x68c72de | ECDSA 公钥设置 |
| 0x68c72aa | AES 完整初始化（IV 装配） |
| 0x68c347c | 更新控制消费者 |

### Ghidra 漏识别区（待办）

0x6867400..0x6867b4e 主循环体大段无函数定义（0686740e/06867b4e 之外）→ **CreateFunc.java seed 0x686749e（Thumb）**让 Ghidra 导出主函数完整反编译；确认 48 表项循环结构/版本门/0x06318000+0x1A 签名开关读取点。

## 4. 音效链（SOUND_TABLE.md 官方版交叉验证）

- **FUN_06479E5E = 音效表读取函数**：`DAT_06479eec + id*0x20` 表步进（28 项，`param_1<0x1c`）；`+4`=采样 VA、`+0x14`=PCM 字节数（采样点×2，16-bit）。
- FUN_06479F66 = 播放控制（错误码 ffee/ef/d6/d7/e7）；下游 FUN_065084ba(id) + FUN_0644dcb8(id, mask&7)。
- 与 SOUND_TABLE.md（装机实测表）**完美吻合**：表结构/步进/28 项/16-bit PCM 全一致——官方 V29 与装机音效链同源。

## 5. koutei.dyc 解析器（入口定位）

- **FUN_06771864 = koutei 解析器入口**（`local_fc = 0xf00140` @ .c:192）——scratch 解析缓冲 VA 0x00F00140 的消费者，与 DECRYPTED_PRODUCTS_ANALYSIS §3.8 koutei_kao（DYC0 头 +0x0C=0x00F00140）闭环。
- 待深挖：解析器完整流程（TV_PIC/LCD_PIC DYC 格式字段消费）。

## 6. key 模板搬运者（待办，下一优先级）

- 模板区头 0x070D57AD 的池引用 @0x06caecfc 落在 Ghidra 未识别区 → capstone 扫 0x06cae000..0x06caf000 找 ldr 目标==0x06caecfc 的函数，或 CreateFunc seed。
- 模板区（file 0xE55700..0xE55900）含 slot88/slot98 key + 64 字符 token + ThreadX 版本串；两 build 字节级一致；**搬运到 RAM 0x88AB4E00 区的写入者仍未定位**。

## 7. 待办清单

1. CreateFunc seed 0x686749e → 更新器主函数完整反编译（48 表项循环/版本门/签名开关）。
2. 0x06caecfc 引用者追踪 → key 模板搬运者定论。
3. 按键表 0x06F10040 消费链（movw/movt 型引用 grep）。
4. 0x06318000 更新控制其余消费者（FUN_0681e6ba/0681ef40/068c347c）逐个定性。
5. EVM 工程菜单/工厂模式入口（DEV_ASSIST_FINDINGS §2 线索）。

## 环境速查

- program 反编译根：`output/decompiled/program/`（24,163 文件）。
- capstone 双参 `Cs(CS_ARCH_ARM, CS_MODE_THUMB)`；literal 目标=(addr+4)&~3+imm（Thumb）。
- CreateFunc.java 参数 `<hexaddr[:t]>`（:t=Thumb TMode）。
