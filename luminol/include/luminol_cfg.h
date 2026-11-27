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
    uint8_t  focus_beep_mute;  /* 0 = Stock, 1 = Mute focus/shutter beep */
    uint8_t  menu_theme;       /* deprecated / ignored (kept for v1 LMCF layout & CRC compat) */
    uint8_t  boot_diag_badge;  /* 0 = Off, 1 = On */
    uint8_t  persist_mode;     /* 0 = Official eep_ow A/B NAND, 1 = RAM Only */
    uint8_t  demo_flag;        /* 0 = Off, 1 = On (reserved toggle for mods) */
    uint8_t  reserved[43];     /* Future Phase 4 feature flags */
} luminol_cfg_t;

_Static_assert(sizeof(luminol_cfg_t) <= LUMINOL_EEP_SLOT_MAX,
               "luminol_cfg_t must fit inside 510-byte eep_ow sector (keep +0x1FE sentinel untouched)");

#endif /* LUMINOL_CFG_H */
