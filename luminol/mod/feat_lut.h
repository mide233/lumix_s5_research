/* feat_lut.h — Phase 6: Real-Time JPEG Direct-Output 3D LUT + SD .CUBE/.VLT Loader. */
#ifndef LUMINOL_FEAT_LUT_H
#define LUMINOL_FEAT_LUT_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

typedef struct {
    uint8_t  supported;        /* 1 if all 4 MC801 V2.90 anchors match */
    uint8_t  enabled;          /* 1 if 0x068243C0 currently hooked */
    uint8_t  mode;             /* 0 = Fast 9x9x33 YUV, 1 = Lossless 9^3 RGB */
    uint8_t  playback_fix;     /* 1 if 0x066AE770 currently patched (13e0) */
    uint8_t  va_mon;           /* live V-Log View Assist (Monitor) flag @ 0x08BDC310 */
    uint8_t  va_id;            /* live active LUT slot 0..4 @ 0x08BDC330 */
    uint8_t  slot_valid[5];    /* 1 if slot 0..4 currently has 0x0001BEEF header */
    uint32_t baked_count;      /* total JPEG frames baked since boot */
    uint32_t last_w;           /* width of last baked frame */
    uint32_t last_h;           /* height of last baked frame */
    uint32_t fail_addr;        /* first mismatched anchor VA (0 if supported) */
} lut_status_t;

/* Inspect live firmware anchors, View Assist state, slot headers & hook status. */
void feat_lut_inspect(lut_status_t *out);

/* Install/update or cleanly remove the 0x068243C0 CDU hook & 0x066AE770 playback fix.
 * Returns 0 on success, <0 on anchor mismatch or verify error. */
int  feat_lut_apply(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg, lut_status_t *out_st);

/* Load a .CUBE or .VLT file from memory and write 2,920-byte 0x0001BEEF into slot (1..4).
 * Strictly preserves +0xBFE eep_ow sector sentinel. Returns 0 on success, <0 on error. */
int  feat_lut_load_mem_to_slot(const luminol_ctx_t *ctx, uint32_t slot,
                               const uint8_t *data, uint32_t len);

/* Load SD card a:\LUMINOL\LUT\SET<slot>.CUBE/.CUB/.VLT (fallback CUSTOM.*) into slot (1..4). */
int  feat_lut_load_sd_to_slot(const luminol_ctx_t *ctx, uint32_t slot);

/* Write built-in preset (0 = CINEWARM Teal&Orange, 1 = BW_HC High-Contrast B&W) to slot (1..4). */
int  feat_lut_write_preset(const luminol_ctx_t *ctx, uint32_t slot, uint32_t preset_id);

/* Restore slot (1..4) from boot-time snapshot (if previously modified by Luminol). */
int  feat_lut_restore_slot(const luminol_ctx_t *ctx, uint32_t slot);

/* Interactive 3D LUT Direct settings & slot loader sub-page; returns 1 if cfg changed. */
int  feat_lut_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg);

#endif /* LUMINOL_FEAT_LUT_H */
