/**
 * keyevent_tbl.c —— Panasonic LUMIX DC-S5 (program.bin V29) 按键事件表参考 dump
 *
 * 【⚠ 勘误 2026-12-10 — 4 字节结构体错位】：
 *   直接复核 output/decrypted/program.bin 确认真实表始于 VA 0x06F1003C
 *   （file 0xC9003C），布局为 {uint32_t code; const char *name;}（129 项至
 *   0x06F10444）。本文件早期按 0x06F10040 {name, code} 解析，导致全部 129 项
 *   事件码整体错位 1 项（例如真值为 KEY_UP=0x4、KEY_DOWN=0x8、KEY_LEFT=0x1、
 *   KEY_RIGHT=0x2、KEY_CENTER=0x10、KEY_PLAY=0x20、KEY_DISPLAY=0x40、
 *   KEY_DELETE=0x80、KEY_SHUTTER_HALF=0x100）。请以 0x06F1003C {code, name}
 *   为准，本文件仅保留 129 项名称清单与段划分参考！
 *
 * 历史解析注：VA 0x06F10040..0x06F10448（file offset 0xC90040..0xC90448），
 * 129 项 × 8B {u32 name_ptr → 0x0708xxxx 字符串簇; u32 event_code}。
 * 来源：直接从 output/decrypted/program.bin 按表布局解析（本文件即全量
 * 字节级 dump，非抽样），名字字符串逐个读出核对；与
 * notes/RE_PROGRAM.md §5 的 53 名半表交叉吻合。
 *
 * ── 段结构（本表自带四段语义）─────────────────────────────────────────
 *   [  0.. 33] 物理按键位图段 —— code = 独占 bit 的事件位图
 *   [ 34.. 61] 转盘/拨杆/操纵杆段 —— code 段内重排（1/2/4/… 各自独立编号）
 *   [ 62.. 71] 操纵杆 8 向段（含 grip 变体）
 *   [ 72.. 83] MODE_DIAL 档位段 —— code = 拨盘位置值（IA=0xb/P=0x10/…）
 *   [ 84.. 89][112] DRIVE_DIAL 档位段 —— code = 驱动拨盘位置值
 *   [ 90..111][113..128] 功能命令段 —— code = 命令参数（0 = 无参/索引寻址）
 *              含隐藏工程功能：COLOR_BAR / TEST_TONE / FORMAT_SD_CARD /
 *              SYSTEM_FREQUENCY / NOTIFY_OVERHEAT(=7) 等
 *
 * ── 两个重复值（原表如此，非笔误）──────────────────────────────────────
 *   WAIT 与 ZOOM_LEVER_WIDE 同为 0x20000000；CONTROL_DIAL_RIGHT 与
 *   ZOOM/位图段值 0x10000000 语义复用 —— 段内才有唯一性，跨段可复用。
 *
 * ── 零静态引用终判（RE_PROGRAM §5，权威）───────────────────────────────
 *   表基址/表尾/0x06F10000 页基址/表内指针在全文件静态命中均为高熵数据流
 *   偶现；字面量池与 movw/movt 双通道皆零 → **本表在 program.bin 内零静态
 *   引用**：表基址由初始化代码运行时构造，或表作为外部协议（psm/遥控）
 *   的名字字典动态寻址。见同目录 README「对按键模拟的含义」。
 */

#include <stdint.h>

typedef struct s5_keyevent_entry {
    const char *name;     /* 指向 0x0708xxxx 字符串簇（dump 时逐个回读） */
    uint32_t    code;     /* 事件码：位图 bit / 档位值 / 命令参数 */
} s5_keyevent_entry_t;

/* VA 0x06F10040 (file 0xC90040) —— 共 129 项（表尾 0x06F10448/0xC90448） */
static const s5_keyevent_entry_t s5_keyevent_table[129] = {

/* ════ 段1：物理按键位图（0..33）—— bit 独占，可按位 OR 组合 ════ */
/*  0 */ { "WAIT",                 0x20000000u },  /* 0x07085268 */
/*  1 */ { "CAPTURE_SCREEN",       0x00000000u },  /* 0x07084f65 — 无参命令位 */
/*  2 */ { "POWER_OFF",            0x00000004u },  /* 0x07084e5c */
/*  3 */ { "KEY_UP",               0x00000008u },  /* 0x0708505a — RE_PROGRAM§5
                                                      "初判4待核"至此定谳：0x8 */
/*  4 */ { "KEY_DOWN",             0x00000001u },  /* 0x07084fd8 */
/*  5 */ { "KEY_LEFT",             0x00000002u },  /* 0x070851cd */
/*  6 */ { "KEY_RIGHT",           0x00000010u },  /* 0x0708525e */
/*  7 */ { "KEY_CENTER",          0x00000020u },  /* 0x070850ab */
/*  8 */ { "KEY_PLAY",            0x00000040u },  /* 0x070852be */
/*  9 */ { "KEY_DISPLAY",         0x00000080u },  /* 0x070852b2 */
/* 10 */ { "KEY_DELETE",          0x00000100u },  /* 0x07084e44 */
/* 11 */ { "KEY_SHUTTER_HALF",    0x00000200u },  /* 0x07084e66 ★半按快门
                                                      （侧载触发器！SD_TEST_RUNBOOK）*/
/* 12 */ { "KEY_SHUTTER_FULL",    0x00000800u },  /* 0x07084f0f */
/* 13 */ { "KEY_MOVIE",           0x00000400u },  /* 0x07084de1 */
/* 14 */ { "KEY_AF_AE_LOCK",      0x00002000u },  /* 0x07084eec */
/* 15 */ { "KEY_Q_MENU",          0x00004000u },  /* 0x07085292 */
/* 16 */ { "KEY_LCD_EVF",         0x00008000u },  /* 0x07084e9a */
/* 17 */ { "KEY_FILM",            0x00010000u },  /* 0x07084f50 */
/* 18 */ { "KEY_LPSW",            0x00020000u },  /* 0x0708529d */
/* 19 */ { "KEY_AF_MF",           0x00040000u },  /* 0x07084e90 */
/* 20 */ { "KEY_IA",              0x00080000u },  /* 0x07084d1d */
/* 21 */ { "KEY_FUNCTION_1",      0x00100000u },  /* 0x07084c80 */
/* 22 */ { "KEY_FUNCTION_2",      0x00200000u },  /* 0x07084cc1 */
/* 23 */ { "KEY_FUNCTION_3",      0x00400000u },  /* 0x07084ce3 */
/* 24 */ { "KEY_FUNCTION_4",      0x80000000u },  /* 0x07084cf2 ★修正：笔记
                                                      "5=0x80000000"实为
                                                      F4=bit31，F5=0x800000 */
/* 25 */ { "KEY_FUNCTION_5",      0x00800000u },  /* 0x07084d01 */
/* 26 */ { "KEY_ISO",             0x01000000u },  /* 0x07084fe1 */
/* 27 */ { "KEY_WB",              0x02000000u },  /* 0x07084d43 */
/* 28 */ { "KEY_EXPOSE",          0x00001000u },  /* 0x07084e39 */
/* 29 */ { "KEY_KURU_PON",        0x04000000u },  /* 0x07084f87 — くるくるポン
                                                      （副拨杆/回转开关）*/
/* 30 */ { "CONTROL_DIAL_LEFT",    0x08000000u },  /* 0x0708517e */
/* 31 */ { "CONTROL_DIAL_RIGHT",   0x10000000u },  /* 0x0708520b */
/* 32 */ { "ZOOM_LEVER_WIDE",     0x20000000u },  /* 0x07084d7f — 与 WAIT 复用值 */
/* 33 */ { "ZOOM_LEVER_TELE",     0x40000000u },  /* 0x07084dfd */

/* ════ 段2：转盘/拨杆/弹出机构（34..61）—— 段内独立编号 ════ */
/* 34 */ { "KEY_STROBO_POP_UP",    0x00000001u },  /* 0x0708501b — 闪光弹起钮 */
/* 35 */ { "FRONT_DIAL_LEFT",     0x00000002u },  /* 0x070851a9 */
/* 36 */ { "FRONT_DIAL_RIGHT",    0x00000004u },  /* 0x07085238 */
/* 37 */ { "REAR_DIAL_LEFT",      0x00000008u },  /* 0x07085195 */
/* 38 */ { "REAR_DIAL_RIGHT",     0x00000010u },  /* 0x07085223 */
/* 39 */ { "GRIP_FRONT_DIAL_LEFT",  0x00000020u },/* 0x070851a4 — 电池手柄拨盘族 */
/* 40 */ { "GRIP_FRONT_DIAL_RIGHT", 0x00000040u },/* 0x07085233 */
/* 41 */ { "GRIP_REAR_DIAL_LEFT",   0x00000080u },/* 0x07085190 */
/* 42 */ { "GRIP_REAR_DIAL_RIGHT",  0x00000400u },/* 0x0708521e */
/* 43 */ { "GRIP_FUNCTION",        0x00000100u },/* 0x07084f79 */
/* 44 */ { "FUNCTION_LEVER_LEFT",  0x00000200u },/* 0x070851b9 */
/* 45 */ { "FUNCTION_LEVER_RIGHT", 0x00000800u },/* 0x07085249 */
/* 46 */ { "KEY_WIFI",             0x00001000u },/* 0x07084ee3 */
/* 47 */ { "KEY_DELETE_LONG_PRESS",0x00002000u },/* 0x070850d7 — 长按=格式化入口
                                                      （与 FORMAT_SD_CARD 命令对）*/
/* 48 */ { "KEY_OIS",              0x00000000u },/* 0x070850cf — 无参命令位 */
/* 49 */ { "RING_DIAL_LEFT",       0x00000000u },/* 0x0708516f — 镜头环无参
                                                      （值 0，事件本身即语义）*/
/* 50 */ { "RING_DIAL_RIGHT",      0x00000000u },/* 0x070851fb */
/* 51 */ { "RING_DIAL2_LEFT",      0x00000000u },/* 0x0708514c */
/* 52 */ { "RING_DIAL2_RIGHT",     0x00010000u },/* 0x070851d6 */
/* 53 */ { "REMOCON_ZOOM_WIDE",    0x00020000u },/* 0x07084d6d — 遥控器段 */
/* 54 */ { "REMOCON_ZOOM_TELE",    0x00040000u },/* 0x07084deb */
/* 55 */ { "KEY_MODE",             0x00080000u },/* 0x07084dac */
/* 56 */ { "KEY_CREATIVE_CONTROL", 0x00100000u },/* 0x07084f3b */
/* 57 */ { "KEY_RESET",            0x00200000u },/* 0x0708513a */
/* 58 */ { "KEY_SET",              0x00400000u },/* 0x07085144 */
/* 59 */ { "KEY_TRIELMAR",         0x00800000u },/* 0x07085077 — Tri-Elmar?
                                                      NOTE(推测):镜头识别开关 */
/* 60 */ { "KEY_4K_PHOTO",         0x00000000u },/* 0x07084ffd */
/* 61 */ { "ND_FILTER",            0x00000004u },/* 0x0708508c */

/* ════ 段3：操纵杆 8 向 + 中心（62..71）—— 段内独立编号 ════ */
/* 62 */ { "JOYSTICK_UP",          0x00000008u },/* 0x0708500f */
/* 63 */ { "JOYSTICK_DOWN",        0x00000001u },/* 0x07084f99 */
/* 64 */ { "JOYSTICK_LEFT",        0x00000002u },/* 0x07085161 */
/* 65 */ { "JOYSTICK_RIGHT",       0x00000010u },/* 0x070851ec */
/* 66 */ { "JOYSTICK_CENTER",      0x00000080u },/* 0x0708509b */
/* 67 */ { "GRIP_JOYSTICK_UP",     0x00000100u },/* 0x0708500a — 手柄摇杆族 */
/* 68 */ { "GRIP_JOYSTICK_DOWN",   0x00000020u },/* 0x07084f94 */
/* 69 */ { "GRIP_JOYSTICK_LEFT",   0x00000040u },/* 0x0708515c */
/* 70 */ { "GRIP_JOYSTICK_RIGHT",  0x00000200u },/* 0x070851e7 */
/* 71 */ { "GRIP_JOYSTICK_CENTER", 0x00000016u },/* 0x07085096 ★异常值 22：
                                                      原表即 0x16（笔误或复用
                                                      档位段语义，NOTE(推测)）*/

/* ════ 段4：模式转盘档位（72..83）—— code = 位置编码 ════ */
/* 72 */ { "MODE_DIAL_IA",         0x0000000Bu },/* 0x07084d10 — 智能自动 */
/* 73 */ { "MODE_DIAL_P",          0x00000010u },/* 0x07085061 */
/* 74 */ { "MODE_DIAL_A",          0x00000011u },/* 0x07084d37 */
/* 75 */ { "MODE_DIAL_S",          0x00000012u },/* 0x07085103 */
/* 76 */ { "MODE_DIAL_M",          0x0000000Du },/* 0x07084f59 */
/* 77 */ { "MODE_DIAL_MOVIE",      0x00000017u },/* 0x07084dd1 */
/* 78 */ { "MODE_DIAL_CUSTOM_1",   0x00000018u },/* 0x07084c6d */
/* 79 */ { "MODE_DIAL_CUSTOM_2",   0x0000001Au },/* 0x07084cae */
/* 80 */ { "MODE_DIAL_CUSTOM_3",   0x0000001Eu },/* 0x07084cd0 */
/* 81 */ { "MODE_DIAL_PANORAMA",   0x00000013u },/* 0x07084d24 */
/* 82 */ { "MODE_DIAL_SCENE",      0x00000009u },/* 0x07084e1f */
/* 83 */ { "MODE_DIAL_CREATIVE_CONTROL", 0x00000002u }, /* 0x07084f20 */

/* ════ 段5：驱动转盘档位（84..89）—— code = 位置编码 ════ */
/* 84 */ { "DRIVE_DIAL_SINGLE",    0x00000000u },/* 0x07084e0d */
/* 85 */ { "DRIVE_DIAL_BURST",     0x00000005u },/* 0x07085281 */
/* 86 */ { "DRIVE_DIAL_4K_PHOTO",  0x00000006u },/* 0x07084fe9 */
/* 87 */ { "DRIVE_DIAL_POST_FOCUS", 0x00000003u },/* 0x070850ed */
/* 88 */ { "DRIVE_DIAL_SELF",      0x00000004u },/* 0x07084e80 */
/* 89 */ { "DRIVE_DIAL_INTERVAL",  0x00000001u },/* 0x07084efb */

/* ════ 段6：功能命令（90..111）—— code = 命令参数/子命令号 ════ */
/* 90 */ { "NEXT_LANGUAGE",        0x00000000u },/* 0x07084db5 — 工程菜单语言轮换 */
/* 91 */ { "PREV_LANGUAGE",       0x00000000u },/* 0x07084dc3 */
/* 92 */ { "SET_OSDDSPMODE",       0x00000001u },/* 0x07084d8f — OSD 显示模式 */
/* 93 */ { "SET_OSDPC",            0x00000002u },/* 0x07084d4a */
/* 94 */ { "SET_OSDMSG_ONE_SHOT",  0x00000003u },/* 0x0708526d */
/* 95 */ { "SET_OSDMSG",           0x00000004u },/* 0x07084eb3 */
/* 96 */ { "CLEAR_OSDMSG",         0x00000005u },/* 0x07084ea6 */
/* 97 */ { "SET_OSDMD",            0x00000000u },/* 0x07084d54 */
/* 98 */ { "LED_POWER",            0x00000001u },/* 0x070850c5 — LED 子命令族 */
/* 99 */ { "LED_SELF",             0x00000002u },/* 0x07084e77 */
/*100 */ { "LED_WIFI",             0x00000003u },/* 0x07084eda */
/*101 */ { "LED_SD_CARD1",         0x00000004u },/* 0x07084c60 */
/*102 */ { "LED_SD_CARD2",         0x00000000u },/* 0x07084c8f */
/*103 */ { "COLOR_BAR",            0x00000000u },/* 0x0708506d ★隐藏工程功能：
                                                      彩条测试图 */
/*104 */ { "TEST_TONE",            0x00000000u },/* 0x07084e2f ★测试音 */
/*105 */ { "FORMAT_SD_CARD",       0x00000000u },/* 0x07084d5e ★SD 格式化命令
                                                      （RE_PROGRAM §5 实证
                                                      名指针 0x07084d5e）*/
/*106 */ { "SYSTEM_FREQUENCY",     0x00000000u },/* 0x070852c7 — PAL/NTSC 切换 */
/*107 */ { "ASPECT",               0x00000000u },/* 0x07085133 */
/*108 */ { "PICTURE_SIZE",         0x00000000u },/* 0x07084e4f */
/*109 */ { "PICTURE_QUALITY",      0x00000000u },/* 0x070852d8 */
/*110 */ { "MOVIE_FORMAT",        0x00000000u },/* 0x07085126 */
/*111 */ { "NOTIFY_OVERHEAT",      0x00000007u },/* 0x0708510f — 过热通知(7) */

/* ════ 段5b：驱动转盘第二档位（112）════ */
/*112 */ { "DRIVE_DIAL_BURST2",    0x00000000u },/* 0x07084c9c — 第二连拍档 */

/* ════ 段6b：功能命令续（113..128）════ */
/*113 */ { "FRONT_FN_LEVER",       0x00000000u },/* 0x070850b6 */
/*114 */ { "KEY_VIEW_MODE",        0x00000000u },/* 0x07084d9e — EVF/LCD 切换 */
/*115 */ { "STATUS_LCD_BACKLIGHT_SWITCH", 0x00000400u }, /* 0x07084ebe —
                                                      肩屏背光（S5 无肩屏→
                                                      手柄屏变体，NOTE(推测)）*/
/*116 */ { "JOYSTICK_LEFT_UP",     0x00001000u },/* 0x07085032 — 斜向段 */
/*117 */ { "JOYSTICK_RIGHT_UP",    0x00000800u },/* 0x07085048 */
/*118 */ { "JOYSTICK_LEFT_DOWN",   0x00002000u },/* 0x07084fac */
/*119 */ { "JOYSTICK_RIGHT_DOWN",  0x00004000u },/* 0x07084fc4 */
/*120 */ { "GRIP_JOYSTICK_LEFT_UP",   0x00010000u },/* 0x0708502d */
/*121 */ { "GRIP_JOYSTICK_RIGHT_UP",  0x00008000u },/* 0x07085043 */
/*122 */ { "GRIP_JOYSTICK_LEFT_DOWN", 0x00020000u },/* 0x07084fa7 */
/*123 */ { "GRIP_JOYSTICK_RIGHT_DOWN",0x00100000u },/* 0x07084fbf */
/*124 */ { "FUNCTION_SW",          0x00000002u },/* 0x070852a6 — 函数开关子命令 */
/*125 */ { "OPEN",                 0x00000000u },/* 0x07084f74 — 快门开(?) */
/*126 */ { "TRIGGER",              0x00000001u },/* 0x07085084 — 触发子命令 */
/*127 */ { "REPEAT",               0x00000003u },/* 0x0708511f */
/*128 */ { "ONE_SHOT",             0x00000100u },/* 0x07085278 */
};

/* ── 与权威笔记的核对结论 ──────────────────────────────────────────
 * 1. RE_PROGRAM §5 位图段全表逐项吻合（DOWN=1/LEFT=2/POWER_OFF=4/
 *    SHUTTER_HALF=0x200/SHUTTER_FULL=0x800/Q_MENU=0x4000/MODE_DIAL
 *    IA=0xb/P=0x10/A=0x11/S=0x12/M=0xd/…）。
 * 2. 两处澄清（本表为字节级权威）：
 *    · KEY_UP = 0x8（笔记"初判4待核"→ 定谳 0x8）；
 *    · FUNCTION_4 = 0x80000000、FUNCTION_5 = 0x00800000（笔记
 *      "5=0x80000000"映射反了，实为 F4=bit31）。
 * 3. 原表自带复用值：WAIT==ZOOM_LEVER_WIDE==0x20000000；
 *    GRIP_JOYSTICK_CENTER=0x16（段外异常，原表如此）。
 * 4. 名字指针簇 0x07084c60..0x070852d8 全部成功回读 → 表完整无损。
 */
