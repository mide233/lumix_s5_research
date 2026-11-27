/* luminol_stub.c — Resident Green-Zone SD Modloader Stub for LUMIX DC-S5.
 *
 * Linked at 0x06351000 (verified 56 KiB zero-ref 0xFF ROM cave, prog==ram).
 * Strictly read-only code/rodata (ZERO .data/.bss inside ROM); mutable runtime
 * state lives in boot-zeroed RAM at LUMINOL_STATE_BASE (0x06370000).
 *
 * Entry vector at 0x06351000 (each slot is a 4-byte Thumb-2 B.W):
 *   +0x00 (0x06351000): luminol_mount_hook(out, drive, opt2, opt3)
 *                       Replaces BL 0x065d3fba at 0x0646F8DC & 0x0646FE98.
 *   +0x04 (0x06351004): luminol_run_mem(buf, len, drive)
 *                       Validates & executes an in-memory LMNL image (for QEMU
 *                       instruction-level testing & RAM harnesses).
 *   +0x08 (0x06351008): luminol_try_drive(drive)
 *                       Runs the full SD open/load/verify/exec flow on drive
 *                       0 (a:\) or 1 (b:\) directly (for Phase 3 RAM dry-run).
 */
#include "luminol_api.h"

/* Verified official firmware addresses (prog == ram 100% byte-identical) */
#define FN_VFS_MOUNT      0x065D3FBBu
#define FN_FILE_OPEN      0x0685C661u
#define FN_FILE_CLOSE     0x0685C813u
#define FN_FILE_READ      0x0685C821u
#define FN_FILE_WRITE     0x0685C851u
#define FN_FILE_SEEK      0x0685C881u
#define FN_FILE_SIZE      0x0685C905u

#define ADDR_BODY_VER     0x063B0000u /* u16 */
#define ADDR_SVC_MODE     0x062B5C26u /* u16: 2 = Service Mode USB */
#define ADDR_LENS_REC     0x08AA96F4u /* u8:  1 = Lens Emergency Recovery */
#define ADDR_GPIO_QMENU   0x7F08106Cu /* bit 4 active-low: Q.MENU safe-skip */
#define ADDR_SOUND_TABLE  0x06E35100u
#define ADDR_KEY_TABLE    0x06F10040u

#define ONCE_MAGIC        0x4C4D4E4Cu /* "LMNL" */
#define READ_CHUNK_SIZE   8192u

typedef uint32_t (*vfs_mount_fn)(void *out, uint32_t drive, uint32_t a2, uint32_t a3);

typedef struct {
    uint32_t once_flag;
    uint32_t mount_calls;
} luminol_boot_latch_t;

typedef struct {
    uint32_t      once_flag_mirror; /* Mirror for legacy diagnostic readers */
    uint32_t      mount_calls_mirror;
    luminol_ctx_t ctx;
} luminol_state_t;

static volatile luminol_boot_latch_t *const LATCH =
    (volatile luminol_boot_latch_t *)LUMINOL_BOOT_LATCH_BASE;
static volatile luminol_state_t *const STATE =
    (volatile luminol_state_t *)LUMINOL_STATE_BASE;
static volatile luminol_diag_t *const DIAG =
    (volatile luminol_diag_t *)LUMINOL_DIAG_BASE;

/* Forward declarations */
uint32_t luminol_mount_hook_impl(void *out, uint32_t drive, uint32_t a2, uint32_t a3);
uint32_t luminol_run_mem_impl(const uint8_t *img, uint32_t total_len, uint32_t drive);
uint32_t luminol_try_drive_impl(uint32_t drive);

/* Fixed 3-slot entry table at 0x06351000 (+0x00, +0x04, +0x08) */
__attribute__((naked, section(".text.entry")))
void luminol_mount_hook(void)
{
    __asm volatile(
        ".thumb\n"
        "b.w luminol_mount_hook_impl\n"
        "b.w luminol_run_mem_impl\n"
        "b.w luminol_try_drive_impl\n"
    );
}

/* ---- 4-core ARMv7 cache sync & safe patching helpers -------------------- */
static void luminol_cache_flush(const void *addr, uint32_t len)
{
    uint32_t start = ((uint32_t)addr) & ~31u;
    uint32_t end   = ((uint32_t)addr + len + 31u) & ~31u;
    uint32_t p, zero = 0;

    if (len == 0)
        return;

    /* Clean D-cache to PoC across range (32 B step covers both 32/64 B lines) */
    for (p = start; p < end; p += 32u) {
        __asm volatile("mcr p15, 0, %0, c7, c10, 1" :: "r"(p) : "memory");
    }
    __asm volatile(
        "dsb ish\n"
        "mcr p15, 0, %0, c7, c1, 0\n"  /* ICIALLUIS: invalidate all I-cache on all 4 cores */
        "mcr p15, 0, %0, c7, c1, 6\n"  /* BPIALLIS: invalidate branch predictors on all 4 cores */
        "dsb ish\n"
        "isb\n"
        :: "r"(zero) : "memory"
    );
}

static void luminol_patch_u16(uint32_t va, uint16_t val)
{
    *(volatile uint16_t *)va = val;
    luminol_cache_flush((const void *)va, 2u);
}

static void luminol_patch_u32(uint32_t va, uint32_t val)
{
    *(volatile uint32_t *)va = val;
    luminol_cache_flush((const void *)va, 4u);
}

static void luminol_hook_thumb_ldr(uint32_t va, uint32_t target_thumb_va)
{
    uint32_t dst = target_thumb_va | 1u;
    if ((va & 3u) == 0u) {
        /* 8 bytes: ldr.w pc, [pc, #0]; .word dst */
        *(volatile uint16_t *)(va + 0u) = 0xF8DFu;
        *(volatile uint16_t *)(va + 2u) = 0xF000u;
        *(volatile uint32_t *)(va + 4u) = dst;
        luminol_cache_flush((const void *)va, 8u);
    } else {
        /* 10 bytes at 4n+2: ldr.w pc, [pc, #4]; nop; .word dst */
        *(volatile uint16_t *)(va + 0u) = 0xF8DFu;
        *(volatile uint16_t *)(va + 2u) = 0xF004u;
        *(volatile uint16_t *)(va + 4u) = 0xBF00u;
        *(volatile uint16_t *)(va + 6u) = (uint16_t)(dst & 0xFFFFu);
        *(volatile uint16_t *)(va + 8u) = (uint16_t)(dst >> 16);
        luminol_cache_flush((const void *)va, 10u);
    }
}

/* ---- Standard IEEE 802.3 CRC32 (bitwise, tiny ROM footprint) ------------ */
static uint32_t luminol_crc32(const uint8_t *data, uint32_t len)
{
    uint32_t crc = 0xFFFFFFFFu;
    for (uint32_t i = 0; i < len; i++) {
        crc ^= data[i];
        for (uint32_t b = 0; b < 8u; b++) {
            uint32_t mask = -(crc & 1u);
            crc = (crc >> 1) ^ (0xEDB88320u & mask);
        }
    }
    return ~crc;
}

static void luminol_zero(void *dst, uint32_t len)
{
    volatile uint8_t *p = (volatile uint8_t *)dst;
    for (uint32_t i = 0; i < len; i++)
        p[i] = 0;
}

static void luminol_copy(void *dst, const void *src, uint32_t len)
{
    uint8_t *d = (uint8_t *)dst;
    const uint8_t *s = (const uint8_t *)src;
    for (uint32_t i = 0; i < len; i++)
        d[i] = s[i];
}

static int luminol_addr_allowed(uint32_t addr, uint32_t total_size)
{
    uint32_t end;
    if ((addr & 3u) != 0u || total_size == 0u)
        return 0;
    if (addr > 0xFFFFFFFFu - total_size)
        return 0;
    end = addr + total_size;
    if (addr >= LUMINOL_WIN0_BASE && end <= LUMINOL_WIN0_END)
        return 1;
    if (addr >= LUMINOL_WIN1_BASE && end <= LUMINOL_WIN1_END)
        return 1;
    return 0;
}

static int luminol_skip_key_held(void)
{
    /* Q.MENU (0x7F08106C bit 4 active-low): 3-sample majority filter */
    uint32_t pressed = 0;
    for (int i = 0; i < 3; i++) {
        if ((*(volatile uint32_t *)ADDR_GPIO_QMENU & 0x10u) == 0u)
            pressed++;
    }
    return pressed >= 2u;
}

static void luminol_init_diag(uint32_t drive, uint16_t body_ver)
{
    DIAG->status       = LUMINOL_ST_START;
    DIAG->detail       = 0;
    DIAG->mod_rc       = 0;
    DIAG->load_addr    = 0;
    DIAG->payload_size = 0;
    DIAG->drive        = drive;
    DIAG->body_ver     = body_ver;
    DIAG->boot_count   = (LATCH->once_flag == 0xFFFFFFFFu) ? 0u : LATCH->mount_calls;
    for (int i = 0; i < 8; i++)
        DIAG->reserved[i] = 0;
    for (int i = 0; i < 32; i++)
        DIAG->mod_name[i] = 0;
}

static uint32_t luminol_validate_header(const luminol_hdr_t *hdr, uint16_t body_ver)
{
    if (hdr->magic != LUMINOL_MAGIC || hdr->hdr_ver != LUMINOL_HDR_VER) {
        DIAG->status = LUMINOL_ST_ERR_HDR;
        DIAG->detail = hdr->magic;
        return LUMINOL_ST_ERR_HDR;
    }
    if ((hdr->min_body_ver != 0u && body_ver < hdr->min_body_ver) ||
        (hdr->max_body_ver != 0u && body_ver > hdr->max_body_ver)) {
        DIAG->status = LUMINOL_ST_ERR_VER;
        DIAG->detail = ((uint32_t)hdr->min_body_ver << 16) | hdr->max_body_ver;
        return LUMINOL_ST_ERR_VER;
    }
    if (hdr->payload_size == 0u ||
        hdr->payload_size > 0xFFFFFFFFu - hdr->bss_size ||
        !luminol_addr_allowed(hdr->load_addr, hdr->payload_size + hdr->bss_size) ||
        (hdr->entry_offset & ~1u) >= hdr->payload_size) {
        DIAG->status = LUMINOL_ST_ERR_ADDR;
        DIAG->detail = hdr->load_addr;
        return LUMINOL_ST_ERR_ADDR;
    }
    for (int i = 0; i < 31; i++)
        DIAG->mod_name[i] = hdr->name[i];
    DIAG->mod_name[31] = '\0';
    DIAG->load_addr    = hdr->load_addr;
    DIAG->payload_size = hdr->payload_size;
    return 0;
}

static uint32_t luminol_verify_and_exec(const luminol_hdr_t *hdr,
                                        uint16_t body_ver,
                                        uint32_t drive)
{
    uint8_t *dst = (uint8_t *)hdr->load_addr;
    uint32_t calc = luminol_crc32(dst, hdr->payload_size);
    if (calc != hdr->crc32) {
        luminol_zero(dst, hdr->payload_size);
        DIAG->status = LUMINOL_ST_ERR_CRC;
        DIAG->detail = calc;
        return LUMINOL_ST_ERR_CRC;
    }

    if (hdr->bss_size)
        luminol_zero(dst + hdr->payload_size, hdr->bss_size);

    luminol_cache_flush(dst, hdr->payload_size + hdr->bss_size);

    /* Populate stable context struct in boot-zeroed state page */
    luminol_ctx_t *ctx = (luminol_ctx_t *)&STATE->ctx;
    ctx->api_ver        = LUMINOL_API_VER;
    ctx->body_ver       = body_ver;
    ctx->drive          = (uint16_t)drive;
    ctx->diag           = DIAG;
    ctx->cache_flush    = luminol_cache_flush;
    ctx->patch_u16      = luminol_patch_u16;
    ctx->patch_u32      = luminol_patch_u32;
    ctx->hook_thumb_ldr = luminol_hook_thumb_ldr;
    ctx->file_open      = (s5_file_open_fn)FN_FILE_OPEN;
    ctx->file_close     = (s5_file_close_fn)FN_FILE_CLOSE;
    ctx->file_read      = (s5_file_read_fn)FN_FILE_READ;
    ctx->file_write     = (s5_file_write_fn)FN_FILE_WRITE;
    ctx->file_seek      = (s5_file_seek_fn)FN_FILE_SEEK;
    ctx->file_size      = (s5_file_size_fn)FN_FILE_SIZE;
    ctx->sound_table    = (void *)ADDR_SOUND_TABLE;
    ctx->key_table      = (void *)ADDR_KEY_TABLE;

    luminol_entry_fn entry = (luminol_entry_fn)((hdr->load_addr + hdr->entry_offset) | 1u);
    int rc = entry(ctx);

    DIAG->mod_rc = (uint32_t)rc;
    DIAG->status = LUMINOL_ST_OK;
    return LUMINOL_ST_OK;
}

/* Core runner for an in-memory LMNL image (also callable from QEMU / RAM tests) */
__attribute__((noinline))
uint32_t luminol_run_mem_impl(const uint8_t *img, uint32_t total_len, uint32_t drive)
{
    uint16_t body_ver = *(volatile uint16_t *)ADDR_BODY_VER;
    luminol_init_diag(drive, body_ver);

    if (luminol_skip_key_held()) {
        DIAG->status = LUMINOL_ST_SKIP_KEY;
        return LUMINOL_ST_SKIP_KEY;
    }
    if (!img || total_len < sizeof(luminol_hdr_t)) {
        DIAG->status = LUMINOL_ST_ERR_HDR;
        DIAG->detail = total_len;
        return LUMINOL_ST_ERR_HDR;
    }

    luminol_hdr_t hdr;
    luminol_copy(&hdr, img, sizeof(hdr));
    uint32_t err = luminol_validate_header(&hdr, body_ver);
    if (err)
        return err;

    if (total_len - sizeof(luminol_hdr_t) < hdr.payload_size) {
        DIAG->status = LUMINOL_ST_ERR_READ;
        DIAG->detail = total_len - sizeof(luminol_hdr_t);
        return LUMINOL_ST_ERR_READ;
    }

    luminol_copy((void *)hdr.load_addr, img + sizeof(luminol_hdr_t), hdr.payload_size);
    return luminol_verify_and_exec(&hdr, body_ver, drive);
}

/* Core runner for SD card drive 0 (a:\LUMINOL.BIN) or 1 (b:\LUMINOL.BIN) */
__attribute__((noinline))
uint32_t luminol_try_drive_impl(uint32_t drive)
{
    if (drive > 1u)
        return 0;

    /* Mode guards: never run in Service Mode USB or Lens Emergency Recovery */
    if (*(volatile uint16_t *)ADDR_SVC_MODE == 2u ||
        *(volatile uint8_t *)ADDR_LENS_REC != 0u) {
        return 0;
    }

    /* One-shot guard per program.bin load (lives in NAND-reloaded 0x06351FF0
     * so dram_sleep BSS preservation at 0x06370000 never suppresses reload!) */
    if (LATCH->once_flag == ONCE_MAGIC)
        return 0;

    uint16_t body_ver = *(volatile uint16_t *)ADDR_BODY_VER;
    luminol_init_diag(drive, body_ver);

    if (luminol_skip_key_held()) {
        LATCH->once_flag = ONCE_MAGIC;
        STATE->once_flag_mirror = ONCE_MAGIC;
        DIAG->status = LUMINOL_ST_SKIP_KEY;
        return LUMINOL_ST_SKIP_KEY;
    }

    const char *path = (drive == 0u) ? "a:\\LUMINOL.BIN" : "b:\\LUMINOL.BIN";
    s5_file_open_fn  f_open  = (s5_file_open_fn)FN_FILE_OPEN;
    s5_file_read_fn  f_read  = (s5_file_read_fn)FN_FILE_READ;
    s5_file_close_fn f_close = (s5_file_close_fn)FN_FILE_CLOSE;

    s5_file_t fp;
    luminol_zero(&fp, sizeof(fp));
    if (f_open(&fp, path, 2, 0) != 0u) {
        /* Leave once_flag clear so Slot 2 can still load if Slot 1 has no file */
        DIAG->status = LUMINOL_ST_NO_FILE;
        return LUMINOL_ST_NO_FILE;
    }

    /* File exists: latch once_flag so errors or re-mounts never loop */
    LATCH->once_flag = ONCE_MAGIC;
    STATE->once_flag_mirror = ONCE_MAGIC;

    luminol_hdr_t hdr;
    uint32_t got = f_read(&fp, &hdr, sizeof(hdr));
    if (got != sizeof(hdr)) {
        f_close(&fp);
        DIAG->status = LUMINOL_ST_ERR_HDR;
        DIAG->detail = got;
        return LUMINOL_ST_ERR_HDR;
    }

    uint32_t err = luminol_validate_header(&hdr, body_ver);
    if (err) {
        f_close(&fp);
        return err;
    }

    uint8_t *dst = (uint8_t *)hdr.load_addr;
    uint32_t rem = hdr.payload_size;
    uint32_t off = 0;
    while (rem > 0u) {
        uint32_t chunk = (rem > READ_CHUNK_SIZE) ? READ_CHUNK_SIZE : rem;
        uint32_t n = f_read(&fp, dst + off, chunk);
        if (n == 0u || n >= 0x80000000u || n > chunk) {
            f_close(&fp);
            luminol_zero(dst, hdr.payload_size);
            DIAG->status = LUMINOL_ST_ERR_READ;
            DIAG->detail = off;
            return LUMINOL_ST_ERR_READ;
        }
        off += n;
        rem -= n;
    }
    f_close(&fp);

    return luminol_verify_and_exec(&hdr, body_ver, drive);
}

/* Switch to dedicated 64 KiB safe stack at 0x0F200000 while running loader */
__attribute__((naked, noinline))
static void luminol_call_on_safe_stack(uint32_t drive __attribute__((unused)))
{
    __asm volatile(
        ".thumb\n"
        "push {r4, lr}\n"
        "mov  r4, sp\n"
        "ldr  sp, =0x0F200000\n"
        "bl   luminol_try_drive_impl\n"
        "mov  sp, r4\n"
        "pop  {r4, pc}\n"
    );
}

/* Green-zone hook replacing BL vfs_mount at 0x0646F8DC and 0x0646FE98 */
uint32_t luminol_mount_hook_impl(void *out, uint32_t drive, uint32_t a2, uint32_t a3)
{
    vfs_mount_fn orig_mount = (vfs_mount_fn)FN_VFS_MOUNT;
    uint32_t rc = orig_mount(out, drive, a2, a3);

    if (LATCH->once_flag == 0xFFFFFFFFu) {
        LATCH->once_flag   = 0u;
        LATCH->mount_calls = 0u;
    }
    LATCH->mount_calls++;
    STATE->mount_calls_mirror = LATCH->mount_calls;
    if (rc == 0u && drive <= 1u && LATCH->once_flag != ONCE_MAGIC) {
        luminol_call_on_safe_stack(drive);
    }
    return rc;
}
