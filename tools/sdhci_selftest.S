/*
 * Bare-metal SDHCI/card smoke test for the pvc03v machine.
 *
 * Boots at 0x80000000 (PVC03V_BOOT unset), drives the standard SDHCI
 * controller at 0x7C300000 through CMD0/CMD8/ACMD41/CMD2/CMD3/CMD7/CMD16
 * and reads LBA 0, then publishes a result block at 0x80080000.
 *
 * Result words:
 *   [0]  0x53444800 | flags
 *   [4]  capabilities
 *   [8]  present state
 *   [12] CMD8 response
 *   [16] ACMD41 response
 *   [20] RCA
 *   [24] CMD17 response (or -1)
 *   [28] first 4 bytes of sector 0
 */
    .syntax unified
    .arm

    .equ SDHCI_BASE,   0x7C300000
    .equ RESULT_BASE,  0x80080000
    .equ DATA_BUF,     0x80100000
    .equ STACK_TOP,    0x80200000

    .equ R_CAP,        0x01
    .equ R_CARD,       0x02
    .equ R_CMD0,       0x04
    .equ R_CMD8,       0x08
    .equ R_ACMD41,     0x10
    .equ R_CMD2,       0x20
    .equ R_CMD3,       0x40
    .equ R_CMD7,       0x80
    .equ R_CMD16,      0x100
    .equ R_CMD17,      0x200
    .equ R_SIG,        0x400

    .equ INT_CC,       0x00000001
    .equ INT_TC,       0x00000002
    .equ INT_BUF_RD,   0x00000020
    .equ INT_ERR,      0x00008000

    .text
    .global _start
_start:
    mrc     p15, 0, r0, c0, c0, 5
    ands    r0, r0, #3
    bne     park

    ldr     sp, =STACK_TOP
    ldr     r4, =SDHCI_BASE
    ldr     r5, =RESULT_BASE
    mov     r6, #0                  @ flags
    mov     r7, #0                  @ last response

    @ Capabilities and card-detect state.
    ldr     r0, [r4, #0x40]
    str     r0, [r5, #4]
    orr     r6, r6, #R_CAP
    ldr     r1, [r4, #0x24]
    str     r1, [r5, #8]
    tst     r1, #(1 << 16)
    orrne   r6, r6, #R_CARD

    @ Power on and enable the card clock.
    mov     r0, #0x0f
    strb    r0, [r4, #0x29]
    ldr     r0, =0x0007
    strh    r0, [r4, #0x2c]
    ldr     r0, =0x000e
    strb    r0, [r4, #0x2e]
    ldr     r0, =0xffffffff
    str     r0, [r4, #0x34]

    @ CMD0: GO_IDLE_STATE.
    mov     r0, #0
    mov     r1, #0
    mov     r2, #0
    bl      sd_cmd
    cmp     r0, #0
    orreq   r6, r6, #R_CMD0

    @ CMD8: SEND_IF_COND, argument 0x1AA, R7 response.
    mov     r0, #8
    ldr     r1, =0x000001aa
    mov     r2, #2
    bl      sd_cmd
    ldr     r7, [r4, #0x10]
    str     r7, [r5, #12]
    cmp     r0, #0
    orreq   r6, r6, #R_CMD8

    @ ACMD41: CMD55 then CMD41 until the card reports ready.
    mov     r8, #0x1000
acmd41_loop:
    mov     r0, #55
    mov     r1, #0
    mov     r2, #2
    bl      sd_cmd
    mov     r0, #41
    ldr     r1, =0x40ff8000
    mov     r2, #2
    bl      sd_cmd
    ldr     r7, [r4, #0x10]
    tst     r7, #0x80000000
    bne     acmd41_done
    subs    r8, r8, #1
    bne     acmd41_loop
    b       acmd41_fail
acmd41_done:
    str     r7, [r5, #16]
    orr     r6, r6, #R_ACMD41
    b       cid_start
acmd41_fail:
    mov     r7, #0xffffffff
    str     r7, [r5, #16]

cid_start:
    @ CMD2: ALL_SEND_CID, R2 (136-bit).
    mov     r0, #2
    mov     r1, #0
    mov     r2, #1
    bl      sd_cmd
    cmp     r0, #0
    orreq   r6, r6, #R_CMD2

    @ CMD3: SEND_RELATIVE_ADDR, R6.
    mov     r0, #3
    mov     r1, #0
    mov     r2, #2
    bl      sd_cmd
    ldr     r7, [r4, #0x10]
    str     r7, [r5, #20]
    cmp     r0, #0
    orreq   r6, r6, #R_CMD3

    @ CMD7: SELECT_CARD using the RCA from CMD3.
    mov     r0, #7
    lsr     r1, r7, #16
    lsl     r1, r1, #16
    mov     r2, #3
    bl      sd_cmd
    cmp     r0, #0
    orreq   r6, r6, #R_CMD7

    @ CMD16: SET_BLOCKLEN 512.
    mov     r0, #16
    mov     r1, #512
    mov     r2, #2
    bl      sd_cmd
    cmp     r0, #0
    orreq   r6, r6, #R_CMD16

    @ CMD17: READ_SINGLE_BLOCK LBA 0 into the data port.
    ldr     r0, =0x00000200
    strh    r0, [r4, #0x04]        @ block size
    mov     r0, #1
    strh    r0, [r4, #0x06]        @ block count
    mov     r0, #0x12              @ block count enable | read
    strh    r0, [r4, #0x0c]
    mov     r0, #17
    mov     r1, #0
    mov     r2, #(2 | (1 << 5))
    bl      sd_cmd
    ldr     r7, [r4, #0x10]
    str     r7, [r5, #24]
    cmp     r0, #0
    bne     done

    @ Wait for buffer-read-ready, then drain 128 words.
    ldr     r2, =SDHCI_BASE
    ldr     r8, =0x00100000
read_wait:
    ldr     r0, [r2, #0x30]
    tst     r0, #INT_ERR
    bne     read_fail
    tst     r0, #INT_BUF_RD
    bne     read_data
    subs    r8, r8, #1
    bne     read_wait
    b       read_fail
read_data:
    ldr     r9, =DATA_BUF
    mov     r10, #128
read_loop:
    ldr     r0, [r2, #0x20]
    str     r0, [r9], #4
    subs    r10, r10, #1
    bne     read_loop
    ldr     r0, =0xffffffff
    str     r0, [r2, #0x30]
    orr     r6, r6, #R_CMD17
    ldr     r9, =DATA_BUF
    add     r9, r9, #508
    ldrh    r0, [r9, #2]
    ldr     r1, =0xaa55
    cmp     r0, r1
    orreq   r6, r6, #R_SIG
    ldr     r0, [r9]
    str     r0, [r5, #28]
    b       done

read_fail:
    mov     r0, #0xffffffff
    str     r0, [r5, #24]

done:
    ldr     r0, =0x53444800
    orr     r0, r0, r6
    str     r0, [r5]
    b       park

@ r0=command, r1=argument, r2=response/data bits.
@ Returns 0 on success, -1 on timeout/error.
sd_cmd:
    push    {r3, r4, r5, lr}
    ldr     r3, =SDHCI_BASE
    str     r1, [r3, #0x08]
    @ SDHCI latches the command from the upper half of a 32-bit write to
    @ 0x0C (transfer mode in the lower half).  Preserve the transfer mode
    @ programmed by the caller, then place the command/response bits high.
    ldrh    r4, [r3, #0x0c]
    lsl     r0, r0, #8
    orr     r2, r2, r0
    lsl     r2, r2, #16
    orr     r2, r2, r4
    str     r2, [r3, #0x0c]
    ldr     r5, =0x00100000
1:
    ldr     r4, [r3, #0x30]
    tst     r4, #INT_ERR
    bne     3f
    tst     r4, #INT_CC
    bne     2f
    subs    r5, r5, #1
    bne     1b
    b       3f
2:
    @ Clear only command-complete; a data command may already have set
    @ buffer-read-ready in the same status word.
    mov     r4, #1
    str     r4, [r3, #0x30]
    mov     r0, #0
    pop     {r3, r4, r5, pc}
3:
    ldr     r4, =0xffffffff
    str     r4, [r3, #0x30]
    mov     r0, #-1
    pop     {r3, r4, r5, pc}

park:
    wfi
    b       park
