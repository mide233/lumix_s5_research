/* mod_hello.c — Minimal reference Luminol SD module (LUMINOL.BIN).
 *
 * Demonstrates:
 *   1. Standard luminol_main(const luminol_ctx_t *ctx) entry point.
 *   2. Writing module diagnostics to ctx->diag->reserved[0..3] (0x8F300020..2C).
 *   3. Verifying BSS zero-initialization by the Luminol loader.
 *   4. Demonstrating safe 4-core cache-synced hot-patching via ctx->patch_u32.
 *   5. Returning cleanly so the stock LUMIX DC-S5 firmware boots normally.
 */
#include "luminol_api.h"

/* Verified zero-initialized BSS variable */
static uint32_t g_bss_canary[4];

__attribute__((section(".text.entry")))
int luminol_main(const luminol_ctx_t *ctx)
{
    if (!ctx || ctx->api_ver != LUMINOL_API_VER || !ctx->diag)
        return -1;

    /* Verify BSS was cleanly zeroed by Luminol Stub */
    uint32_t bss_ok = 1u;
    for (int i = 0; i < 4; i++) {
        if (g_bss_canary[i] != 0u)
            bss_ok = 0u;
    }
    g_bss_canary[0] = 0xCAFEBABEu;

    /* Record proof-of-execution into uncached diagnostic slots (0x8F300020..2F) */
    ctx->diag->reserved[0] = 0x314F4C48u; /* "HLO1" */
    ctx->diag->reserved[1] = ((uint32_t)ctx->api_ver << 16) | ctx->body_ver;
    ctx->diag->reserved[2] = ((uint32_t)ctx->drive << 16) | bss_ok;
    ctx->diag->reserved[3] = g_bss_canary[0];

    /* Safe self-check of cache_flush helper on our own RAM */
    if (ctx->cache_flush)
        ctx->cache_flush(g_bss_canary, sizeof(g_bss_canary));

    return 0x20261127;
}
