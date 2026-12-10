# src/sound — LUMIX DC-S5 音效链（SFX chain）重建

> **一句话职责**：把"UI 事件 → 音效请求 → 队列 #17 → 消费线程 → 28 项音效表查找
> → AVIO 音频层 PCM(DMA) 输出"整条链路重建为接近原开发者源码的 C，作为自定义
> 对焦音 / 快门音等音效功能的源码级参考。

对象：官方 V29 program.bin（VA 基址 0x06280000，file offset = VA − 0x06280000）。
Ghidra 全量反编译树 `output/decompiled/program/`（24,163 函数）；本模块多个关键
函数位于 Ghidra 未建函数的"空洞"里，已用 capstone（Thumb）从 program.bin
直接反汇编重建：0x0647994c（播放包装）、0x064783ea（消费循环）、0x06479e3c
（配置半字）、0x064783b0/da（消息投递）、0x06479ace/c22/c56/c8a（取消与重播）、
0x06479918/0x0647c450（完成回调/收尾）。所有 `DAT_<池VA>` 字面量池引用已用
Python 读 program.bin 解析成真实值（表 @0x06E35100 ← 池 0x06479eec 等）。

---

## 1. 核心发现

1. **音效表三重定位闭环**：静态表本体 @VA 0x06E35100（file 0xBB5100，28 项 ×
   0x20B）＝ 装机 RAM 0x86E35100（Lumix_Tool 实测 dump，SOUND_TABLE.md）逐字节
   一致；播放时 **每次都重新读表**（`s5_sound_table_lookup` 只在播放瞬间取
   `表+id*0x20`）→ 改 RAM 表立即生效、无需重启，这正是侧载工具（LUMIX_SFX.BIN
   路线）可行的固件侧前提。
2. **id 1/2/3（对焦音三档）实际播放长度 = 2×表内字节数**：播放包装器 0x6479a28
   处 `lsls r4,r0,#1` 只对 id∈{1,2,3} 把长度翻倍。dump 证明 A 库之后的"空隙"
   （如 id1 的 0x06AA6A00..0x06AAA280）存着真实的第二段波形（峰值≈2695）——
   即对焦音是**双段"嘀嘀"音**，`sfx_id01_focus.pcm`（14464B）只是前半，
   完整 PCM 应为 28928B。
3. **FUN_06479f66 语义纠错（推翻早期"播放控制"标注）**：全二进制 BL 位模式扫描
   发现 135 个调用点——0x063ba886 起的开机初始化以掩码 1/2/4 调用 133 次为
   线程 2..0x115 逐个绑定单核。其操作对象是 ThreadX TX_THREAD（magic 'THRD'
   =0x54485244），写入的 TCB+0x98 低 3 位字段被 SMP 派发器 FUN_06477f4c 当
   "核排除掩码"消费（位=1 禁核）。真实语义 = **线程核亲和设置**（调用方给
   "允许核掩码"，内部取反存排除掩码），与 PCM 播放无关；错误码族
   0xffffffee/ef/e7/d6/d7 属内核服务通用错误码。
4. **variant = 操作音菜单档位**：公开请求 API `FUN_06479b96`
   （固件内日志名实锤 **"AUDIO_PlaySoundLoopStart"**）之前，事件层先经
   `FUN_06721ce8` 把基础 id 加 0/1/2（等级存于 0x090C9408+0xF3）——同一动作的
   音效在表内以**相邻 id 成组**（对焦音组 1/2/3）；variant 又决定配置半字取
   低/高字节（包络预设），variant==0 会被过滤器直接拒绝。
5. **播放模式机与队列族**：播放前须把 AUDIO_PLAY_MODE 切到 1（转移表
   @0x06E354C8，紧跟音效表；mode2→1 的转移回调 = avio 停止），id 7/27 在模式 1
   下独占（filter 特判）；请求走队列 #17（槽 0x06F49928），burst 完成/取消走
   队列 #15（0x06F49920），avio 停止通知走 #21（0x06F49930）——0x06F49920 起
   的 u32 列表即队列索引槽表（SOUND_TABLE.md 曾误读为"ID 白名单"）。
6. **PCM 到硬件的最后一跳**：表里存的是 **VA**，提交前经 `0x64a1f88`
   （MMU 走查 FUN_066808be/0x066808ae，失败打印 "Radr:%p Src:%lx"）翻译成
   **PA** 填进 DMA 描述符 → `FUN_064bd750(chan=1)` 写通道寄存器结构
   0x7C140618/0x7C140844，外设定时器通道 3（日志串 "Open_CH( %d )"）按
   `len×速率常数×2/2000` 挂完成轮询。→ **【2026-12-10 安全勘误】严禁再将自定义 PCM 放在 `0x8F000000`（实为 `20_osdover.bin` 实时映射，写入即毁原厂 OSD）！** 请统一通过官方 1.75 GiB 动态 DRAM 分配器 `0x067E2E80 (tag=1, Bank 0 Cached)` 分配 128 B 对齐缓冲并保留尾部 `>= 2 KiB` 全零静音垫。

---

## 2. 文件 / 函数清单

### sound_table.c —— 音效表本体 + 表访问
| 重建函数 | 原地址 | 一句话语义 |
|---|---|---|
| `s5_sound_table[28]` | 0x06E35100 | 表本体常量数组（含 cfg 半字两家族、每项注释 sfx 文件与时长） |
| `s5_sound_cfg_hw_a[]` / `_b[]` | 0x0631ACB0 / 0x0631AEE0 | 配置半字表 dump（两字节包络参数） |
| `s5_sound_table_lookup()` | VA 0x06479e5e (FUN_06479e5e) | 按 id/type 查表 → 采样 VA + 字节数（type==3 → B 库 + ×2；双库模式 → 列+1） |
| `s5_sound_bank_mode()` | VA 0x0646e6a0 | 读 0x08A9D624+0x40 双库模式开关 |
| `s5_sound_cfg_part()` | VA 0x06479e3c（Ghidra 空洞） | 读 +0x18 配置半字，variant 1→低字节 / 2→高字节 / 其它 0xFF |

### playback.c —— 请求端 → 消费 → 播放 → AVIO → 内核服务
| 重建函数 | 原地址 | 一句话语义 |
|---|---|---|
| `s5_sound_level_offset()` | VA 0x06721ce8 | 菜单音量档位 0/1/2 → id 偏移 0/1/2 |
| `s5_sound_fg_flag()` | VA 0x06478786 | 取"前台来源"字节（消息第 3 字节） |
| `s5_sound_post_play_msg()` | VA 0x064783b0（空洞） | 打包 {0,id,variant,fg} → 队列 #17 |
| `s5_sound_post_cancel_msg()` | VA 0x064783da（空洞） | 投递 type=1 取消消息 → 队列 #17 |
| `s5_sound_play_request()` | VA 0x06479b96 | 公开播放 API "AUDIO_PlaySoundLoopStart"（预过滤 + 置 loop 标志 + 入队） |
| `s5_sound_consume()` | VA 0x064783ea（空洞） | 消费线程循环：收 #17 → 分发播放/取消（线程表 0x063b0a04，栈顶 0x099D0B90） |
| `s5_sound_filter()` | VA 0x06479a40 | 28 项门 + 双抑制 + 录像态门 + 模式机规则（id7/27 特判、模式 2 只放 id7） |
| `s5_sound_flag_inhibit()` / `_mode_inhibit()` / `_movie_state()` | 0x0647875c / 0x06478620 / 0x0659864a | 过滤器的三个外部状态读取 |
| `s5_sound_mode_get/state_get` / `s5_snd_mode_set_fg()` | 0x0647ab38 / 0x0647ac24 / 0x0647ab44 | 播放模式机读取 / fg 标志写入（0x08A95020） |
| `s5_sound_mode_transition()` | VA 0x0647ab4a | 查转移表 0x06E354C8 切换 AUDIO_PLAY_MODE（拒绝→播放中止） |
| `s5_sound_type_get/set()` | 0x0647c5fa / 0x0647c5f4 | 播放类型 type（0..3）存取 @0x08A94D70 |
| `s5_coord_hold_set()` | VA 0x0671d358 | "提示音占用"位图（bit1，id 11-13 除外） |
| `s5_sound_play_one()` | VA 0x0647994c（空洞） | ★播放包装器：模式切换 → 请求 A → avio init → ★表查找 → VA→PA → 请求 B |
| `s5_sound_finished_cb()` | VA 0x06479918（空洞） | 播放完成回调（0x06479919）：发取消复位引擎 + 清保持位 |
| `s5_sound_cancel_finish()` | VA 0x0647c450（空洞） | 取消收尾：清 playing；有 id 槽再通知队列 #15 |
| `s5_sound_cancel_handle()` | VA 0x06479ace（空洞） | type=1 消息处理：avio 停止 + 模式机回 0 |
| `s5_sound_repeat_set/_tick/_active_clear()` | 0x06479c56 / 0x06479c22 / 0x06479c8a | 重播窗口设置 / 节拍重发 / 活动音效清除（id=0x1C） |
| `s5_sound_loop_clear()` | VA 0x06479bec | burst 结束且 id 匹配 → 清 loop 标志 |
| `s5_sound_burst_finish_notify()` | VA 0x06479b66 | "AVIO_AUDIO_NotifyBurstFinish" → 队列 #15 发 {1,0x14} |
| `s5_avio_play_init()` | VA 0x064a5c76 | "avio_audio_play_init"：拷请求 A 到 0x08B4F350 + 流配置 + 回写 type |
| `s5_avio_play_start()` | VA 0x064a5d18 | "avio_audio_play_start"：拼 9 字命令 + 完成回调 → 提交 |
| `s5_avio_post_stop_msg()` | VA 0x0649e772 | 停止通知 → 队列 #21（ISR 走直投变体） |
| `s5_avio_play_stop()` | VA 0x064a5d94 | avio 停止（双通道轮询 + 定时器通道 3 关闭） |
| `s5_avio_playmute_set()` | VA 0x064a55e0 | "avio_audio_set_playmute_type"：播放时压低其它音轨（调用 (3,1)） |
| `s5_va_to_pa()` | VA 0x64a1f88→0x066c1b7e | VA→PA 翻译（MMU 走查，自定义 PCM 可放任意映射 RAM 的根据） |
| `s5_avio_submit_play()` | VA 0x064c034a | 组 DMA 描述符（src_pa/块大小/块数）+ 定时器通道 3 挂完成轮询 |
| `s5_avio_channel_start()` | VA 0x064bd750 | 通道启动（chan=1 → 0x064cc90c 写 0x7C140618 命令块 + 0x064cc6d2 使能） |
| `s5_queue_send()` / `s5_queue_receive()` | VA 0x0657b7f4 / 0x066ee184 | ThreadX 消息队列收发（对象表 0x08E1B94C，错误码族同源） |
| `s5_thread_current/_check/_get()` | 0x068f8de4 / 0x06508492 / 0x065084ba | 线程获取/校验（注册表 0x08E15798，+0xC0 索引） |
| `s5_thread_affinity_field_set()` | VA 0x0644dcb8 | TCB+0x98 低 3 位"核排除掩码"写入 + 触发重调度 |
| `s5_thread_core_allow()` | VA 0x06479f66 | ★线程核亲和设置（原"播放控制"纠错，133 项开机绑定表 0x063ba886） |
| `s5_krn_in_isr()` / `s5_krn_crit_enter/leave()` | 0x068f8db8 / 0x068f8cb4 / 0x068f8d44 | SMP 内核服务：ISR 态检测 / 自旋锁进出（0x00020940） |

> 交叉参考：`output/decrypted_extracted/audio/sfx/`（28 个 PCM，sfx_id01_focus
> =对焦音）、`sfx-wav/`（44100Hz/16bit/mono WAV 头实锤）、
> `notes/RE_PROGRAM.md` §4、`notes/repos/Lumix_Tool/docs/SOUND_TABLE.md`（实测权威）。

---

## 3. 数据结构（已验证布局）

**表项 `s5_sound_entry`（32B/项，基址 0x06E35100）** —— 见 sound_table.c：

| 偏移 | 字段 | 说明 |
|---|---|---|
| +0x00 | id | 0..27（`<0x1C` 双重硬门：FUN_06479a40 + FUN_06479e5e） |
| +0x04 | pcm_a_va | A 库采样 VA（type 0/1/2 用） |
| +0x08 | pcm_a_end | = +4 + pcm_bytes（部分项 0） |
| +0x0C | pcm_b_va | B 库采样 VA（type==3 用，长度 ×2） |
| +0x10 | pcm_b_end | B 库结束（部分项 0） |
| +0x14 | pcm_bytes | PCM 字节数 = 采样点×2；**id 1/2/3 实播 = 此值×2** |
| +0x18 | cfg_hw_va | → 0x0631ACB0(+2×id) / 0x0631AEE0(+2×(id−14)) 半字 |
| +0x1C | flags | 观测 0/1；1 的项均带 B 库（疑似支持 type3 双库） |

**配置半字** `{lo, hi}`（hi≈lo×1.6，NOTE(推测): 淡入/淡出包络预设）；
variant==1 取 lo、==2 取 hi、==0 → 0xFF（但 variant==0 会被过滤器拒绝）。

**音效运行态 `s5_snd_state` @0x08A95004**：+0x00 busy、+0x01 playing、
+0x02 loop_ongoing、+0x03 variant、+0x04 cur_id（播放包装器写入）、+0x08 loop_id、
+0x0C repeat_id（0x1C=无）、+0x10 repeat_flag、+0x14/+0x18 重播窗口（/10）。

**播放模式机 @0x08A95020**：+0x00 inhibit、+0x01 fg_flag（消息第 3 字节）、
+0x04 mode、+0x08 state(1/2/3)；转移表 @0x06E354C8（0x30B/模式 × 8B/项
{u8 en; u32 cb}，mode2→1 的 cb=0x064A5D95=avio 停止）。

**消息（u32）**：`{type, id, variant, fg}` 小端字节序；type 0=播放、1=取消。

**队列对象**：+0x04 容量、+0x0C 环基址、+0x10 写、+0x14 读、+0x18 计数、
+0x1C/+0x20 等待链；对象表 0x08E1B94C（idx−1），总数 0x08AA7FE0。

**ThreadX TX_THREAD 相关字段**：+0x00 magic 'THRD'(0x54485244)、+0x30 状态字、
+0x94 当前核、**+0x98 低 3 位=核排除掩码 / bit15=需重调度**、+0xC0 注册表索引；
注册表 0x08E15798、计数 0x08AA7FD4、每 CPU 当前线程槽 0x00020040+cpu×4、
系统态 0x000209C0+cpu×4、自旋锁结构 0x00020940（3 核 SMP，MPIDR&3）。

---

## 4. 【自定义固件开发要点】

### 4.1 表结构约束
- **28 项是硬门**：`s5_sound_filter`（<0x1C）与 `s5_sound_table_lookup`（<0x1C）
  双重检查 —— 想扩到第 29 项必须同时改这两处（0x06479a40 的 cmp 与 0x06479e5e
  的边界），并保证新表项落在 0x06E35100..0x06E3547F（其后 0x06E354C8 紧跟
  模式转移表，**勿越界覆盖**）。
- 步进固定 0x20（`lsl #5` 索引），表项 +0x00 的 id 必须与槽位一致
  （Lumix_Tool 的侧载自检与此一致，保留该约束可继续复用其工具链）。
- 只替换 `+0x04`（PCM VA）与 `+0x14`（字节数）即可；`+0x18` cfg 指针**保留
  原值**（包络预设），`+0x0C/+0x10` 保留（type==3 双库路径会读）。
- ⚠ **id 1/2/3 的长度与停止机制（【真机实证更新】）**：虽然外层包装器对这三个 id 存在 `×2` 逻辑，但 `s5_avio_submit_play`（`0x064C034A`）下发的 SP804 Timer #3 停止定时实际按 **`1×size`** 终止播放——因此替换自定义对焦音时**无需减半 `+0x14`**，只需在 PCM 末尾补 **`>= 2,048 B` 全零静音垫**防环形 DMA 尾音爆音即可（详见 `notes/VERIFIED_FACTS.md` §13）。
- B 库列（+0x0C）只在播放类型 type==3 时使用；type 由 avio play_init 末尾
  写入 0x08A94D70，本链观测到提示音路径 type≠3，故替换 PCM 只需管好 A 库。

### 4.2 PCM 格式
- **【勘误已实证】48,000 Hz / 单声道 / signed 16-bit LE**（反汇编 `0x064C034A` SP804 Timer #3 常量 `0x44AA2 = 281,250 ticks/page @ 27 MHz` + 真机实测确认，取代早期 `sfx-wav` 44.1 kHz 估算）。时长 ≈ `pcm_bytes / 96000` 秒；末尾须补 `>= 2,048 B` 全零静音。
- 引擎不解析任何文件头——表项直接指裸 PCM；建议 ≤3s（与侧载工具经验一致，
  写入耗时 ≈ 采样点数 × 2ms）。

### 4.3 与 LUMIX_SFX.BIN 侧载路线的衔接点
- 固件侧**零改动**即可侧载：表在 RAM 0x86E35100，运行时经 0x9C 写命令改
  `+4/+0x14` → 下一次触发即读新表项（本重建证明每次播放都查表，无启动缓存；
  SOUND_TABLE.md 里"ID20 无变化"更可能是 id20 非快门音，而非缓存）。
- 自定义 PCM 放 **0x8F000000 暂存区**（8MiB，热重启保留、有 MMU 映射）：
  播放前 VA→PA 翻译（`s5_va_to_pa`）会正确处理该区映射——这是实测成功
  （id1 换自定义对焦音）的代码侧闭环。
- 侧载器自检口径可与固件对齐：id 0..27 顺序、`+0x14∈[1,0x100000]`、
  `+4 ∈ [0x06280000,0x07280000)∪暂存区`——对应固件的 `<0x1C` 门与 VA→PA 步骤。
- 若走**改 program.bin 重刷**路线：直接替换 file 0xBB5100 处表本体（及 0x817580
  起的 PCM 波形区）即可，无需动代码；注意保持表后 0x06E354C8 转移表完整。

### 4.4 id 分配建议
- **相邻 id 成组 = 音量三档**：请求侧 `s5_sound_level_offset` 按菜单等级把基础
  id +0/1/2（0x090C9408+0xF3）。自定义"对焦音/快门音"应整组替换（如 1/2/3），
  否则改了高档没改低档会出现"只有某档变声"。**快门音不在 id20**（已实测证伪），
  可用 SOUND_TABLE.md §6.3 的二分法（改一半 id → 热重启 → 听）定位，静态侧
  本重建已给出全部触发路径与常量。
- id 7/27 在过滤器里独占（模式 1 下其后新音效被拒）——别把高频 UI 音效
  分配到这两个槽，反之可用它们做"独占提示"。
- id 11/12/13（0.09s 短滴答）播放时不置"占用保持位"，适合高频键音复用。
- id 8 与 id 24 共享采样地址——替换 id24 会连带 id8（除非同步改 id24 的 +4）。
- 长音效复用 id7（2.28s）/id26（1.16s）大槽位；新表项的 `+0x14` 上限建议
  ≤0x31000（id7 原值），防 DMA 描述符块数溢出（desc 块数 = len_eff/len）。

---

## 5. 环境速查（本模块复现用）

- program.bin：`/work/output/decrypted/program.bin`（16,674,816B）；VA−0x06280000=file offset。
- 反编译树：`output/decompiled/program/<8位小写hex>_FUN_*.c` + `_index.csv`。
- 字面量池解析：`/opt/venv/bin/python`（capstone 5.0.7 可用；`/tmp` 不可写，
  heredoc 直接喂 stdin 可用）。
- 关键池→值：0x06479eec→0x06E35100（表）、0x0647847c→0x06F49928（队列槽）、
  0x06479cb8→0x08A95004（音效运行态）、0x065085dc→0x08E15798（线程表）、
  0x0647aca4→0x08A95020（模式机）、0x0647ad18→0x06E354C8（转移表）。
