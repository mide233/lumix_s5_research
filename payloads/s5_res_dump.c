/* s5_res_dump.c — resource-partition dump payload (read-only)
 *
 * Runs from the focus-sound hook (same chain as flash_dump.c).  The host
 * sets a parameter block at 0x8F300100, then half-presses the shutter.
 *
 * Parameters (all u32, little endian @ 0x8F300100):
 *   [0] magic  = 0x50445535 ("PDU5")
 *   [1] mode   = 0: contiguous pages   (start=page, count=pages)
 *                1: feed-page scan    (start=first block, count=blocks,
 *                                      step 2, page = block*64 + 256)
 *                2: resilient feed scan (same addressing as mode 1, but
 *                                      records one u32 per block and keeps
 *                                      going after a read error)
 *                3: list dump: [2]=list of start pages, [3]=entries,
 *                                     128 pages (2 blocks) per entry to [4]
 *   [2] start
 *   [3] count
 *   [4] buffer (bit31-clear DMA form; CPU mirror = +0x80000000)
 *   [5] mode 2 scratch page (bit31-clear)
 *   [6] mode 2 result array (bit31-clear, 4 bytes per block)
 *   [7] scan step in blocks (mode 1/2; 0 or absent = 2)
 *
 * Mode 2 result values: 0..0xFEFF = feed logical index L
 *                       0xFFFF     = page read OK but no ddff marker
 *                       0xFFFFFFFE = page read failed (skipped)
 *
 * Markers @ 0x8F3000D0:
 *   [0] 0xCAFED00D alive
 *   [1] return code (0 = success)
 *   [2] first u32 of the buffer (CPU mirror)
 *   [3] count echoed
 *
 * The primitive is the validated read-only NAND reader:
 *   int ll(u32 start_page, u32 page_count, u32 buffer);  0x86407618|1
 * Page i data lands at buffer + i*2112 (2048 data + first 64 OOB bytes).
 */
typedef unsigned int u32;

static inline void cache_inval(const void *p)
{
    __asm volatile("mcr p15, 0, %0, c7, c6, 1" :: "r"((u32)p) : "memory");
    __asm volatile("dsb\n\tisb" ::: "memory");
}

static inline void dma_wait(void)
{
    for (volatile u32 i = 0; i < 100000u; i++)
        ;
}

#define PARAM_ADDR 0x8F300100u
#define MARK_ADDR  0x8F3000D0u
#define LL_READ    0x86407619u

__attribute__((naked, section(".text.entry")))
void _start(void)
{
    __asm volatile(
        "push {r0, r1, r2, r3, ip, lr} \n"
        "bl  body                     \n"
        "pop  {r0, r1, r2, r3, ip, pc} \n"
    );
}

__attribute__((noinline))
void body(void)
{
    volatile u32 *p = (volatile u32 *)PARAM_ADDR;
    volatile u32 *m = (volatile u32 *)MARK_ADDR;
    typedef int (*ll_fn)(u32, u32, u32);
    ll_fn ll = (ll_fn)LL_READ;
    u32 magic = p[0], mode = p[1], start = p[2], count = p[3], buf = p[4];
    u32 ret = 0xFFFFFFFFu;

    if (magic == 0x50445535u) {
        if (mode == 0) {
            ret = (u32)ll(start, count, buf);
        } else if (mode == 1) {
            u32 i, step = p[7];

            if (!step)
                step = 2;
            ret = 0;
            for (i = 0; i < count; i++) {
                u32 page = (start + step * i) * 64u + 256u;
                int r = ll(page, 1u, buf + i * 2112u);

                if (r) {
                    ret = (u32)r;
                    break;
                }
            }
        } else if (mode == 2) {
            u32 scratch = p[5], outbuf = p[6];
            volatile unsigned char *sp =
                (volatile unsigned char *)((scratch & 0x7FFFFFFFu) | 0x80000000u);
            volatile u32 *out =
                (volatile u32 *)((outbuf & 0x7FFFFFFFu) | 0x80000000u);
            u32 i, step = p[7];

            if (!step)
                step = 2;
            ret = 0;
            for (i = 0; i < count; i++) {
                u32 page = (start + step * i) * 64u + 256u;
                int r = ll(page, 1u, scratch);
                u32 v;

                if (r) {
                    v = 0xFFFFFFFEu;
                } else {
                    dma_wait();
                    cache_inval((const void *)(sp + 512));
                    if (sp[512] == 0xDDu && sp[513] == 0xFFu)
                        v = ((u32)sp[514] << 8) | (u32)sp[515];
                    else
                        v = 0xFFFFu;
                }
                out[i] = v;
            }
        } else if (mode == 3) {
            volatile u32 *list =
                (volatile u32 *)((p[2] & 0x7FFFFFFFu) | 0x80000000u);
            u32 i;

            ret = 0;
            for (i = 0; i < count; i++) {
                u32 page = list[i];
                int r = ll(page, 128u, buf + i * (128u * 2112u));

                if (r) {
                    ret = (u32)r;
                    break;
                }
            }
        }
    }

    m[0] = 0xCAFED00Du;
    m[1] = ret;
    m[2] = *(volatile u32 *)((buf & 0x7FFFFFFFu) | 0x80000000u);
    m[3] = count;
}
