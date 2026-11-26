/*
 * pvc03v NAND controller self-test.
 *
 * Runs as a bare-metal -kernel image at 0x80000000 (no PVC03V_BOOT=loader1).
 * Core 0 drives the controller at 0x70021000 directly, mimicking the
 * official driver's register sequences:
 *   - erase block at NAND_PAGE (64 pages)
 *   - read back and verify erased (0xff) data
 *   - program one page from a packed 4x(512+8) stream
 *   - read back and compare the packed stream
 *
 * Results are written to RESULT_BASE and observed with QMP pmemsave.
 * Build with -DVERIFY_ONLY to only perform the readback comparison; that
 * mode is used for the cross-process persistence check.
 */
#define RESULT_BASE 0x80080000
#define DATA_BUF    0x80100000
#define READ_BUF    0x80180000
#define NAND_PAGE   64000
#define STACK_TOP   0x80200000

#define R_MAGIC     0x4e535431      /* "NST1" */
#define R_ERASE_OK  0x00000001
#define R_ERASE_FF  0x00000002
#define R_PROG_OK   0x00000004
#define R_READBACK  0x00000008
#define R_ECC_ERR   0x00000100

    .syntax unified
    .arm
    .global _start
_start:
    mrc     p15, 0, r0, c0, c0, 5     /* MPIDR */
    ands    r0, r0, #0xff
    bne     park

    ldr     sp, =STACK_TOP
    ldr     r11, =RESULT_BASE
    ldr     r10, =DATA_BUF
    ldr     r7, =READ_BUF

    /* Clear result block. */
    mov     r1, #0
    mov     r2, #16
    mov     r3, r11
1:
    str     r1, [r3], #4
    subs    r2, r2, #1
    bne     1b

    ldr     r4, =NAND_PAGE
    ldr     r0, =0x70021000
    mov     r9, #0                  /* result flags */

#ifndef VERIFY_ONLY
    /* ---- erase block at page NAND_PAGE ---- */
    mov     r1, #0x60
    strh    r1, [r0, #0x10]
    mov     r1, #0xd0
    strh    r1, [r0, #0x18]
    mov     r1, #0
    strh    r1, [r0, #0x12]
    strh    r4, [r0, #0x14]
    lsr     r2, r4, #16
    strh    r2, [r0, #0x16]
    mov     r1, #0xd0
    strh    r1, [r0, #0x18]
    mov     r1, #2
    strh    r1, [r0, #0x0e]
    mov     r1, #0x100
    strh    r1, [r0, #0x04]
    ldr     r1, =0x1b2
    strh    r1, [r0, #0x04]

    mov     r1, #0x70
    strh    r1, [r0, #0x10]
    ldrh    r1, [r0, #0x00]
    orr     r1, r1, #0x10
    strh    r1, [r0, #0x00]
    mov     r1, #0x100
    strh    r1, [r0, #0x04]
    mov     r1, #0x8002
    strh    r1, [r0, #0x04]
    ldrh    r1, [r0, #0x08]
    str     r1, [r11, #4]           /* erase status */
    tst     r1, #1
    orreq   r9, r9, #R_ERASE_OK

    /* ---- erase verification: all 2080 stream bytes must be 0xff ---- */
    mov     r10, r7                 /* read destination */
    bl      read_page
    mov     r8, #0
    mov     r5, #0                  /* mismatch count */
    mov     r6, #0xffffffff         /* first mismatch */
2:
    /* The controller masks the BCH parity tail of spare bytes 7 on
     * quarters 1..3; the read stream returns 0xff there by design. */
    ldr     r1, =1039
    cmp     r8, r1
    beq     3f
    ldr     r1, =1559
    cmp     r8, r1
    beq     3f
    ldr     r1, =2079
    cmp     r8, r1
    beq     3f
#ifdef IGNORE_BAD_MARKER
    /* Bad-block test: spare byte 0 (stream offset 512) is the factory
     * marker and must survive erase, so do not require it to be 0xff. */
    mov     r1, #512
    cmp     r8, r1
    beq     3f
#endif
    ldrb    r1, [r7, r8]
    cmp     r1, #0xff
    beq     3f
    cmn     r6, #1
    bne     4f
    mov     r6, r8
4:
    add     r5, r5, #1
3:
    add     r8, r8, #1
    cmp     r8, #2080
    bne     2b
    str     r5, [r11, #12]
    str     r6, [r11, #16]
    cmp     r5, #0
    orreq   r9, r9, #R_ERASE_FF
#ifdef ERASE_ONLY
    ldr     r1, =R_MAGIC
    orr     r1, r9, r1
    str     r1, [r11, #0]
    dsb
    b       park
#endif

    /* ---- fill packed program stream with a deterministic pattern ---- */
    ldr     r10, =DATA_BUF
    mov     r8, #0
    mov     r7, #0x41
5:
    strb    r7, [r10, r8]
    add     r7, r7, #13
    add     r8, r8, #1
    cmp     r8, #2112
    bne     5b

    /* ---- program page ---- */
    mov     r1, #0x80
    strh    r1, [r0, #0x10]
    mov     r1, #0
    strh    r1, [r0, #0x12]
    strh    r4, [r0, #0x14]
    lsr     r2, r4, #16
    strh    r2, [r0, #0x16]
    mov     r1, #0x10
    strh    r1, [r0, #0x10]
    strh    r1, [r0, #0x1a]
    mov     r1, #2
    strh    r1, [r0, #0x0e]
    mov     r1, #0x840
    strh    r1, [r0, #0x02]
    mov     r1, #0x100
    strh    r1, [r0, #0x04]
    ldr     r1, =0x683e
    strh    r1, [r0, #0x04]

    mov     r8, #0
6:
    ldrh    r1, [r10, r8]
    strh    r1, [r0, #0x1c]
    add     r8, r8, #2
    cmp     r8, #2112
    bne     6b

    mov     r1, #0x70
    strh    r1, [r0, #0x10]
    ldrh    r1, [r0, #0x00]
    orr     r1, r1, #0x10
    strh    r1, [r0, #0x00]
    mov     r1, #0x100
    strh    r1, [r0, #0x04]
    mov     r1, #0x8002
    strh    r1, [r0, #0x04]
    ldrh    r1, [r0, #0x08]
    str     r1, [r11, #8]           /* program status */
    tst     r1, #1
    orreq   r9, r9, #R_PROG_OK
#else
    /* VERIFY_ONLY: regenerate the same expected pattern. */
    mov     r8, #0
    mov     r7, #0x41
7:
    strb    r7, [r10, r8]
    add     r7, r7, #13
    add     r8, r8, #1
    cmp     r8, #2112
    bne     7b
#endif

    /* ---- read page and compare 2080 bytes against expected ---- */
    ldr     r10, =READ_BUF
    ldr     r7, =DATA_BUF
    bl      read_page
#ifdef VERIFY_ONLY
    /* ECC/read-status check: bit 1 marks an uncorrectable page. */
    mov     r1, #0x8002
    strh    r1, [r0, #0x04]
    ldrh    r1, [r0, #0x08]
    str     r1, [r11, #8]
    tst     r1, #2
    orrne   r9, r9, #R_ECC_ERR
#endif
    mov     r8, #0
    mov     r5, #0
    mov     r6, #0xffffffff
8:
    ldr     r1, =1039
    cmp     r8, r1
    beq     9f
    ldr     r1, =1559
    cmp     r8, r1
    beq     9f
    ldr     r1, =2079
    cmp     r8, r1
    beq     9f
    ldrb    r1, [r10, r8]
    ldrb    r2, [r7, r8]
    cmp     r1, r2
    beq     9f
    cmn     r6, #1
    bne     10f
    mov     r6, r8
10:
    add     r5, r5, #1
9:
    add     r8, r8, #1
    cmp     r8, #2080
    bne     8b
    str     r5, [r11, #20]
    str     r6, [r11, #24]
    cmp     r5, #0
    orreq   r9, r9, #R_READBACK
    str     r4, [r11, #28]          /* page */
    ldr     r1, =R_MAGIC
    orr     r1, r9, r1
    str     r1, [r11, #0]           /* publish magic + flags last */
    dsb
    b       park

/* Read one page at r4 into r10 as four 520-byte quarters.  Preserves r0,
 * r7, r8, r9, r10, r11. */
read_page:
    mov     r1, #0x10
    strh    r1, [r0, #0x40]         /* flush read FIFO */
    mov     r1, #0
    strh    r1, [r0, #0x12]
    strh    r4, [r0, #0x14]
    lsr     r2, r4, #16
    strh    r2, [r0, #0x16]
    mov     r1, #0x100
    strh    r1, [r0, #0x04]
    ldr     r1, =0x3be
    strh    r1, [r0, #0x04]
    mov     r3, r10
    mov     r5, #4
11:
    mov     r6, #260
12:
    ldrh    r1, [r0, #0x1c]
    strh    r1, [r3], #2
    subs    r6, r6, #1
    bne     12b
    subs    r5, r5, #1
    beq     13f
    ldr     r1, =0x700
    strh    r1, [r0, #0x04]
    b       11b
13:
    bx      lr

park:
    wfi
    b       park
