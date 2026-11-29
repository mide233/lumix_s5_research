/* feat_menu_bg.h — Feature #1: Official Main Menu Translucent Photo Wallpaper. */
#ifndef LUMINOL_FEAT_MENU_BG_H
#define LUMINOL_FEAT_MENU_BG_H

#include <stdint.h>
#include "luminol_api.h"
#include "luminol_cfg.h"

/* Install the 6 postboot1 wallpaper hook sites (page-compose + present + eglSwap). */
void feat_menu_bg_install_hook(const luminol_ctx_t *ctx);

/* Restore all 6 postboot1 wallpaper hook sites back to stock Thumb-2 halfwords.
 * Returns number of sites restored (6 when previously installed, 0 if already stock). */
int  feat_menu_bg_restore_hook(const luminol_ctx_t *ctx);

/* Suspend/resume overlay while Luminol's own Control Center UI is displayed. */
void feat_menu_bg_set_suspended(int suspended);

/* Sync runtime enable/opacity/mode flags from cfg. */
void feat_menu_bg_sync_cfg(const luminol_cfg_t *cfg);

/* Decode a 24-bit BMP or baseline JPEG from memory into 0x8F400000 (960x640 RGBA).
 * Returns 0 on success, <0 on error. */
int  feat_menu_bg_load_mem(const luminol_ctx_t *ctx, const uint8_t *data, uint32_t len);

/* Load a:\LUMINOL\MENU_BG.JPG (fallback MENU_BG.BMP) from SD card into 0x8F400000.
 * Returns 0 on success, <0 on error. */
int  feat_menu_bg_load_sd(const luminol_ctx_t *ctx);

/* Returns 1 if a decoded 960x640 wallpaper is currently ready in 0x8F400000. */
int  feat_menu_bg_is_ready(void);

/* Returns last decoded source width/height (for UI info). */
void feat_menu_bg_get_info(uint32_t *w, uint32_t *h, uint32_t *fmt_code);

/* Interactive Official Menu Wallpaper settings sub-page; returns 1 if cfg changed. */
int  feat_menu_bg_ui(const luminol_ctx_t *ctx, luminol_cfg_t *cfg);

#endif /* LUMINOL_FEAT_MENU_BG_H */
