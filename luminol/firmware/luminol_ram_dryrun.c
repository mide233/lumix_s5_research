/* luminol_ram_dryrun.c — Phase 3 ZERO-FLASH real-hardware dry-run trigger.
 *
 * Linked at 0x06370800 (below the 0x06371000 LUMINOL.BIN load window).
 * Installed via Service Mode USB into volatile RAM together with
 * luminol_stub.bin @ 0x86351000 and focus hook @ 0x8647994C.
 *
 * On shutter half-press in Normal Mode:
 *   1. Checks one-shot arm magic *(u32*)0x8F300080 == 0x4C554D31 ("LUM1").
 *   2. Clears arm magic immediately so repeat half-presses are no-ops.
 *   3. Switches to dedicated 64 KiB safe stack @ 0x0F200000.
 *   4. Calls luminol_try_drive(0) @ 0x06351009 (a:\LUMINOL.BIN) — if LNOF,
 *      automatically retries luminol_try_drive(1) (b:\LUMINOL.BIN).
 *   5. Restores SP and returns cleanly to stock firmware.
 *
 * ZERO NAND writes — battery pull reverts 100% of RAM changes.
 */
#include "luminol_api.h"

#define ARM_SLOT            0x8F300080u
#define ARM_MAGIC_LUMINOL   0x4C554D31u /* "LUM1" */
#define ARM_DONE_LUMINOL    0x4C554D00u
#define FN_TRY_DRIVE        0x06351009u /* luminol_stub.bin +0x08 (Thumb) */

typedef uint32_t (*try_drive_fn)(uint32_t drive);

__attribute__((used, noinline))
static void dryrun_body(void)
{
    volatile uint32_t *arm = (volatile uint32_t *)ARM_SLOT;
    if (*arm != ARM_MAGIC_LUMINOL)
        return;
    *arm = ARM_DONE_LUMINOL;

    /* Reset once_flag in case of repeat RAM dry-run without battery pull */
    *(volatile uint32_t *)LUMINOL_STATE_BASE = 0u;

    try_drive_fn fn = (try_drive_fn)FN_TRY_DRIVE;
    uint32_t rc = fn(0u);
    if (rc == LUMINOL_ST_NO_FILE)
        fn(1u);
}

__attribute__((naked, section(".text.entry")))
void _start(void)
{
    __asm volatile(
        ".thumb\n"
        "push {r0, r1, r2, r3, r4, r5, ip, lr}\n"
        "mov  r4, sp\n"
        "ldr  sp, =0x0F200000\n"
        "bl   dryrun_body\n"
        "mov  sp, r4\n"
        "pop  {r0, r1, r2, r3, r4, r5, ip, pc}\n"
    );
}
