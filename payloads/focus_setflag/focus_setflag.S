    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function

@ Normal-mode focus payload: set the update signature flag to 1, then return.
@ Marker 0x8F7F1000 = 0xBBBBBBBB before the flag write,
@ 0xCCCCCCCC after a successful write; 0x8F7F1004 gets the readback halfword.
@ Re-executes the original focus wrapper prologue and branches to 0x86479955.

_start:
    push    {r0-r3, r12, lr}

    ldr     r0, =0x8F7F1000
    ldr     r1, =0xBBBBBBBB
    str     r1, [r0]

    ldr     r0, =0x8631801A
    movs    r1, #1
    strh    r1, [r0]

    ldrh    r2, [r0]
    ldr     r3, =0x8F7F1004
    str     r2, [r3]

    ldr     r0, =0x8F7F1000
    ldr     r1, =0xCCCCCCCC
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
