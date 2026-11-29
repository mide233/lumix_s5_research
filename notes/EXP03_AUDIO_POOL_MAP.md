# EXP-03：官方音频/DMA 活跃区与 8 MiB 池所有权（S5 V2.90，只读）

> 日期：2026-11-29  
> 固件：官方 V2.90 `program.bin`（VA `0x06280000`，16,674,816 B）  
> 环境：QEMU `pvc03v`，私有 flash `/tmp/exp03/flash.bin`  
> 私有 flash SHA-256：`64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b`（与 `output/qemu/flash_full.bin` 相同；实验前后未变）  
> 端点：QMP `/tmp/exp03.qmp`、SVC `/tmp/exp03.svc`、GDB `127.0.0.1:12403`  
> 约束：未改仓库源码、`official_firmware/`、`output/decrypted/`、`qemu/pvc03v.c` 或 Phase 5/6 代码；仅新增本文件。  
> 原始日志/截图/快照：`/tmp/exp03/`（未提交；本文只保留摘要与关键字节）。

**Abstract (EN)** — Official UI SFX PCM lives in the program image (`0x06A82500..0x06BB8500`), not in the `0x8F000000..0x8F800000` pool. 121 boot snapshots (8 MiB each, 200 ms apart), 31 snapshots over a 150 s UI + media-timeout run, and 20 event snapshots all show the pool remains zero. A 4 KiB canary at `0x8F200000` is DMA-readable and plays back byte-identically; official playback does not overwrite it. Recording/movie audio remains unverified because QEMU lacks SDHCI/media and only models AVIO ch1 playback. The real-machine 8 MiB dump is a `0x55` DDR-test pattern, not PCM.

## 结论（TL;DR）

1. **官方 28 项音效（UI/提示音表）的 PCM 全部在 `program` 镜像内**：`0x06A82500..0x06BB8500`（VA），不在 `0x8F000000..0x8F800000` 池。播放时 DMA 直接读这些地址。  
   【实测】QEMU `PVC03V_AUDIO_TRACE` + 两次 GDB 触发的真实播放；【代码推导】`src/sound/README.md` §1、§3。
2. **QEMU 启动、向导、菜单、回放模式、两种提示音、约 100 s media-timeout 错误框，全部没有写 8 MiB 池**。  
   - Boot：121 次 8 MiB 快照（200 ms 间隔，0..24 s）全 `0x00`，0 个 1 KiB 块变化。  
   - 长跑：31 次 8 MiB 快照（5 s 间隔，0..150 s）全 `0x00`，0 个块变化；130/150 s 截图已是 media-timeout 的“请关闭相机，然后重新打开”错误框（mean 4.99），池仍全 0。  
   - 交互：20 次 8 MiB 快照（向导/菜单/回放/半按/全按/录像尝试）全 `0x00`。  
   【实测】
3. **`0x8F0E0000..0x8F1F0000` 没有“官方音频”证据**。真机 dump `s5_scratch_8m.bin` 不是 PCM，而是 **0x55 填充 + DDR 测试/保持模式的位翻转分布**（见 §3.7），不能用来证明该段是官方音频。  
   【实测】dump 统计；【推测】其来源为 DDR 测试/保持测试残留。
4. **`0x8F200000` 是合格的 SFX first-fit 起点**：4 KiB canary 放在 `0x8F200000`，把声音表 slot 1 指向 `0x0F200000`/`0x800`，经官方播放路径 DMA 读出 `src=0x0F200000, len=0x1000`，WAV 与 canary 逐字节相同；播放后池中只有这 4 个 1 KiB 块变化（就是 canary 本身），官方代码没有覆盖它。  
   【实测】canary 实验；仅 4 个块变化，canary 外 0 非零字节。
5. **录像/录音路径仍未闭合**：QEMU 没有 SDHCI/media，movie 模式 + 快门只得到“无记忆卡”；`pvc03v` 只建模 AVIO ch1 的**播放**源/长度，不建模录音输入 DMA。因此“录像时官方是否写 `0x8F200000`”仍是未知，不能据此宣称整池安全。  
   【实测】QEMU 限制；【推测】录像可能使用池。
6. **对 Luminol 的建议**：保留 `0x8F200000` 作为 UI SFX first-fit 起点；不要把 `0x8F0E0000..0x8F1F0000` 标成“官方音频”后随意使用。当前 `feat_sfx.c` 的回绕循环仍可分配到该段；若想保守，应把它加入隔离/注册表，或显式接受该风险。  
   【代码推导】`luminol/mod/feat_sfx.c:204-211`、`ui_gfx.c:62-68`。

**置信度**：  
- “官方 UI 音效不使用池”＝高（直接 DMA 源 + 28 项表全在 program 镜像）。  
- “QEMU 启动/UI/媒体错误不写池”＝高（可重复、全 0、含错误路径）。  
- “真机启动/UI 不写池”＝中（QEMU 模型有 bring-up skip；真机 dump 支持但不等于写跟踪）。  
- “录像/录音不使用池”＝未知（QEMU 未建模）。  
- “`0x8F200000` 可安全做 UI SFX 起点”＝中高（canary 已验证 DMA/播放；录像场景未验证）。

---

## 1. 假设卡与判据（按 `LUMINOL_LESSONS_LEARNED §1.2`）

| 项 | 内容 |
|---|---|
| 假设 H1 | 官方 UI 音效（28 项）的 PCM 在 `program` 镜像内，播放 DMA 不经过 8 MiB 池 |
| 控制组 | 同一 QEMU 镜像、同一私有 flash、不触发声音 vs 触发 id1/id5 |
| 预期 | 触发时 trace 出现 `+0x18/+0x1c`，src 在 `0x06A8..0x06BB`；池快照前后不变 |
| 接受判据 | 至少 2 个不同 id 的 DMA src/size 与声音表一致；池 1 KiB 块 0 变化 |
| 拒绝判据 | DMA src 落在 `0x8F000000..0x8F800000`，或池出现可重复写入 |
| 假设 H2 | 启动/UI/媒体错误路径不会写 `0x8F000000..0x8F800000` |
| 接受判据 | 0..150 s 的多次 8 MiB 快照全 0，含 media-timeout 错误框 |
| 拒绝判据 | 任一块非 0 或前后变化可重复 |
| 假设 H3 | `0x8F200000` 可作为 SFX 源，且官方播放不覆盖它 |
| 接受判据 | canary 被 DMA 读出且 WAV 逐字节一致；播放后仅 canary 块变化 |
| 拒绝判据 | DMA 读不到、内容被改写、或出现系统错误 |
| 时间盒 | 单问题 4 h；本次在时间盒内完成，H1–H3 均未被拒绝，未触发“两次失败即停” |

---

## 2. 方法与最小命令

### 2.1 私有 flash

```sh
mkdir -p /tmp/exp03
cp -f /work/output/qemu/flash_full.bin /tmp/exp03/flash.bin
sha256sum /tmp/exp03/flash.bin   # 64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b
```

### 2.2 QEMU 启动（只读基线）

```sh
PVC03V_BOOT=loader1 \
PVC03V_FLASH=/tmp/exp03/flash.bin \
PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 PVC03V_SKIP_RES_SVC=1 \
PVC03V_SKIP_PARK=1 PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
PVC03V_SVC=1 PVC03V_AUDIO_TRACE=1 \
PVC03V_AUDIO_CAPTURE=/tmp/exp03/audio.wav \
/work/tools_re/qemu-build/qemu-system-arm -M pvc03v -smp 4 \
  -kernel /work/output/decrypted/loader1.bin \
  -device loader,file=/work/output/decrypted/program.bin,addr=0x86280000 \
  -display none -serial file:/tmp/exp03/uart.log -monitor none \
  -qmp unix:/tmp/exp03.qmp,server,nowait \
  -gdb tcp:127.0.0.1:12403 \
  -chardev socket,id=pvc03v-svc,path=/tmp/exp03.svc,server=on,wait=off \
  -S
```

`-S` + QMP `cont` 可先取“第一条指令前”的池快照；本次 bootscan 用 `/tmp/exp03/bootscan.py`，200 ms 一次 `pmemsave`。

### 2.3 QMP 8 MiB 快照

```python
# 连接 /tmp/exp03.qmp，qmp_capabilities 后：
{"execute":"pmemsave","arguments":{"val":0x8F000000,"size":0x800000,
 "filename":"/tmp/exp03/pool_t000.bin"}}
```

每次 8 MiB 约 8–15 ms（本机），对 guest 时序扰动很小。

### 2.4 GDB 触发官方播放（不写 guest 代码）

用固件内已有的 Thumb `b .` 地址 `0x0640910C` 作返回落点，直接调用 `s5_sound_post_play_msg`（`0x064783B1`，Thumb），返回后恢复全部寄存器：

```gdb
target remote 127.0.0.1:12403
thread 1
set scheduler-locking on
hbreak *0x0640910C
set $r0=1          # sound id
set $r1=1          # variant
set $lr=0x0640910D
set $cpsr=($cpsr | 0x20)
set $pc=0x064783B0
continue
# 命中后恢复保存的 r0-r11/sp/lr/pc/cpsr，detach
```

完整脚本：`/tmp/exp03/call_sound.py`、`/tmp/exp03/longrun.py`。

### 2.5 Canary（唯一一次池写入；一次性 QEMU）

```gdb
# QMP stop 后：
restore /tmp/exp03/canary.pcm binary 0x8F200000
set *(unsigned int*)0x86E35124 = 0x0F200000   # sound table slot 1 addr (+0x24)
set *(unsigned int*)0x86E35134 = 0x00000800   # slot 1 size  (+0x34)
detach
```

`canary.pcm` = 4096 B、44.1 kHz、s16le、单声道、440 Hz 正弦；slot 1 的 id∈{1,2,3} 会把长度 ×2，所以 `size=0x800` 实际播放 `0x1000` B。播放后恢复表项原值 `addr=0x06AA3180, size=0x3880`，QEMU 退出即丢弃私有 flash。

---

## 3. 观测结果

### 3.1 官方音效表：28 项全部在 `program` 镜像

从 QEMU 运行期 `0x86E35100` dump 解析（`/tmp/exp03/sound_pre_snd.bin`）：

```text
id  start       end         size     note
 0  0x06a97580  0x06a9d380  0x005e00
 1  0x06aa3180  0x06aa6a00  0x003880  id1-3 实播长度 ×2
 2  0x06aaa280  0x06aadb00  0x003880  id1-3 实播长度 ×2
 3  0x06ab1380  0x06ab4c00  0x003880  id1-3 实播长度 ×2
 4  0x06b22980  0x06b2ca80  0x00a100
 5  0x06b51f00  0x06b69280  0x017380
 6  0x06b2ca80  0x06b51f00  0x025480
 7  0x06b69280  0x06b9a280  0x031000
 8  0x06a82500  0x06a86c80  0x004780  id24 共享同址
 9  0x06a86c80  0x06a92480  0x00b800
10  0x06a92480  0x06a97580  0x005100
11  0x06ad4780  0x06ad6700  0x001f80
12  0x06af9c80  0x06afbc00  0x001f80
13  0x06b1ea80  0x06b20a00  0x001f80
14  0x06acb180  0x06acfc80  0x004b00
15  0x06af0680  0x06af5180  0x004b00
16  0x06b17980  0x06b1b200  0x003880
17  0x06ac1b80  0x06ac6680  0x004b00
18  0x06ae4a80  0x06aea880  0x005e00
19  0x06b0bd80  0x06b11b80  0x005e00
20  0x06ab8480  0x06abd000  0x004b80
21  0x06ad8680  0x06ade880  0x006200
22  0x06afdb80  0x06b04c80  0x007100
23  0x06b9a280  0x06b9ae80  0x000c00
24  0x06a82500  0x06a86c80  0x004780  与 id8 同址
25  0x06b9ae80  0x06b9f500  0x004680
26  0x06b9f500  0x06bb8500  0x019000
27  0x06bb8500  0x06bbdc80  0x005780
```

- 表中 end 为“表内 size”的结束；id1–3 实播时 end 再延后一个 size（×2）。全部起点 ≥ `0x06A82500`，按 ×2 后的终点也 ≤ `0x06BB8500`；表内 size 总和 `0x0FA500` ≈ 1.0 MiB。  
- **没有任何一项落在 `0x8F000000..0x8F800000`**。  
  【实测】QEMU 运行期 dump；【代码推导】`src/sound/README.md` §1、§3。

### 3.2 真实播放的 DMA 源（两次独立 id）

| id | 表内 addr | 表内 size | 实播 DMA len | 捕获 | 来源 |
|---:|---|---:|---:|---|---|
| 1 | `0x06AA3180` | `0x3880` | `0x7100`（×2） | 28,928 B，non-zero 4,957 samples | `/tmp/exp03/sound.err`、`sound_audio.wav` |
| 5 | `0x06B51F00` | `0x17380` | `0x17380` | 95,104 B，non-zero 29,060 samples | `/tmp/exp03/long.err`、`long.wav.01` |

- trace 形式：`write +0x18 = 0x6aa3180`、`write +0x1c = 0x7100`，随后 `captured ... src=0x6aa3180 bytes=28928`。  
- `+0x04` 存的是**低位别名 VA**（bit31=0），硬件忽略 bit31，所以实际读 `PA 0x86AA3180`；QEMU 的低别名映射到同一块 RAM。  
- 两次播放前后 8 MiB 池快照均全 0；**池不是官方 UI 音效的 DMA 源**。  
  【实测】`PVC03V_AUDIO_TRACE` / `PVC03V_AUDIO_CAPTURE`；【代码推导】`src/sound/playback.c` 的 VA→PA、AVIO ch1 路径。

### 3.3 启动阶段 200 ms 扫描（0..24 s）

- 121 个 8 MiB 快照（t=0 为第一条指令前，t=0.2..24.0 s 每 200 ms）。
- **所有快照全 `0x00`；相邻快照 0 个 1 KiB 块变化。**
- t=24 s 截图已是首次开机“请设置时区”对话框（mean 27.29）。  
  【实测】`/tmp/exp03/bs_t0000.bin` .. `bs_t0120.bin`；脚本 `bootscan.py`。

### 3.4 150 s 长跑（含 media-timeout 错误框）

动作时间线：14/18 s 向导 `ret`，24 s `back` 到 HUD，30 s 播 id1，36–56 s 菜单导航，62–70 s 回放模式，78 s 播 id5，86–94 s 菜单，105 s 再播 id1，112 s 返回。

- 31 个 8 MiB 快照（0, 5, .., 150 s）全 `0x00`，0 个块变化。
- 截图：20 s mean 27.7（向导）；60 s mean 27.24（HUD/菜单）；100 s mean 29.8（橙色高亮菜单项）；130/150 s mean **4.99**（“请关闭相机，然后重新打开”错误框）。
- **即使进入官方 media-timeout 错误路径，池仍全 0。**  
  【实测】`/tmp/exp03/lr_t*.bin`、`lr_100.ppm`、`lr_130.ppm`、`longrun.py`。

### 3.5 交互事件逐次快照

20 个快照：boot0、menu0、enter_timezone、enter_clock、back_hud、half_shutter、full_shutter、open_menu、menu_down、menu_right、menu_enter、menu_back、menu_up、back_hud2、movie_start、movie_stop、play_mode、play_down、back_hud3、final。

- **全部全 `0x00`；声音表在事件前后无变化**（28 项 stock 表不变）。
- 半按/全按没有产生官方提示音（首次开机/Live HUD 下未触发声音消息），这与 M3b 记录“首次开机向导本身不产生提示音”一致；用 GDB 直接投递队列消息才捕获到 §3.2 的 DMA。  
  【实测】`/tmp/exp03/inter.py`、`i_*_pool.bin`、`i_*_snd.bin`。

### 3.6 不跳过 resource-service / media-init 的对照

| 配置 | 结果 | 池 |
|---|---|---|
| `SKIP_RES_SVC=0`（resource service 调用保留） | 60 s 到向导，13 个快照 | 全 0，0 变化 |
| `SKIP_MEDIA_INIT=0`（media init 保留） | 60 s 到向导，13 个快照 | 全 0，0 变化 |

说明：至少在这个 QEMU 模型里，resource-service/media-init 的 bring-up 路径本身也不写池。  
【实测】`/tmp/exp03/noskip.py res0 0 1 60`、`noskip.py med0 1 0 60`。

### 3.7 真机 `s5_scratch_8m.bin` 重新判读：不是音频

`output/s5_scratch_8m.bin`（`0x8F000000..0x8F800000`，8,388,608 B，SHA-256 `924edf175dc5095df30bcf2c8e061690e94fca8e32bf231b0e86a5d83c43013e`）的统计：

- **每个字节与 `0x55` 的 Hamming 距离分布**（bit flips from 0x55）：

  ```text
  distance: 0        1        2        3       4      5     6    7   8
  count:    1,172,626 2,617,180 2,549,349 1,428,600 499,099 105,840 14,457 1,257 200
  ```

  即整段基本是 **0x55 填充 + 0–2 bit 翻转**，不是 PCM 波形。
- 字节熵（首 1 MiB）≈ 5.41；top byte `0x55`（14.0%），其次 `0xD5/0x5D/0x54/0x44/0x45/0xCD/0x4D` 等 0x55 的邻近值。
- `0xDEADBEEF` 恰在 `0x8F300000`，后随 4 B 0；`0xCCCCCCCC` 在 `0x8F7F1000`，后随 `0x00000001`（与 `DECRYPTION_WORKLOG` 的 setflag marker `0x8F7F1004=1` 一致）。
- 无 `RIFF`、无 `LMXT`、无 `hsqs`、无 ASCII 音频头；按 s16 解码是高频噪声，且整段 RMS 近似常数（≈19k），没有音频的静音/包络。
- 结论：这是 **DDR 测试/保持（retention）类 pattern 的残留**，不是“官方音频内容”；不能用它来证明 `0x8F0E0000..0x8F1F0000` 是官方音频。  
  【实测】dump 统计；【推测】来源为 DDR 测试/保持测试；与 `VERIFIED_FACTS §12` 的“空闲态填 0x55”记录方向一致。

### 3.8 Canary：`0x8F200000` 可被官方播放路径 DMA 读取

- 写入：4,096 B 440 Hz 正弦到 `0x8F200000`；声音表 slot 1 → `addr=0x0F200000, size=0x800`。
- 播放：GDB 调 `s5_sound_post_play_msg(1,1)`。
- trace：`write +0x18 = 0xf200000`、`write +0x1c = 0x1000`、`captured ... src=0xf200000 bytes=4096 nonzero=2047`。
- WAV 数据与 canary **逐字节相同**（SHA 前 16 位 `6dece86c0b91b6b9`）。
- 播放前后池 diff：**仅 `0x8F200000/0x8F200400/0x8F200800/0x8F200C00` 四个 1 KiB 块变化**；canary 外 0 非零字节；canary 本身完整。  
- 表项随后恢复为 `addr=0x06AA3180, size=0x3880`。  
- 本次官方-only 基线没有出现“系统错误”；这与旧 `p5_poke_lo` 的“写 8 KiB 零 → 系统错误”不直接矛盾，因为旧实验包含 Luminol live SFX/MemDiag/SVC 写路径，变量不止“地址”。  
  【实测】`/tmp/exp03/canary.py`、`canary.wav`、`canary_pre_pool.bin`、`canary_post_pool.bin`。

---

## 4. 区间表（`0x8F000000..0x8F800000`）

> “官方写”指 QEMU 中官方固件/官方 DMA 的写；Luminol 自己的固定区只作备注，不计入官方写。  
> 【实测】= 本次 QEMU 快照/trace；【代码推导】= 源码/表；【推测】= 未闭合。

| 区间 | 大小 | 本次观察到的官方写 | 触发 | 证据 | 判定 |
|---|---:|---|---|---|---|
| `0x8F000000..0x8F0C0000` | 768 KiB | 无 | boot/UI/menu/playback/media-timeout | 121+31+20 快照全 0；0 变化 | 【实测】未使用；仅经 SFX 分配器 |
| `0x8F0C0000..0x8F0E0000` | 128 KiB | 无 | 同上 | 同上；Luminol LUT 注册区 | 【实测】官方未写；Luminol 已登记 |
| **`0x8F0E0000..0x8F1F0000`** | ~1.06 MiB | **无** | 同上 | 同上；真机 dump 为 0x55 测试 pattern | 【实测】无官方音频证据；【推测】空闲/测试残留，不等于安全 |
| `0x8F1F0000..0x8F200000` | 64 KiB | 无 | 同上 | 同上；Luminol 栈 | 【实测】官方未写；Luminol 专用 |
| **`0x8F200000..0x8F300000`** | 1 MiB | **无**（canary 除外） | boot/UI/menu/playback/media-timeout/提示音 | 快照全 0；canary 4 KiB 被 DMA 读出且未被覆盖 | 【实测】UI SFX 安全起点；录像未知 |
| `0x8F300000..0x8F301000` | 4 KiB | 无 | 同上 | 快照全 0；Luminol diag | 【实测】官方未写；Luminol 专用 |
| `0x8F301000..0x8F400000` | ~1 MiB | 无 | 同上 | 快照全 0 | 【实测】官方未写；仅经分配器 |
| `0x8F400000..0x8F660000` | 2.4 MiB | 无 | 同上 | 快照全 0；Luminol wallpaper 注册 | 【实测】官方未写；Luminol 专用 |
| `0x8F660000..0x8F800000` | 1.6 MiB | 无 | 同上 | 快照全 0；Luminol 文件暂存未登记 | 【实测】官方未写；Luminol 自冲突风险 |

**重要边界**：本次只能证明“官方 UI/启动/错误路径不写”。录像/录音、movie 音频、`music` 分区播放、以及真机上的官方堆分配，均未被本次 QEMU 覆盖。  

---

## 5. 对 Luminol SFX 分配器的含义

1. **保留 `0x8F200000` 作为 first-fit 起点**：  
   - 它在 Luminol 栈 `0x8F1F0000..0x8F200000` 之上，天然避开栈。  
   - Canary 证明该地址可被官方 AVIO ch1 DMA 读取，且官方播放不会覆盖。  
   - 本次所有 boot/UI/错误路径都不写它。  
   【实测】+【代码推导】`feat_sfx.c:204`。

2. **不要再把 `0x8F0E0000..0x8F1F0000` 称为“官方音频”**：  
   - 28 项官方音效没有一项指向池；真机 dump 也不是音频。  
   - 它仍是 **未登记、所有权未闭合** 的旧 MemDiag 区；当前 `range_conflicts()` 不保护它。  
   【实测】+【代码推导】`ui_gfx.c:62-68`。

3. **当前回绕循环会分配 `0x8F0E0000..0x8F1F0000`**：  
   ```c
   for (a = SCRATCH_PHYS_START; a + need <= LMN_STACK_PHYS_START; a += 1024)
   ```
   即上窗口满后会从 `0x8F000000` 扫到 `0x8F1F0000`，包含该段。若决定“隔离”，必须把 `0x8F0E0000..0x8F1F0000` 加入注册表/隔离表，而不是只改注释。  
   【代码推导】`feat_sfx.c:208-211`。  

   代价：该段 ~1.06 MiB，约等于 4 个 3 s 满长 slot；隔离会降低 28 槽满载时的容量。若不隔离，应在发布说明中明确“回绕可能使用旧 MemDiag 区，真机录像未验证”。

4. **容量提醒**：上窗口 `0x8F200000..0x8F800000` 内还有 wallpaper `0x8F400000..0x8F660000` 与 diag `0x8F300000..0x8F301000`；first-fit 实际可用是分段的。28 个 3 s 满长 slot 不可能全部放下，分配器应在满时返回失败，而不是无限回绕覆盖 live slot。  
   【代码推导】注册表 + `feat_sfx.c`。

5. **`0x8F200000` 旧“写零报错”单样本不能作为地址敏感证据**：  
   - 本次 4 KiB canary 写入 + 官方播放无错误；旧实验用的是 SVC 逐半字写 + Luminol live SFX/MemDiag/Save&Exit，变量更多。  
   - 需要控制实验区分“地址”“写入内容”“SVC 写路径/时序”“Luminol live slot”四者。  
   【推测】旧错误更可能是 Luminol 状态/写入路径，而不是 `0x8F200000` 本身；【待验证】。

---

## 6. 复现脚本/产物索引

| 文件 | 用途 |
|---|---|
| `/tmp/exp03/pilot.py` | 首次 boot + 35 s 快照，确认池全 0、声音表位置 |
| `/tmp/exp03/bootscan.py` | `-S` + QMP `cont`，200 ms × 121 次 8 MiB 快照 |
| `/tmp/exp03/inter.py` | 向导/菜单/回放/半按/全按/录像尝试 + 逐事件快照 |
| `/tmp/exp03/call_sound.py` | GDB `b .` 落点调用 `s5_sound_post_play_msg`，验证 id1/id5 |
| `/tmp/exp03/longrun.py` | 150 s UI + 声音 + media-timeout，5 s 快照 |
| `/tmp/exp03/noskip.py` | `SKIP_RES_SVC=0` / `SKIP_MEDIA_INIT=0` 对照 |
| `/tmp/exp03/canary.py` | 4 KiB canary @ `0x8F200000`，表项改/还原，DMA/WAV 校验 |
| `/tmp/exp03/movie2.py` | movie 模式 + 快门尝试（无 SD，得到“无记忆卡”） |

关键产物：

```text
/tmp/exp03/sound_pre_snd.bin        # 28 项官方声音表
/tmp/exp03/sound.err                # id1 trace: src=0x6aa3180 len=0x7100
/tmp/exp03/long.err                 # id1 + id5 + media-timeout
/tmp/exp03/sound_audio.wav          # id1 28,928 B
/tmp/exp03/long.wav.01              # id5 95,104 B
/tmp/exp03/canary_pre_pool.bin      # 全 0
/tmp/exp03/canary_post_pool.bin     # 仅 4 个 1 KiB 块非 0（canary）
/tmp/exp03/bs_t0000.bin .. bs_t0120.bin
/tmp/exp03/lr_t000.bin .. lr_t150.bin
```

关键命令（简版）：

```sh
# bootscan
python3 /tmp/exp03/bootscan.py
# 150 s long run
python3 /tmp/exp03/longrun.py
# 播放 id1 / id5
python3 /tmp/exp03/call_sound.py 1 5
# canary
python3 /tmp/exp03/canary.py
# 不跳过 resource service / media init
python3 /tmp/exp03/noskip.py res0 0 1 60
python3 /tmp/exp03/noskip.py med0 1 0 60
```

---

## 7. 剩余未知与下一步实验

| # | 未知 | 为什么本次没闭合 | 下一步（≤2 个） | 判据 | 时间盒 |
|---:|---|---|---|---|---|
| U1 | 录像/录音时官方是否写 `0x8F200000..0x8F300000` | QEMU 无 SDHCI/media；`pvc03v` 只建模 AVIO ch1 播放，不建模录音 DMA；movie 模式只到“无记忆卡” | 真机 canary：`0x8F200000` 放 4 KiB tone → 录 10 s 视频 → 读回；同做 `0x8F0E0000` 与 `0x8F700000` 对照 | 录像后 canary 不变＝该段安全；被改写＝录像所有 | 1–2 h |
| U2 | `music` 分区/影片音频播放是否把 PCM 放进池 | 无 SD/媒体模型，无法触发 `music` 播放 | 真机播放带音频片段，前后 dump `0x8F000000..0x8F800000`；或 QEMU 增加媒体/录音模型 | 池出现可重复音频范围 | 2–4 h |
| U3 | 池的真实 owner（free heap / record buffer / DDR test） | 真机 dump 是 0x55 测试 pattern，只能说明“当时不是音频”，不能说明分配器以后不用 | 找官方 allocator 的 pool 描述符；或在真机录像时看分配器高水位 | 找到 base/size 或看到分配 | 2–4 h |
| U4 | `0x8F200000` 旧“写零错误”的充分原因 | 本次 canary 用 GDB 写，旧实验用 SVC + Luminol；变量不止地址 | 控制实验：SVC 写 8 KiB 零 vs 回写同字节 vs GDB 写，均在 Luminol + Save&Exit 下 | 只有 SVC 零写错＝路径/时序；只有某地址错＝地址敏感 | 45–90 min |
| U5 | 其他 DMA 通道（ch0/2）是否碰池 | QEMU 只覆盖 `0x7C140600+0x18/0x1c` | 在 `pvc03v.c` 增加 ch0/2 只读 trace，或真机 GDB 观察描述符 | 出现池地址 | 2–4 h |

**建议顺序**：先做 U1（真机 canary，直接回答“录像是否碰池”），再做 U4（旧错误归因），U2/U3 按需。  

**停止规则**：如果 U1 显示录像会写 `0x8F200000`，不要再把该段当 UI SFX 安全区；应把 first-fit 移到录像不用的区间，或加录像态门控。若 U1 显示不写，则 `0x8F200000` 可作为 UI+录像的统一起点，但仍需 U4 解释旧错误。

---

## 8. 对知识地图的修正建议（只记录，不改原文件）

1. `DC_S5_FIRMWARE_KNOWLEDGE_MAP §4.4/§6.2` 的“官方音频/暂存池”应降级为：  
   **“8 MiB scratch/free/unknown；官方 28 项 UI SFX 的 PCM 在 program 镜像 `0x06A82500..0x06BB8500`，不在池；录像/录音对池的使用未验证。”**  
   【实测】+【代码推导】。
2. `0x8F0E0000..0x8F1F0000` 不应再写“官方音频”；应写“旧 MemDiag；未登记；无官方音频证据；录像未知”。  
   【实测】+【推测】。
3. `0x8F200000` 的“写 8 KiB 零曾触发系统错误”应标注为“单样本、与 Luminol live SFX/MemDiag/SVC 写路径混杂；本次 4 KiB canary 未复现”。  
   【实测】本次负结果；【待验证】旧样本。
4. `s5_scratch_8m.bin` 的说明应加一句：**“0x55 填充 + 位翻转分布，是 DDR 测试/保持 pattern，不是音频 PCM；不能作为音频范围证据。”**  
   【实测】。

---

## 9. 证据等级汇总

| 结论 | 标签 | 证据 |
|---|---|---|
| 28 项官方音效 PCM 在 `0x06A82500..0x06BB8500` | 【实测】+【代码推导】 | 运行期表 dump + 两次 DMA trace + `src/sound/README` |
| UI 音效 DMA 不经过 8 MiB 池 | 【实测】 | id1/id5 src 均在 program 镜像；池前后全 0 |
| boot/UI/menu/playback/media-timeout 不写池 | 【实测】 | 121+31+20 次 8 MiB 快照全 0；含错误框 |
| `0x8F200000` 可作 SFX 源且播放不覆盖 | 【实测】 | canary DMA `src=0x0F200000 len=0x1000`，WAV 逐字节一致，仅 4 块变化 |
| `0x8F0E0000..0x8F1F0000` 不是官方音频 | 【实测】+【推测】 | 无官方写；真机 dump 是 0x55 测试 pattern；`program.bin` 中该地址的 4 B 字面量出现 0 次（不排除运行时计算地址） |
| 录像/录音是否用池 | 【推测】/未知 | QEMU 未建模；movie 仅到“无记忆卡”；`AVIO_AUDIO_Rec_Start(base_adr,...)` 存在但调用者未定位 |
| 池可能是 free/scratch 或 record buffer | 【推测】 | 0x55 pattern + 无 boot/UI 写；二者尚未区分 |

---

*本实验为只读内存所有权实验；唯一一次池写入是 §3.8 的 4 KiB canary，位于一次性 QEMU 私有 flash，播放后已退出丢弃；未对仓库源码/官方镜像/Phase 5-6 代码做任何修改。*
