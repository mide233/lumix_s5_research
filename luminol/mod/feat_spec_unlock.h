/* feat_spec_unlock.h — Feature #3: OpenGate 6K 3:2 / 5.9K 16:9 + Unlimited Rec Unlocker. */
#ifndef LUMINOL_FEAT_SPEC_UNLOCK_H
#define LUMINOL_FEAT_SPEC_UNLOCK_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

typedef struct {
    uint8_t  supported;        /* 1 if all 11 MC801 V2.90 ROM anchors match (safe to patch) */
    uint8_t  rom_supported;    /* 1 if the 11 ROM anchors match */
    uint8_t  ntsc_tpl_ok;      /* 1 if 0x08A68C4C == 0x00CE (active NTSC MOV template) */
    uint8_t  live_mov_ok;      /* 1 if 0x08A6844C == 0x00CE (live UI currently in MOV) */
    uint8_t  unlocked;         /* 1 if all applicable patches currently active */
    uint8_t  verified_anchors; /* 0..13 */
    uint8_t  unlocked_words;   /* count of unlocked applicable halfwords */
    uint8_t  total_anchors;    /* 13 */
    uint8_t  total_patches;    /* applicable patches (19 in MOV, 13 in MP4) */
    uint32_t fail_addr;        /* First mismatched ROM anchor address (0 if all OK) */
    uint16_t fail_val;         /* Actual value read at fail_addr */
} spec_unlock_status_t;

void feat_spec_unlock_inspect(spec_unlock_status_t *out);

/* Applies (enable=1) or restores stock (enable=0) 19 volatile RAM halfwords.
 * Uses ctx->patch_u16() for 0x068261B6 to guarantee 4-core ARMv7 I/D-cache sync.
 * Returns 0 on full 19/19 success, 1 on partial (ROM applied; RAM table not ready yet), <0 on error. */
int  feat_spec_unlock_apply(const luminol_ctx_t *ctx, int enable, spec_unlock_status_t *out_st);

/* Interactive Spec Unlocker sub-page; returns 1 if cfg->spec_unlock_enable changed. */
int  feat_spec_unlock_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg);

#endif /* LUMINOL_FEAT_SPEC_UNLOCK_H */
