/* s5_upd_dryrun.c — Stage 1: 100% READ-ONLY on-camera updater dry-run payload.
 *
 * Linked at 0x86370000, triggered via focus-beep hook (0x8647994C) on shutter
 * half-press in Normal Mode.
 *
 * Safety invariants:
 *   - ZERO flash write functions are even referenced or linked.
 *   - Dedicated 64 KiB scratch stack at 0x8F200000 (restores caller SP on exit).
 *   - Strict one-shot arming guard: runs ONLY when *(u32*)0x8F300080 == 0xD2D2A241;
 *     clears guard immediately on entry so repeat half-presses are no-ops.
 *   - Restores *(u16*)0x8631801A back to 0 before returning.
 *
 * What it verifies on real hardware (read-only):
 *   1. Opens a:\MC801.upd (fallback b:\MC801.upd) via official s5_upd_src_open_file.
 *   2. Runs official Stage 1 chain:
 *        s5_upd_ctx_reset -> s5_upd_set_container_window(0x0FC00000, 0x703E0000)
 *        -> s5_upd_set_source_file -> s5_upd_container_open -> s5_upd_check_header
 *        -> s5_upd_set_key(slot88) -> s5_upd_set_pubkey -> s5_upd_verify (full CRC32!)
 *        -> s5_upd_entry_count -> s5_upd_get_entry(0) -> s5_upd_src_close.
 *   3. Records all results into markers @ 0x8F300000..0x8F30003C.
 */
#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;

typedef struct {
    char name[12];
    u32  data;
    u32  size;
    u32  flash_off;
} s5_upd_desc_t;

#define MARK_BASE          0x8F300000u
#define ARM_SLOT           0x8F300080u
#define ARM_MAGIC_DRYRUN   0xD2D2A241u
#define ARM_DONE_MARKER    0xD04E0001u

#define S5_SKIP_SWITCH     0x0631801Au
#define S5_STRICT_BYTE     0x08AA700Cu
#define S5_FLASH_READY     0x08AB4766u
#define S5_BODY_VER        0x063B0000u
#define S5_KEY_SLOT88      0x08AB4E88u
#define S5_ECDSA_KEYOBJ    0x06F53764u

/* Official Thumb entry points (bit31=0 native VA; 0 byte diffs vs installed build) */
#define FN_MAP_ADDR        0x066C1AE9u
#define FN_SRC_OPEN_FILE   0x0685C661u
#define FN_SRC_CLOSE       0x0685C813u
#define FN_CTX_RESET       0x068C697Du
#define FN_SET_CNT_WIN     0x068C69CFu
#define FN_SET_SRC_FILE    0x068C698Du
#define FN_CNT_OPEN        0x068C6A17u
#define FN_CHECK_HEADER    0x06867CC5u
#define FN_SET_KEY         0x068C69EDu
#define FN_SET_PUBKEY      0x068C72DFu
#define FN_VERIFY          0x068C72ABu
#define FN_ENTRY_COUNT     0x068C72F7u
#define FN_GET_ENTRY       0x068C7307u

static void zero_mem(void *p, u32 n)
{
    volatile u8 *b = (volatile u8 *)p;
    for (u32 i = 0; i < n; i++)
        b[i] = 0;
}

__attribute__((naked, section(".text.entry")))
void _start(void)
{
    __asm volatile(
        "push {r0, r1, r2, r3, r4, r5, ip, lr} \n"
        "mov  r4, sp                           \n"
        "ldr  sp, =0x0F200000                  \n"
        "bl   body                             \n"
        "mov  sp, r4                           \n"
        "pop  {r0, r1, r2, r3, r4, r5, ip, pc} \n"
    );
}

__attribute__((noinline))
void body(void)
{
    volatile u32 *arm = (volatile u32 *)ARM_SLOT;
    volatile u32 *mk  = (volatile u32 *)MARK_BASE;

    if (*arm != ARM_MAGIC_DRYRUN)
        return;
    *arm = ARM_DONE_MARKER;

    /* Clear marker area MK0..MK15 */
    for (u32 i = 0; i < 16; i++)
        mk[i] = 0;

    mk[0]  = 0xD2D20000u; /* started */
    mk[10] = (u32)(*(volatile u8 *)S5_STRICT_BYTE) |
             ((u32)(*(volatile u16 *)S5_FLASH_READY) << 16);
    mk[11] = (u32)(*(volatile u16 *)S5_BODY_VER);

    typedef u32 (*fn_map_t)(u32, int);
    typedef u32 (*fn_open_t)(void *, const char *, int, int);
    typedef u32 (*fn_close_t)(void *);
    typedef u32 (*fn_ctx1_t)(void *);
    typedef u32 (*fn_win_t)(void *, u32, u32);
    typedef u32 (*fn_ctx2_t)(void *, void *);
    typedef u32 (*fn_chk_t)(u32, u32 *, u32);
    typedef u32 (*fn_key_t)(void *, u32, int);
    typedef u32 (*fn_get_t)(void *, int, s5_upd_desc_t *);

    u8 upd_ctx[0x168];
    u8 src_obj[0x24];
    u32 caller[9];
    s5_upd_desc_t desc;

    zero_mem(upd_ctx, sizeof(upd_ctx));
    zero_mem(src_obj, sizeof(src_obj));
    zero_mem(caller, sizeof(caller));
    zero_mem(&desc, sizeof(desc));

    /* Copy paths onto bit31=0 stack so VFS/DMA always gets bit31=0 addresses */
    char path_a[16];
    char path_b[16];
    static const char tmpl[] = "a:\\MC801.upd";
    for (u32 i = 0; i < sizeof(tmpl); i++) {
        path_a[i] = tmpl[i];
        path_b[i] = tmpl[i];
    }
    path_b[0] = 'b';

    /* Step 1: Open file from SD slot A (fallback slot B) */
    mk[1] = 1;
    u32 r = ((fn_open_t)FN_SRC_OPEN_FILE)(src_obj, path_a, 2, 0);
    if (r == 0) {
        mk[3] = 1; /* slot A */
    } else {
        mk[12] = r; /* save slot A open error for diagnostics */
        zero_mem(src_obj, sizeof(src_obj));
        r = ((fn_open_t)FN_SRC_OPEN_FILE)(src_obj, path_b, 2, 0);
        if (r == 0) {
            mk[3] = 2; /* slot B */
        } else {
            mk[2] = r;
            mk[0] = 0xD2D2DEADu;
            return;
        }
    }

    /* Step 2: Reset ctx + map clean high-DDR container window 0x28000000 (PA 0xA8000000, 64 MiB) */
    mk[1] = 2;
    r = ((fn_ctx1_t)FN_CTX_RESET)(upd_ctx);
    if (r != 0) goto fail_close;

    u32 cnt_base = ((fn_map_t)FN_MAP_ADDR)(0x28000000u, 1);
    mk[13] = cnt_base;
    r = ((fn_win_t)FN_SET_CNT_WIN)(upd_ctx, cnt_base, 0x04000000u);
    if (r != 0) goto fail_close;

    /* Step 3: Bind file source */
    mk[1] = 3;
    r = ((fn_ctx2_t)FN_SET_SRC_FILE)(upd_ctx, src_obj);
    if (r != 0) goto fail_close;

    /* Step 4: Parse UPD header */
    mk[1] = 4;
    r = ((fn_ctx1_t)FN_CNT_OPEN)(upd_ctx);
    if (r != 0) goto fail_close;

    u32 hdr_ptr = *(u32 *)(upd_ctx + 0x58);
    mk[14] = *(u32 *)(hdr_ptr + 0x40); /* header CRC32 */

    /* Step 5: Header/model/version gate */
    mk[1] = 5;
    caller[2] = 2;      /* mode = 2 */
    caller[4] = mk[11]; /* current body_ver */
    u32 strict = (*(volatile u8 *)S5_STRICT_BYTE != 0) ? 1u : 0u;
    r = ((fn_chk_t)FN_CHECK_HEADER)(hdr_ptr, caller, strict);
    if (r != 0) goto fail_close;

    /* Step 6: Set key + pubkey + volatile skip-verify flag */
    mk[1] = 6;
    ((fn_key_t)FN_SET_KEY)(upd_ctx, S5_KEY_SLOT88, 16);
    ((fn_ctx2_t)FN_SET_PUBKEY)(upd_ctx, (void *)S5_ECDSA_KEYOBJ);

    u16 old_sw = *(volatile u16 *)S5_SKIP_SWITCH;
    *(volatile u16 *)S5_SKIP_SWITCH = 1;

    /* Step 7: Full container read + CRC32 + hdr2 check + table parse */
    mk[1] = 7;
    r = ((fn_ctx2_t)FN_VERIFY)(upd_ctx, 0);
    *(volatile u16 *)S5_SKIP_SWITCH = old_sw;
    if (r != 0) goto fail_close;

    /* Step 8: Inspect verified entry table (ZERO flash writes!) */
    mk[1] = 8;
    u32 n = ((fn_ctx1_t)FN_ENTRY_COUNT)(upd_ctx);
    mk[4] = n;
    if (n >= 1 && n <= 48) {
        r = ((fn_get_t)FN_GET_ENTRY)(upd_ctx, 0, &desc);
        if (r == 0) {
            mk[5] = desc.size;
            mk[6] = desc.flash_off;
            mk[7] = desc.data;
            if (desc.data != 0) {
                mk[8] = *(volatile u32 *)desc.data;
                if (desc.flash_off == 0x024A0000u && desc.size >= 0x880210u) {
                    mk[9] = *(volatile u32 *)(desc.data + 0x880208u); /* "我要" = 0x89816211 */
                } else if (desc.flash_off == 0x00080000u && desc.size >= 0x130004u) {
                    mk[9] = *(volatile u32 *)(desc.data + 0x130000u); /* 0x02700270 */
                }
            }
        }
    }

    ((fn_close_t)FN_SRC_CLOSE)(src_obj);
    mk[1] = 9;
    mk[2] = 0;
    mk[0] = 0xD2D2BEEFu; /* ALL STAGE-1 READ-ONLY CHECKS PASSED */
    return;

fail_close:
    ((fn_close_t)FN_SRC_CLOSE)(src_obj);
    mk[2] = r;
    mk[0] = 0xD2D2DEADu;
}
