/* luminol_cfg.h — Persistent configuration schema (SD card only).
 *
 * Storage model (2026-11-30):
 *   - The 64-byte v1 "LMCF" record + IEEE CRC32 lives in \LUMINOL\LUMINOL.CFG
 *     (fallback \LUMINOL.CFG) on the SD card and is rewritten on every exit
 *     from the Control Center when anything changed.
 *   - Luminol never writes NAND and never writes the official eep_ow RAM
 *     shadow (0x062BA000 / 0x062DA000): the official power-off path
 *     (0x066BFE9A) flushes that entire 640 KiB region to NAND, so touching the
 *     shadow would cause NAND writes we cannot control.
 *   - The eep_ow shadow is still READ once at boot (read-only) as a migration
 *     path, so settings written by older builds are not lost; the next exit
 *     re-saves them as a normal SD file.
 *
 * persist_mode is kept only so old records keep a valid CRC/layout; storage is
 * always SD.  LUMINOL_PERSIST_RAM_ONLY remains useful for "don't write the card
 * during this session" debugging.
 */
#ifndef LUMINOL_CFG_H
#define LUMINOL_CFG_H

#include <stdint.h>

#define LUMINOL_EEP_SLOT_VA       0x062BA000u
#define LUMINOL_EEP_SLOT_MAX      510u        /* NEVER touch +0x1FE..+0x1FF (0xDF19)! */
#define LUMINOL_EEP_SENTINEL_VA   0x062BA1FEu
#define LUMINOL_EEP_B_SLOT_VA     0x062DA000u /* eep_ow B RAM shadow +0x1A000 */
#define LUMINOL_EEP_B_SENTINEL_VA 0x062DA1FEu
#define LUMINOL_EEP_A_FLASH_AP    0x40DBA000u /* 0x40DA0000 + 0x1A000 (NAND 0x1FFA000) */
#define LUMINOL_EEP_B_FLASH_AP    0x40DDA000u /* 0x40DC0000 + 0x1A000 (NAND 0x201A000) */
#define LUMINOL_EEP_SECTOR_SIZE   0x200u      /* 512 B sector */
#define LUMINOL_EEP_SENTINEL      0xDF19u

#define LUMINOL_PERSIST_RAM_ONLY  1u          /* Legacy: skip the SD write this session */
#define LUMINOL_PERSIST_SD_AUTO   2u          /* Default/only real backend: SD file (0 NAND) */

#define LUMINOL_CFG_MAGIC       0x46434D4Cu /* "LMCF" */
#define LUMINOL_CFG_VER         1u

typedef struct {
    uint32_t magic;            /* +0x00: LUMINOL_CFG_MAGIC ("LMCF") */
    uint16_t version;          /* +0x04: LUMINOL_CFG_VER (1) */
    uint16_t size;             /* +0x06: sizeof(luminol_cfg_t) */
    uint32_t save_count;       /* +0x08: incremented on every SD save (one per exit) */
    uint32_t crc32;            /* +0x0C: IEEE CRC32 over bytes [0x10..size) */

    /* ---- User-configurable Luminol settings (offset >= 0x10) ---- */
    uint8_t  focus_beep_mute;    /* +0x10: 0 = Stock, 1 = Mute focus/shutter beep */
    uint8_t  menu_theme;         /* +0x11: deprecated / ignored (kept for v1 LMCF layout & CRC compat) */
    uint8_t  boot_diag_badge;    /* +0x12: 0 = Off, 1 = On */
    uint8_t  persist_mode;       /* +0x13: legacy (storage is always SD); 1 = skip SD write this session */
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
