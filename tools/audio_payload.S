/*
 * M3b audio test payload.
 *
 * Runs from RAM at 0x86370000 after the official UI is up, posts the same
 * {type=0,id=1,variant=1} message that UI sound events use to queue #17, and
 * exits QEMU via the NAND debug mailbox so the consumer thread's PCM burst is
 * captured by the host.  Directly calling the queue path also exercises the
 * sound table, AVIO layer and DMA descriptor writes.
 *
 * This is a test-only RAM payload; it does not modify official firmware.
 */
    .syntax unified
    .arm
    .text
    .global _start
_start:
    push    {r0-r12, lr}
    sub     sp, sp, #8

    /* r0 = sound id 1, r1 = variant 1 (low envelope). */
    mov     r0, #1
    mov     r1, #1
    ldr     r12, =0x064783b1          /* s5_sound_post_play_msg, Thumb */
    blx     r12
    mov     r4, r0

    ldr     r1, =0x86370A00
    str     r4, [r1]
    ldr     r2, =0x41554431           /* "AUD1" */
    str     r2, [r1, #4]

    /* Give the AVIO/DMA descriptor writes a moment to land. */
    ldr     r2, =0x01000000
1:
    subs    r2, r2, #1
    bne     1b

    ldr     r0, =0x70021078
    str     r4, [r0]                  /* log return through debug mailbox */
    ldr     r0, =0x70021074
    ldr     r1, =0x50565854           /* "PVXT": clean shutdown */
    str     r1, [r0]
2:
    wfi
    b       2b
