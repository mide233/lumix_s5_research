    .syntax unified
    .thumb
    .arch armv7-a
    .text
    .global _start
    .type _start, %function
    .thumb_func

@ Normal-mode focus payload: draw a high-contrast OSD test pattern, hold briefly, return.
@ Fills both OSD planes red with a white square at (100,100), then busy-waits.
@ Markers at 0x8F7F1000:
@   D1D1D1D1 = entered
@   D2D2D2D2 = both planes drawn
@   D3D3D3D3 = delay finished, about to return
@ Re-executes the original focus wrapper prologue and branches to 0x86479955.

_start:
    push    {r0-r7, lr}

    ldr     r0, =0x8F7F1000
    ldr     r1, =0xD1D1D1D1
    str     r1, [r0]

    ldr     r0, =0x8DC00000
    bl      fill_red
    ldr     r0, =0x8DF00000
    bl      fill_red

    ldr     r0, =0x8DC00000
    bl      draw_square
    ldr     r0, =0x8DF00000
    bl      draw_square

    ldr     r0, =0x8F7F1000
    ldr     r1, =0xD2D2D2D2
    str     r1, [r0]

    @ Roughly 0.5-1 s hold; short enough to avoid a watchdog reset.
    ldr     r0, =0x08000000
1:  subs    r0, r0, #1
    bne     1b

    ldr     r0, =0x8F7F1000
    ldr     r1, =0xD3D3D3D3
    str     r1, [r0]

    pop     {r0-r7, lr}

    @ original focus wrapper prologue at 0x8647994C
    .short  0xb5f0          @ push {r4,r5,r6,r7,lr}
    .short  0xb091          @ sub sp, #0x44
    .short  0x460d          @ mov r5, r1
    .short  0x4604          @ mov r4, r0
    ldr     r3, =0x86479955
    bx      r3

@ r0 = plane base. Fill 720 rows x 1024 pixels with opaque red (A,B,G,R).
fill_red:
    ldr     r1, =0xFF0000FF
    ldr     r2, =720
    ldr     r3, =1024
    ldr     r6, =4096
1:  mov     r4, r3
    mov     r5, r0
2:  str     r1, [r5], #4
    subs    r4, r4, #1
    bne     2b
    add     r0, r0, r6
    subs    r2, r2, #1
    bne     1b
    bx      lr

@ r0 = plane base. Draw a 160x160 opaque white square at (100,100).
draw_square:
    ldr     r1, =0xFFFFFFFF
    ldr     r2, =160
    ldr     r5, =0x64000       @ 100 rows * 4096
    add     r0, r0, r5
    ldr     r6, =400           @ 100 pixels * 4
    add     r0, r0, r6
    ldr     r6, =4096
1:  mov     r3, r0
    ldr     r4, =160
2:  str     r1, [r3], #4
    subs    r4, r4, #1
    bne     2b
    add     r0, r0, r6
    subs    r2, r2, #1
    bne     1b
    bx      lr

    .ltorg
    .size _start, .-_start
