/*
 * Firmware-side SD read probe, injected through GDB after normal boot.
 *
 * s5_sd_ensure_open(0, 1) initialises the in-place sdd_ctx_t at
 * 0x08AB0774+0x30 (normal mode).  Then s5_sdd_read is called with that
 * context address (not its contents), reading LBA 0 into a scratch buffer.
 *
 * The payload is ARM code; the gdb script must clear CPSR.T before entry.
 * Results are logged through the pvc03v NAND debug mailbox and the machine
 * is shut down cleanly.
 */
    .syntax unified
    .arm

    .equ CTX_GLOBAL,  0x88AB0774
    .equ UNIT_TABLE,  0x08AF6018
    .equ CARD_INFO,   0x08AF57C8
    .equ IO_STATE,    0x08AB0794
    .equ CTX,         0x08AB07A4
    .equ PARAM,       0x86370C00
    .equ BUF,         0x86372000
    .equ RESULT,      0x86370A00
    .equ MAILBOX,     0x70021078
    .equ EXIT,        0x70021074
    .equ EXIT_MAGIC,  0x50565854
    .equ ENSURE_OPEN, 0x063ca2d7
    .equ SDD_READ,    0x063c0505

    .text
    .global _start
_start:
    push    {r0-r12, lr}
    sub     sp, sp, #8
    and     sp, sp, #0xfffffff0

    @ Snapshot the globals before initialisation.
    ldr     r4, =CTX_GLOBAL
    ldr     r5, [r4, #0x28]
    ldr     r6, [r4, #0x30]
    ldr     r8, =RESULT
    str     r5, [r8, #16]
    str     r6, [r8, #20]
    ldr     r11, =MAILBOX
    str     r5, [r11]
    str     r6, [r11]

    @ The media/SD service never ran in this boot, so bootstrap the unit
    @ table and io-state link that sdd_open expects.
    ldr     r0, =UNIT_TABLE
    ldr     r1, =CARD_INFO
    str     r1, [r0]
    mov     r2, #0
    str     r2, [r0, #4]
    ldr     r0, =CARD_INFO
    ldr     r1, =IO_STATE
    str     r1, [r0, #0x318]
    @ Pretend the card-detect state machine already reached SDHC-ready.
    mov     r2, #1
    strh    r2, [r0]
    @ io+0x78 holds the RTOS semaphore id used as the unit idle lock.
    @ Semaphore 8 is a valid kernel object in this boot (flash uses it).
    mov     r2, #8
    str     r2, [r1]
    str     r2, [r1, #0x78]
    ldr     r0, =CTX
    ldr     r1, =CARD_INFO
    str     r1, [r0]
    mov     r2, #1
    str     r2, [r0, #4]

    @ Ensure the card is powered/open.  ABI is (unused, take_lock).
    mov     r0, #0
    mov     r1, #1
    ldr     r6, =ENSURE_OPEN
    blx     r6
    mov     r7, r0
    str     r7, [r8]
    str     r7, [r11]

    @ Log the context words written by open, then read LBA 0.
    ldr     r4, =CTX
    ldr     r5, [r4]
    ldr     r6, [r4, #4]
    str     r5, [r8, #24]
    str     r6, [r8, #28]
    str     r5, [r11]
    str     r6, [r11]

    ldr     r8, =PARAM
    ldr     r9, =BUF
    str     r9, [r8]
    mov     r0, #1
    str     r0, [r8, #4]

    ldr     r0, =CTX
    mov     r1, r8
    mov     r2, #1                 @ one 512-byte sector
    mov     r3, #0                 @ LBA 0
    ldr     r6, =SDD_READ
    blx     r6
    mov     r10, r0

    ldr     r8, =RESULT
    str     r10, [r8, #4]
    ldr     r9, =BUF
    ldr     r1, [r9]
    str     r1, [r8, #8]
    add     r9, r9, #508
    ldrh    r1, [r9, #2]
    str     r1, [r8, #12]

    @ Log: read result, first word, MBR signature.
    ldr     r11, =MAILBOX
    str     r10, [r11]
    ldr     r1, [r8, #8]
    str     r1, [r11]
    ldr     r1, [r8, #12]
    str     r1, [r11]

    ldr     r0, =EXIT
    ldr     r1, =EXIT_MAGIC
    str     r1, [r0]
1:
    wfi
    b       1b
