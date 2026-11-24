    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function

@ S5 SHA-256 partition-plaintext capture (loader1 proof of concept)
@ Hook: 0x868C32FA (physical) = SHA-256 compress entry
@ At entry: r0 = SHA ctx, r1 = plaintext buffer, r2 = length,
@           r4 = partition entry + 4, lr = return address.
@ Capture only the first partition-loop call (loader1, len 0x1000),
@ copy plaintext to 0x8F400000, log metadata at 0x8F7F0000,
@ then corrupt the first plaintext byte so the partition SHA fails.
@ Re-execute the original 8 bytes and branch to 0x868C3302.

_start:
    push    {r0-r3, r12, lr}

    ldr     r3, =0x868C71E3          @ SHA call from partition loop
    cmp     lr, r3
    bne     1f

    ldr     r3, =0x00001000          @ loader1 size
    cmp     r2, r3
    bne     1f

    ldr     r3, =0x8F7F0000          @ already captured?
    ldr     r12, [r3]
    cmp     r12, #0
    bne     1f

    @ metadata: count, magic, buf, len, entry, lr
    adds    r12, r12, #1
    str     r12, [r3]
    subs    r12, r12, #1
    lsls    r12, r12, #5
    add     r12, r3, r12
    adds    r12, r12, #0x10
    ldr     r0, =0x53484131          @ "SHA1"
    str     r0, [r12]
    str     r1, [r12, #4]
    str     r2, [r12, #8]
    str     r4, [r12, #0xc]
    str     lr, [r12, #0x10]

    @ copy 0x1000 bytes to 0x8F400000
    ldr     r3, =0x8F400000
    ldr     r12, =0x00001000
2:
    ldrb    r0, [r1], #1
    strb    r0, [r3], #1
    subs    r12, r12, #1
    bne     2b

    @ corrupt first plaintext byte after capture
    ldr     r3, =0x00001000
    subs    r1, r1, r3
    ldrb    r0, [r1]
    eors    r0, r0, #1
    strb    r0, [r1]

1:
    pop     {r0-r3, r12, lr}

    @ original first 8 bytes at 0x868C32FA
    push.w  {r4, r5, r6, r7, r8, sb, sl, lr}
    add.w   sb, r0, #0x20
    ldr     r3, =0x868C3303
    bx      r3

    .ltorg
    .size _start, .-_start
