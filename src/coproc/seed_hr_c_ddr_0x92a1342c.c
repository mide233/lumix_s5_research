/*
 * seed_hr_c_ddr_0x92a1342c.c — hr_c_ddr 容器 seed 函数 @VA 0x92a1342c 重建
 *
 * 容器：coproc_hr/hr_c_ddr.bin（524,288B = 512KB）
 *   家族判定（任务已实证，直接采用）：Thumb 代码容器（hr 命名全称
 *   待定，notes 推测与 hudet 家族配对）。
 * 装载：整容器映到 VA 0x92a0c000（与 hm_c_ddr 同：无 0x30 头，首字节
 *   即流）；本 seed 文件偏移 0x742c。
 *
 * Ghidra 农场产物（92a1342c_entry_92a1342c.c）：碎片 + 垃圾——
 *   if (in_ZR || in_NG != in_OV) { *(r6+0xb) = r0; halt_baddata(); }
 *   （in_ZR/in_NG/in_OV 是 capstone/Ghidra 对"条件分支依赖入口 flag"的
 *   典型噪声：函数入口 flag 未定义 → 伪代码里出现幽灵条件。）
 */

#ifndef SEED_HR_C_DDR_C
#define SEED_HR_C_DDR_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 原始字节 @0x92a1342c（文件 0x742c）                                  */
/* ------------------------------------------------------------------ */

static const uint8_t seed_bytes[0x20] = {
    0x7b, 0xb5, 0x63, 0xdc, 0x01, 0x3e, 0xf0, 0x60,
    0x3a, 0xe8, 0xcf, 0xf0, 0x3d, 0xb0, 0x05, 0x3e,
    0x62, 0x38, 0x63, 0x8c, 0xc0, 0x8a, 0x46, 0x15,
    0xc0, 0xc1, 0x80, 0xdc, 0x61, 0x93, 0x2a, 0x38,
};

/* capstone(THUMB) 最佳解码：
 *
 *   92a1342c  push  {r0, r1, r3, r4, r5, r6, lr}  ; 7b b5
 *   92a1342e  bgt   #0x92a134f8                  ; 63 dc
 *   92a13430  subs  r6, #1                       ; 01 3e
 *   92a13432  str   r0, [r6, #0xc]               ; f0 60
 *   （后续流入 NEON/协处理编码区，无法连贯）
 *
 * bgt 目标 @0x92a134f8（文件 0x7468）解码即崩：
 *   strh r1,[r0]; strb.w pc,[r0,fp]; add r0,sp,#0xf4 …
 * 把 pc 存进内存、fp 当基址——非真指令流特征。
 *
 * 入口第二指令就是依赖调用方 flag 的条件分支（bgt），这是
 * "字节流恰好命中 PUSH 编码"的最强反证之一：真实编译产物绝不会
 * 在函数序言后紧跟未定义 flag 的条件跳转。
 */

/* ------------------------------------------------------------------ */
/* 重建结论                                                             */
/* ------------------------------------------------------------------ */

/*
 * 与 hm_c_ddr seed 同判（对照实验与计数见 coproc_family.md §家族判定）：
 * 0x92a1342c 不存在可直接反汇编的 Thumb 函数体；半字对齐
 * push/pop 计数 724/518，不均衡（真代码两者应近似配对）。
 *
 * Ghidra 伪代码里的 *(unaff_r6 + 0xb) = param_1 只是 push/bgt 后字节
 * 的伪解码（"str r0,[r6,#0xc]"被 Ghidra 归并成 +0xb 存储访问），
 * 不构成任何可采信语义——本文件按规则 1 不为其命名函数。
 *
 * NOTE(推测)：hr_c_ddr 与 hm_c_ddr 共享同一批字节母题
 * （3d d8 / 3e 01 / e8 3a / c0 3c / 35 f0 …），两者的私有流格式
 * 同源；"hr" 与 "hm" 大概率是同一协处理器族的两种配置/阶段
 * （hm=hudet master? hr=?)，全称待定与 notes §3.5 一致。
 */

#endif /* SEED_HR_C_DDR_C */
