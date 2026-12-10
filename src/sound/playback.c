/*
 * playback.c — Panasonic LUMIX DC-S5 音效播放链完整重建
 * （Ghidra 伪代码合并+清理，控制流/常量保真；中文注释，NOTE(推测)=推断）
 *
 * ── 整链（请求 → 表查找 → PCM 输出）──────────────────────────────────────
 *
 *   UI/事件层（066ce8f4 状态机、064742c8 一次性守卫 等）
 *     │  id 可能先经 s5_sound_level_offset()（操作音量菜单 → id+0/1/2）
 *     ▼
 *   s5_sound_play_request(id, variant)      【VA 0x06479b96, "AUDIO_PlaySoundLoopStart"】
 *     │  预过滤 + 置 loop 标志 → 打包消息 {type,id,variant,fg} → 队列 #17
 *     ▼                    (队列对象表 @RAM 0x08E1B94C, 槽地址 0x06F49928)
 *   s5_sound_consume()                     【VA 0x064783ea, 独立线程(栈顶 0x099D0B90)】
 *     │  msg.type==0 → s5_sound_filter() 通过 → s5_sound_play_one()
 *     │  msg.type==1 → s5_sound_cancel_handle()
 *     ▼
 *   s5_sound_play_one(id, variant)         【VA 0x0647994c】
 *     │  type = s5_sound_type_get()（RAM 0x08A94D70）
 *     │  播放模式机 →1：s5_sound_mode_transition(1)
 *     │  cfg 半字分部：s5_sound_cfg_part(id,type)
 *     │  请求A(0x28B) → s5_avio_play_init()   【"avio_audio_play_init"】
 *     │  静音电影音轨：s5_avio_playmute_set(3,1)
 *     │  ★表查找：s5_sound_table_lookup(id,type,&va,&len)（见 sound_table.c）
 *     │  id∈{1,2,3} → len ×2（双段对焦音，dump 验证后半为真实音频）
 *     │  VA→PA：s5_va_to_pa(va)（MMU 翻译，失败打印 "Radr:%p Src:%lx"）
 *     │  请求B{pa,len_eff,len,完成回调 0x06479919} → s5_avio_play_start()
 *     ▼                                      【"avio_audio_play_start"】
 *   s5_avio_submit_play(cmd, cb)           【VA 0x064c034a】
 *     │  组 0xB0B DMA 描述符{src_pa, 块大小=len, 块数=len_eff/len, fmt}
 *     │  s5_avio_channel_start(1, &desc)     【VA 0x064bd750 → 0x064cc90c 等
 *     │                                       写通道寄存器结构 0x7C140618/0x7C140844】
 *     │  外设定时器通道3（"Open_CH"）以播放时长挂完成轮询 DAT_064c02f3
 *     ▼
 *   音频 DMA/硬件通道 —— PCM 48,000 Hz / 16-bit signed LE / 单声道 由 AVIO 层送出（SP804 Timer #3 常量 0x44AA2 实证）
 *
 * ── 纠错说明 ────────────────────────────────────────────────────────────
 * 早期笔记把 FUN_06479f66 标为"播放控制"。全二进制 BL 扫描发现它有 135 个调用点
 * （0x063ba886 起的开机初始化序列以掩码 1/2/4 调用 133 次），且其操作对象是
 * ThreadX TX_THREAD（magic 'THRD' = 0x54485244）、写入的 3 位字段 +0x98 被 SMP
 * 派发器 FUN_06477f4c 当作"核排除掩码"消费 —— 它实为【线程核亲和设置】，
 * 属音效链邻近的 ThreadX-SMP 内核服务，与 PCM 播放无直接关系。本文件按真实
 * 语义重建（见文末内核服务一节），供自定义固件开发时正确取舍。
 */

#include <stdint.h>
#include <stdbool.h>

/* ═══════════════════════ 常量 / RAM 布局 ═══════════════════════ */

/* 错误码族（本模块统一的负数错误码） */
#define SND_ERR_BAD_INDEX   ((uint32_t)0xFFFFFFEEu)  /* 索引/句柄越界 */
#define SND_ERR_NULL_PARAM  ((uint32_t)0xFFFFFFEFu)  /* 空参数 / 掩码为 0 */
#define SND_ERR_ISR_CONTEXT ((uint32_t)0xFFFFFFE7u)   /* 处于不可阻塞上下文 */
#define SND_ERR_NO_OBJECT   ((uint32_t)0xFFFFFFD6u)   /* 对象不存在/未注册 */
#define SND_ERR_SET_FAILED  ((uint32_t)0xFFFFFFD7u)   /* 字段写入失败 */
#define SND_ERR_QUEUE_FULL  ((uint32_t)0xFFFFFFCEu)   /* 环形队列满 */
#define SND_OK              (0u)

/* 音效消息队列：槽地址 0x06F49928 内放队列索引（值 17）。
 * 同族槽：0x06F49920→15（AVIO burst 事件队列），0x06F49924→16，0x06F49930→21 等。
 * 队列对象表 @RAM 0x08E1B94C（索引从 1 起，表项 -1 偏移），总数计数 @0x08AA7FE0。 */
#define S5_SND_QUEUE_SLOT_VA   0x06F49928u
#define S5_SND_QUEUE_INDEX     17u
#define S5_AVIO_QUEUE_SLOT_VA  0x06F49920u   /* *(&slot)=15，burst 完成事件走这里 */
#define S5_STOP_QUEUE_SLOT_VA  0x06F49930u   /* *(&slot)=21，avio 层停止消息 */

/* 消息布局（u32，小端字节序自低到高） */
typedef union {
    uint32_t raw;
    struct { uint8_t type; uint8_t id; uint8_t variant; uint8_t fg; } b;
} s5_snd_msg;
#define SND_MSG_PLAY    0   /* 播放请求 */
#define SND_MSG_CANCEL  1   /* 取消/停止 */

/* 音效运行态结构 @RAM 0x08A95004（字段由各函数读写位置拼合） */
typedef struct {
    uint8_t  busy;          /* +0x00 由 06479b58 读取（NOTE(推测): 播放占用） */
    uint8_t  playing;       /* +0x01 完成回调置 1，cancel_finisher 清 0 */
    uint8_t  loop_ongoing;  /* +0x02 play_request 置 1；本 id burst 结束时清 0 */
    uint8_t  variant;       /* +0x03 repeat_set 写入 */
    uint32_t cur_id;        /* +0x04 play_one 写入当前 id；filter/cancel 读 */
    uint32_t loop_id;       /* +0x08 play_request 写入；loop_clear 比较 */
    uint32_t repeat_id;      /* +0x0C repeat_set 写入；=0x1C 表示无 */
    uint32_t repeat_flag;   /* +0x10 repeat_tick 播完一轮清 0 */
    uint32_t repeat_win_a;  /* +0x14 repeat_set: 参数3/10 */
    uint32_t repeat_ctr;    /* +0x18 repeat_set: 参数4/10；tick 递减到 0 触发重播 */
} s5_snd_state;
#define S5_SND_STATE_RAM  ((s5_snd_state *)0x08A95004u)

/* 播放模式机状态 @RAM 0x08A95020（"AUDIO_PLAY_MODE %d to %d"） */
typedef struct {
    uint8_t  inhibit;       /* +0x00 mode_transition 检查（非 0 时模式 1/2 有特判） */
    uint8_t  fg_flag;       /* +0x01 消费循环按消息 fg 字节写入（UI 前台来源标志） */
    uint8_t  _pad[2];
    uint32_t mode;          /* +0x04 当前播放模式（mode_get 读取） */
    uint32_t state;         /* +0x08 当前状态 1/2/3（state_get 读取） */
} s5_snd_mode_state;
#define S5_SND_MODE_RAM     ((s5_snd_mode_state *)0x08A95020u)
/* 模式转移表 @VA 0x06E354C8（紧跟音效表后 0x8 字节），每模式一行 0x30B，
 * 每项 8B {u8 enabled; u32 cb}：mode0 行全开 cb=0x0647AAE9/0x0647AB0F；
 * mode2→1 的 cb = 0x064A5D95（即 s5_avio_play_stop+1）——模式切换自动停播。 */
#define S5_SND_XMODE_TBL_VA 0x06E354C8u

/* 播放类型 type（0..3）存放处 @RAM 0x08A94D70 */
#define S5_SND_TYPE_RAM     (*(volatile uint32_t *)0x08A94D70u)

/* avio 播放上下文 @RAM 0x08B4F350（play_init 把请求 A 拷贝进来，0x28B） */
typedef struct {
    uint32_t type;          /* +0x00 */
    uint32_t _r0;           /* +0x04 */
    uint32_t w8;            /* +0x08 byte0=1 byte1=2（声道/格式） */
    uint32_t w12;           /* +0x0C byte0=0 byte1=1 */
    uint32_t w16;           /* +0x10 =1 */
    uint32_t _r14;          /* +0x14 非 0 时改用 +0x1C/+0x20 覆盖 type/后项 */
    uint32_t _r18;          /* +0x18 */
    uint32_t type2;         /* +0x1C =type（覆盖候选） */
    uint32_t _r20;          /* +0x20 */
    uint32_t cfg_part;      /* +0x24 = s5_sound_cfg_part() 结果 */
} s5_avio_ctx;
#define S5_AVIO_CTX_RAM     ((volatile s5_avio_ctx *)0x08B4F350u)
#define S5_AVIO_CTX_TAIL    (*(volatile uint32_t *)0x08A94FD8u)  /* play_init 存尾值 */

/* 拍摄/系统状态结构（属其它模块，本链只读）
 * 0x08A9D624: +0x40 双库模式（s5_sound_bank_mode），+0x4C 抑制态（==3 拦截图 2） */
/* 0x08A94D74: +0x08 全局抑制标志（s5_sound_flag_inhibit），+0x09 fg 来源字节，
 *             +0x1C FUN_06478718 的兜底值（NOTE(推测): 拍摄态音量/等级） */
#define S5_SND_FLAG_RAM     0x08A94D74u   /* 结构基址（按 +N 字节偏移访问） */
/* 0x08A9D952: 电影/录像状态结构（FUN_0659864a 读 +0x1E，FUN_06478718 读 +0x22） */

/* 协调保持标志结构 @RAM 0x08A93978：s5_coord_hold_set 维护 byte(+2) 位图、
 * u16(+6) 与阈值比较。播放期间置位 bit1（id 11..13 除外），完成回调清零。 */
#define S5_SND_COORD_RAM    0x08A93978u   /* 结构基址 */

/* 操作音量菜单等级 @RAM 0x090C9408 + 0xF3（0/1/2 → id 偏移 0/1/2） */
#define S5_SND_LEVEL_RAM    0x090C9408u   /* 结构基址 */

/* 播放时长换算常量（s5_avio_submit_play 内，按 (type==3, sub) 四选一）
 * ticks = len_eff × const × 2 / 2000；48k 档恰为 48000/256 与 48000/512
 * （NOTE(推测): 外设定时器通道 3 的分频 tick） */
#define SND_RATE_MOVIE_SUB   0x0002DC6Cu  /* 187500 */
#define SND_RATE_NORM_SUB    0x00044AA2u  /* 280098 */
#define SND_RATE_MOVIE      0x00016E36u  /*  93750 */
#define SND_RATE_NORM       0x00022551u  /* 140049 */

/* 外设寄存器结构（AVIO 音频通道，物理地址形态 0x7C14xxxx —— DSP/音频子系统侧） */
#define S5_AVIO_CH_REG_A    (*(volatile uint32_t *)0x7C140618u) /* 通道命令块 */
#define S5_AVIO_CH_REG_B    (*(volatile uint32_t *)0x7C140844u)
#define S5_AVIO_CH_EN       (*(volatile uint32_t *)0x7C140600u) /* +0x14/+0x2C 忙标志 */

/* 音效表项数（与 sound_table.c 的 S5_SOUND_TABLE_SIZE 一致；过滤器硬门 <0x1C） */
#define S5_SOUND_TABLE_SIZE 28

/* ── 前置声明（本文件跨节互调 / 跨文件引用，定义见后文或 sound_table.c） ── */
extern uint32_t s5_sound_table_lookup(uint32_t id, int type,
                                      uint32_t *out_va, int *out_len); /* sound_table.c VA 0x06479e5e */
extern uint32_t s5_sound_cfg_part(uint32_t id, int variant);            /* sound_table.c VA 0x06479e3c */
extern uint32_t s5_sound_inhibit_state(void);              /* VA 0x0646e6a8: *(0x08A9D624+0x4C) */
extern uint32_t s5_queue_send(int queue_idx, uint32_t msg);           /* VA 0x0657b7f4 */
extern uint32_t s5_queue_receive(int queue_idx, uint32_t *msg_out);   /* VA 0x066ee184 */
extern uint32_t s5_krn_crit_enter(void);                    /* VA 0x068f8cb4 */
extern void     s5_krn_crit_leave(uint32_t saved_i);        /* VA 0x068f8d44 */
extern uint32_t s5_krn_in_isr(void);                        /* VA 0x068f8db8 */
extern uint32_t s5_thread_get(int idx);                     /* VA 0x065084ba */
extern int      s5_thread_check(uint32_t tcb);              /* VA 0x06508492 */
extern uint32_t s5_thread_current(void);                    /* VA 0x068f8de4 */
extern uint32_t s5_thread_affinity_field_set(uint32_t tcb,
                                             uint32_t mask3);           /* VA 0x0644dcb8 */
int      s5_sound_filter(uint32_t id, int variant, int fg); /* VA 0x06479a40 */
void     s5_sound_cancel_handle(void);                     /* VA 0x06479ace */
int      s5_sound_play_one(uint8_t id, uint8_t variant);    /* VA 0x0647994c */
uint32_t s5_sound_mode_get(void);                           /* VA 0x0647ab38 */
uint32_t s5_sound_state_get(void);                          /* VA 0x0647ac24 */
void     s5_snd_mode_set_fg(uint8_t v);                     /* VA 0x0647ab44 */
int      s5_sound_mode_transition(int new_mode);            /* VA 0x0647ab4a */
void     s5_avio_play_init(void *reqA);                     /* VA 0x064a5c76 */
void     s5_avio_play_start(void *reqB);                    /* VA 0x064a5d18 */
uint32_t s5_avio_play_stop(void);                           /* VA 0x064a5d94 */
uint32_t s5_va_to_pa(uint32_t va);                          /* VA 0x64a1f88 */
void     s5_coord_hold_set(uint32_t bit, uint32_t val);     /* VA 0x0671d358 */
extern uint32_t s5_lock_audio_enter(void);
extern void     s5_lock_audio_leave(int id, int prev);
extern void     s5_bzero(void *p, uint32_t n);
extern void     s5_trace_call2(int lvl, const char *tag);

/* 本文件内定义、但先被调用的函数 */
uint8_t  s5_sound_flag_inhibit(void);                        /* VA 0x0647875c */
int      s5_sound_mode_inhibit(void);                        /* VA 0x06478620 */
uint32_t s5_sound_movie_state(void);                          /* VA 0x0659864a */
void     s5_sound_cancel_finish(void);                       /* VA 0x0647c450 */
uint32_t s5_avio_playmute_set(int type, uint32_t on);        /* VA 0x064a55e0 */
void     s5_avio_post_stop_msg(uint8_t a, uint8_t b);        /* VA 0x0649e772 */
uint32_t s5_avio_submit_play(void *cmd, uint32_t done_cb);  /* VA 0x064c034a */
uint32_t s5_avio_channel_start(int chan, void *desc);        /* VA 0x064bd750 */

/* 底层小工具 / 邻近模块函数（签名与文末 extern 块一致） */
extern uint32_t s5_queue_send_from_isr(uint32_t q, uint32_t msg);
extern void     s5_avio_ctx_config_step(void *reqA);
extern void     s5_avio_post_mute_state(uint32_t a, uint32_t b);
extern void     s5_avio_set_done_cb(uint32_t cb);
extern void     s5_avio_done_poll(void);
extern void     s5_avio_codec_epilogue(int a, int b);
extern int      s5_avio_chan_busy(int chan);
extern void     s5_avio_chan_mark_busy(int chan);
extern void     s5_avio_ch_program(const void *p);
extern void     s5_avio_ch_program2(const void *p);
extern void     s5_avio_ch_enable(const uint8_t *p);
extern void     s5_avio_ch_enable2(const uint8_t *p);
extern void     s5_avio_outsel(uint32_t v);
extern void     s5_peri_timer_open(int ch);
extern void     s5_peri_timer_arm(int ch, uint32_t ticks, void *poll);
extern void     s5_peri_timer_channel_cfg(int ch, uint32_t a, uint32_t b);
extern void     s5_peri_timer_flush(int ch);
extern void     s5_thread_deliver(uint32_t tcb, uint32_t msg);
extern void     s5_thread_block_on_queue(uint32_t tcb, uint32_t obj,
                                         int qidx, uint32_t *out);
extern void     s5_thread_wake(uint32_t tcb);
extern void     s5_krn_reschedule(void);
extern uint32_t s5_thread_current_slot_value(uint32_t cpu);
extern uint32_t s5_mmu_translate_a(uint32_t va, uint32_t *out);
extern uint32_t s5_mmu_translate_b(uint32_t va, uint32_t *out);
extern void     s5_dbg_print(const char *fmt, ...);
extern uint32_t s5_mpidr(void);
extern uint32_t s5_primask_save(void);
extern void     s5_primask_restore(uint32_t f);
extern int      s5_strex_try_set(volatile uint32_t *p);
extern void     s5_dmb(void);
extern void     s5_sev(void);
extern void     s5_memcpy(void *d, const void *s, uint32_t n);
extern void     s5_sleep_ms(uint32_t ms);

/* ═══════════════════════ 请求端（UI → 队列） ═══════════════════════ */

/* VA 0x06721ce8 (Thumb) — 操作音等级 → id 偏移（Ghidra: FUN_06721ce8）
 * 相机"操作音/对焦音"菜单等级存于 0x090C9408+0xF3：等级 1 → id+1，等级 2 → id+2。
 * 即同一动作的音效在表内以相邻 id 成组（如对焦音 1/2/3 = 低/中/高档）。 */
int s5_sound_level_offset(int id)
{
    uint8_t level = *(volatile uint8_t *)(S5_SND_LEVEL_RAM + 0xF3);
    if (level == 1)
        return id + 1;
    if (level == 2)
        return id + 2;
    return id;
}

/* VA 0x06478786 — fg 来源字节：*(0x08A94D74+9)，随消息第 3 字节
 * 传递，最终写入播放模式机 +0x01（"UI 前台请求"标志），并参与电影态门控。 */
static uint8_t s5_sound_fg_flag(void)            /* VA 0x06478786 */
{
    return *(volatile uint8_t *)(S5_SND_FLAG_RAM + 9);
}

/* VA 0x064783b0 (Thumb) — 播放消息投递（Ghidra 未建函数，自反汇编重建）
 * 打包 {type=0, id, variant, fg=s5_sound_fg_flag()} → 队列 #17。 */
uint32_t s5_sound_post_play_msg(uint8_t id, uint8_t variant)
{
    s5_snd_msg m;
    m.b.type = SND_MSG_PLAY;
    m.b.id = id;
    m.b.variant = variant;
    m.b.fg = s5_sound_fg_flag();
    return s5_queue_send(*(volatile uint32_t *)S5_SND_QUEUE_SLOT_VA, m.raw);
}

/* VA 0x064783da (Thumb) — 取消消息投递：{type=1,0,0,0} → 队列 #17
 * （经 0x64bcfc6 小包装：先 FUN_065477bc 检查 ISR 上下文再发）。 */
uint32_t s5_sound_post_cancel_msg(void)
{
    return s5_queue_send(*(volatile uint32_t *)S5_SND_QUEUE_SLOT_VA, 0x00000001u);
}

/* VA 0x06479b96 (Thumb) — 公开播放请求 API（Ghidra: FUN_06479b96）
 * 固件内日志名实锤："AUDIO_PlaySoundLoopStart"（@0x06479d44 字符串）。
 * 流程：先过一遍 filter（拒绝即返回 1）→ 置 loop 标志/记录 id → 发队列 #17。
 * 调用方：0x064742c8（一次性守卫包装：仅首次放行）、0x066ce912 / 0x066cebde
 * （相机状态→声音事件机，id 经 s5_sound_level_offset 映射）等。 */
uint32_t s5_sound_play_request(uint8_t id, uint8_t variant)
{
    uint32_t lock;
    uint8_t  fg = s5_sound_fg_flag();

    if (s5_sound_filter(id, variant, fg) == 0)
        return 1;                                /* 被过滤：直接拒绝 */

    lock = s5_lock_audio_enter();                /* VA 0x0668076c(0)：自旋锁 #0 进入 */
    S5_SND_STATE_RAM->loop_ongoing = 1;
    S5_SND_STATE_RAM->loop_id = id;
    s5_lock_audio_leave(0, lock != 0);           /* VA 0x066807e4(0) */

    {
        s5_snd_msg m;
        m.b.type = SND_MSG_PLAY;
        m.b.id = id;
        m.b.variant = variant;
        m.b.fg = s5_sound_fg_flag();
        return s5_queue_send(*(volatile uint32_t *)S5_SND_QUEUE_SLOT_VA, m.raw);
    }
}

/* ═══════════════════════ 消费线程（队列 → 过滤 → 播放） ═══════════════════════ */

/* VA 0x064783ea (Thumb) — 音效消费循环（Ghidra 未建函数，自反汇编重建）
 * 独立线程：注册于线程表 @0x063b0a04（entry=0x064783EB, 栈顶 0x099D0B90），
 * 循环收队列 #17 消息：
 *   type==0 → filter → 通过则 s5_sound_play_one(id, variant)
 *   type==1 → s5_sound_cancel_handle()
 * 0x64783fa..0x6478408 处有一组被 NOP 掉的调试 trace（magic "AUID"@0x06478480，
 * 参数 1,"AUID",msg.type,id,variant + nop.w）——发布版固件把该调用抹成了 NOP。 */
void s5_sound_consume(void)
{
    for (;;) {
        s5_snd_msg m;
        uint32_t  raw_out;

        s5_queue_receive(*(volatile uint32_t *)S5_SND_QUEUE_SLOT_VA, &raw_out);
        m.raw = raw_out;

        if (m.b.type == SND_MSG_CANCEL) {
            s5_sound_cancel_handle();
            continue;
        }
        if (m.b.type != SND_MSG_PLAY)
            continue;

        /* 先把"前台来源"标志写进播放模式机（0/1），再过滤 */
        s5_snd_mode_set_fg(m.b.fg ? 1 : 0);
        if (s5_sound_filter(m.b.id, m.b.variant, m.b.fg ? 1 : 0) == 0)
            continue;

        s5_sound_play_one(m.b.id, m.b.variant);
    }
}

/* VA 0x06479a40 (Thumb) — 播放前置过滤器（Ghidra: FUN_06479a40）
 * 返回 1 = 放行，0 = 拦截。规则（与反编译逐条对应）：
 *   ① id >= 0x1C（28 项硬门）→ 0；
 *   ② 全局抑制标志（0x08A94D74+8）非 0 → 0；
 *   ③ 拍摄抑制态（FUN_0646e6a8()==3）→ 0；
 *   ④ id==7 且状态机 state==1：仅置"挂起"标志 busy=1 并拦截（推迟到状态离开再放）；
 *   ⑤ 其它 id：state==1（录像中）且电影态 !=3 且非前台请求(fg==0) → 0；
 *   ⑥ 模式机当前 id 为 7 或 27 时，模式 1 下拒绝后续新音效（提示音独占）；
 *   ⑦ variant==0 → 0；
 *   ⑧ 模式 2 只放行 id 7。 */
int s5_sound_filter(uint32_t id, int variant, int fg)
{
    volatile uint8_t *state_ram = (volatile uint8_t *)S5_SND_STATE_RAM;

    if (id >= S5_SOUND_TABLE_SIZE)
        return 0;
    if (s5_sound_flag_inhibit() != 0)      /* VA 0x0647875c: *(0x08A94D74+8) */
        return 0;
    if (s5_sound_mode_inhibit() != 0)      /* VA 0x06478620: FUN_0646e6a8()==3 */
        return 0;

    if (id == 7) {
        if (s5_sound_state_get() == 1) {   /* 录像/回放态 1：id7 挂起 */
            *state_ram = 1;                /* DAT_06479cb8 指向的结构首字节置 1 */
            return 0;
        }
    } else {
        /* 非 id7：录像态 + 电影态!=3 + 非前台 → 静音拒绝 */
        if (s5_sound_state_get() == 1 &&
            s5_sound_movie_state() != 3 && fg == 0)
            return 0;
    }

    {
        uint32_t mode = s5_sound_mode_get();          /* VA 0x0647ab38 */
        uint32_t last = S5_SND_STATE_RAM->cur_id;     /* play_one 写入的当前 id */

        if (((mode != 1) || (last != 7 && last != 0x1B)) &&
            (variant != 0) &&
            (mode != 2 || id == 7))
            return 1;
    }
    return 0;
}

/* 抑制条件读取（过滤器 ②③） */
uint8_t s5_sound_flag_inhibit(void)        /* VA 0x0647875c */
{
    return *(volatile uint8_t *)(S5_SND_FLAG_RAM + 8);
}
int s5_sound_mode_inhibit(void)            /* VA 0x06478620 */
{
    return s5_sound_inhibit_state() == 3;  /* VA 0x0646e6a8: *(0x08A9D624+0x4C) */
}
uint32_t s5_sound_movie_state(void)        /* VA 0x0659864a: *(0x08A9D952+0x1E) */
{
    return *(volatile uint32_t *)(0x08A9D952u + 0x1E);
}

/* ═══════════════════════ 播放模式机（AUDIO_PLAY_MODE） ═══════════════════════ */

/* VA 0x0647ab38 — 当前播放模式：*(0x08A95020+4) */
uint32_t s5_sound_mode_get(void)  { return S5_SND_MODE_RAM->mode; }
/* VA 0x0647ac24 — 当前状态（1=录像/回放,2,3）：*(0x08A95020+8) */
uint32_t s5_sound_state_get(void) { return S5_SND_MODE_RAM->state; }
/* VA 0x0647ab44 — 前台来源标志写入：*(0x08A95020+1) = 0/1 */
void s5_snd_mode_set_fg(uint8_t v) { S5_SND_MODE_RAM->fg_flag = v; }

/* VA 0x0647ab4a — 播放模式切换（Ghidra: FUN_0647ab4a）
 * 查转移表 0x06E354C8 + 旧模式×0x30 + 新模式×8：
 *   项未启用（首字节 0）→ 返回 0（切换被拒，播放包装器据此中止）；
 *   启用 → 写新模式，若项带回调则调用 cb(2, "AUDIO_PLAY_MODE %d to %d", 旧, 新)。
 * 附加门：旧模式 ∈{1,2} 且 inhibit==0 且新==1 且 fg_flag==0 → 直接返回 0
 * （非前台请求不得在模式 1/2 下切入模式 1）。返回 1 = 切换成功。 */
int s5_sound_mode_transition(int new_mode)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_MODE_RAM;
    const struct { uint8_t en; uint32_t cb; } *ent;
    uint32_t old_mode;
    int      lock, ok = 0;

    s5_trace_call2(1, "audio_state_change_play_mode");/* 调试 trace veneer（见文末注） */

    if (((S5_SND_MODE_RAM->state == 1) || (S5_SND_MODE_RAM->state == 2)) &&
        (st[0] == 0) && (new_mode == 1 && st[1] == 0)) {
        return 0;                    /* 非前台在 1/2 态切 1 → 拒绝 */
    }

    lock = s5_lock_audio_enter();
    old_mode = S5_SND_MODE_RAM->mode;
    ent = (const void *)(S5_SND_XMODE_TBL_VA + old_mode * 0x30 + new_mode * 8);
    if (ent->en == 0) {
        ok = 0;
    } else {
        S5_SND_MODE_RAM->mode = new_mode;
        if (ent->cb != 0)
            ((void (*)(int, const char *, uint32_t, uint32_t))ent->cb)
                (2, "AUDIO_PLAY_MODE %d to %d", old_mode, new_mode);
        ok = 1;
    }
    s5_lock_audio_leave(0, lock != 0);
    return ok;
}

/* VA 0x0647c5fa — 播放类型 type 读取：*(0x08A94D70)，0..3。
 * type 决定表读取用哪一列（见 sound_table.c）与配置半字取哪个字节。 */
uint32_t s5_sound_type_get(void)  { return S5_SND_TYPE_RAM; }
/* VA 0x0647c5f4 — 播放类型写入（avio play_init 末尾回写本次 type） */
void s5_sound_type_set(uint32_t t) { S5_SND_TYPE_RAM = t; }

/* VA 0x0671d358 — 协调保持位图（Ghidra: FUN_0671d358）
 * bit = 1<<(param_1&7)，写 0x08A93978+2 的字节位图：
 *   val==0 → 清位；val==0xFFFF → 置位；否则与 u16(+6) 取 min 式更新。
 * 播放包装器对 id∉{11,12,13} 置 bit1，完成回调清 bit1（"提示音占用"保持）。 */
void s5_coord_hold_set(uint32_t bit, uint32_t val)
{
    uint8_t b = (uint8_t)(1u << (bit & 7));
    volatile uint8_t *flags = (volatile uint8_t *)(S5_SND_COORD_RAM + 2);

    if (val == 0)
        *flags &= (uint8_t)~b;
    else if (val == 0xFFFF)
        *flags |= b;
    else if (*(volatile uint16_t *)(S5_SND_COORD_RAM + 6) <= val)
        *(volatile uint16_t *)(S5_SND_COORD_RAM + 6) = (uint16_t)val;
}

/* ═══════════════════════ 播放执行（核心） ═══════════════════════ */

/* VA 0x0647994c (Thumb) — 播放包装器（Ghidra 未建函数，自反汇编重建）
 * 消费循环对每条通过过滤的播放消息调用本函数。 */
int s5_sound_play_one(uint8_t id, uint8_t variant)
{
    uint32_t type = s5_sound_type_get();       /* 0x6479954: bl 0x647c5fa */
    uint32_t cfg_part;
    uint32_t sample_va;
    int      len;
    uint32_t lock;

    /* 0x647995a: 把 id 存入运行态 +0x04（filter 的"当前 id"、cancel 用） */
    S5_SND_STATE_RAM->cur_id = id;

    /* 0x647995e: 播放模式机 → 模式 1；切换被拒则整体放弃 */
    if (s5_sound_mode_transition(1) == 0)
        return 0;

    /* 0x647996c: 配置半字分部 —— ⚠ 第二参数是 variant（0x6479968 `mov r1,r5`），
     * variant==1 → 低字节 / ==2 → 高字节 / 其它 → 0xFF */
    cfg_part = s5_sound_cfg_part(id, variant);

    /* 0x6479972: id∉{11,12,13} 时置"提示音占用"保持位（完成回调清零） */
    if ((uint32_t)(id - 0xB) >= 3)
        s5_coord_hold_set(1, 0xFFFF);

    /* ── 请求 A（0x28B，字段为反汇编中的立即数；先 bzero 再按立即数填）── */
    {
        struct {
            uint32_t type;      /* +0x00 */
            uint32_t zero4;     /* +0x04 =0 */
            uint8_t  b08, b09;  /* +0x08 =1, +0x09 =2 */
            uint8_t  b0a, b0b;  /* +0x0A =0, +0x0B =0 */
            uint8_t  b0c, b0d;  /* +0x0C =0, +0x0D =1 */
            uint8_t  b0e, b0f;  /* +0x0E =0, +0x0F =0 */
            uint32_t one10;     /* +0x10 =1 */
            uint32_t zero14;    /* +0x14 =0 */
            uint32_t zero18;    /* +0x18 =0 */
            uint32_t type1c;    /* +0x1C =type */
            uint32_t zero20;    /* +0x20 =0 */
            uint32_t cfg24;     /* +0x24 =cfg_part */
        } reqA;

        s5_bzero(&reqA, sizeof(reqA));     /* 0x6479884: bzero(sp,0x28) */
        reqA.type = type;  reqA.zero4 = 0;
        reqA.b08 = 1;      reqA.b09 = 2;
        reqA.b0a = 0;      reqA.b0b = 0;
        reqA.b0c = 0;      reqA.b0d = 1;
        reqA.b0e = 0;      reqA.b0f = 0;
        reqA.one10 = 1;    reqA.zero14 = 0;
        reqA.zero18 = 0;   reqA.type1c = type;
        reqA.zero20 = 0;   reqA.cfg24 = cfg_part;

        lock = s5_lock_audio_enter();
        s5_lock_audio_leave(0, lock != 0);

        s5_avio_play_init(&reqA);           /* 0x64799da: "avio_audio_play_init" */
        s5_avio_playmute_set(3, 1);         /* 0x64799e0: 播放时压低其它音轨 */
    }

    /* ── 表查找（★整链核心）── */
    s5_sound_table_lookup(id, type, &sample_va, &len);   /* 0x64799ee */

    /* ── 请求 B：{PA, len_eff, len, 完成回调} ──
     * id 1/2/3 长度强制 ×2（对焦音为"双段"波形：A 库后半紧跟其后，
     * dump 已验证 0x06AA6A00..0x06AAA280 区段含真实音频，峰值约 2695/32767） */
    {
        uint32_t len_eff = (id == 1 || id == 2 || id == 3) ? len << 1 : len;
        struct {
            uint32_t pa;        /* VA→PA 翻译结果 */
            uint32_t len_eff;
            uint32_t len;
            uint32_t done_cb;   /* 0x06479919 = s5_sound_finished_cb|1 (Thumb) */
        } reqB;

        s5_bzero(&reqB, sizeof(reqB));
        lock = s5_lock_audio_enter();
        reqB.done_cb = 0x06479919u;
        reqB.pa = s5_va_to_pa(sample_va);   /* 0x64799a14: bl 0x64a1f88 */
        reqB.len_eff = len_eff;
        reqB.len = len;
        s5_lock_audio_leave(0, lock != 0);

        s5_avio_play_start(&reqB);          /* 0x64799a38: "avio_audio_play_start" */
    }
    return 0;
}

/* VA 0x06479918 (Thumb) — 播放完成回调（请求 B 带给 avio 层，翻译为 cb 指针
 * 0x06479919）。若"跳过"标志(+0x02)未置：标 playing、发取消消息复位引擎、
 * 清协调保持位 bit1，再走 cancel_finisher。 */
void s5_sound_finished_cb(void)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_STATE_RAM;

    s5_trace_call2(2, "AVIO_AUDIO_NotifyBurstFinish");   /* NOP trace veneer */

    if (st[2] != 0)                          /* +0x02 非 0：跳过（保持循环音） */
        return;

    st[1] = 1;                               /* playing = 1 */
    s5_sound_post_cancel_msg();              /* 0x6479936: bl 0x64783da */
    s5_coord_hold_set(1, 0);                 /* 0x647993e: bl 0x671d358(1,0) */
    s5_sound_cancel_finish();               /* 0x6479946: 尾跳 0x647c450 */
}

/* VA 0x0647c450 (Thumb) — 取消收尾（自反汇编重建）
 * 清 playing(+0x01)；若当前 id 槽(+0x04)非 0，再向队列 #15 投递 type=1 消息
 * （0x06F49920 槽=AVIO burst 事件队列），确保引擎侧状态机复位。 */
void s5_sound_cancel_finish(void)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_STATE_RAM;

    st[1] = 0;                               /* playing = 0 */
    if (S5_SND_STATE_RAM->cur_id != 0)
        s5_queue_send(*(volatile uint32_t *)S5_AVIO_QUEUE_SLOT_VA, 0x00000001u);
}

/* VA 0x06479ace (Thumb) — 取消消息处理（消费循环 type==1 分支）
 * 条件：playing(+0x01) 非 0 且播放模式==1；否则忽略。
 * 动作：avio 停止 → playing 清 0 → 播放模式机切回 0（0x0647ab4a 尾调用）。 */
void s5_sound_cancel_handle(void)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_STATE_RAM;

    s5_trace_call2(1, "AUDIO_NotifyCancel"); /* NOP trace veneer（参数仅供识别） */

    if (st[1] == 0)
        return;
    if (s5_sound_mode_get() != 1)
        return;

    s5_avio_play_stop();                     /* 0x6479ae8: bl 0x64a5d94 */
    st[1] = 0;
    s5_sound_mode_transition(0);             /* 0x6479af4: 尾跳 0x647ab4a(0) */
}

/* ═══════════════════════ 循环 / 重播机制 ═══════════════════════ */

/* VA 0x06479c56 (Thumb) — 重播窗口设置（自反汇编重建）
 * 记录 id/variant 与两个计数窗口（除以 10 后存 +0x14/+0x18），配合
 * s5_sound_repeat_tick() 实现"窗口内自动重播同一音效"。
 * NOTE(推测): 周期任务（0x0647e922 一带）按节拍调用 repeat_tick。 */
void s5_sound_repeat_set(uint8_t id, uint8_t variant, int win_a, int win_b)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_STATE_RAM;

    st[3] = variant;                          /* *(state+3) */
    S5_SND_STATE_RAM->repeat_id = id;         /* *(state+0x0C) */
    S5_SND_STATE_RAM->repeat_win_a = (uint32_t)win_a / 10;
    S5_SND_STATE_RAM->repeat_ctr    = (uint32_t)win_b / 10;
}

/* VA 0x06479c22 (Thumb) — 重播节拍（自反汇编重建；调用点 0x0647e922）
 * 当前 id != 0x1C（有活动音效）且计数 +0x18 减到 0 时：
 * 以记录的 id/variant 重发播放消息（0x64783b0），并清 +0x10。 */
void s5_sound_repeat_tick(void)
{
    volatile uint8_t *st = (volatile uint8_t *)S5_SND_STATE_RAM;

    if (S5_SND_STATE_RAM->repeat_id == 0x1C)  /* 无活动音效 */
        return;

    if ((int32_t)S5_SND_STATE_RAM->repeat_ctr < 1)
        return;

    S5_SND_STATE_RAM->repeat_ctr--;
    if (S5_SND_STATE_RAM->repeat_ctr == 0) {
        s5_sound_post_play_msg((uint8_t)S5_SND_STATE_RAM->repeat_id, st[3]);
        S5_SND_STATE_RAM->repeat_flag = 0;
    }
}

/* VA 0x06479c8a (Thumb) — 活动音效清除：*(state+0x0C) = 0x1C（无音效）
 * （调用点 0x06474126 一带，配合 0x064742c8 的一次性守卫使用）。 */
void s5_sound_active_clear(void)
{
    S5_SND_STATE_RAM->repeat_id = 0x1C;
}

/* VA 0x06479bec (Thumb) — 循环标志清除（burst 完成通知路径调用）
 * 若结束的 burst id == 记录的 loop_id(+0x08) → 清 loop_ongoing(+0x02)。 */
void s5_sound_loop_clear(uint8_t id)
{
    uint32_t lock = s5_lock_audio_enter();

    if (S5_SND_STATE_RAM->loop_id == id)
        ((volatile uint8_t *)S5_SND_STATE_RAM)[2] = 0;

    s5_lock_audio_leave(0, lock != 0);
}

/* VA 0x06479b66 (Thumb) — burst 完成通知（"AVIO_AUDIO_NotifyBurstFinish"）
 * 播放模式==0 且状态机 !=1 时，向队列 #15 发 {type=1,0x14} 消息
 * （SOUND_TABLE.md 观察到的 0x14 路由消息即此）。调用方 0x066ce9de / 0x06720e1a。 */
void s5_sound_burst_finish_notify(void)
{
    if (s5_sound_mode_get() == 0 && s5_sound_state_get() != 1) {
        s5_snd_msg m;
        m.raw = 0;
        m.b.type = SND_MSG_CANCEL;
        m.b.id = 0x14;
        s5_queue_send(*(volatile uint32_t *)S5_AVIO_QUEUE_SLOT_VA, m.raw);
    }
}

/* ═══════════════════════ AVIO 音频层（提交 / 停止） ═══════════════════════ */

/* VA 0x064a5c76 — avio 播放初始化（Ghidra: FUN_064a5c76，日志串
 * "avio_audio_play_init" @0x064a5f0c）。拷贝请求 A(0x28B) 到 0x08B4F350，
 * 随后配置 avio 流（FUN_0649e89c/FUN_0649e840/FUN_064a5b48/FUN_064a5bd2/
 * FUN_064c0224），最后 s5_sound_type_set(req->type)。 */
void s5_avio_play_init(void *reqA)
{
    uint32_t lock = s5_lock_audio_enter();

    s5_memcpy((void *)S5_AVIO_CTX_RAM, reqA, 0x28);
    s5_lock_audio_leave(0, lock != 0);

    /* 逐级下发（参数取自请求 A 的槽位；深挖到 avio 流配置层为止）：
     *   FUN_0649e89c(req[+9]=2)          — 流类型
     *   FUN_0649e840(req[0]=type, 0)     — 通道/句柄配置
     *   FUN_064a5b48 → FUN_0649e85a      — 参数对装配
     *   FUN_064a5bd2(type,0,req[5],0,FUN_06478718(),req[8],req[6],0,req[+2],1,out)
     *   FUN_064c0224(out)                — 组 0x70B 路径描述 → FUN_064bd61c(2,..)
     */
    s5_avio_ctx_config_step(reqA);

    /* 原伪代码 *DAT_064a5f2c = local_4c：Ghidra 已丢失 local_4c 的赋值来源
     * （疑为 FUN_064a5b48 装配产物之一，NOTE(推测): 本次配置尾值/音量码）。
     * 本函数确定的可观测末动作是回写播放类型 type。 */
    s5_sound_type_set(((s5_avio_ctx *)reqA)->type);
}

/* VA 0x064a5d18 — avio 播放启动（日志串 "avio_audio_play_start" @0x064a5f30）
 * 从 0x08B4F350 上下文取 type 与 fmt，拼 9 字命令（见下方 cmd 结构），
 * 经 s5_avio_submit_play() 下发；末尾 FUN_0649e772(ctx[+3], ctx[+0xD])
 * 向队列 #21 发停止通知消息。 */
void s5_avio_play_start(void *reqB)
{
    struct {
        uint32_t is_movie;        /* cmd[0] = (ctx->type == 3)（0x647c600） */
        uint32_t sub;             /* cmd[1] = (ctx->w18==0||1) ? ctx->w18 : 0 */
        uint32_t pa;              /* cmd[2] = reqB->pa */
        uint32_t len_eff;         /* cmd[3] = reqB->len_eff */
        uint32_t len;             /* cmd[4] = reqB->len */
        uint16_t fmt;             /* cmd[5] = ctx 字节 +8（=1 → 2/1=2 倍时长） */
        uint32_t one;             /* cmd[6] = 1（决定 DMA 描述符布局 B） */
        uint32_t tail;            /* cmd[7] = ctx 字节 +0x0B */
        uint32_t vol_tail;        /* cmd[8] = 0x08A94FD8 当前值 */
    } cmd;

    cmd.is_movie = (S5_AVIO_CTX_RAM->type == 3) ? 1 : 0;    /* VA 0x0647c600 */
    cmd.sub      = (S5_AVIO_CTX_RAM->_r18 == 0 || S5_AVIO_CTX_RAM->_r18 == 1)
                   ? S5_AVIO_CTX_RAM->_r18 : 0;            /* VA 0x0647c610 */
    cmd.pa       = ((uint32_t *)reqB)[0];
    cmd.len_eff  = ((uint32_t *)reqB)[1];
    cmd.len      = ((uint32_t *)reqB)[2];
    cmd.fmt      = (uint16_t)(*(volatile uint8_t *)((uint8_t *)S5_AVIO_CTX_RAM + 8));
    cmd.one      = 1;
    cmd.tail     = *(volatile uint8_t *)((uint8_t *)S5_AVIO_CTX_RAM + 0x0B);
    cmd.vol_tail = S5_AVIO_CTX_TAIL;

    s5_avio_submit_play(&cmd, ((uint32_t *)reqB)[3]);      /* 完成回调透传 */

    s5_avio_post_stop_msg(*(volatile uint8_t *)((uint8_t *)S5_AVIO_CTX_RAM + 0x0C),
                          *(volatile uint8_t *)((uint8_t *)S5_AVIO_CTX_RAM + 0x0D));
}

/* VA 0x0649e772 — 停止通知消息：{(a<<8)|(b<<0x10)|1} → 队列 #21
 * （ISR 上下文时走 FUN_065968d4 直投变体）。 */
void s5_avio_post_stop_msg(uint8_t a, uint8_t b)
{
    uint32_t q = *(volatile uint32_t *)S5_STOP_QUEUE_SLOT_VA;
    s5_snd_msg m;
    m.raw = ((uint32_t)a << 8) | ((uint32_t)b << 0x10) | 1u;
    if (s5_krn_in_isr() != 0)
        s5_queue_send_from_isr(q, m.raw);   /* VA 0x65968d4 */
    else
        s5_queue_send(q, m.raw);
}

/* VA 0x064a5d94 — avio 播放停止（Ghidra: FUN_064a5d94）
 * FUN_0649e772(0,0) 先发停止消息；ctx(+0x10) 非 0 时复走 0x0647b9aa；
 * 查 FUN_064bd932 的通道忙态，双通道各自 FUN_064bd84a 停止 + 定时器通道 3
 * 关闭（FUN_06554d28/06554bc2）+ FUN_064c01c0。返回 0=已停 1=本就空闲。 */
uint32_t s5_avio_play_stop(void)
{
    s5_avio_post_stop_msg(0, 0);
    /* ……细节见 Ghidra 064a5d94.c（通道轮询与双路停止）…… */
    return 0;
}

/* VA 0x064a55e0 — 播放静音类型设置（日志串 "avio_audio_set_playmute_type"）
 * 写 0x08A94FD2 数组第 type 项为 on/off，随后向队列 #2 发 0x20B 状态消息
 * （FUN_064bd656(2,msg)）。播放包装器调用 (3,1)：提示音播放期间压住其它音轨。 */
uint32_t s5_avio_playmute_set(int type, uint32_t on)
{
    uint32_t lock = s5_lock_audio_enter();
    volatile int8_t *arr = (volatile int8_t *)0x08A94FD2u;

    arr[type]  = (int8_t)on;
    arr[type-4] = (int8_t)on;   /* 源码即如此（镜像写入 -4 偏移段） */
    s5_lock_audio_leave(0, lock != 0);

    /* 组 0x20B 消息 {mute_a, mute_b} → FUN_064bd656(2, msg) */
    s5_avio_post_mute_state((uint32_t)(arr[0] != 0 || arr[3] != 0),
                            (uint32_t)(arr[-4] != 0 || arr[-3] != 0 || arr[-2] != 0));
    return 0;
}

/* VA 0x64a1f88 → thunk 0x066c1b7e — VA→PA 地址翻译（MMU 页表走查）
 * 先 FUN_066808be(va,&out)，不中再 FUN_066808ae(va,&out)；两者都失败时
 * 打印 "Radr:%p Src:%lx"（@0x066c1c1c）并原样返回。成功返回物理地址供
 * DMA 描述符使用 —— 这就是自定义 PCM 可以放在任意有 MMU 映射的 RAM
 * （如 0x8F000000 暂存区）仍能播放的原因。 */
uint32_t s5_va_to_pa(uint32_t va)
{
    uint32_t out[2] = { va, 0 };
    int r;

    r = s5_mmu_translate_a(va, out);
    if (r == 0 || r == 2)
        return out[0];
    r = s5_mmu_translate_b(va, out);
    if (r == 0 || r == 2)
        return out[0];

    s5_dbg_print("Radr:%p Src:%lx", va);
    return out[0];
}

/* VA 0x064c034a — avio 播放提交（Ghidra: FUN_064c034a，0xB0B DMA 描述符）
 * cmd[3]==0 或 cmd[4]==0 → 返回 3（非法）。之后：
 *   ① 通道命令块：{pa(cmd[2]) ×2 份, len(cmd[3]), fmt=1/2, 帧类型 2/7,
 *      块数 = cmd[3]/cmd[4], movie/sub 标志}
 *   ② s5_avio_channel_start(1, &desc)（cmd[6]!=0 走"布局 B"，即提示音常态路径）
 *   ③ 播放时长 tick = cmd[4] × RATE × (2/cmd[5]) / 2000，挂到外设定时器
 *      通道 3（"Open_CH(3)"，完成轮询函数指针 DAT_064c02f3）
 *   ④ FUN_064c01c0(尾标志) 收尾。返回 0 成功。 */
uint32_t s5_avio_submit_play(void *cmd_, uint32_t done_cb)
{
    uint32_t *cmd = (uint32_t *)cmd_;
    struct {
        uint8_t  pad[0x40];      /* 布局 B 自 +0x4C 起被 0x064cc90c 消费 */
        uint32_t desc_a[4];      /* +0x4C.. 通道命令（写 0x7C140618 侧） */
        uint32_t more[0x10];
        uint32_t desc_b[3];      /* +0x9C.. 三字传输描述（0x064cc6d2 消费） */
    } desc;
    uint32_t rate, ticks;

    if (cmd[3] == 0 || cmd[4] == 0)
        return 3;

    /* 记录回调（DAT_064c057c 结构 +0x10 = done_cb） */
    s5_avio_set_done_cb(done_cb);

    /* 速率四选一（is_movie × sub） */
    if (cmd[0] == 0)
        rate = (cmd[1] == 1) ? SND_RATE_MOVIE_SUB : SND_RATE_NORM_SUB;
    else
        rate = (cmd[1] == 1) ? SND_RATE_MOVIE : SND_RATE_NORM;

    ticks = ((uint64_t)cmd[4] * rate * (2 / (uint16_t)*(uint16_t *)&cmd[5])) / 2000;

    s5_peri_timer_open(3);                        /* "Open_CH(3)"，已开则返回 2 */
    s5_peri_timer_arm(3, ticks - 1, &s5_avio_done_poll);

    s5_bzero(&desc, sizeof(desc));
    if (cmd[6] == 0) {                           /* 布局 A（本链不走） */
        /* {pa, len, fmt=1/2, 帧 2, …} */
        s5_avio_channel_start(0, (void *)&desc);
    } else {                                      /* 布局 B（提示音常态） */
        /* {pa(cmd[2]), len(cmd[3]), fmt=1/2, 帧 7, pa, len(cmd[4]), 块数=cmd[3]/cmd[4]} */
        s5_avio_channel_start(1, (void *)&desc);
    }

    s5_peri_timer_channel_cfg(3, 0xFFFFFFFF, 0xFFFFFFFF);
    s5_peri_timer_flush(3);
    s5_sleep_ms(1);                               /* FUN_066c23e8(1) */
    s5_avio_codec_epilogue(cmd[7] != 1, ((uint8_t *)cmd)[0x1D] != 1);
    return 0;
}

/* VA 0x064bd750 — avio 通道启动（Ghidra: FUN_064bd750）
 * chan==0/1/2 对应三条输出通道；忙标志在 0x7C140600+0x14/+0x2C 与
 * 0x090D8718+4/+8。chan=1（提示音路径）：0x064cc90c 把描述符抄进
 * 0x7C140618 命令块（+0x18 pa、+0x1C 块大小、+0x20..、+0x24..、+0x28 len、
 * +0x3C cb 等），0x064cc6d2 置通道使能位；忙时返回 0xCB，成功返回 200。 */
uint32_t s5_avio_channel_start(int chan, void *desc)
{
    if (s5_avio_chan_busy(chan))
        return 0xCB;

    if (chan == 1) {
        s5_avio_ch_program(desc + 0x13 * 4);       /* VA 0x064cc90c */
        s5_avio_ch_enable((uint8_t *)desc + 0x27 * 4); /* VA 0x064cc6d2 */
    } else {
        s5_avio_ch_program2(desc + 1);            /* VA 0x064cc884（chan 2/0） */
        s5_avio_ch_enable2((uint8_t *)desc + 0x26 * 4); /* VA 0x064cc67c */
    }
    s5_avio_outsel(*(uint32_t *)desc);             /* VA 0x064cc664：输出选择位 */
    s5_avio_chan_mark_busy(chan);
    return 200;
}

/* ═══════════════════════ 消息队列（ThreadX 消息对象族） ═══════════════════════ */

/* 对象布局（由 send/receive 双向拼合）：
 *   +0x04 容量(消息数)  +0x0C 环形缓冲基址  +0x10 写指针  +0x14 读指针
 *   +0x18 计数          +0x1C 等待发送线程链  +0x20 等待接收线程链
 * 对象表 @0x08E1B94C（idx-1 索引），总数 @0x08AA7FE0，活动计数 @0x08AB4E68。
 * NOTE(推测): +0x1C/+0x20 为"等待者"链，直接投递时唤醒对应线程（FUN_06583a98）。 */

/* VA 0x0657b7f4 — 队列发送（Ghidra: FUN_0657b7f4）
 * 无等待者：环形缓冲未满则写入并计数+1，满则 SND_ERR_QUEUE_FULL；
 * 有等待接收线程：把消息直接交给其 TCB(+0x114)，复位其阻塞现场并唤醒
 * （FUN_06583a98），全程持 SMP 自旋锁。 */
uint32_t s5_queue_send(int queue_idx, uint32_t msg)
{
    uint32_t crit, obj;

    if (queue_idx < 1 || *(uint32_t *)0x08AA7FE0u < (uint32_t)queue_idx ||
        0x7FFE < queue_idx)
        return SND_ERR_BAD_INDEX;
    if (s5_krn_in_isr() != 0)
        return SND_ERR_ISR_CONTEXT;

    crit = s5_krn_crit_enter();
    obj  = *(uint32_t *)(0x08E1B94Cu + queue_idx * 4 - 4);
    if (obj == 0) {
        s5_krn_crit_leave(crit);
        return SND_ERR_NO_OBJECT;
    }
    if (*(uint32_t *)(obj + 0x1C) == 0) {           /* 无直接接收者 */
        if (*(uint32_t *)(obj + 0x18) < *(uint32_t *)(obj + 4)) {
            ((uint32_t *)(*(uint32_t *)(obj + 0x0C)))[*(uint32_t *)(obj + 0x10)] = msg;
            (*(uint32_t *)(obj + 0x18))++;
            (*(uint32_t *)(obj + 0x10)) =
                ((*(uint32_t *)(obj + 0x10)) + 1) % *(uint32_t *)(obj + 4);
        } else {
            s5_krn_crit_leave(crit);
            return SND_ERR_QUEUE_FULL;
        }
    } else {                                        /* 有阻塞中的接收线程 */
        s5_thread_deliver(*(uint32_t *)(obj + 0x1C), msg);
        *(uint32_t *)0x08AB4E68u += 1;
        s5_krn_crit_leave(crit);
        s5_thread_wake(*(uint32_t *)(obj + 0x1C));
        crit = s5_krn_crit_enter();
    }
    s5_krn_crit_leave(crit);
    return SND_OK;
}

/* VA 0x066ee184 — 队列接收（Ghidra: FUN_066ee184；0x64bcff0 为其跳板）
 * 有消息：从环形读出并计数-1；无消息：阻塞当前线程（把 TCB 挂到对象
 * +0x20 等待链，保存队列上下文 +0x104/+0x108/+0x10C/+0x110/+0x114，
 * 状态置 4）直到 send 侧投递唤醒。消费线程 s5_sound_consume() 即阻塞于此。 */
uint32_t s5_queue_receive(int queue_idx, uint32_t *msg_out)
{
    uint32_t crit, obj, self;

    if (queue_idx < 1 || *(uint32_t *)0x08AA7FE0u < (uint32_t)queue_idx ||
        0x7FFE < queue_idx)
        return SND_ERR_BAD_INDEX;
    if (msg_out == 0)
        return SND_ERR_NULL_PARAM;
    if (s5_krn_in_isr() != 0)
        return SND_ERR_ISR_CONTEXT;

    crit = s5_krn_crit_enter();
    obj  = *(uint32_t *)(0x08E1B94Cu + queue_idx * 4 - 4);
    if (obj == 0) {
        s5_krn_crit_leave(crit);
        return SND_ERR_NO_OBJECT;
    }
    if (*(uint32_t *)(obj + 0x20) == 0) {          /* 无阻塞竞争者 */
        if (*(uint32_t *)(obj + 0x18) != 0) {      /* 有消息：直接取 */
            *msg_out = ((uint32_t *)(*(uint32_t *)(obj + 0x0C)))[*(uint32_t *)(obj + 0x14)];
            (*(uint32_t *)(obj + 0x18))--;
            (*(uint32_t *)(obj + 0x14)) =
                ((*(uint32_t *)(obj + 0x14)) + 1) % *(uint32_t *)(obj + 4);
            s5_krn_crit_leave(crit);
            return SND_OK;
        }
        /* 无消息：阻塞自身（当前线程来自每 CPU 槽 0x00020040） */
        self = s5_thread_current();
        if (self == 0) {
            s5_krn_crit_leave(crit);
            return SND_ERR_NO_OBJECT;
        }
        s5_thread_block_on_queue(self, obj, queue_idx, msg_out);
        *(uint32_t *)0x08AB4E68u += 1;
        s5_krn_crit_leave(crit);
        s5_thread_wake(self);
        crit = s5_krn_crit_enter();
        *msg_out = *(uint32_t *)(self + 0x110);     /* 唤醒后取回消息 */
    } else {
        /* 已有接收者在等待（本链消费线程独占队列，不触发该分支） */
        s5_krn_crit_leave(crit);
        return SND_ERR_ISR_CONTEXT;
    }
    s5_krn_crit_leave(crit);
    return SND_OK;
}

/* ═══════════════════════ ThreadX-SMP 内核服务（原"播放控制"纠正） ═══════════ */

/* 本节对象均为 ThreadX TX_THREAD（首 magic 0x54485244 = 'THRD'）。
 * 线程注册表 @RAM 0x08E15798（表项 idx-1 索引），注册计数 @0x08AA7FD4；
 * 每 CPU"当前线程"槽 @0x00020040 + cpu×4；每 CPU 系统态 @0x000209C0 + cpu×4
 * （非 0 = 不可阻塞上下文）；SMP 自旋锁结构 @0x00020940：
 *   [0]=锁 [1]=持锁线程 [2]=持锁 CPU [3]=嵌套计数。
 * TCB 相关字段：+0x30 状态字（0=就绪）、+0x94 当前核号、+0x98 低 3 位 =
 * "核排除掩码"（位=1 的核禁止运行）、bit15=需要重新调度（FUN_068f8e94）、
 * +0xC0 注册表索引。MPIDR(cp15) & 3 = CPU 号（本机 3 核）。
 */

/* VA 0x068f8de4 — 当前线程：*(0x00020040 + cpu×4) */
uint32_t s5_thread_current(void)
{
    uint32_t cpu = s5_mpidr() & 3;
    return *(uint32_t *)(0x00020040u + cpu * 4);
}

/* VA 0x068f8db8 — 不可阻塞上下文检测：*(0x000209C0 + cpu×4) != 0
 * 队列/亲和等会阻塞或改调度状态的 API 一律先查它（错误码 0xFFFFFFE7）。 */
uint32_t s5_krn_in_isr(void)
{
    uint32_t cpu = s5_mpidr() & 3;
    return *(uint32_t *)(0x000209C0u + cpu * 4);
}

/* VA 0x06508492 — 线程句柄校验：+0xC0 索引在 1..注册数内且表项回指一致 */
int s5_thread_check(uint32_t tcb)
{
    uint32_t idx, entry;

    if (tcb == 0)
        return 0;
    idx = *(uint32_t *)(tcb + 0xC0);
    if (idx < 1 || *(uint32_t *)0x08AA7FD4u < idx)
        return 0;
    entry = *(uint32_t *)(0x08E15798u + idx * 4 - 4);
    if (tcb != entry)
        return 0;
    return (int)entry;
}

/* VA 0x065084ba — 线程获取（Ghidra: FUN_065084ba）
 * idx==0 → 当前 CPU 的线程（s5_thread_current + s5_thread_check）；
 * idx>=1 → 注册表[idx-1]。返回 0 = 无效。 */
uint32_t s5_thread_get(int idx)
{
    if (idx == 0) {
        uint32_t self = s5_thread_current();
        return (uint32_t)s5_thread_check(self);
    }
    return *(uint32_t *)(0x08E15798u + idx * 4 - 4);
}

/* VA 0x0644dcb8 — 线程核排除掩码写入（Ghidra: FUN_0644dcb8）
 * 校验 TX_THREAD magic；持 SMP 自旋锁把 3 位掩码写进 +0x98；
 * 若线程 +0x30 状态字为 0（就绪），比对每 CPU 槽决定是否踢一次调度
 * （FUN_068f8e94：置 +0x98 bit15 并 SEV 唤醒各核）。返回 0xE=校验失败。 */
uint32_t s5_thread_affinity_field_set(uint32_t tcb, uint32_t exclude_mask3)
{
    uint32_t crit, cpu;

    if (tcb == 0 || *(uint32_t *)tcb != 0x54485244u)   /* 'THRD' */
        return 0xE;

    crit = s5_krn_crit_enter();
    *(uint32_t *)(tcb + 0x98) =
        (*(uint32_t *)(tcb + 0x98) & 0xFFFFFFF8u) | (exclude_mask3 & 7);
    if (*(uint32_t *)(tcb + 0x30) == 0) {
        cpu = s5_mpidr() & 3;
        if ((*(uint32_t *)(0x0002004Cu + cpu * 4) !=
             *(uint32_t *)(0x00020040u + cpu * 4)) &&
            (*(uint32_t *)(0x000209C0u + cpu * 4) == 0) &&
            *(uint32_t *)0x08AB4E68u == 0) {
            *(uint32_t *)0x08AB4E68u += 1;
            s5_krn_crit_leave(crit);
            s5_krn_reschedule();                     /* VA 0x068f8e94 */
            return 0;
        }
    }
    s5_krn_crit_leave(crit);
    return 0;
}

/* VA 0x06479f66 (Thumb) — 线程核亲和设置（Ghidra: FUN_06479f66）
 * ⚠ 早期笔记称"播放控制"，证据链推翻（见文件头）：本函数与 PCM 无关。
 * 语义：把线程 #idx 的"允许核掩码"（1..3 位）取反映射为内部"核排除掩码"
 * （~allow & 7）写入 TCB+0x98。idx==0 → 当前线程；上限 = 注册数(0x08AA7FD4)
 * 与 0x7FFE 的较小者。
 * 调用面（全二进制 BL 扫描 135 处）：
 *   · 0x063ba886..0x063bad06 开机初始化：对线程 2..0x115 逐一指定单核
 *     （掩码 1/2/4 分别=允许核0/1/2），共 133 次 —— SMP 核绑定总表；
 *   · 0x0644f9e4：FUN_06479f66(0,1) 当前线程绑核 0（关机/电源路径）；
 *   · 0x0648170a：FUN_06479f66(*(0x06F48ECC),1) 指定线程绑核 0。 */
uint32_t s5_thread_core_allow(int thread_idx, uint32_t allow_mask)
{
    uint32_t tcb, crit, max_idx = *(uint32_t *)0x08AA7FD4u;
    uint32_t result = SND_OK;

    if ((int)thread_idx < 0 || max_idx < (uint32_t)thread_idx || 0x7FFE < (uint32_t)thread_idx)
        return SND_ERR_BAD_INDEX;
    if ((allow_mask & 7) == 0)
        return SND_ERR_NULL_PARAM;          /* 空掩码无意义 */
    if (s5_krn_in_isr() != 0)
        return SND_ERR_ISR_CONTEXT;

    crit = s5_krn_crit_enter();
    tcb = s5_thread_get(thread_idx);
    if (tcb == 0) {
        result = SND_ERR_NO_OBJECT;
    } else {
        if (s5_thread_affinity_field_set(tcb, ~allow_mask & 7) != 0)
            result = SND_ERR_SET_FAILED;
        crit = s5_krn_crit_enter();         /* 第二段临界区（反编译两次 cb4） */
    }
    s5_krn_crit_leave(crit);
    return result;
}

/* VA 0x068f8cb4 / 0x068f8d44 — SMP 自旋锁进出（Ghidra: FUN_068f8cb4/d44）
 * LDREX/STREX 抢锁 @0x00020940[0]，登记持锁线程/CPU 与嵌套计数 [3]；
 * 离开时计数减到 0 → 清锁、DMB、SEV（SendEvent）。返回进入前的
 * PRIMASK 状态供调用方恢复。返回值高 8 位即saved-I 位（bVar1<<0x1B）。 */
uint32_t s5_krn_crit_enter(void)
{
    uint32_t cpu, saved;
    volatile uint32_t *lock = (volatile uint32_t *)0x00020940u;

    for (;;) {
        saved = s5_primask_save();
        cpu = s5_mpidr() & 3;
        if (lock[2] == cpu)                /* 本核已持锁 → 嵌套 */
            break;
        if (lock[0] == 0 && s5_strex_try_set(&lock[0])) {
            lock[1] = s5_thread_current_slot_value(cpu);
            lock[2] = cpu;
            break;
        }
        s5_primask_restore(saved);
    }
    s5_dmb();
    lock[3]++;                             /* 嵌套计数 */
    return saved << 0x1B;                  /* 与反编译一致：把 I 位挪到 bit27 */
}

void s5_krn_crit_leave(uint32_t saved_i)
{
    volatile uint32_t *lock = (volatile uint32_t *)0x00020940u;

    if (lock[2] == (s5_mpidr() & 3) && --lock[3] == 0 &&
        *(uint32_t *)0x08AB4E68u == 0) {
        lock[2] = 0xFFFFFFFFu;
        s5_dmb();
        lock[0] = 0;
        s5_dmb();
        s5_sev();                          /* SendEvent 唤醒其它核 */
    }
    s5_primask_restore(saved_i >> 0x1B);
}

/* ═══════════════════════ 底层小工具（占位签名） ═══════════════════════ */

/* 以下为跨模块公共例程，本模块只声明语义（全部可在
 * output/decompiled/program/ 找到对应 FUN_*.c）：
 *
 * s5_bzero(void*, n)        — VA 0x066c261c（ARM 态 blx 调用，清零）
 * s5_memcpy(dst, src, n)    — VA 0x066c259c（play_init 拷 0x28B 上下文）
 * s5_lock_audio_enter/leave  — VA 0x0668076c/0x066807e4：锁对象
 *                              (id+0x10)*0x40+0x60000（id=0 → 0x00060400）
 *                              的 LDREX 自旋锁 + 每 CPU 嵌套计数表
 *                              （0x090EDA74 起，索引 id*3+cpu）
 * s5_mpidr()                 — cp15 MPIDR 读取（MRC p15,0,r0,c0,c0,5）
 * s5_sleep_ms(1)             — VA 0x066c23e8
 * s5_trace_call2(...)        — 反汇编中的 "movs r0,#N; adr r1,magic; …; nop.w"
 *                              发布版固件把调试 trace 调用 NOP 化了
 *                              （0x64783fa 与 0x0647991a 两处实锤），仅保留参数装配
 * s5_peri_timer_*            — VA 0x06554b64/06554c20/06554ca2/06554cde，
 *                              日志串 "Open_CH( %d )"，通道 3 供提示音计时
 * s5_dbg_print(fmt, ...)     — VA 0x066c2284（"Radr:%p Src:%lx" 等打印）
 * s5_mmu_translate_a/b       — VA 0x066808be/0x066808ae（VA→PA 走查）
 * s5_thread_wake/deliver/block_on_queue — VA 0x06583a98/0x06498810 等，
 *                              ThreadX 阻塞/唤醒配套（thunk_FUN_066ee184 内联展开）
 * s5_strex_try_set / s5_dmb / s5_sev / s5_primask_save/restore — ARM 原语
 */
extern uint32_t s5_queue_send_from_isr(uint32_t q, uint32_t msg);
extern void     s5_avio_ctx_config_step(void *reqA);
extern void     s5_avio_chan_program(const void *p);
extern void     s5_avio_post_mute_state(uint32_t a, uint32_t b);
extern void     s5_avio_set_done_cb(uint32_t cb);
extern void     s5_avio_done_poll(void);
extern void     s5_avio_codec_epilogue(int a, int b);
extern int      s5_avio_chan_busy(int chan);
extern void     s5_avio_chan_mark_busy(int chan);
extern void     s5_avio_ch_program(const void *p);
extern void     s5_avio_ch_program2(const void *p);
extern void     s5_avio_ch_enable(const uint8_t *p);
extern void     s5_avio_ch_enable2(const uint8_t *p);
extern void     s5_avio_outsel(uint32_t v);
extern void     s5_peri_timer_open(int ch);
extern void     s5_peri_timer_arm(int ch, uint32_t ticks, void *poll);
extern void     s5_peri_timer_channel_cfg(int ch, uint32_t a, uint32_t b);
extern void     s5_peri_timer_flush(int ch);
extern void     s5_thread_deliver(uint32_t tcb, uint32_t msg);
extern void     s5_thread_block_on_queue(uint32_t tcb, uint32_t obj,
                                        int qidx, uint32_t *out);
extern void     s5_thread_wake(uint32_t tcb);
extern void     s5_krn_reschedule(void);
extern uint32_t s5_thread_current_slot_value(uint32_t cpu);
extern uint32_t s5_mmu_translate_a(uint32_t va, uint32_t *out);
extern uint32_t s5_mmu_translate_b(uint32_t va, uint32_t *out);
extern void     s5_dbg_print(const char *fmt, ...);
extern uint32_t s5_mpidr(void);
extern uint32_t s5_primask_save(void);
extern void     s5_primask_restore(uint32_t f);
extern int      s5_strex_try_set(volatile uint32_t *p);
extern void     s5_dmb(void);
extern void     s5_sev(void);
extern void     s5_bzero(void *p, uint32_t n);
extern void     s5_memcpy(void *d, const void *s, uint32_t n);
extern uint32_t s5_lock_audio_enter(void);
extern void     s5_lock_audio_leave(int id, int prev);
extern void     s5_sleep_ms(uint32_t ms);
extern void     s5_trace_call2(int lvl, const char *tag);
