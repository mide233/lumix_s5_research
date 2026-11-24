/**
 * koutei_parser.c —— Panasonic LUMIX DC-S5 (program.bin V29) koutei 校正图
 * 解析/入库链重建
 *
 * 来源：output/decompiled/program/ 06771864 / 06771bf4 / 06772dde /
 *       067c075a / 067c06ae / 067c08a0 / 067c0d7a / 067c0e24 / 067c0f7a /
 *       067c0f1c / 0654eb86 / 06788df6 / 067ff130 等。
 * 权威：notes/RE_PROGRAM.md §6（入口定位）、notes/DECRYPTED_PRODUCTS_ANALYSIS.md
 *       §3.8（koutei_kao = DYC0 头 +0x0C=0x00F00140）、样例
 *       output/decrypted/koutei_kao.bin（114688B）与
 *       output/decrypted_extracted/raw/av_osd/koutei_kao.bin。
 *
 * ── koutei 是什么 ─────────────────────────────────────────────────────
 * "koutei"(校正) = 工厂校正/测试图体系。官方容器 47 项中 koutei_kao 是
 * "顔(かお)"校正图样例；机上另有 A:\koutei.dyc 文件与 TV_PIC1/2、LCD_PIC1/2
 * 四个 DYC 图目录（盘符模板 'A:\TV_PIC2\%08d.DYC' 等，VA 0x067a04e8..0x067a052c）。
 * 本链把 DYC 源图（内含 JPEG）解码→适配缩放→合成进 **scratch VA 0x00F00140**
 * →重编码 ≤20KB JPEG→按槽位(id+3) **擦除 128KB NAND 块并烧写** 校正分区。
 *
 * ── 0xF00140 的两处实证闭环（本文件核心）────────────────────────────
 *  ① DYC0 文件头 +0x0C = 0x00F00140（koutei_kao.bin 实测 dump，见下节结构）；
 *  ② 解析器 FUN_06771864 在合成请求结构第二字段写 0xF00140
 *     （反编译 .c:192 `local_fc = 0xf00140;`，movw/movt 型立即数——
 *     RE_PROGRAM §1 的"池零命中"反例规律吻合）。
 */

#include <stdint.h>

/* ═══════════════ 1. 常量 ═══════════════ */

/* koutei 全局区（RAM，字面量池解析）：
 *   DAT_06771fe4 = DAT_06771964 = DAT_06772e38 = 0x08AA6F54  koutei 上下文
 *   DAT_06771fe8 = 0x08CE8560  koutei 参数区（见下述字段偏移）
 *   DAT_0677195c = 0x08CE9F40  默认校正图源（FUN_06772dde 写 0x10000B 用）
 * 参数区 0x08CE8560 内偏移（调用点实证）：
 *   -0x24 = 源图描述符（fun_param_2） -0x20/-0x1E = u16 对（描述符字段）
 *   -0x14/-0x10 = u32 对  -0x18/-0x16 = u16 对  -0x04 = {u16 w,u16 h}
 *   +0x890 = u16 显示格式（3/6/8 → 显示格式 2/3/1，见 s5_koutei_dispatch）*/
#define KOUTEI_CTX_RAM        0x08AA6F54u
#define KOUTEI_PARAM_RAM      0x08CE8560u
#define KOUTEI_DEFAULT_IMG    0x08CE9F40u
#define KOUTEI_SCRATCH_VA     0x00F00140u  /* ★ DYC0 头 +0x0C 同值 */

/* DYC0 文件头（koutei_kao.bin 实测） */
typedef struct dyc0_header {
    char     magic[4];       /* +0x00 "DYC0"（u32 LE 0x30435944） */
    uint32_t field_04;       /* +0x04 = 0x00000100  NOTE(推测): 数据/参数区偏移或步长 */
    uint32_t field_08;       /* +0x08 = 3          NOTE(推测): 版本/格式代号 */
    uint32_t scratch_va;     /* +0x0C = 0x00F00140 ★ 实证 = 解析器消费的 scratch VA */
    uint32_t field_10;       /* +0x10 = 0x00000200  NOTE(推测): 块/对齐尺寸 512 */
    uint32_t pixels;         /* +0x14 = 0x00012C00 = 320*240（LCD 像素数） */
    uint32_t field_18;       /* +0x18 = 0x00000200  同 +0x10 */
    uint32_t width;          /* +0x1C = 0x00000140 = 320 */
    uint32_t zeros[9];       /* +0x20..0x40 全零 */
} dyc0_header_t;             /* 头实测 hex：
    44594330 00000100 00000003 00f00140 00000200 00012c00 00000200 00000140 …0 */

/* koutei NAND 槽位表（DAT_067c0780 → 0x06F167C0，20 项 × 12B，program 镜像内）
 * entry = {u32 id; u32 dst(dst_base|intra_offset); u32 max_size}
 * dst 低 17 位 = 128KB 块内偏移，高 15 位 = 128KB 对齐的块基址。
 * 写入流程 = 整块擦除 0x20000 + 块内偏移 memcpy + 整块编程（s5_koutei_flash_store）。*/
typedef struct koutei_nand_slot {
    uint32_t id;
    uint32_t dst;      /* = base | offset */
    uint32_t max_size;
} koutei_nand_slot_t;

static const koutei_nand_slot_t koutei_nand_slot_tbl[20] = {  /* VA 0x06F167C0 */
    /*  id   dst(base+off)         max     —— 校正区 0x0..0xA0000(640KB) */
    { 0x00, 0x00000000u,          0x10000 }, /* id0/1 大槽 64KB；id 从 2 起跳号 */
    { 0x01, 0x00020000u,          0x10000 },
    { 0x03, 0x00040000u,          0x05400 },
    { 0x04, 0x00040000u|0x5400,  0x05400 },
    { 0x05, 0x00040000u|0xA800,  0x05400 },
    { 0x06, 0x00050000u,          0x05400 },
    { 0x07, 0x00050000u|0x5400,  0x05400 },
    { 0x08, 0x00050000u|0xA800,  0x05400 },
    { 0x09, 0x00060000u,          0x05400 },
    { 0x0a, 0x00060000u|0x5400,  0x05400 },
    { 0x0b, 0x00060000u|0xA800,  0x05400 },
    { 0x0c, 0x00070000u,          0x05400 },
    { 0x0d, 0x00070000u|0x5400,  0x05400 },
    { 0x0e, 0x00070000u|0xA800,  0x05400 },
    { 0x0f, 0x00080000u,          0x05400 },
    { 0x10, 0x00080000u|0x5400,  0x05400 },
    { 0x11, 0x00080000u|0xA800,  0x05400 },
    { 0x12, 0x00090000u,          0x05400 },
    { 0x13, 0x00090000u|0x5400,  0x05400 },
    { 0x14, 0x00090000u|0xA800,  0x05400 },
};
/* 槽容量 0x5400(21504B) 与编码上限 0x5000(20480B)+512 对齐 < 0x5400 自洽。 */

/* 编码参数 */
#define KOUTEI_JPEG_FIRST_QUALITY   0x17Eu  /* 首选参数（重试时 -0x20 递减） */
#define KOUTEI_JPEG_MAX_OUT          0x5001u/* 输出尺寸上限（< 0x5001 才收） */
#define KOUTEI_OUT_BUF_SIZE          0x8000u/* 编码输出缓冲 32KB */
#define KOUTEI_ALIGN                 0x200u /* 尺寸 512 对齐后入库 */
#define KOUTEI_LAND_W                0x140u /* 横屏 320 */
#define KOUTEI_LAND_H                0xF0u  /*     240 */
#define KOUTEI_ZOOM_NUM              0x8Cu /* ×140/100 放大基 */

/* 表面（帧缓冲描述符）——布局由 FUN_067c0d7a 写入顺序实锤 */
typedef struct koutei_surface {
    uint32_t format;   /* +0x00: 0=打包16bpp(尺寸×2) 2=双平面 3=YUV420(尺寸×1.5) */
    uint16_t width;    /* +0x04 */
    uint16_t height;   /* +0x06 */
    uint32_t buffer;   /* +0x08 VA（合成前须窗口解析成物理） */
    uint32_t stride;   /* +0x0C 由宽度推出：512 对齐族（见 s5_koutei_surface_size）*/
    uint32_t buffer2;  /* +0x10 双平面/YUV420 第二平面 */
    uint32_t stride2;  /* +0x14 */
} koutei_surface_t;   /* 共 0x18B —— FUN_067c0d7a 先 memset0 0x18 实证 */

/* 源图信息块（FUN_06771864 栈上 local_9c 块，喂给 JPEG 解码器） */
typedef struct koutei_src_info {
    uint32_t zero;     /* +0x00 =0 */
    uint16_t w;        /* +0x04 ← 源描述符 +0x0C */
    uint16_t h;        /* +0x06 ← 源描述符 +0x0E */
    uint32_t f10;      /* +0x08 ← 源描述符 +0x10 */
    uint32_t f14;      /* +0x0C ← +0x14 */
    uint32_t f18;      /* +0x10 ← +0x18 */
    uint32_t f1c;      /* +0x14 ← +0x1C */
} koutei_src_info_t;   /* NOTE(推测): f10..f1c 为 JPEG 数据指针/长度对 */

/* ═══════════════ 2. 邻域工具函数（语义命名） ═══════════════ */

/** VA 0x067c0e24 (Thumb) — 表面字节数计算（不含分配）。
 *  stride = koutei_stride(width)；fmt 0→stride*h*2；2→stride*h；
 *  3→stride*h*1.5；其他 0。 */
static uint32_t s5_koutei_surface_size(uint32_t w, uint32_t h, uint32_t fmt)
{
    uint32_t n = (uint32_t)(w + 0x7f) >> 7;              /* ceil(w/128) */
    uint32_t stride = ((5u - n) & 3) + n;                  /* 对齐到 512 的阶梯 */
    stride <<= 7;
    if (fmt == 0) return stride * h * 2;
    if (fmt == 2) return stride * h;
    if (fmt == 3) return stride * ((h * 3) / 2);          /* YUV420 半高第二平面 */
    return 0;
}

/** VA 0x067c0d7a (Thumb) — 表面描述符构造（FUN_066c261c 先清 0x18B）。
 *  fmt=0: buffer2 = buffer+stride*h、stride2=stride
 *  fmt=2: buffer2/stride2 留 0（由调用者另配）
 *  其他 → 返回 -7；缓冲不足(param_6 < 需求) → 返回 -1。 */
static int s5_koutei_surface_init(koutei_surface_t *s, uint32_t w, uint32_t h,
                                  uint32_t fmt, uint32_t buffer, uint32_t bufsz);

/** VA 0x06788df6 (Thumb) — 显示/帧管理器实例查询（display id 0..0xd →
 *  表 DAT_06788e98 偏移；koutei 链固定用 1）。
 *  vtable: +0x04 = release；+0x0C = alloc(size) → 缓冲地址。 */
static void *s5_koutei_get_display_mgr(uint32_t display_id);

/* 地址/缓存族（与更新器共用的基础库）：
 *   FUN_066c1ae8 (VA 0x066c1ae8) —— 地址窗口解析（内部走 0x866808b6/0x866808c6
 *     窗口表查找；失败打日志 'Radr0x%p,Src0x%lx' @0x066c1c1c 并原样返回）。
 *     ★ 命名冲突声明：RE_PROGRAM §3 曾标其为"开容器"——实为窗口解析，
 *     以本反汇编为准（VERIFIED_FACTS §4 已证该函数族语义）。
 *   FUN_066c1b4c (VA 0x066c1b4c) —— 窗口表 VA→phys 转换（SD 引擎同款）。
 *   FUN_066c215c (VA 0x066c215c) —— cache clean（64B 行对齐，≤2MB 分段，
 *     底层 FUN_0640fdc8）—— 硬件访问前冲刷。
 *   FUN_066c2230 (VA 0x066c2230) —— cache invalidate（DMA 收包后失效）。
 *   FUN_066c22b4 (VA 0x066c22b4) —— memcpy。
 *   FUN_066c261c (VA 0x066c261c) —— 对齐 memset0（32B 展开）。
 *   FUN_0668240e / FUN_06682476 / FUN_066824ce —— 缓冲管理器
 *     注册描述符 / 释放 / 分配(size)（0x20000 级 DMA 缓冲）。 */
static void *s5_addr_window_resolve(uint32_t va);
static uint32_t s5_va_to_phys(uint32_t va, uint32_t mode);
static void s5_cache_clean_range(uint32_t addr, uint32_t hi, uint32_t len);
static void s5_cache_invalidate(void);
static void *s5_memcpy(void *dst, const void *src, uint32_t n);
static void *s5_memset0(void *dst, uint32_t n);

/** VA 0x0654eb86 (Thumb) — JPEG 编码请求（0x830/0x831 请求标签；
 *  入参 param_2 为 0x40B 请求结构，param_2[0]=1 → 0x831 分支；
 *  经 FUN_067b5c9c 提交编码任务，*param_3 = 输出字节数）。
 *  koutei 用法：quality 参数 0x17e→0x15e→0x13e 三级重试。 */
static int s5_jpeg_encode(void *codec, void *req, uint32_t *out_size);
/** VA 0x0654a3d0 (Thumb) — JPEG 编码器单例获取。 */
static void *s5_jpeg_get_codec(void);
/** VA 0x067c0f7a → 0x067c0f1c (Thumb) — JPEG 解码到表面：
 *  两个表面经 FUN_067c0ec2 适配成解码描述符对，FUN_067b5c70 提交；
 *  param_5 ^ 1 = 方向标志。失败返回 -6。 */
static int s5_koutei_jpeg_decode(koutei_surface_t *dst, koutei_src_info_t *src,
                                void *crop_blk, void *crop_rect);

/** VA 0x067c08a0 (Thumb) — 合成分发器（koutei scratch 消费现场）：
 *  param_1 = 请求结构（见 s5_koutei_parse_store 内 req 注释），
 *  param_2 = 源表面（缓冲已窗口解析），param_6 = 模式 0..3 →
 *  FUN_067c0784 / FUN_067c0c00 / FUN_067c0b6a / FUN_067c0a62 四种
 *  逐行转换 blit（内部逐行 memcpy + 4B 转换循环 FUN_066c2238）。
 *  进入前把 param_5 的 8B 裁剪矩形拷入并把坐标对齐到偶数（&0xfffefffe）。 */
static int s5_koutei_blit(void *req, koutei_surface_t *src,
                          uint32_t p3, uint32_t p4, void *crop8, int mode);

/* ═══════════════ 3. NAND 校正分区写入 ═══════════════ */

/** VA 0x067c075a (Thumb) — 槽位查找：id → koutei_nand_slot_tbl 中
 *  首个 id 匹配项（20 项线性扫描），未命中返回 0。 */
static const koutei_nand_slot_t *s5_koutei_slot_lookup(uint32_t id)
{
    for (uint32_t i = 0; i < 20; i++)
        if (koutei_nand_slot_tbl[i].id == id)
            return &koutei_nand_slot_tbl[i];
    return 0;
}

/** VA 0x067c06ae (Thumb) — 校正图入库：把 src(已编码 JPEG) 烧进槽位 id 的
 *  NAND 块。流程（capstone 逐条核对）：
 *   ① slot = lookup(id)；slot==0 → 返回 0
 *   ② size > slot->max_size → 0；s5_buf_alloc(1,0x20000) 失败 → 0
 *   ③ phys = s5_va_to_phys(buf, 0)
 *   ④ dst = slot->dst & 0xFFFE0000（128KB 对齐块基址）
 *      s5_nand_erase(phys, dst, 0x20000)         (FUN_068325c8)
 *      s5_memcpy(phys + (slot->dst & 0x1FFFF), src, size)
 *      ok = s5_nand_program(phys, dst, 0x20000)  (FUN_068325dc) 返回 0x20000
 *      s5_cache_invalidate()；s5_buf_free(buf)
 *   返回 ok==0x20000（成功 1）。
 * NOTE(推测): erase/program 为 NAND 128KB 块原语（与 VERIFIED_FACTS §0
 *   flash 布局自洽：校正区在数据区低段 0x0..0xA0000）。*/
static int s5_koutei_flash_store(uint32_t id, uint32_t src, uint32_t size)
{
    const koutei_nand_slot_t *slot = s5_koutei_slot_lookup(id);
    if (slot == 0) return 0;
    if (*(uint32_t *)((char *)slot + 8) < size) return 0;
    uint32_t buf = (uint32_t)s5_buf_alloc(1, 0x20000);
    if (buf == 0) return 0;
    uint32_t phys = s5_va_to_phys(buf, 0);
    uint32_t blk = slot->dst & 0xFFFE0000u;
    s5_nand_erase(phys, blk, 0x20000);
    s5_memcpy((void *)(phys + (slot->dst & 0x1FFFF)), (void *)src, size);
    int ok = (s5_nand_program(phys, blk, 0x20000) == 0x20000);
    s5_cache_invalidate();
    s5_buf_free((void *)buf);
    return ok;
}

/* ═══════════════ 4. 解析器主体（★任务指定函数） ═══════════════ */

/**
 * VA 0x06771864 (Thumb) —— s5_koutei_parse_store：koutei 校正图
 * 解析→缩放合成→JPEG 重编码→NAND 入库。RE_PROGRAM §6 定位的
 * "koutei 解析器入口"，scratch 缓冲 VA 0x00F00140 消费者
 * （反编译 .c:192 `local_fc = 0xf00140;`）。
 *
 * 真实 ABI（调用点 0x06771cdc 逐条核对；Ghidra 6 参签名正确、
 * 调用方反编译只显示 4 参是因为 param_5/6 经 strd 压栈）：
 *   r0 = item_id   koutei 项 ID（=上层 dispatch 的命令序号）
 *   r1 = src_desc  源图描述符 → 0x08CE8560-0x24
 *                   {u16 +0x0C/+0x0E = 显示宽/高; u32 +0x10..+0x1C}
 *   r2 = src_dims  {u16 w, u16 h} → 0x08CE8560-0x04（解码后源图尺寸）
 *   r3 = item_hdr  项配置（= 项查找结果+8）：u16+0x04/+0x06 显示中心，
 *                   u16+0x0C 缩放基准（×140/100）
 *   [sp]   = format    显示格式 0..3（1/3 = 竖屏 240×320）
 *   [sp+4] = out_size  输出 JPEG 尺寸回写槽（调用方栈帧 sp+0xb0）
 * 返回 0 成功；-4 = 管理器/表面/编码失败；-0x66 = NAND 入库失败。
 */
int s5_koutei_parse_store(uint32_t item_id,
                          const uint32_t *src_desc,
                          const uint16_t src_dims[2],
                          const uint16_t *item_hdr,
                          uint32_t format, uint32_t *out_size)
{
    void *mgr = s5_koutei_get_display_mgr(1);
    int ret = -4;
    uint32_t frame_scaled = 0, frame_lcd = 0, frame_out = 0;
    koutei_surface_t surf_scaled, surf_lcd;
    uint32_t x_off, y_off, fit_w, fit_h;
    uint16_t src_w = src_dims[0], src_h = src_dims[1];

    if (mgr == 0)
        return -4;
    {
        int portrait = (format == 1 || format == 3);

        /* ── 适配框：item_hdr[0x0C](u16) × 1.4 为基准 z ────────────
         * 竖屏: 框 = (z, z*320/240)，LCD 240×320
         * 横屏: 框 = (z*320/240, z)，LCD 320×240                     */
        uint32_t z = item_hdr[3] * KOUTEI_ZOOM_NUM / 100;   /* +0x0C ×140/100 */
        uint32_t box_w, box_h, lcd_w, lcd_h;
        if (portrait) { lcd_w = 0xF0; lcd_h = 0x140; box_w = z; box_h = z * 0x140 / 0xF0; }
        else          { lcd_w = 0x140; lcd_h = 0xF0; box_w = z * 0x140 / 0xF0; box_h = z; }

        /* ── 等比适配：源比框小才缩进框，否则用满框 ─────────────────
         * (10.10 定点比较框/源纵横比)                                  */
        if (src_w < box_w || src_h < box_h) {
            if ((box_w << 10) / box_h < ((uint32_t)src_w << 10) / src_h) {
                fit_w = (uint32_t)src_h * box_w / box_h; fit_h = src_h;   /* 按高 */
            } else {
                fit_w = src_w; fit_h = (uint32_t)src_w * box_h / box_w;    /* 按宽 */
            }
        } else {
            fit_w = box_w; fit_h = box_h;
        }

        /* ── 目标矩形（显示中心 item_hdr[+0x04]/[+0x06]，10.10 定点）── */
        uint32_t sx = ((uint32_t)src_desc[3] << 10) / src_w;  /* desc+0x0C 相对显示宽 */
        uint32_t sy = ((uint32_t)src_desc[4] << 10) / src_h;  /* desc+0x0E 相对显示高 */
        uint32_t rw = sx * fit_w, rh = sy * fit_h;
        x_off = ((uint32_t)item_hdr[1] * sx >> 10) - (rw >> 11);  /* +0x04 中心 x */
        y_off = ((uint32_t)item_hdr[2] * sy >> 10) - (rh >> 11);  /* +0x06 中心 y */
        if ((int)x_off < 0) x_off = 0;
        else if (src_desc[3] < x_off + (rw >> 10)) x_off = src_desc[3] - (rw >> 10);
        if ((int)y_off < 0) y_off = 0;
        else if (src_desc[4] < y_off + (rh >> 10)) y_off = src_desc[4] - (rh >> 10);
        x_off &= ~1u; y_off &= ~1u;
        fit_w = (rw >> 10) & ~1u; fit_h = (rh >> 10) & ~1u;
    }

    /* ── 源信息块（喂 JPEG 解码器）──────────────────────────────── */
    koutei_src_info_t srcinfo;
    s5_memset0(&srcinfo, sizeof(srcinfo));
    srcinfo.w = src_desc[3];                       /* desc +0x0C */
    srcinfo.h = src_desc[4];                       /* desc +0x0E */
    srcinfo.f10 = src_desc[4+0];                   /* desc +0x10 */
    srcinfo.f14 = src_desc[4+1];                   /* desc +0x14 */
    srcinfo.f18 = src_desc[4+2];                   /* desc +0x18 */
    srcinfo.f1c = src_desc[4+3];                   /* desc +0x1C */

    /* ── 表面①：缩放落幅面（尺寸 = 适配框 lcd_w×lcd_h 级）────────── */
    {
        uint32_t need = s5_koutei_surface_size(lcd_w, lcd_h, 0);
        uint32_t buf = (uint32_t)((void ***)mgr)[0][3](mgr, need);  /* vtable+0x0C alloc */
        if (buf == 0) goto release_mgr;
        s5_buf_register(&frame_scaled, buf);       /* FUN_0668240e 描述符注册 */
        s5_cache_clean_range((uint32_t)s5_addr_window_resolve(frame_scaled), 0,
                             (uint32_t)frame_scaled);
        s5_koutei_surface_init(&surf_scaled, lcd_w, lcd_h, 0,
                               (uint32_t)s5_addr_window_resolve(frame_scaled), need);

        /* 裁剪矩形（&local_5c 块：{0,0,w,h} 8B + 表面字段对）*/
        uint16_t crop[4] = { (uint16_t)x_off, (uint16_t)y_off,
                             (uint16_t)fit_w,  (uint16_t)fit_h };
        uint32_t crop_blk[7];
        crop_blk[0] = 0; crop_blk[1] = 0;           /* {u16 0, u16 0} */
        crop_blk[2] = *(uint32_t *)&crop[0];        /* x,y */
        crop_blk[3] = *(uint32_t *)&crop[2];        /* w,h */

        /* ── 解码 DYC 内 JPEG → 表面①（缩放/裁剪一步完成）────── */
        if (s5_koutei_jpeg_decode(&surf_scaled, &srcinfo, crop_blk, crop) != 0)
            goto release_mgr;
    }

    /* ── 表面②：LCD 固定 320×240 ───────────────────────────────── */
    {
        uint32_t need = s5_koutei_surface_size(KOUTEI_LAND_W, KOUTEI_LAND_H, 0);
        uint32_t buf = (uint32_t)((void ***)mgr)[0][3](mgr, need);
        if (buf == 0) goto release_scaled;
        s5_buf_register(&frame_lcd, buf);
        s5_cache_clean_range((uint32_t)s5_addr_window_resolve(frame_lcd), 0,
                             (uint32_t)frame_lcd);
        s5_koutei_surface_init(&surf_lcd, KOUTEI_LAND_W, KOUTEI_LAND_H, 0,
                               (uint32_t)s5_addr_window_resolve(frame_lcd), need);

        /* 源表面（缓冲窗口解析后的副本）*/
        koutei_surface_t srcp = surf_scaled;
        srcp.buffer = s5_va_to_phys(surf_scaled.buffer, 0);
        srcp.buffer2 = s5_va_to_phys(surf_scaled.buffer2, 0);

        /* ── 合成请求结构（★scratch 消费现场，反编译 .c:192）─────
         * {u32 0; u32 KOUTEI_SCRATCH_VA(0xF00140); u32 物理缓冲(表面②);
         *  u32 表面② stride; u32 表面② buffer2(物理); u32 裁剪块指针;
         *  u32 format; u32 表面② stride2}
         * NOTE(推测): 0xF00140 = DYC0 头 +0x0C 的解析缓冲，模式/格式
         * 字段选择合成分支（s5_koutei_blit mode 0..3 之一）。        */
        uint32_t req[8];
        req[0] = 0;
        req[1] = KOUTEI_SCRATCH_VA;                       /* ★ 0x00F00140 */
        req[2] = s5_va_to_phys(surf_lcd.buffer, 0);
        req[3] = surf_lcd.stride;
        req[4] = s5_va_to_phys(surf_lcd.buffer2, 0);
        req[5] = (uint32_t)(uintptr_t)&x_off;             /* 裁剪块指针 */
        req[6] = format;
        req[7] = surf_lcd.stride2;
        s5_koutei_blit(req, &srcp, 0, 0, (void *)&x_off, 0);
        s5_cache_invalidate();
    }

    /* ── 重编码：32KB 输出缓冲 + 质量三级重试 ───────────────────── */
    {
        uint32_t out = (uint32_t)((void ***)mgr)[0][3](mgr, KOUTEI_OUT_BUF_SIZE);
        if (out == 0) goto release_scaled;
        s5_buf_register(&frame_out, out);
        s5_cache_clean_range((uint32_t)s5_addr_window_resolve(frame_out), 0,
                             (uint32_t)frame_out);

        uint32_t out_desc[3];                 /* FUN_0668240e 填的缓冲描述符 */
        uint32_t enc_req[15];                 /* 0x3C B，memset0 后填 */
        uint32_t quality = KOUTEI_JPEG_FIRST_QUALITY;
        uint32_t produced = 0;
        int ok = 0;

        s5_memset0(enc_req, 0x3c);
        enc_req[0] = 1; enc_req[1] = 1;       /* 请求类型/子类型（0x830/0x831 族）*/
        enc_req[2] = surf_lcd.buffer;         /* NOTE: 表面②字段原样搬入 */
        enc_req[3] = surf_lcd.stride;
        enc_req[4] = surf_lcd.buffer2;
        enc_req[5] = surf_lcd.buffer2;
        enc_req[6] = (uint32_t)(uintptr_t)&x_off;   /* 裁剪块 */
        enc_req[7] = format;
        enc_req[8] = 0;
        enc_req[9] = 0;
        enc_req[10] = 0;
        enc_req[11] = (uint32_t)(uintptr_t)out_desc;
        enc_req[14] = quality;                /* 0x17E 起步 */

        for (uint32_t attempt = 0; attempt < 3; attempt++) {
            ok = s5_jpeg_encode(s5_jpeg_get_codec(), enc_req, &produced);
            if (ok == 0 && produced != 0 && produced < KOUTEI_JPEG_MAX_OUT)
                break;                        /* < 0x5001 收工 */
            quality -= 0x20;                  /* 0x17E → 0x15E → 0x13E */
            enc_req[14] = quality;
        }
        if (!(ok == 0 && produced != 0 && produced < KOUTEI_JPEG_MAX_OUT))
            goto release_out;                  /* 三级重试全败 → -4 */

        /* ── 入库：512 对齐 → NAND 槽位 item_id+3 ────────────────── */
        uint32_t sz = (produced + 0x1ff) & ~0x1ffu;
        if (!s5_koutei_flash_store(item_id + 3,
                                   s5_va_to_phys(*(uint32_t *)out_desc, 0), sz)) {
            ret = -0x66;                      /* 入库失败 */
            goto release_out;
        }
        s5_cache_invalidate();
        *out_size = sz;
        ret = 0;
    }

release_out:
    if (frame_out) s5_buf_free((void *)frame_out);
release_scaled:
    if (frame_scaled) s5_buf_free((void *)frame_scaled);
    if (frame_lcd) s5_buf_free((void *)frame_lcd);
    /* NOTE(保真): 原函数收尾按 frame 逆序释放，且 mgr 经 vtable+0x04
     * release；上述标号化重写与原控制流等价（Ghidra goto 网络简化）。*/
    ((void ***)mgr)[0][1](mgr);
    return ret;
release_mgr:
    ((void ***)mgr)[0][1](mgr);
    return -4;
}
/* NOTE(保真说明)：
 *  · 反编译中三处 vtable 调用 (*piVar3+4)/(*piVar3+0xc) 与释放三帧
 *    （FUN_06682476(iVar15/iVar6/iVar14)）全部保留为对应语义；
 *  · 栈别名区（local_108 与 auStack_40/b4 的重叠）已按读写顺序展开成
 *    上面的独立结构体；唯一无法从静态读出的是 enc_req 各字段精确位名，
 *    已按 FUN_0654eb86 的消费（param_2[2]/[4]/[5]/[6]/[8]/0x22/0xc/0xd/
 *    [10]/[0xe]）标注为"表面②字段原样搬入 + quality@+0x38"。 */

/* ═══════════════ 5. 上层调度与路径 ═══════════════ */

/**
 * VA 0x06771bf4 (Thumb) —— s5_koutei_dispatch：koutei 命令调度器。
 *  · 上下文就绪门：ctx[3]/ctx[0]/ctx[7] 标志（DAT_06771fe4=0x08AA6F54）
 *  · s5_koutei_item_lookup(KOUTEI_PARAM_RAM, cmd)（FUN_0676757a）→ 项记录
 *  · FUN_067c2c7a(param_1, &hdr) 解析项头（count>2 → -4）
 *  · cmd bit14 置位（0x4000..0x7fff）→ 特殊路径 FUN_067c30fe/067c2fbc/
 *    FUN_06787824（'Firm Meta Data' 串 @0x06766e88 的族区，NOTE(推测)）
 *  · 显示格式映射：*(u16*)(KOUTEI_PARAM_RAM+0x890) ∈ {3,6,8} → {2,3,1}
 *    其余 → 0（即 s5_koutei_parse_store 的 format 参数）
 *  · 调 s5_koutei_parse_store(format, param-0x24, param-0x04, item+8,
 *    &fmt, &out)（调用点 0x06771cdc，strd 压栈两参）
 *  · 成功：登记项表（auStack_90[idx*10..] + auStack_88[idx*5] = out）、
 *    FUN_067c2d78(hdr) 收尾、*param_3 = cmd 回显；0x7fff 例外不广播
 *  · 失败：FUN_0678771c 广播错误
 */
int s5_koutei_dispatch(void *param_1, int cmd, uint16_t *ack);

/**
 * VA 0x06772dde (Thumb) —— s5_koutei_save_default：把默认校正图
 * (KOUTEI_DEFAULT_IMG=0x08CE9F40, 0x10000B) 直接入库：
 *   FUN_067716ca() 就绪检查 → 计数器 +1（超 2 清零）→
 *   s5_koutei_flash_store(slot_from_ctx+0x10, 0x08CE9F40, 0x10000) →
 *   ctx+0xB 清 0 → thunk_EXT_FUN_0789512e()（广播/事件）。
 * NOTE: 'A:\koutei.dyc' 字符串位于 0x06772d0c（本函数池区），全文件
 *   池引用零命中 → movw/movt 构造引用（RE_PROGRAM §1 反例规律）。
 */
int s5_koutei_save_default(void);

/**
 * VA 0x067ff130 (Thumb) —— s5_body_id_build：构造 body-ID 描述符
 * （0x38B）："DC-S5"(0x0631C020, 16B) + "S5___"(+0x20, 6B) + "MC801"
 * (+0x20 处字符串拷贝) + u16@0x063B0000/0x063B0002（★降级程序写的
 * 版本字段实证地址）+ u16×2 + u32@0x063B000C。
 * （被 SD 更新探测链用作 %s 源，见 src/storage/sdd.c。）
 */
void s5_body_id_build(void *dst);

/* ═══════════════ 6. 外部符号（跨模块引用，语义名） ═══════════════ */
extern void  *s5_buf_alloc(uint32_t cls, uint32_t size);   /* FUN_066824ce */
extern void   s5_buf_register(void *handle, uint32_t *desc);/* FUN_0668240e */
extern void   s5_buf_free(void *handle);                   /* FUN_06682476 */
extern void   s5_nand_erase(uint32_t phys, uint32_t dst, uint32_t n);   /* FUN_068325c8 */
extern uint32_t s5_nand_program(uint32_t phys, uint32_t dst, uint32_t n);/* FUN_068325dc */
