/* Entry stub for the pvc03v OSD/key self-test payload. */
    .syntax unified
    .arm
    .section .text.start, "ax", %progbits
    .global _start
_start:
    mrc     p15, 0, r0, c0, c0, 5      /* MPIDR */
    and     r0, r0, #3
    cmp     r0, #0
    bne     park
    ldr     sp, =0x88100000            /* 1 MiB above the payload */
    bl      main
park:
    wfi
    b       park
