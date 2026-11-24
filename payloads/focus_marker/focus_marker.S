    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function

@ Marker-only normal-mode focus payload.
@ Writes 0xAAAAAAAA to 0x8F7F1000, then returns to the focus wrapper.
@ No version write, no other side effects.

_start:
    push    {r0-r3, r12, lr}
    ldr     r0, =0x8F7F1000
    ldr     r1, =0xAAAAAAAA
    str     r1, [r0]
    pop     {r0-r3, r12, lr}

    @ original focus wrapper prologue at 0x8647994C
    .short  0xb5f0          @ push {r4,r5,r6,r7,lr}
    .short  0xb091          @ sub sp, #0x44
    .short  0x460d          @ mov r5, r1
    .short  0x4604          @ mov r4, r0
    ldr     r3, =0x86479955
    bx      r3

    .ltorg
    .size _start, .-_start
