/*
 * Update-signature trace payload for the Panasonic DC-S5 v2.9.
 *
 * Hooked at the ECDSA verify wrapper 0x068C08C6.  At entry:
 *   r0 = signature pointer (64 bytes, r||s)
 *   r1 = SHA-256 digest pointer (32 bytes)
 *   r2 = public-key pointer (64 bytes, x||y)
 *   r9 = updater context (sb)
 *   lr = return address inside the updater
 *
 * The payload logs the pointers and copies the pointed-to data into the
 * zero hole at 0x86371000.  It then re-executes the original 8 bytes at
 * 0x068C08C6 and jumps back to 0x068C08CE.
 *
 * This file is compiled freestanding; no libc.
 */

#include <stdint.h>

#define LOG_BASE 0x86371000u
#define LOG_MAGIC 0x53463554u /* "T5FS" */
#define MAX_RECORDS 8u
#define REC_SIZE 0x100u

static inline int valid_ptr(uint32_t p, uint32_t n)
{
    return p >= 0x80000000u && p < 0x90000000u && (p & 1u) == 0 && p + n <= 0x90000000u;
}

static inline void copy_bytes(volatile uint8_t *dst, const volatile uint8_t *src, uint32_t n)
{
    for (uint32_t i = 0; i < n; i++)
        dst[i] = src[i];
}

__attribute__((noinline, used))
void trace_log(uint32_t *regs)
{
    volatile uint32_t *log = (volatile uint32_t *)LOG_BASE;
    if (log[0] != LOG_MAGIC) {
        log[0] = LOG_MAGIC;
        log[1] = 0;
    }

    uint32_t idx = log[1];
    if (idx >= MAX_RECORDS)
        return;

    volatile uint32_t *rec = (volatile uint32_t *)(LOG_BASE + 0x10u + idx * REC_SIZE);
    uint32_t sig = regs[0];
    uint32_t hash = regs[1];
    uint32_t pub = regs[2];
    uint32_t sb = regs[9];

    rec[0] = 0x53463554u; /* "T5FS" */
    rec[1] = idx;
    rec[2] = regs[13];    /* lr: caller of the verify wrapper */
    rec[3] = sig;
    rec[4] = hash;
    rec[5] = pub;
    rec[6] = sb;
    rec[7] = regs[3];

    /* sb+0x64 is the update file/context pointer; +0x58 is the signature
       source used by the updater.  Read-only dereferences, guarded. */
    uint32_t ctx64 = 0;
    uint32_t ctx58 = 0;
    if (valid_ptr(sb, 0x100)) {
        ctx64 = *(volatile uint32_t *)(sb + 0x64);
        if (valid_ptr(ctx64, 0x100))
            ctx58 = *(volatile uint32_t *)(ctx64 + 0x58);
    }
    rec[8] = ctx64;
    rec[9] = ctx58;

    if (valid_ptr(hash, 32))
        copy_bytes((volatile uint8_t *)(rec + 0x10), (const volatile uint8_t *)hash, 32);
    if (valid_ptr(sig, 64))
        copy_bytes((volatile uint8_t *)(rec + 0x18), (const volatile uint8_t *)sig, 64);
    if (valid_ptr(pub, 64))
        copy_bytes((volatile uint8_t *)(rec + 0x28), (const volatile uint8_t *)pub, 64);

    log[1] = idx + 1;
}
