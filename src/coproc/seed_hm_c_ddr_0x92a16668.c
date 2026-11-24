/*
 * seed_hm_c_ddr_0x92a16668.c — hm_c_ddr 容器 seed 函数 @VA 0x92a16668 重建
 *
 * 容器：coproc_hm/hm_c_ddr.bin（3,145,728B = 3MB）
 *   家族判定（任务已实证，直接采用）：hudet 人体检测 AI 主固件。
 *   hm_d_ddr（1MB）为配套数据面（MC891/CDNNManager/CDNNBuffer/
 *   UserInputBuffer/EXTERNAL_USER_MEM/detect.c 断言串所在，实证见
 *   notes/DECRYPTED_PRODUCTS_ANALYSIS.md §3.5；本容器内无字符串）。
 * 装载模型：整容器（含 48B 头）映到 VA 0x92a0c000，即 VA = 0x92a0c000
 *   + 文件偏移（Ghidra farm 日志 "-loader-baseAddr 0x92A0C000" 印证；
 *   hm_c_ddr 头 48B 即代码起点，无 0x30 头——与 64KB code 容器不同）。
 *   本 seed：文件偏移 0xa668。
 *
 * Ghidra 农场产物（92a16668_entry_92a16668.c）：纯垃圾——
 *   "Control flow encountered bad instruction data" → halt_baddata()，
 *   无任何可读函数体。
 */

#ifndef SEED_HM_C_DDR_C
#define SEED_HM_C_DDR_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 原始字节 @0x92a16668（文件 0xa668，本 seed 起最长有效解码窗口）      */
/* ------------------------------------------------------------------ */

static const uint8_t seed_bytes[0x20] = {
    0x80, 0xb5, 0x69, 0x93, 0x50, 0x08, 0xff, 0xf8,
    0x38, 0xb4, 0x05, 0x3e, 0x63, 0x01, 0x1b, 0xe8,
    0x58, 0x38, 0x4b, 0x41, 0x35, 0xf0, 0xa0, 0x19,
    0x51, 0x08, 0xff, 0xf8, 0xc0, 0x3c, 0x46, 0x05,
};

/* capstone(THUMB) 最佳解码（LE 半字流，与 farm 同一对齐）：
 *
 *   92a16668  push  {r7, lr}            ; 80 b5   ← 序言"看起来"成立
 *   92a1666a  str   r3, [sp, #0x1a4]    ; 69 93
 *   92a1666c  lsrs  r0, r2, #1          ; 50 08
 *   92a1666e  （0xf8ff 0xb438：无有效编码，解码终止）
 *
 * seed 前方 16B 是 `c0 3c c0 3c c0 3c c0 3c`（半字 0x3cc0 连续 8 个）
 * ——这是容器内反复出现的字面量母题（与 64KB code 容器头 @0x2a 的
 * 0x3cc0 同源），说明 seed 前邻区是"表/池"，不是函数序言区。
 */

/* ------------------------------------------------------------------ */
/* 重建结论（负结果，证据链完整）                                       */
/* ------------------------------------------------------------------ */

/*
 * 1) 按 farm 同样的 LE-Thumb 对齐，本 seed 只能解出 3 条"像样"指令，
 *    第 4 条即崩；±1/±2/±3 字节滑动对齐无一给出 >7 条的连贯流。
 * 2) 全容器 BL 目标自洽性检验：50,988 处 Thumb32 BL 形匹配中，目标
 *    在镜像内的仅 483 处且完全散布（真编译产物应聚集在函数入口）。
 * 3) 对照实验（方法有效性）：用同一套方法扫已实证为真 Thumb 的
 *    dram_sleep（boot 链产物），31 个 push{..,lr}..pop{..,pc} 完整
 *    函数体、blx/bl 目标合理——方法可分辨真代码，而 hm_c_ddr 上
 *    同判据为 0。
 * 4) 半字对齐 push(0xb4xx/0xb5xx)/pop(0xbcxx/0xbdxx) 计数 2764/5183，
 *    远不成对——与家族判定中"313 push/283 pop"的均衡比无法复现
 *    （冲突声明见 coproc_family.md §家族判定）。
 *
 * 故本 seed 的"重建"只能是：字节实证 + 最优解码片段 + 负结论——
 * 0x92a16668 处不存在可直接反汇编的 Thumb 函数；该区是结构化私有流
 * （字面量池/表 + 编码数据），"push {r7,lr}"是表值巧合。
 *
 * NOTE(推测)：按家族判定，hm_c_ddr 整体是 hudet 主固件。字节级证据
 * 表明它并非"装载即可执行"的裸 Thumb 镜像，更可能是：
 *   (a) 装载时由主固件/RTOS 解包的压缩或编码格式；
 *   (b) 面向协处理器非 ARM ISA 的指令流（CDNN 引擎/DSP）；
 *   (c) CDNN 虚拟机程序+参数混合流。
 * 三种解释都与"hudet 功能归属"不矛盾——归属按笔记采信。
 */

#endif /* SEED_HM_C_DDR_C */
