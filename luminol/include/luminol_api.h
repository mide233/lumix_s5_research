/* luminol_api.h — Public ABI & container format for Luminol (LUMIX DC-S5 Modloader).
 *
 * Code layout matches decrypted V2.90 program.bin and live installed RAM dump
 * (s5_program_ram.bin); see notes/PROGRAM_RAM_IMAGE_DELTA.md for the 182
 * runtime/data page deltas (eep shadows, history, lens_hist, build stamp).
 */
#ifndef LUMINOL_API_H
#define LUMINOL_API_H

#include <stdint.h>

/* ---- Container header ("LMNL", 64 bytes) -------------------------------- */
#define LUMINOL_MAGIC          0x4C4E4D4Cu /* "LMNL" little-endian */
#define LUMINOL_HDR_VER        1u
#define LUMINOL_API_VER        1u

/* Allowed executable RAM windows for LUMINOL.BIN payload + BSS */
#define LUMINOL_STUB_BASE       0x06351000u /* Inside 63 KiB 0xFF cave 0x06350400..0x06360000 */
#define LUMINOL_BOOT_LATCH_BASE 0x06351FF0u /* Boot-local once_flag/mounts inside NAND-reloaded .text */
#define LUMINOL_STATE_BASE      0x06370000u /* 4 KiB runtime ctx page (preserved by dram_sleep!) */
#define LUMINOL_WIN0_BASE      0x06371000u /* Stub-accepted 252 KiB window (mod links @ 0x06374000; red line 0x06380000!) */
#define LUMINOL_WIN0_END       0x063B0000u
#define LUMINOL_WIN1_BASE      0x0F000000u /* Low alias of PA 0x8F000000 8 MiB scratch/audio pool (NOT separate RAM!) */
#define LUMINOL_WIN1_END       0x0F1F0000u
#define LUMINOL_STACK_TOP      0x0F200000u /* 64 KiB dedicated safe stack (PA 0x8F1F0000..0x8F200000) */

/* Uncached diagnostic area (128 bytes, readable via Service USB / QEMU SVC) */
#define LUMINOL_DIAG_BASE      0x8F300000u

/* Diagnostic status codes (written to diag->status @ 0x8F300000) */
#define LUMINOL_ST_NONE        0x00000000u
#define LUMINOL_ST_START       0x4C4D0001u /* Mount hook entered */
#define LUMINOL_ST_SKIP_KEY    0x4C534B50u /* "LSKP": Q.MENU safe-skip held */
#define LUMINOL_ST_NO_FILE     0x4C4E4F46u /* "LNOF": LUMINOL.BIN not present */
#define LUMINOL_ST_ERR_HDR     0x4C450001u /* Short read / bad magic / hdr_ver */
#define LUMINOL_ST_ERR_VER     0x4C450002u /* body_ver outside [min, max] */
#define LUMINOL_ST_ERR_ADDR    0x4C450003u /* load_addr / size / entry invalid */
#define LUMINOL_ST_ERR_READ    0x4C450004u /* Payload read short/error */
#define LUMINOL_ST_ERR_CRC     0x4C450005u /* IEEE CRC32 mismatch */
#define LUMINOL_ST_OK          0x4C4D4F4Bu /* "LMOK": module executed & returned */

typedef struct {
    uint32_t magic;            /* +0x00: LUMINOL_MAGIC ("LMNL") */
    uint16_t hdr_ver;          /* +0x04: LUMINOL_HDR_VER (1) */
    uint16_t flags;            /* +0x06: reserved (0) */
    uint16_t min_body_ver;     /* +0x08: 0 = unrestricted */
    uint16_t max_body_ver;     /* +0x0A: 0 = unrestricted */
    uint32_t load_addr;        /* +0x0C: target VA (4-byte aligned, in WIN0/WIN1) */
    uint32_t entry_offset;     /* +0x10: offset from load_addr (bit 0 = 1 for Thumb) */
    uint32_t payload_size;     /* +0x14: bytes following this 64-byte header */
    uint32_t bss_size;         /* +0x18: zero-initialized bytes after payload */
    uint32_t crc32;            /* +0x1C: IEEE CRC32 over payload bytes */
    char     name[32];         /* +0x20: NUL-terminated ASCII module name */
} luminol_hdr_t;

/* Opaque 28-byte official file object used by s5_file_* (0x0685C661..0x0685C905) */
typedef struct {
    uint32_t words[7];
} s5_file_t;

typedef uint32_t (*s5_file_open_fn)(s5_file_t *f, const char *path, int disp, int mode);
typedef uint32_t (*s5_file_close_fn)(s5_file_t *f);
typedef uint32_t (*s5_file_read_fn)(s5_file_t *f, void *buf, uint32_t len);
typedef uint32_t (*s5_file_write_fn)(s5_file_t *f, const void *buf, uint32_t len);
typedef int64_t  (*s5_file_seek_fn)(s5_file_t *f, int64_t off, int whence);
typedef int64_t  (*s5_file_size_fn)(s5_file_t *f);

/* Diagnostic record at LUMINOL_DIAG_BASE (0x8F300000, uncached) */
typedef struct {
    uint32_t status;           /* +0x00: LUMINOL_ST_* */
    uint32_t detail;           /* +0x04: extra info (e.g. calc CRC / bytes read) */
    uint32_t mod_rc;           /* +0x08: return value from luminol_main() */
    uint32_t load_addr;        /* +0x0C: loaded VA */
    uint32_t payload_size;     /* +0x10: loaded payload size */
    uint32_t drive;            /* +0x14: 0 = a:\ (Slot 1), 1 = b:\ (Slot 2), 0xFF = mem */
    uint32_t body_ver;         /* +0x18: *(uint16_t*)0x063B0000 */
    uint32_t boot_count;       /* +0x1C: mount hook invocations seen */
    uint32_t reserved[8];      /* +0x20..0x3F: scratch for modules (mod_diag[0..7]) */
    char     mod_name[32];     /* +0x40..0x5F: copied from hdr->name */
} luminol_diag_t;

/* Context struct passed to luminol_main(const luminol_ctx_t *ctx) */
typedef struct {
    uint32_t          api_ver;       /* LUMINOL_API_VER (1) */
    uint16_t          body_ver;      /* *(uint16_t*)0x063B0000 */
    uint16_t          drive;         /* 0 = a:\, 1 = b:\, 0xFF = memory test (luminol_run_mem) */
    volatile luminol_diag_t *diag;   /* 0x8F300000 */

    /* 4-core ARMv7 cache sync & safe hot-patch helpers */
    void (*cache_flush)(const void *addr, uint32_t len);
    void (*patch_u16)(uint32_t va, uint16_t val);
    void (*patch_u32)(uint32_t va, uint32_t val);
    void (*hook_thumb_ldr)(uint32_t va, uint32_t target_thumb_va);

    /* Official VFS file API (FAT32 + exFAT, a:\ and b:\) */
    s5_file_open_fn   file_open;     /* 0x0685C661 (disp: 2=OPEN_EXISTING(R), 1=CREATE_ALWAYS(W), 3=OPEN_ALWAYS; mode: 0=R, 1=W, 2=RW) */
    s5_file_close_fn  file_close;    /* 0x0685C813 */
    s5_file_read_fn   file_read;     /* 0x0685C821 */
    s5_file_write_fn  file_write;    /* 0x0685C851 */
    s5_file_seek_fn   file_seek;     /* 0x0685C881 */
    s5_file_size_fn   file_size;     /* 0x0685C905 */

    /* Useful verified firmware data tables */
    void             *sound_table;   /* 0x06E35100 (28 entries) */
    void             *key_table;     /* 0x06F10040 (129 entries) */
} luminol_ctx_t;

typedef int (*luminol_entry_fn)(const luminol_ctx_t *ctx);

#endif /* LUMINOL_API_H */
