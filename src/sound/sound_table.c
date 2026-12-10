/*
 * sound_table.c — Panasonic LUMIX DC-S5 音效表（28 项）重建
 *
 * 来源：官方 V29 program.bin（解密容器）0x06E35100 处的静态表本体
 *       （file offset = VA - 0x06280000 = 0x00BB5100），28 项 × 0x20 字节。
 *       运行期同一张表位于 RAM 物理 0x86E35100 —— Lumix_Tool 实测（SOUND_TABLE.md，
 *       notes/repos/Lumix_Tool/docs/）已证明：改 RAM 表项后无需重启固件代码即可生效，
 *       因为 s5_sound_table_lookup() 每次播放都重新读表。
 *
 * 与实测表交叉验证：28 项 / 0x20 步进 / +0x04 采样 VA / +0x14 PCM 字节数 ——
 * 逐字节一致（官方 V29 program 与装机 v2.9 RAM 表同源）。
 */

#include <stdint.h>

/* 前置声明（定义在本文件后部） */
uint32_t s5_sound_bank_mode(void);

/* 表基址（字面量池 0x06479eec → 0x06E35100，被 s5_sound_table_lookup 引用） */
#define S5_SOUND_TABLE_VA      0x06E35100u   /* 静态表本体（program 段内） */
#define S5_SOUND_TABLE_SIZE    28            /* 固定 28 项，id 上限硬门 0x1C */
#define S5_SOUND_ENTRY_STRIDE 0x20          /* 每项 32 字节（lsl #5 索引） */

/* 配置半字表（每项 +0x18 指向这里，两个家族） */
#define S5_SND_CFG_TBL_A      0x0631ACB0u   /* id 0..13 使用（id8/id9 共享一项） */
#define S5_SND_CFG_TBL_B      0x0631AEE0u   /* id 14..22 使用 */

/*
 * 表项结构（32 字节，布局由 FUN_06479e5e 的读取方式 + 实测工具 dump 共同确认）
 *
 *  +0x00 id          编号 0..27（与槽位一致；被 FUN_06479a40 用 <0x1C 门校验）
 *  +0x04 pcm_a_va    A 库（主 PCM）起始 VA —— 常规播放用（type 0/1/2）
 *  +0x08 pcm_a_end   A 库结束 VA = pcm_a_va + pcm_bytes（部分项为 0，未存结束地址）
 *  +0x0C pcm_b_va    B 库起始 VA —— type==3（双库）播放时使用
 *  +0x10 pcm_b_end   B 库结束 VA（部分项为 0）
 *  +0x14 pcm_bytes   PCM 字节数 = 采样点数 × 2（16-bit）；
 *                    ⚠ id 1/2/3 播放时被 s5_sound_play_one() 强制 ×2（见 playback.c）
 *  +0x18 cfg_hw_va   → 配置半字（两字节包络参数，见下方 cfg 表）：
 *                      variant==1 取低字节、variant==2 取高字节（s5_sound_cfg_part()，
 *                      第二参数是消息 variant 字节＝操作音菜单档位，非 type）
 *  +0x1C flags       标志位（观测值 0/1；==1 的项都带 B 库地址，疑似"支持双库/循环"）
 */
typedef struct {
    uint32_t id;
    uint32_t pcm_a_va;
    uint32_t pcm_a_end_va;
    uint32_t pcm_b_va;
    uint32_t pcm_b_end_va;
    uint32_t pcm_bytes;
    uint32_t cfg_hw_va;
    uint32_t flags;
} s5_sound_entry;

/*
 * 音效表本体（从 program.bin 0x06E35100 逐字节 dump，勿凭记忆重写）
 *
 * PCM 格式（【勘误已实证】）：原生硬件采样率为 **48,000 Hz** / 单声道 / signed 16-bit LE
 * （`0x064C034A` SP804 Timer #3 常量 `0x44AA2` 实证，取代早期 sfx-wav 44100 Hz 估算）。
 * id 1/2/3 时长由 Timer #3 按 `1×size` 停止，无需减半 `+0x14`，末尾补 `>= 2 KiB` 静音垫即可。
 * sfx 文件对应 output/decrypted_extracted/audio/sfx/sfx_idXX.pcm（wav 版在 sfx-wav/）。
 */
static const s5_sound_entry s5_sound_table[S5_SOUND_TABLE_SIZE] = {
    /* id  采样时长   实际播放长度   cfg 半字    备注 */
    /* 0  */ { 0x00, 0x06A97580u, 0x06A9D380u, 0x06BE7D80u, 0x06BF3980u, 0x00005E00u, S5_SND_CFG_TBL_A + 0x00, 0x0 },  /* 24064B/0.27s, sfx_id00.pcm */
    /* 1  */ { 0x01, 0x06AA3180u, 0x06AA6A00u, 0x06BFF580u, 0x06C06680u, 0x00003880u, S5_SND_CFG_TBL_A + 0x02, 0x1 },  /* 对焦音(实测): 表存 14464B, 播放 ×2 = 28928B, sfx_id01_focus.pcm 只含前半! */
    /* 2  */ { 0x02, 0x06AAA280u, 0x06AADB00u, 0x06C0D780u, 0x06C14800u, 0x00003880u, S5_SND_CFG_TBL_A + 0x04, 0x1 },  /* 对焦音变体2, 播放 ×2 = 28928B */
    /* 3  */ { 0x03, 0x06AB1380u, 0x06AB4C00u, 0x06C1B900u, 0x06C22A00u, 0x00003880u, S5_SND_CFG_TBL_A + 0x06, 0x1 },  /* 对焦音变体3, 播放 ×2 = 28928B */
    /* 4  */ { 0x04, 0x06B22980u, 0x00000000u, 0x06CFEB00u, 0x00000000u, 0x0000A100u, S5_SND_CFG_TBL_A + 0x0A, 0x0 },  /* 41216B/0.47s */
    /* 5  */ { 0x05, 0x06B51F00u, 0x00000000u, 0x06D5D600u, 0x00000000u, 0x00017380u, S5_SND_CFG_TBL_A + 0x0C, 0x0 },  /* 95104B/1.08s */
    /* 6  */ { 0x06, 0x06B2CA80u, 0x00000000u, 0x06D12D00u, 0x00000000u, 0x00025480u, S5_SND_CFG_TBL_A + 0x0E, 0x0 },  /* 152704B/1.73s */
    /* 7  */ { 0x07, 0x06B69280u, 0x00000000u, 0x06D8BD00u, 0x00000000u, 0x00031000u, S5_SND_CFG_TBL_A + 0x10, 0x0 },  /* 200704B/2.28s, 过滤器对 id7 有专门特判 */
    /* 8  */ { 0x08, 0x06A82500u, 0x00000000u, 0x06BBDC80u, 0x00000000u, 0x00004780u, S5_SND_CFG_TBL_A + 0x12, 0x0 },  /* 18304B/0.21s, 与 id24 同采样(复用) */
    /* 9  */ { 0x09, 0x06A86C80u, 0x00000000u, 0x06BC6B80u, 0x00000000u, 0x0000B800u, S5_SND_CFG_TBL_A + 0x12, 0x0 },  /* 47104B/0.53s, cfg 与 id8 共享 */
    /* 10 */ { 0x0A, 0x06A92480u, 0x00000000u, 0x06BDDB80u, 0x00000000u, 0x00005100u, S5_SND_CFG_TBL_A + 0x14, 0x0 },  /* 20736B/0.24s */
    /* 11 */ { 0x0B, 0x06AD4780u, 0x06AD6700u, 0x06C62100u, 0x06C66100u, 0x00001F80u, S5_SND_CFG_TBL_A + 0x16, 0x1 },  /* 8064B/0.09s, 播放时跳过 sfx-hold 置位 */
    /* 12 */ { 0x0C, 0x06AF9C80u, 0x06AFBC00u, 0x06CACD00u, 0x06CB0D00u, 0x00001F80u, S5_SND_CFG_TBL_A + 0x18, 0x1 },  /* 8064B/0.09s, 同上 */
    /* 13 */ { 0x0D, 0x06B1EA80u, 0x06B20A00u, 0x06CF6B00u, 0x06CFAB00u, 0x00001F80u, S5_SND_CFG_TBL_A + 0x1A, 0x1 },  /* 8064B/0.09s, 同上 */
    /* 14 */ { 0x0E, 0x06ACB180u, 0x06ACFC80u, 0x06C4F500u, 0x06C58B00u, 0x00004B00u, S5_SND_CFG_TBL_B + 0x00, 0x1 },  /* 19200B/0.22s, 换用 cfg 家族 B */
    /* 15 */ { 0x0F, 0x06AF0680u, 0x06AF5180u, 0x06C9A100u, 0x06CA3700u, 0x00004B00u, S5_SND_CFG_TBL_B + 0x02, 0x1 },  /* 19200B/0.22s */
    /* 16 */ { 0x10, 0x06B17980u, 0x06B1B200u, 0x06CE8900u, 0x06CEFA00u, 0x00003880u, S5_SND_CFG_TBL_B + 0x04, 0x1 },  /* 14464B/0.16s */
    /* 17 */ { 0x11, 0x06AC1B80u, 0x06AC6680u, 0x06C3C900u, 0x06C45F00u, 0x00004B00u, S5_SND_CFG_TBL_B + 0x06, 0x1 },  /* 19200B/0.22s */
    /* 18 */ { 0x12, 0x06AE4A80u, 0x06AEA880u, 0x06C82900u, 0x06C8E500u, 0x00005E00u, S5_SND_CFG_TBL_B + 0x08, 0x1 },  /* 24064B/0.27s */
    /* 19 */ { 0x13, 0x06B0BD80u, 0x06B11B80u, 0x06CD1100u, 0x06CDCD00u, 0x00005E00u, S5_SND_CFG_TBL_B + 0x0A, 0x1 },  /* 24064B/0.27s */
    /* 20 */ { 0x14, 0x06AB8480u, 0x06ABD000u, 0x06C29B00u, 0x06C33200u, 0x00004B80u, S5_SND_CFG_TBL_B + 0x0C, 0x1 },  /* 19328B/0.22s, 实测证伪"快门音" */
    /* 21 */ { 0x15, 0x06AD8680u, 0x06ADE880u, 0x06C6A100u, 0x06C76500u, 0x00006200u, S5_SND_CFG_TBL_B + 0x0E, 0x1 },  /* 25088B/0.28s */
    /* 22 */ { 0x16, 0x06AFDB80u, 0x06B04C80u, 0x06CB4D00u, 0x06CC2F00u, 0x00007100u, S5_SND_CFG_TBL_B + 0x10, 0x1 },  /* 28928B/0.33s */
    /* 23 */ { 0x17, 0x06B9A280u, 0x00000000u, 0x06DEDD00u, 0x00000000u, 0x00000C00u, S5_SND_CFG_TBL_A + 0x22, 0x0 },  /* 3072B/0.03s, 最短提示音 */
    /* 24 */ { 0x18, 0x06A82500u, 0x00000000u, 0x06BBDC80u, 0x00000000u, 0x00004780u, S5_SND_CFG_TBL_A + 0x24, 0x0 },  /* 18304B, 复用 id8 采样 */
    /* 25 */ { 0x19, 0x06B9AE80u, 0x00000000u, 0x06DEF500u, 0x00000000u, 0x00004680u, S5_SND_CFG_TBL_A + 0x26, 0x1 },  /* 18048B/0.20s */
    /* 26 */ { 0x1A, 0x06B9F500u, 0x00000000u, 0x06DF8200u, 0x00000000u, 0x00019000u, S5_SND_CFG_TBL_A + 0x2C, 0x1 },  /* 102400B/1.16s, 仅次于 id7 的大槽位 */
    /* 27 */ { 0x1B, 0x06BB8500u, 0x00000000u, 0x06E2A200u, 0x00000000u, 0x00005780u, S5_SND_CFG_TBL_A + 0x2E, 0x0 },  /* 22400B/0.25s, 过滤器里与 id7 并列特判 */
};

/*
 * 配置半字表本体（0x0631ACB0 家族 dump；仅列出被 +0x18 指到的项）
 * 每项两个字节 {lo, hi}，hi ≈ lo × 1.6 —— NOTE(推测): 包络参数
 * （淡入/淡出斜率或起止音量），type==1 用 lo、type==2 用 hi。
 * 0x0631AEE0 家族同理，供 id14..22 使用。
 */
static const uint16_t s5_sound_cfg_hw_a[] = {   /* @0x0631ACB0 */
    0x0C18, /* id0  → lo=0x0C hi=0x18 */
    0x1022, /* id1  → lo=0x10 hi=0x22 */
    0x1628, /* id2  → lo=0x16 hi=0x28 */
    0x1022, /* id3  → lo=0x10 hi=0x22 */
    0x1C2E, /* (id4 指向 +0x0A) */
    0x1C2E, /* (id5) */
    0x1C2E, /* (id6) */
    0x1C28, /* (id7) → hi 特殊: 0x28 */
    0x2032, /* (id8/id9 共享) */
    0x2A3C, /* (id10) */
    0x1C2E, /* (id11) */
    0x1C2E, /* (id12) */
    0x2638, /* (id13) */
    /* +0x22..0x2E 处: 0x3244(id23) 0x283A(id24) 0x1C2E(id25) .. 0x1C2E(id26) 0x1C28(id27) */
};
static const uint16_t s5_sound_cfg_hw_b[] = {   /* @0x0631AEE0, id14..22 */
    0x1C2E, 0x1C2E, 0x2638, 0x1C2E, 0x1C2E, 0x2638, 0x1C2E, 0x1C2E, 0x2638,
};

/*
 * 运行期"双库模式"开关（FUN_0646e6a0）：*(0x08A9D624 + 0x40) == 1 时，
 * 下列 id 改读 +0x08/+0x10 列（即 A 库结束地址当"第二段起始"用 —— dump 已验证
 * id1 的 +0x08 之后紧跟真实的音频数据，该模式=播"后半段"）。NOTE(推测): 与拍摄
 * 状态结构 0x08A9D624 相关的第二采样段选择。
 */
#define S5_SND_BANK_MODE_RAM 0x08A9D624u  /* +0x40 = 双库模式标志 */

/* VA 0x06479e5e (Thumb) — 音效表读取（Ghidra: FUN_06479e5e）
 *
 * 语义：按 id/variant 查表，返回 PCM 起始 VA 与字节长度。
 *   param_1 = 音效 id（必须 < 0x1C）
 *   param_2 = 播放类型 type（来自 s5_sound_type_get()，0..3）
 *   *out_va  = PCM 起始 VA（选中的库列）
 *   *out_len = PCM 字节数（type==3 时 ×2）
 *   返回 2 = 命中；0 = id 越界（输出清零）
 *
 * 库列选择（iVar3 = 列号，字节偏移 = 4 + iVar3*4）：
 *   type 0/1/2 → +0x04（A 库）；type 3 → +0x0C（B 库）且长度 ×2；
 *   若双库模式（FUN_0646e6a0()==1）且 id ∈ {0..3, 0xB..0x16} → 列号 +1
 *   （即 A 库 +0x08 段 / B 库 +0x10 段）。
 */
uint32_t s5_sound_table_lookup(uint32_t id, int type, uint32_t *out_va, int *out_len)
{
    int col = 0;        /* 默认读 +0x04 */
    int len_mul = 1;    /* 默认长度 ×1 */

    if (type == 3) {    /* 双库播放：B 库 + 长度翻倍 */
        col = 2;
        len_mul = 2;
    }

    /* 双库模式下的"第二段"选择（s5_sound_bank_mode） */
    if (s5_sound_bank_mode() == 1) {
        switch (id) {
        case 0: case 1: case 2: case 3:
        case 0xB: case 0xC: case 0xD: case 0xE: case 0xF:
        case 0x10: case 0x11: case 0x12: case 0x13:
        case 0x14: case 0x15: case 0x16:
            col += 1;  /* A 库 → +0x08 段；B 库 → +0x10 段 */
            break;
        default:
            break;
        }
    }

    if (id < S5_SOUND_TABLE_SIZE) {
        const s5_sound_entry *e =
            (const s5_sound_entry *)(S5_SOUND_TABLE_VA + id * S5_SOUND_ENTRY_STRIDE);
        *out_va = (&e->pcm_a_va)[col];      /* 列偏移 4 + col*4 */
        *out_len = len_mul * (int)e->pcm_bytes;
        return 2;                            /* 命中（调用方不检查该值） */
    }
    *out_va = 0;
    *out_len = 0;
    return 0;                                /* id 越界 */
}

/* VA 0x0646e6a0 (Thumb) — 双库模式开关读取
 * 返回 *(0x08A9D624 + 0x40)。该结构属拍摄/系统状态模块（NOTE(推测)），
 * ==1 时表读取改用"第二采样段"列。
 */
uint32_t s5_sound_bank_mode(void)
{
    return *(volatile uint32_t *)(S5_SND_BANK_MODE_RAM + 0x40);
}

/* VA 0x06479e3c (Thumb) — 配置半字读取（Ghidra 未建函数，自反汇编重建）
 * 语义：读表项 +0x18 指向的配置半字，按 variant 取字节：
 *   variant==1 → 低字节；variant==2 → 高字节；其它（含 0）→ 0xFF。
 *   id >= 0x1C → 0xFF。调用方 s5_sound_play_one() 把结果放进 avio 请求 +0x24。
 * ⚠ 第二参数是消息的 variant 字节（= FUN_06721ce8 菜单档位偏移后的值），
 *   不是播放类型 type——反汇编 0x6479968 `mov r1, r5`（r5=param_2）实锤。
 * 表基址经字面量池 0x06479eec 引用（与 s5_sound_table_lookup 同一池）。
 */
uint32_t s5_sound_cfg_part(uint32_t id, int variant)
{
    if (id >= S5_SOUND_TABLE_SIZE)
        return 0xFF;

    {
        const s5_sound_entry *e =
            (const s5_sound_entry *)(S5_SOUND_TABLE_VA + id * S5_SOUND_ENTRY_STRIDE);
        uint16_t hw = *(const uint16_t *)e->cfg_hw_va;   /* [pc,#0xA8] → 0x06E35100 */

        if (variant == 1)
            return hw & 0xFF;        /* uxtb：低字节 */
        if (variant == 2)
            return hw >> 8;         /* 高字节 */
        return 0xFF;
    }
}
