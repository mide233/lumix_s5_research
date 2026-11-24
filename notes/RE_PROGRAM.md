# S5 主固件 program 逆向工程记录（RE_PROGRAM）

> 对象：官方 V29 `output/decrypted/program.bin`（16,674,816B，VA 基址 0x06280000，Thumb/ARM 混合 ThreadX）。
> 反编译产物：`output/decompiled/program/`（24,163 函数 .c + _index.csv）。
> 本文 = P0 阶段成果：字面量池消费链 + 更新器主循环破案 + 音效/koutei 链入口。
> 结论日期：2026-11-24。

---

## 1. Ghidra 伪代码引用规律（方法论）

- **`ldr literal` 引用在反编译里呈现为 `DAT_<字面量池地址>`，值不内联**——直接 grep 目标值（如 `0x6318000`）零命中 ≠ 零引用。
- 正确流程：① Python 扫 program.bin 找目标值的字面量池位置（file off + 0x06280000 = 池 VA）→ ② grep `DAT_<池VA>` 找引用函数。
- **真正的主力引用形态是 16 位 ADR（±1KB 池邻串）**：全 program 实测字符串引用 4,203 处中 ADR 占 4,071（97%），u32 字面量池扫描仅得 1,040 处（漏 3/4）；**MOVW+MOVT 配对实测为 0**——`movw r7,#0x140` 是 320/240 画幅数值常量而非地址拼接（旧判修正）。导航“谁引用 X”应从 ADR 半字扫描起步，池扫描与直查立即数各作补充。
- 反编译文件名 = `<8位入口VA>_FUN_*.c`；`_index.csv` = name,address,body_file 共 24,163 行。

## 2. 字面量池命中总表（Python u32 全扫）

| 目标值 | 池 VA | 引用函数 | 身份 |
|---|---|---|---|
| 0x06318000 更新控制 | 0x644925c | 0x06448ea6（0x06448caa 状态机族内） | 真消费者；FUN_0644912e 只消费池 0x6449270=0x08ab1410 |
| 0x06318000 | 0x681eb7c | FUN_0681e6ba | 消费者 |
| 0x06318000 | 0x681efb0 | 0x681ee9c | 真消费者；FUN_0681ef40 实消费 0x08aa700c+8 |
| **0x06318000** | **0x6867740** | **FUN_0686740e** | **USBCHARGE 表项判定（更新器）** |
| 0x06318000 | 0x68c38d0 | 六个模板函数 068c37dc..068c3892 | 真消费者；FUN_068c347c 是哈希对象输出装配器（不读控制块） |
| 0x06318000 | 0x68c71cc | 0x68c7048（大 worker 验签开关读取） | 真消费者；0x68c6dfc 命中为 push.w 中间半字假阳性 |
| 0x06318000 | 0x68c75bc | 0x68c750e（0x68c74fe 门函数） | 真消费者；thunk@068c73cc 只是 veneer b.w 0x78948da |
| **0x08AB4E88 slot88 key** | **0x6867750** | 更新器主循环 0x686749e | **容器 AES key 槽** |
| 0x08AB4E00 UART 表 | 0x644dcb4 | FUN_0644dc94 | UART 驱动指针表+状态机（非 ThreadX 区） |
| 0x06E35100 音效表 | 0x6479eec | FUN_06479e5e | 音效表读取函数 |
| 0x00F00140 koutei buf | （池零命中） | FUN_06771864:192 | ADR/立即数型，koutei 解析器 |
| 0x06F10040 按键表 | （池零命中） | 表驱动/movw 型 | 待追 |
| 0x070D57AD 模板区头 | 0x06caecfc | （无引用） | **高熵数据流偶现误判，已排除——见 §7** |

> 注：上表 5 处归属已按 src/updater 的 pc 相对回扫实证修正（2026-11），证据见 `src/updater/update_control.c` 文件头。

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

- 字符串族：`eep_ow_a / eep_ow_b / eep_adj / USBCHARGE / loader1 / loader2 / loader3 / program / storage`（48 表项名比较族；旧读 EXTF/RLXU/INT 系误读，见 §3 勘误）。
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

### 主函数反编译全解（program_seed/0686749e_entry_686749e.c，417 行全文已读）

> seed 已完成（CreateFunc 686749e:t → FarmSeed 项目全量重导出 24163 文件）。以下为完整控制流。

**阶段 1（容器打开 + AES/ECDSA 装配）**
- `uStack_108 = (*pcRam06867748 != 0)`——0x6867748 池字指向 RAM **0x08AA700C**（"严格/USB"标志，由控制块 +0x1E 泵入），**不是验签开关**；验签跳过开关真身见本节末尾「勘误」。
- 来源分流：`param_1[7]==0` → flash 基址 0xfc00000 + iRam0686774c；否则 `param_1[8]`（USB/SD 路径）；`*param_1!=0` → FUN_0685c660 USB 更新分支；FUN_066c1ae8(基址,1)=开容器。
- AES/ECDSA 对象链（与 §asm 现场一一对应）：068c697c(new)→068c69ce(init)→068c69b6/068c698c(set-IV)→068c6a16 → **068c69ec(obj, slot88=0x08AB4E88, 0x10)=set-key** → **068c72de(obj, 0x06f53764)=ECDSA 公钥** → 068c72aa(obj,cfg)=完整配置（USB 更新 cfg 含 0x6867758+计数 100+0x32）。
- func_06867cc4(iStack_138, param_1, uStack_108)=**签名验证（带跳过开关）**；成功 → 06867d8c 进度日志。

**阶段 2（48 表项第一遍：分类扫描 + 五项集齐门）**
- func_068c72f6(obj)=表项总数；FUN_068c7306(obj,i,&desc)=取 24B 描述符；FUN_066bdd24 按名分流 loader1/loader2/loader3/program/storage 到 5 个栈槽。
- flags 位：`*(desc+0x20)<<0xe<0`=加密位（bit17）；`<<0xf<0`=bit16。
- **五项集齐门（code_r0x0686778e）**：loader1+loader2+loader3+program+storage 五槽**全非零才进第二遍**——loader 家族完整性门，缺一即中止。
- storage 基址：缺省 0x92<<0x11=**0x1240000**；表内有 storage → 用其 flash 地址字段>>0x11。

**阶段 3（第二遍：逐项应用）**
- loader1/2/3 → 特殊路径（code_r0x06867938）；**eep_ow_a/eep_ow_b/eep_adj**（池串 0x6867b8c/b98/ba4，旧读 EXTF/RLXU/INT 系误读）→ func_068c351c(基址,开关,flags&0xf)=**EEPROM 实时影子刷新**——写 flash 前一律用机身影子（0x062A0000/0x062E0000/0x06320000/0x06300000/0x0631C020 "DC-S5"）覆盖容器镜像。
- **eep_fix**（flags==4 特判）：FUN_066c22b4(+0x1c020, iRam06867c14, 0x10)+FUN_066c22b4(+0x1c040, +0x20, 6)+func_06867e0a(0xbf)+func_06867e0a(0xff)——EEPROM 参数修复。
- eep_act_a/b → 068c37ce；**flags=2 数据模板六项**（history/lens_hist/fileinfo/ninsho_db/wifi_info/menu_save）→ 068c37dc/3802/3826/384a/386e/3892（带尺寸+flags&0xf）。

**阶段 4（flash 编程三步）**
- func_06867da4(obj,总数)=全表结果检查。
- ① loader1+2+3 flash 地址串联（iStack_94+7c+64）→ **func_06860a52 + FUN_06860964(1) 写第一片**。
- ② program+storage → **func_0680970a(0, uVar5-4) + func_0680972e 写第二片**。
- ③ 第三遍循环：其余表项 → **func_06809758((偏移>>9, 尺寸>>9, 基址))** 按 512B 扇区连写。

**收尾**：进度 100%+FUN_066c23e8(1000) 延时+06867d6e；flags&0xf!=4 → func_0642c112()；param_1[3]!=0 → 0683918e/0685fcca/06878f74 特殊模式链；错误码 DAT_06867b88/-0x58。

### 对主线的意义

- **验签跳过开关真身 = u16@0x06318000+0x1A**（读点 0x68c7048；==1 时同时跳 ECDSA 与全部分区 SHA）；0x6867748 池字实为 0x08AA700C"严格/USB"标志（泵入 +0x1E）。O3 路线（主动调用免验签更新器）以此开关为准（V29 VA；装机 RAM 视角 +0x80000000）。
- **五项集齐门 + 三步 flash 编程** = 伪造容器的最小充分结构：loader1/2/3/program/storage 五项齐全 + 其余 43 项任意子集即可走完整更新器路径。
- eep_fix/eep_ow_a/eep_ow_b/eep_adj 特判 = 容器内非标准分区的应用钩子（EEPROM 影子改写族）。

### 勘误（src/updater 全量重建后，2026-11）

- **验签开关**：真身 = `u16@0x06318000+0x1A`（==1 同时跳 ECDSA 与全部分区 SHA）；旧判 `0x6867748` 实为 RAM `0x08AA700C` 的"严格/USB"标志指针，仅泵入控制块 +0x1E。
- **池区字符串**：`0x6867b8c/b98/ba4` = `eep_ow_a / eep_ow_b / eep_adj`（全 bin 无 EXTF/RLXU）；068c351c = EEPROM 实时影子刷新。
- **五项集齐门**：仅在 hdr+0x20 bit17 置位、或 storage 基址非缺省且 bit16 置位时生效；storage 缺省基址 0x92 时免门直通（V29 官方容器实际走免门路径）。storage 条目必须 size==0。
- **验签链几何**：签名=文件 0x220、被签区 0x2A0..0x142C（长 0x4C+92N）、条目=payload+0xEC+92i、IV=entry+0x3C、SHA=entry+0x1C、头自校验 SHA-256(payload) vs hdr+0x40。

## 4. 音效链（SOUND_TABLE.md 官方版交叉验证）

- **FUN_06479E5E = 音效表读取函数**：`DAT_06479eec + id*0x20` 表步进（28 项，`param_1<0x1c`）；`+4`=采样 VA、`+0x14`=PCM 字节数（采样点×2，16-bit）。
- FUN_06479F66 = 播放控制（错误码 ffee/ef/d6/d7/e7）；下游 FUN_065084ba(id) + FUN_0644dcb8(id, mask&7)。
- 与 SOUND_TABLE.md（装机实测表）**完美吻合**：表结构/步进/28 项/16-bit PCM 全一致——官方 V29 与装机音效链同源。

## 5. 🔥 keyevent_tbl 按键事件表（129 项全 dump + 零静态引用终判）

- **表本体 = VA 0x06F10040..0x06F10448（file 0xc90040..0xc90448）**：8B/项 `{u32 name_ptr; u32 event_code}`，共 **129 项**；名字指针指向 0x0708xxxx 字符串簇（FORMAT_SD_CARD@0x07084d5e 等）。
- **破案方法**：字面量/movw/movt 对表基址全负（movw #0x4e6a 仅 2 处数值巧合、movt #0x0708 全文件零）→ **把按键名字符串 VA 当指针值全文件反搜**，53 名全部命中 file 0xc90xxx。旧"字符串簇旁零指针表"误判系搜索窗口错（真表在 0x06F1xxxx）。
- **消费者静态引用终判负**：表基址/表尾/0x06F10000 页基址/表内指针在全文件中的全部命中均为 misaligned 高熵数据流偶现（pre/post 无池特征）→ **keyevent_tbl 在 program.bin 内零静态引用**，引用方式为寄存器/参数传递（初始化代码运行时构造基址）或作为外部协议名字字典（psm/遥控协议匹配型）。

### 物理按键位图段
| 键 | 码 | | 键 | 码 |
|---|---|---|---|---|
| DOWN | 0x1 | | SHUTTER_HALF | **0x200** |
| LEFT | 0x2 | | MOVIE | 0x400 |
| POWER_OFF | 0x4 | | **SHUTTER_FULL** | **0x800** |
| KEY_UP | 0x8（初判 4 待核） | | EXPOSE | 0x1000 |
| RIGHT | 0x10 | | AF_AE_LOCK | 0x2000 |
| CENTER | 0x20 | | Q_MENU | **0x4000** |
| PLAY | 0x40 | | LCD_EVF | 0x8000 |
| DISPLAY | 0x80 | | FILM | 0x10000 |
| DELETE | 0x100 | | LPSW | 0x20000 |
| IA | 0x80000 | | AF_MF | 0x40000 |
| FUNCTION_1..5 | 0x100000..0x800000（5=0x80000000） | | ISO | 0x1000000 |
| WB | 0x2000000 | | KURU_PON | 0x4000000 |
| CONTROL_DIAL_L/R | 0x8000000/0x10000000 | | ZOOM_WIDE/TELE | 0x20000000/0x40000000 |
| WAIT | 0x20000000 | | CAPTURE_SCREEN | 0 |

### 转盘/拨杆段
FRONT/REAR_DIAL、GRIP_FRONT/REAR_DIAL、FUNCTION_LEVER、RING_DIAL×2、STROBO_POP_UP、ND_FILTER、JOYSTICK 8 向+CENTER、GRIP_JOYSTICK 8 向。

### 模式/驱动转盘档位
- MODE_DIAL：IA=0xb、P=0x10、A=0x11、S=0x12、M=0xd、MOVIE=0x17、CUSTOM_1/2/3=0x18/0x1a/0x1e、PANORAMA=0x13、SCENE=9、CREATIVE_CONTROL=2。
- DRIVE_DIAL：SINGLE=0、BURST=5、4K_PHOTO=6、POST_FOCUS=3、SELF=4、INTERVAL=1、BURST2=0。

### 功能命令段（隐藏工程功能名字实锤）
NEXT/PREV_LANGUAGE、SET_OSDDSPMODE/PC/MSG(_ONE_SHOT)/MD、CLEAR_OSDMSG、LED_POWER/SELF/WIFI/SD_CARD1/2、**COLOR_BAR、TEST_TONE、FORMAT_SD_CARD**、SYSTEM_FREQUENCY、ASPECT、PICTURE_SIZE/QUALITY、MOVIE_FORMAT、NOTIFY_OVERHEAT=7、FRONT_FN_LEVER、KEY_VIEW_MODE、STATUS_LCD_BACKLIGHT_SWITCH、FUNCTION_SW、OPEN、TRIGGER、REPEAT、ONE_SHOT、KEY_RESET/SET/TRIELMAR/4K_PHOTO/MODE/OIS。

### 主线价值
- **按键模拟直接资产**：侧载二进制可用这些码做 DOOM 输入/遥控 UI；隐藏工程功能（COLOR_BAR/TEST_TONE 等）入口名字+码在手。
- 与 DEV_ASSIST_FINDINGS 旧 96 名称表交叉吻合（SHUTTER_HALF=0x200/FULL=0x800/Q_MENU=0x4000）。

## 6. koutei.dyc 解析器（入口定位）

- **FUN_06771864 = koutei 解析器入口**（`local_fc = 0xf00140` @ .c:192）——scratch 解析缓冲 VA 0x00F00140 的消费者，与 DECRYPTED_PRODUCTS_ANALYSIS §3.8 koutei_kao（DYC0 头 +0x0C=0x00F00140）闭环。
- 待深挖：解析器完整流程（TV_PIC/LCD_PIC DYC 格式字段消费）。

## 7. key 模板搬运者（负结果 + 修正）

- ~~模板区头 0x070D57AD 的池引用 @0x06caecfc~~——**判定为高熵数据流偶现，非字面量引用**（0x06caecfc 周边 ±36B 全是 0xc6c98000/0x59ecfe7 类随机 u32，且 Thumb ldr literal 线扫 0x06cae000..0x06caf000 零命中指向它）。
- **终判：program 内对 key 模板区（0x070D5780..0x070D59FF）的字面量级引用为零**（全文件 u32 窗口扫描唯一命中已排除）。
- 搬运者候选收窄：① postboot 压缩体内（P5，受阻压缩算法）；② 表驱动/寄存器计算间接引用；③ 运行时派生（非直接拷贝）；④ 模板区为死数据、RAM 槽另有写入机制。
- 模板区本身（file 0xE55700..0xE55900）两 build 字节级一致的事实不变（DECRYPTION_WORKLOG §5.1）。

## 8. 待办清单

1. CreateFunc seed 0x686749e → 更新器主函数完整反编译（48 表项循环/版本门/签名开关）。
2. ~~0x06caecfc 引用者追踪~~ **已完成（负结果）**：高熵数据流偶现误判已排除；program 内 key 模板区字面量级引用为零（§6 终判）。搬运者候选收窄为 postboot 压缩体/表驱动/运行时派生/死数据四种假设（§7）。
3. ~~按键表 0x06F10040 消费链~~ **已完成**：本体 129 项全 dump（§5）；零静态引用终判（引用=寄存器传递或外部协议字典）；待 0x686749e seed 反编译后从运行时数据流再追。
4. 0x06318000 更新控制其余消费者（FUN_0681e6ba/0681ef40/068c347c）逐个定性。
5. EVM 工程菜单/工厂模式入口（DEV_ASSIST_FINDINGS §2 线索）。

## 环境速查

- program 反编译根：`output/decompiled/program/`（24,163 文件）。
- capstone 双参 `Cs(CS_ARCH_ARM, CS_MODE_THUMB)`；literal 目标=(addr+4)&~3+imm（Thumb）。
- CreateFunc.java 参数 `<hexaddr[:t]>`（:t=Thumb TMode）。
