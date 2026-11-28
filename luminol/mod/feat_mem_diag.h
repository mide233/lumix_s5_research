/* feat_mem_diag.h — Feature #4: Read-only 8 MiB scratch RAM scanner & visual diagnostics UI. */
#ifndef LUMINOL_FEAT_MEM_DIAG_H
#define LUMINOL_FEAT_MEM_DIAG_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

/* Packed 2-bit block classification (8,192 blocks x 2 bits = 2,048 B).
 * Stack-local scratch inside feat_mem_diag_scan(); never stored in .bss or
 * the 8 MiB pool. FREE merges 0x55-fill and all-zero blocks; the scan still
 * counts those two separately in the summary for statistics. */
#define MEM_KIND_FREE       0u  /* 0x55 fill or all zero (writable) */
#define MEM_KIND_DATA       1u
#define MEM_KIND_SFX        2u  /* LMXTSLOT / live sound table allocation */
#define MEM_KIND_LMN_SYS    3u  /* Luminol reserved region (scratch registry) */

#define MEM_KIND_MAP_BYTES  2048u

#define MEM_MAX_RUNS        128u

typedef struct {
    uint32_t start;  /* physical address (0x8Fxxxxxx) */
    uint32_t end;    /* exclusive physical end */
    uint16_t kib;
    uint8_t  kind;
    uint8_t  pad;
} mem_run_t;

typedef struct {
    uint32_t total_kib;
    uint32_t free55_kib;
    uint32_t zero_kib;
    uint32_t data_kib;
    uint32_t sfx_kib;
    uint32_t lmn_sys_kib;
    uint32_t writable_kib;
    uint32_t largest_free_kib;
    uint32_t sfx_live_count;
    uint32_t run_count;
    mem_run_t runs[MEM_MAX_RUNS];
} mem_diag_summary_t;

/* Performs read-only 8 MiB scan of [0x8F000000, 0x8F800000) in <15ms. */
void feat_mem_diag_scan(mem_diag_summary_t *out, int menu_bg_active);

/* Returns 1 if physical [start, end) overlaps any Luminol hard-reserved area. */
int  feat_mem_is_reserved(uint32_t phys_start, uint32_t phys_end, int menu_bg_active);

/* Exports readable summary + runs to SD a:\LUMINOL\MEM_DIAG.TXT (returns 0 on OK). */
int  feat_mem_diag_export_sd(const luminol_ctx_t *ctx, const mem_diag_summary_t *sum);

/* Interactive 960x640 visual Memory Diagnostics sub-page. */
void feat_mem_diag_ui(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg);

#endif /* LUMINOL_FEAT_MEM_DIAG_H */
