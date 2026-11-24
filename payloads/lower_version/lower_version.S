    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function

@ Diagnostic normal-mode focus payload.
@ Marker 0x11111111 before the version write, 0x22222222 after it.
@ Only write the primary body-version field at 0x863B0000 (4 bytes, aligned).
@ Re-execute the original focus wrapper prologue and return to 0x86479954.

_start:
    push    {r0-r3, r12, lr}

    ldr     r0, =0x8F7F1000
    ldr     r1, =0x11111111
    str     r1, [r0]

    ldr     r0, =0x863B0000
    ldr     r1, =0x02890289
    str     r1, [r0]

    ldr     r0, =0x8F7F1000
    ldr     r1, =0x22222222
    str     r1, [r0]

    pop     {r0-r3, r12, lr}

    @ original focus wrapper prologue
    .short  0xb5f0          @ push {r4,r5,r6,r7,lr}
    .short  0xb091          @ sub sp, #0x244
    .short  0x460d          @ mov r5, r1
    .short  0x4604          @ mov r4, r0
    ldr     r3, =0x86479955
    bx      r3

    .ltorg
    .size _start, .-_start
