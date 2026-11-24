/*
 * Entry trampoline for the update-signature trace payload.
 *
 * Hook site: virtual 0x068C08C6 = physical 0x868C08C6.
 * Hook bytes at 0x868C08C6:
 *   ldr.w pc, [pc, #0]
 *   .word 0x86370001
 *
 * Original bytes at 0x868C08C6:
 *   70 b5    push {r4, r5, r6, lr}
 *   b0 b0    sub sp, #0xc0
 *   0d 46    mov r5, r1
 *   14 46    mov r4, r2
 * Next original instruction: 0x868C08CE (mov r6, r0)
 */

    .syntax unified
    .thumb
    .text
    .global _start
    .type _start, %function
_start:
    push.w {r0-r12, lr}
    mov r0, sp
    bl trace_log
    pop.w {r0-r12, lr}

    /* Re-execute the overwritten 8 bytes. */
    push {r4, r5, r6, lr}
    sub sp, #0xc0
    mov r5, r1
    mov r4, r2

    /* Absolute jump back to 0x868C08CE without clobbering a register. */
    .align 2
    ldr.w pc, [pc, #0]
    .word 0x868C08CE

    .size _start, .-_start
