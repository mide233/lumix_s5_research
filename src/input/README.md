# input/ —— 按键事件表（keyevent_tbl）全量重建

> **【字节级勘误 2026-12-10】**：直接复核 `output/decrypted/program.bin` 确认：
> 1. 本表**真实起始 VA 为 `0x06F1003C`（file `0xC9003C`），结构体布局为 `{uint32_t code; const char *name;}`**（共 129 项至 `0x06F10444`），而非早期按 `0x06F10040` 解析的 `{name, code}`！
> 2. **推翻旧“零静态引用”结论**：字面量池 **`0x0664C04C`** 直接指向 `0x06F1003C`，消费者函数 **`0x0664BF94`** 遍历 `[0..124]` (`cmp r4, #0x7d`) 匹配名称并向队列 `0x115` 投递 `0x0011F002`（后 4 项 `[125..128]` 为动作修饰符 `OPEN/TRIGGER/REPEAT/ONE_SHOT`）。
> 3. **完整 129 项精确码值表请直接查阅 [`notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md`](../../notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md) §1.5**；下方旧正文与 `keyevent_tbl.c` 为早期按 `0x06F10040` 解析版本，存在 4 字节整体错位，仅留作历史存档对照。

**一句话职责**：把 program.bin 内按键事件表 dump 成常量参考数组（含英文名原文与六段分区注释）；**注意下方历史正文及 `keyevent_tbl.c` 为早期按 `0x06F10040` 解析版本，存在 4 字节错位**。

## 核心发现

1. **129 项全量字节级 dump 完成**：表 = VA 0x06F10040..0x06F10448（file 0xC90040..0xC90448），8B/项 `{u32 name_ptr; u32 event_code}`；129 个名字指针（0x07084c60..0x070852d8 簇）**全部成功回读**，无一悬空 → 表完整无损，本目录即权威拷贝。
2. **与 RE_PROGRAM §5 交叉核对：全吻合 + 两处澄清（本 dump 为字节级权威）**：
   - 位图段逐项吻合：DOWN=1/LEFT=2/POWER_OFF=4/**SHUTTER_HALF=0x200**/**SHUTTER_FULL=0x800**/Q_MENU=0x4000/IA=0x80000/ISO=0x1000000/WB=0x2000000/CONTROL_DIAL_L/R=0x8000000/0x10000000/ZOOM_WIDE/TELE=0x20000000/0x40000000；
   - MODE_DIAL 档位段吻合：IA=0xb/P=0x10/A=0x11/S=0x12/M=0xd/MOVIE=0x17/C1/C2/C3=0x18/0x1a/0x1e/PANORAMA=0x13/SCENE=9/CREATIVE=2；
   - DRIVE_DIAL 段吻合：SINGLE=0/BURST=5/4K=6/POST_FOCUS=3/SELF=4/INTERVAL=1/BURST2=0；
   - 澄清① KEY_UP=**0x8**（笔记"初判 4 待核"至此定谳）；澄清② FUNCTION_**4**=0x80000000、FUNCTION_**5**=0x800000（笔记"5=0x80000000"的映射反了，实为 F4=bit31）。
3. **原表自带复用值与异常值（非笔误，原样保留）**：WAIT 与 ZOOM_LEVER_WIDE 同为 0x20000000；GRIP_JOYSTICK_CENTER=0x16（段外异常——疑复用档位段语义，NOTE(推测)）。段的唯一性只在段内成立，跨段码值可复用 → **消费方必须按"段/索引"而非纯码值解释**。
4. **隐藏工程功能名实锤在手**：COLOR_BAR（0x0708506d）、TEST_TONE、FORMAT_SD_CARD（0x07084d5e）、SYSTEM_FREQUENCY、NOTIFY_OVERHEAT(=7)、NEXT/PREV_LANGUAGE、LED_POWER/SELF/WIFI/SD_CARD1/2、STATUS_LCD_BACKLIGHT_SWITCH 等 34 项功能命令段全部带名入册；命令段大量 code=0 → 语义由表索引/后续参数承载（NOTE(推测)：协议字典按名匹配后由索引分派）。

## 零静态引用终判（对按键模拟开发的意义）

RE_PROGRAM §5 权威结论：表基址/表尾/0x06F10000 页基址/表内指针在 program.bin 全文件的静态命中**均为高熵数据流偶现**；字面量池与 movw/movt 两条通道双负 → **本表零静态引用**：
- 引用方式 = 初始化代码**运行时构造基址**（表驱动装载，加载后基址在寄存器/数据链里），或
- 表作为**外部协议名字字典**（psm/遥控协议"名字→码"匹配型，与 psm 菜单溢出研究线天然衔接）。

**对按键模拟（DOOM 输入/遥控 UI）的直接含义**：
1. 码值本身已是完整资产——半按快门 0x200 之类不必再逆向；但**不能靠"谁引用了表"找到按键分发器**（静态链是断的），按键注入点须另寻：要么 hook 按键状态轮询/中断消费函数（输入硬层），要么走协议字典路径（若是 psm 字典，伪造协议消息即可注入按键事件，改动面更小）。
2. 排查思路建议（后续工作）：对 0x06F10040 做**运行时数据流追踪**（如 RE_PROGRAM §8 待办——从 0x686749e 反编译后的数据链再追），或对 0x0708xxxx 名字串逐个反搜协议 handler（psm/ptpip 的字符串表匹配处）。
3. 复用值提示：遥控 UI 想区分 WAIT 与 ZOOM_LEVER_WIDE 时不能只发 0x20000000——需按段索引或时序语义区分，避免误触发变焦。

## 文件/函数清单

| 文件 | 内容 | 说明 |
|---|---|---|
| keyevent_tbl.c | `s5_keyevent_table[129]` | 全表常量数组：129 行，含英文名原文注释、name 指针 VA 注释、六段分区注释（位图/转盘/摇杆/MODE_DIAL/DRIVE_DIAL/功能命令）、核对结论头注 |

（本目录为数据资产重建，无函数逻辑；表在原固件中无静态消费者函数可列——见上节终判。）

## 数据结构

```c
typedef struct s5_keyevent_entry {
    const char *name;   /* 指向 0x0708xxxx 字符串簇（dump 时逐个回读核对） */
    uint32_t    code;   /* 位图 bit（段1）/ 段内编号（段2/3）/ 档位值（段4/5）/ 命令参数（段6） */
} s5_keyevent_entry_t;  /* 8B/项 × 129 @ VA 0x06F10040 (file 0xC90040) */
```

段布局：[0..33] 物理按键位图｜[34..61] 转盘/拨杆/弹出机构｜[62..71] 操纵杆 8 向+中心（含 grip 变体）｜[72..83] MODE_DIAL｜[84..89]+[112] DRIVE_DIAL｜[90..111]+[113..128] 功能命令。

## 【自定义固件开发要点】

1. **DOOM 输入映射表可直接抄**：位图段即 bitmask 键盘语义（DOWN/LEFT/RIGHT/CENTER/PLAY/DELETE/SHUTTER_*…），转盘/摇杆段当轴用；`s5_keyevent_table` 数组本身就是 `enum` 化的键名→码字典，头文件级即取即用。
2. **半按快门 = 0x200 是已实证的侧载触发器**（SD_TEST_RUNBOOK：正常模式半按触发 payload）——按键模拟 payload 若复用同一 hook 点，注意别把自己的注入事件再喂回触发键（防自触发循环）。
3. **隐藏工程功能的调用面在"名字+索引"而非码值**：COLOR_BAR/TEST_TONE/FORMAT_SD_CARD 码全为 0 → 想从固件内部触发它们，需要找到字典消费者按**索引/名字**分派的入口（结合零静态引用终判，入口在运行时数据链或 psm 协议侧——这是下一步逆向目标，本表已把"该找哪些名字"钉死）。
4. **FORMAT_SD_CARD 慎用**：名字实锤 + KEY_DELETE_LONG_PRESS(0x2000) 与之配对——遥控/模拟层若误发长按删除将走向格式化流程；实验 payload 应把 DELETE 长按从可注入集合里剔除。
5. **两 build 适配**：表位于资源区（0x06F1xxxx 属 0x200000+ 不变区，DECRYPTED_PRODUCTS_ANALYSIS §3.2），V29 与装机一致 → 装机侧载 payload 可放心硬编码本表码值。
