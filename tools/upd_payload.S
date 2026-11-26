/*
 * Debug-only RAM payload that drives the official firmware updater
 * (s5_upd_main) from a container already resident in RAM.
 *
 * Linked at 0x86370000, entered through an 8-byte detour installed at
 * 0x8647994C (s5_sound_play_one wrapper):
 *
 *     df f8 00 f0     ldr.w pc, [pc, #0]
 *     01 00 37 86     .word 0x86370001
 *
 * The payload:
 *   - disables the updater signature check (debug only),
 *   - arms the deferred NAND write gate,
 *   - builds the caller struct expected by s5_upd_main,
 *   - calls s5_upd_main with MC801.upd loaded at 0xA8000000,
 *   - stores the return code and a marker at 0x86370A00,
 *   - requests a clean QEMU shutdown so PVC03V_FLASH_SAVE persists NAND.
 */
    .syntax unified
    .cpu cortex-a7
    .thumb

    .equ CALLER_BASE,   0x86370800
    .equ RESULT_BASE,   0x86370A00
    .equ UPD_BASE,      0xA8000000
#ifndef UPD_SIZE
#define UPD_SIZE        0x019E8600
#endif

    .equ SIG_SKIP,      0x0631801A
    .equ NAND_ARM,      0x70021070
    .equ NAND_EXIT,     0x70021074
    .equ S5_UPD_MAIN,   0x0686749F  /* VA, Thumb bit for blx */

    .equ MAGIC_ARM,     0x50564357
    .equ MAGIC_EXIT,    0x50565854
    .equ MAGIC_DONE,    0x55504431

    .section .text
    .global _start
    .type _start, %function
_start:
    push    {r0-r12, lr}
    sub     sp, sp, #4              /* keep the stack 8-byte aligned */

    ldr     r0, =SIG_SKIP
    movs    r1, #1
    strh    r1, [r0]

    ldr     r0, =NAND_ARM
    ldr     r1, =MAGIC_ARM
    str     r1, [r0]

    /* caller[0..19] = 0 */
    ldr     r0, =CALLER_BASE
    movs    r1, #0
    movs    r2, #20
1:
    str     r1, [r0], #4
    subs    r2, r2, #1
    bne     1b

    ldr     r0, =CALLER_BASE
    ldr     r1, =UPD_BASE
    str     r1, [r0, #20]           /* caller[5] = source window */
    ldr     r1, =UPD_SIZE
    str     r1, [r0, #24]           /* caller[6] = source length */

    movs    r1, #0                  /* progress = NULL */
    ldr     r3, =S5_UPD_MAIN
    blx     r3

    ldr     r2, =RESULT_BASE
    str     r0, [r2]                /* updater return code */
    ldr     r1, =MAGIC_DONE
    str     r1, [r2, #4]            /* completion marker */

    ldr     r1, =0x70021078
    str     r0, [r1]                /* QEMU debug log */

    ldr     r0, =NAND_EXIT
    ldr     r1, =MAGIC_EXIT
    str     r1, [r0]

2:
    wfi
    b       2b

    .ltorg
    .size _start, . - _start
