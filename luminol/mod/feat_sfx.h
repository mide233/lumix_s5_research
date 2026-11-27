/* feat_sfx.h — Feature #2: 28-slot Custom WAV/PCM Camera Sound Effects Manager. */
#ifndef LUMINOL_FEAT_SFX_H
#define LUMINOL_FEAT_SFX_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

/* Snapshot all 28 stock 32-byte sound table entries at boot (safe to call once). */
void     feat_sfx_init(void);

/* Apply or clear Focus Beep Mute (slots 0..3) using the true 32-byte sound table layout. */
void     feat_sfx_apply_mute(int mute);

/* Count how many of the 28 slots currently point into 0x8F000000..0x8F800000 scratch RAM. */
uint32_t feat_sfx_custom_count(void);

/* Decode a RIFF/WAVE (16-bit mono/stereo, 8..96 kHz -> 44.1 kHz mono s16le, max 3s)
 * from memory buffer and install into sound slot `idx` (0..27) using a guarded
 * 1 KiB-aligned LMXTSLOT + 2 KiB silent DMA tail region in 0x8F scratch RAM.
 * Returns 0 on success, <0 on error. */
int      feat_sfx_apply_wav_mem(const luminol_ctx_t *ctx, uint32_t idx,
                                const uint8_t *wav_data, uint32_t wav_len,
                                int menu_bg_active);

/* Load a:\LUMINOL\SFX\XX.WAV (fallback CUSTOM.WAV) and apply to slot `idx`. */
int      feat_sfx_apply_slot_sd(const luminol_ctx_t *ctx, uint32_t idx, int menu_bg_active);

/* Auto-apply all slots enabled in cfg->sfx_slot_mask (if cfg->sfx_enable != 0).
 * Returns number of slots successfully loaded. */
int      feat_sfx_apply_boot(const luminol_ctx_t *ctx, const luminol_cfg_t *cfg);

/* Restore a single slot or all 28 slots back to their snapshotted stock entries. */
int      feat_sfx_restore_slot(const luminol_ctx_t *ctx, uint32_t idx);
void     feat_sfx_restore_all(const luminol_ctx_t *ctx);

/* Play a sound slot live via official wrapper 0x0647994D(idx, 0). */
void     feat_sfx_preview(uint32_t idx);

/* Interactive 28-slot Custom Sound Manager sub-page; returns 1 if cfg changed. */
int      feat_sfx_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg);

#endif /* LUMINOL_FEAT_SFX_H */
