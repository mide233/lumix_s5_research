/* luminol_cfg.h — Persistent configuration schema (SD + official eep_ow shadow).
 *
 * Primary graceful persistence (persist_mode == 2, "SD + AUTO", default):
 *   - Writes 64 B v1 "LMCF" + IEEE CRC32 to SD card (\LUMINOL\LUMINOL.CFG,
 *     fallback \LUMINOL.CFG) via official VFS (create_mode=1, rw_mode=1) AND
 *     updates official eep_ow RAM shadows (A @ 0x062BA000, B @ 0x062DA000).
 *   - Zero direct NAND writes/erases during runtime; official power-off
 *     (0x066BFE9A) also persists the RAM shadow automatically, matching
 *     Panasonic's native menu persistence model.
 *
 * Optional explicit NAND mode (persist_mode == 0, "EEP LITE"):
 *   - Writes ONLY the two 512 B page-208 sectors (A @ 0x40DBA000, B @ 0x40DDA000,
 *     strictly preserving +0x1FE = 0xDF19) via official FN_RAM_TO_FLASH
 *     (0x06809784), never calling 640 KiB 0x068324CB or touching history/lens_hist.
 *
 * Optional RAM-only mode (persist_mode == 1, "RAM ONLY"):
 *   - Updates RAM shadows only (0 SD writes, 0 NAND writes).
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

#define LUMINOL_PERSIST_EEP_LITE  0u          /* Explicit 512 B commit-lite (+ SD mirror) */
#define LUMINOL_PERSIST_RAM_ONLY  1u          /* RAM shadow only (0 SD, 0 NAND) */
#define LUMINOL_PERSIST_SD_AUTO   2u          /* Default: SD LUMINOL.CFG + RAM shadow (0 NAND) */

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
    uint8_t  persist_mode;       /* +0x13: 2 = SD + AUTO (default, 0 NAND), 1 = RAM ONLY, 0 = 512 B EEP LITE */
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
