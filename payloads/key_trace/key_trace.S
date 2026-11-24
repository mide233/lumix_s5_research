    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function

@ S5 update AES key capture (proof of concept)
@ Hook: 0x868550EC (physical) = AES object set-key method (vtable +0x0C)
@        virtual 0x068550EC, file offset 0x5D50EC
@ At entry: r0 = AES object, r1 = pointer to 16-byte key, lr = return address
@ The updater calls this once at object init with r1 = sb + 0x34.
@ Capture obj, key pointer, lr and the 16 key bytes to 0x8F7E0000,
@ then re-execute the original 6 bytes and continue at 0x68550F4.
@ Nothing is modified; if the key pointer is not in known RAM, skip.

_start:
    push    {r0-r3, r12, lr}

    mov     r2, r0                  @ AES object
    mov     r3, r1                  @ key source
    cbz     r3, 9f

    @ allow low update-context RAM 0x0C000000..0x0D000000
    ldr     r0, =0x0C000000
    cmp     r3, r0
    blo     2f
    ldr     r0, =0x0D000000
    cmp     r3, r0
    blo     1f
2:
    @ allow program virtual space 0x06000000..0x07000000
    ldr     r0, =0x06000000
    cmp     r3, r0
    blo     3f
    ldr     r0, =0x07000000
    cmp     r3, r0
    blo     1f
3:
    @ allow main RAM 0x80000000..0x90000000
    ldr     r0, =0x80000000
    cmp     r3, r0
    blo     9f
    ldr     r0, =0x90000000
    cmp     r3, r0
    bhs     9f

1:
    ldr     r12, =0x8F7E0000
    ldr     r0, [r12]               @ count
    cmp     r0, #8
    bhs     9f
    adds    r0, r0, #1
    str     r0, [r12]
    subs    r0, r0, #1
    lsls    r0, r0, #5              @ 32-byte records
    add     r0, r12
    adds    r0, r0, #0x10

    ldr     r1, =0x4B455931         @ "KEY1"
    str     r1, [r0]
    str     r3, [r0, #4]            @ key source pointer
    str     r2, [r0, #8]            @ AES object
    str     lr, [r0, #0xc]          @ caller

    ldr     r1, [r3]
    str     r1, [r0, #0x10]
    ldr     r1, [r3, #4]
    str     r1, [r0, #0x14]
    ldr     r1, [r3, #8]
    str     r1, [r0, #0x18]
    ldr     r1, [r3, #0xc]
    str     r1, [r0, #0x1c]

9:
    pop     {r0-r3, r12, lr}

    @ original first 6 bytes at 0x68550EC:
    @   push {r4,lr}; mov r4,r0; ldr r0,[r0,#0x10]
    @ then continue at 0x68550F4 (asrs r2,r0,#3), Thumb target 0x68550F5
    push    {r4, lr}
    mov     r4, r0
    ldr     r0, [r0, #0x10]
    ldr     r3, =0x68550F5
    bx      r3

    .ltorg
    .size _start, .-_start
