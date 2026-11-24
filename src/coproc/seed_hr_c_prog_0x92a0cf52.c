/*
 * seed_hr_c_prog_0x92a0cf52.c — hr_c_prog 容器 seed 函数 @VA 0x92a0cf52 重建
 *
 * 容器：coproc_hr/hr_c_prog.bin（65,536B = 64KB，48B 头 + 内容到
 *   0x5e20，其后全零；256B 熵谱 d/c 交错）
 *   家族判定（任务已实证，直接采用）：参数表固件非程序
 *   （ipu_code/hm_c_prog/hm_d_prog/hr_d_prog 同组）。
 *   48B 头与 rc/nr 同构：@0x0c=0x92a0c000、@0x2a=0x3cc0、
 *   @0x2c=0x92a00000。
 * 装载：整容器映到 0x92a0c000；本 seed 文件偏移 0xf52。
 *
 * Ghidra 农场产物（92a0cf52_entry_92a0cf52.c）：本组五件中"最像
 *   代码"的碎片——
 *     if (!in_CY || in_ZR) { 链表搬运状伪码; *(p1*0x10+0x44)=0x92a0d1c0;
 *     *iVar2=iVar2; *(iVar2+4)=iVar3; halt_baddata(); }
 *     VectorShiftLeft(unaff_d9, 5, 0x40, 1);  ← NEON 伪解码
 *   其中 0x92a0d1c0 是指向本容器镜像内的真 VA——全组唯一一处
 *   "字面量指回自身镜像"的实锤（见下）。
 */

#ifndef SEED_HR_C_PROG_C
#define SEED_HR_C_PROG_C

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* 原始字节 @0x92a0cf52（文件 0xf52）                                   */
/* ------------------------------------------------------------------ */

static const uint8_t seed_bytes[0x20] = {
    0xa1, 0xb5, 0x3d, 0xd8, 0x46, 0x6c, 0xa0, 0xcd,
    0x06, 0x24, 0xa0, 0xc5, 0x00, 0x01, 0xa0, 0xcd,
    0x97, 0xa6, 0xb6, 0xe0, 0xc0, 0x01, 0x84, 0xff,
    0x8e, 0xc6, 0x00, 0xf8, 0x08, 0xc8, 0x85, 0xff,
};

/* capstone(THUMB) 最佳解码：
 *
 *   92a0cf52  push  {r0, r5, r7, lr}     ; a1 b5
 *   92a0cf54  bhi   #0x92a0cfd2          ; 3d d8  ← 幽灵 flag 分支
 *   92a0cf56  ldr   r6, [r0, #0x44]      ; 46 6c
 *   92a0cf58  ldm   r5, {r5, r7}         ; a0 cd
 *   92a0cf5a  movs  r4, #6               ; 06 24
 *   92a0cf5c  stm   r5!, {r5, r7}        ; a0 c5
 *   92a0cf5e  lsls  r0, r0, #4           ; 00 01
 *   92a0cf60  ldm   r5, {r5, r7}         ; a0 cd
 *   92a0cf62  adr   r6, #0x25c           ; 97 a6
 *   92a0cf64  b     #0x92a0d0d4          ; b6 e0
 *   92a0cf66  lsls  r0, r0, #7           ; c0 01
 *   92a0cf68  vrsubhn.i16 d12, q10, q7   ; 84 ff 8e c6 ← NEON 伪解码
 *   （崩溃）
 *
 * ldm/stm 交替 + "r5 自载自存"（ldm r5,{r5,r7} 紧跟 stm r5!,{r5,r7}）
 * 是链表/记录搬运的字节巧合形态，Ghidra 把它归并成
 * *piVar1=piVar1; piVar1[1]=iVar2 的伪链表；真正值得注意的是它带出
 * 的字面量 0x92a0d1c0（在镜像内，=0x92a0c000+0x11c0）——hr_c_prog
 * 流中嵌有指向自身 VA 的指针字，符合"参数表固件带描述符"而非
 * "纯参数数组"的画像。
 */

/* ------------------------------------------------------------------ */
/* 重建结论                                                             */
/* ------------------------------------------------------------------ */

/*
 * 0x92a0cf52 无可反汇编函数体（家族判定为参数表固件——非程序，
 * 与字节证据一致：本组五件中它的解码连贯性反而最高，但仍无
 * 出入均衡的 push/pop、无 BL 聚集）。半字对齐 push/pop 计数
 * 35/118（pop 远多）——表值巧合。
 *
 * NOTE(推测)：0x92a0d1c0 这类"自指 VA"意味着 hr_c_prog 的内容不是
 * 线性参数数组，而是带指针字段的记录结构（类似 rc_code 头部
 * 0x9578/0x9548 缓冲窗指针的表区），装载后在 0x92a0c000 窗内被
 * 协处理器/主固件按结构解释。对自定义固件：此容器可整体替换为
 * 同构记录流（保持 48B 头 + 记录布局），但不是可执行程序——
 * 不要尝试往里写 ARM/Thumb 函数。
 */

#endif /* SEED_HR_C_PROG_C */
