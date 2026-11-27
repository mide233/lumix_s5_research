/* s5_upd_flash.c — Stage 2/3: Interlocked official s5_upd_main flasher payload.
 *
 * Linked at 0x86370000, triggered via focus-beep hook (0x8647994C) on shutter
 * half-press in Normal Mode.
 *
 * Multi-layer safety interlocks (MUST ALL PASS before s5_upd_main is invoked):
 *   1. Dedicated 64 KiB scratch stack at 0x8F200000 (restores caller SP on exit).
 *   2. One-shot arming guard @ 0x8F300080 == 0x5AFE2701 (cleared IMMEDIATELY).
 *   3. Host-supplied expected CRC32 @ 0x8F300084 (non-zero): pre-opens a:\MC801.upd
 *      (fallback b:\MC801.upd), parses 0x200-byte UPD header ONLY, and verifies:
 *        - magic == "UPD\0"
 *        - hdr[0x40] (CRC32) == expected_crc32
 *      If mismatch -> aborts with MK0=0xF1A5BAD1 and ZERO flash writes!
 *   4. Inside official s5_upd_main (0x8686749E), Panasonic's own s5_upd_verify_full
 *      re-computes CRC32 over the ENTIRE payload from SD card and checks hdr==hdr2
 *      before any NAND write can happen.
 *   5. Always restores *(u16*)0x8631801A = 0 before returning.
 *
 * Markers @ 0x8F300000..0x8F300028:
 *   MK0: 0xF1A50000 (started) -> 0xF1A5BEEF (ret==0 SUCCESS) / 0xF1A5BAD1 (CRC mismatch)
 *        / 0xF1A5DEAD (s5_upd_main error, code in MK2)
 *   MK1: step reached (1=precheck open, 2=precheck hdr, 3=crc ok, 4=calling s5_upd_main, 5=done)
 *   MK2: return code (0 = SUCCESS)
 *   MK3: slot used (1=a:\, 2=b:\)
 *   MK4: observed header CRC32
 *   MK5: expected header CRC32
 */
#include <stdint.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;

#define MARK_BASE          0x8F300000u
#define ARM_SLOT           0x8F300080u
#define EXPECT_CRC_SLOT    0x8F300084u
#define ARM_MAGIC_FLASH    0x5AFE2701u
#define ARM_DONE_MARKER    0xD04E0002u

#define S5_SKIP_SWITCH     0x0631801Au
#define S5_BODY_VER        0x063B0000u

/* Official Thumb entry points (bit31=0 native VA; 0 byte diffs vs installed build) */
#define FN_MAP_ADDR        0x066C1AE9u
#define FN_SRC_OPEN_FILE   0x0685C661u
#define FN_SRC_CLOSE       0x0685C813u
#define FN_CTX_RESET       0x068C697Du
#define FN_SET_CNT_WIN     0x068C69CFu
#define FN_SET_SRC_FILE    0x068C698Du
#define FN_CNT_OPEN        0x068C6A17u
#define FN_UPD_MAIN        0x0686749Fu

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
    u32 expect_crc = *(volatile u32 *)EXPECT_CRC_SLOT;

    if (*arm != ARM_MAGIC_FLASH || expect_crc == 0)
        return;
    *arm = ARM_DONE_MARKER;

    for (u32 i = 0; i < 16; i++)
        mk[i] = 0;

    mk[0] = 0xF1A50000u;
    mk[5] = expect_crc;

    typedef u32 (*fn_map_t)(u32, int);
    typedef u32 (*fn_open_t)(void *, const char *, int, int);
    typedef u32 (*fn_close_t)(void *);
    typedef u32 (*fn_ctx1_t)(void *);
    typedef u32 (*fn_win_t)(void *, u32, u32);
    typedef u32 (*fn_ctx2_t)(void *, void *);
    typedef int (*fn_upd_main_t)(u32 *, void *);

    char path_a[16];
    char path_b[16];
    static const char tmpl[] = "a:\\MC801.upd";
    for (u32 i = 0; i < sizeof(tmpl); i++) {
        path_a[i] = tmpl[i];
        path_b[i] = tmpl[i];
    }
    path_b[0] = 'b';

    u8 upd_ctx[0x168];
    u8 src_obj[0x24];
    zero_mem(upd_ctx, sizeof(upd_ctx));
    zero_mem(src_obj, sizeof(src_obj));

    /* Pre-check Step 1: Open file and inspect 0x200-byte header ONLY */
    mk[1] = 1;
    const char *chosen_path = path_a;
    u32 r = ((fn_open_t)FN_SRC_OPEN_FILE)(src_obj, path_a, 2, 0);
    if (r == 0) {
        mk[3] = 1;
    } else {
        zero_mem(src_obj, sizeof(src_obj));
        chosen_path = path_b;
        r = ((fn_open_t)FN_SRC_OPEN_FILE)(src_obj, path_b, 2, 0);
        if (r == 0) {
            mk[3] = 2;
        } else {
            mk[2] = r;
            mk[0] = 0xF1A5DEADu;
            return;
        }
    }

    mk[1] = 2;
    r = ((fn_ctx1_t)FN_CTX_RESET)(upd_ctx);
    if (r == 0) {
        u32 cnt_base = ((fn_map_t)FN_MAP_ADDR)(0x28000000u, 1);
        r = ((fn_win_t)FN_SET_CNT_WIN)(upd_ctx, cnt_base, 0x04000000u);
    }
    if (r == 0)
        r = ((fn_ctx2_t)FN_SET_SRC_FILE)(upd_ctx, src_obj);
    if (r == 0)
        r = ((fn_ctx1_t)FN_CNT_OPEN)(upd_ctx);

    u32 hdr_crc = 0;
    if (r == 0) {
        u32 hdr_ptr = *(u32 *)(upd_ctx + 0x58);
        hdr_crc = *(u32 *)(hdr_ptr + 0x40);
    }
    ((fn_close_t)FN_SRC_CLOSE)(src_obj);

    mk[4] = hdr_crc;
    if (r != 0) {
        mk[2] = r;
        mk[0] = 0xF1A5DEADu;
        return;
    }
    if (hdr_crc != expect_crc) {
        mk[2] = 0xBAD0C2C0u;
        mk[0] = 0xF1A5BAD1u; /* CRC mismatch -> ABORT with ZERO flash writes */
        return;
    }

    /* Pre-check passed! Invoke official s5_upd_main(caller, 0) */
    mk[1] = 4;
    u32 caller[9];
    zero_mem(caller, sizeof(caller));
    caller[0] = (u32)(uintptr_t)chosen_path; /* file path on SD */
    caller[1] = 0;                           /* invert_hdr = 0 */
    caller[2] = 2;                           /* mode = 2 */
    caller[3] = 0;                           /* special = 0 (skip wait tail) */
    caller[4] = (u32)(*(volatile u16 *)S5_BODY_VER);
    caller[7] = 0x28000000u;                 /* clean high-DDR window (PA 0xA8000000) */
    caller[8] = 0x04000000u;                 /* 64 MiB window */

    u16 old_sw = *(volatile u16 *)S5_SKIP_SWITCH;
    *(volatile u16 *)S5_SKIP_SWITCH = 1;
    int ur = ((fn_upd_main_t)FN_UPD_MAIN)(caller, 0);
    *(volatile u16 *)S5_SKIP_SWITCH = old_sw;

    mk[1] = 5;
    mk[2] = (u32)ur;
    mk[0] = (ur == 0) ? 0xF1A5BEEFu : 0xF1A5DEADu;
}
