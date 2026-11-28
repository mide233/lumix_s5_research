/* luminol_cfg.h — Persistent configuration schema stored in official eep_ow.
 *
 * Uses official Panasonic A/B user-settings EEPROM sector +0x1A000
 * (VA 0x062BA000..0x062BA1FD, 510 usable bytes; verified 0x00 in both stock
 * eep_ow_a.bin and live s5_program_ram.bin, and strictly avoids the +0x1FE
 * sector sentinel magic 0xDF19 checked by 0x06832250).
 *
 * Committed via official s5_eep_ow_commit_save() (VA 0x068324CB) for 100%
 * native A/B ping-pong NAND persistence identical to stock camera settings.
 */
#ifndef LUMINOL_CFG_H
#define LUMINOL_CFG_H

#include <stdint.h>

#define LUMINOL_EEP_SLOT_VA     0x062BA000u
#define LUMINOL_EEP_SLOT_MAX    510u        /* NEVER touch +0x1FE..+0x1FF (0xDF19)! */
#define LUMINOL_EEP_SENTINEL_VA 0x062BA1FEu
#define LUMINOL_EEP_SENTINEL    0xDF19u

#define LUMINOL_CFG_MAGIC       0x46434D4Cu /* "LMCF" */
#define LUMINOL_CFG_VER         1u

typedef struct {
    uint32_t magic;            /* +0x00: LUMINOL_CFG_MAGIC ("LMCF") */
    uint16_t version;          /* +0x04: LUMINOL_CFG_VER (1) */
    uint16_t size;             /* +0x06: sizeof(luminol_cfg_t) */
    uint32_t save_count;       /* +0x08: incremented on every eep_ow commit */
    uint32_t crc32;            /* +0x0C: IEEE CRC32 over bytes [0x10..size) */

    /* ---- User-configurable Luminol settings (offset >= 0x10) ---- */
    uint8_t  focus_beep_mute;    /* +0x10: 0 = Stock, 1 = Mute focus/shutter beep */
    uint8_t  menu_theme;         /* +0x11: deprecated / ignored (kept for v1 LMCF layout & CRC compat) */
    uint8_t  boot_diag_badge;    /* +0x12: 0 = Off, 1 = On */
    uint8_t  persist_mode;       /* +0x13: 0 = Official eep_ow A/B NAND, 1 = RAM Only */
    uint8_t  demo_flag;          /* +0x14: 0 = Off, 1 = On (reserved toggle for mods) */

    /* ---- Phase 5 feature settings (uses former reserved[43], keeps 64B v1 layout!) ---- */
    uint8_t  menu_bg_enable;     /* +0x15: 0 = Off, 1 = Official Main Menu photo wallpaper */
    uint8_t  menu_bg_opacity;    /* +0x16: 0 = 25%, 1 = 15%, 2 = 35%, 3 = 50% */
    uint8_t  menu_bg_mode;       /* +0x17: 0 = BG-pixel blend (crisp text), 1 = GPU SRC_OVER */
    uint8_t  sfx_enable;         /* +0x18: 0 = Off, 1 = Auto-load custom SD WAV SFX */
    uint8_t  spec_unlock_enable; /* +0x19: 0 = Stock, 1 = OpenGate 6K/5.9K + Unlimited Rec */
    uint8_t  reserved_pad[2];    /* +0x1A..+0x1B: alignment pad (0) */
    uint32_t sfx_slot_mask;      /* +0x1C: 28-bit bitmask of sound slots 0..27 to replace */

    /* ---- Phase 6 feature settings (uses former reserved[32], keeps 64B v1 layout!) ---- */
    uint8_t  lut_enable;         /* +0x20: 0 = Off, 1 = Real-Time 3D LUT JPEG Direct Output */
    uint8_t  lut_mode;           /* +0x21: 0 = Fast 9x9x33 YUV, 1 = Lossless 9^3 RGB */
    uint8_t  lut_playback_fix;   /* +0x22: 0 = Playback double-LUT fix ON (default), 1 = OFF */
    uint8_t  reserved[29];       /* +0x23..+0x3F: reserved for future phases */
} luminol_cfg_t;

_Static_assert(sizeof(luminol_cfg_t) == 64u,
               "luminol_cfg_t must remain 64 bytes for v1 LMCF/eep_ow backwards compatibility");
_Static_assert(sizeof(luminol_cfg_t) <= LUMINOL_EEP_SLOT_MAX,
               "luminol_cfg_t must fit inside 510-byte eep_ow sector (keep +0x1FE sentinel untouched)");

#endif /* LUMINOL_CFG_H */
