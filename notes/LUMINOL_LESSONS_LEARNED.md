# Luminol / S5 衍生开发：Phase 5–6 经验教训、调试时间盒与提交门禁

> 版本：v1.0 ｜ 日期：2026-11-29 ｜ 基线：`main @ 1d6a67e5e9dff3e421c32f0cbd83fbfb8bbb8dc4`（Phase 6 已本地提交，未 push）
> **第一目标：避免下一个 Luminol/S5 衍生功能再出现“单个问题调 20+ 小时”的盲试。**
> 适用范围：Luminol 模块（`feat_*`）、S5 固件热补丁、QEMU `pvc03v` 模型、测试脚本/基础设施、笔记与交接文档。本文不要求每条教训都对应一个可 patch 地址；模块构建、hook 生命周期、QEMU 测试、调试流程、文档卫生、衍生项目工作流都算“二次开发”成果。
> 证据标签：【已实测】有 QEMU 实跑/截图/内存转储/命令输出；【代码推导】由源码、链接脚本、反汇编必然推出；【待验证】有线索但未经实验确认，必须写清所需实验。
> 配套：[`LUMINOL_STABILITY_PLAYBOOK.md`](LUMINOL_STABILITY_PLAYBOOK.md)（工程契约）、[`LUMINOL_DEV_HARNESS_AND_ASSETS.md`](LUMINOL_DEV_HARNESS_AND_ASSETS.md)（测试协议）、[`LUMINOL_DOCS_AUDIT_2026-11-29.md`](LUMINOL_DOCS_AUDIT_2026-11-29.md)（37 条文档不一致）。

---

## 0. 怎么用这份文档

- **刚接手项目**：先读 §1（时间盒/决策树），再读 §2（复发失效模式）和 §8（提交前检查清单）。
- **正在调一个具体问题**：直接跳到 §1.3 的四类症状决策树；每步都给了命令或代码位置。
- **要改内存/加 hook**：读 §3.1–§3.3；先过 BSS 与 scratch 门槛，再动代码。
- **要改测试/文档**：读 §4–§5；测试必须能证明“它真的测到了”，文档必须区分历史值与最终值。
- **要上真机**：读 §6；QEMU 绿了不等于真机通过。
- **范围说明**：本文的“二次开发”是宽口径——Luminol 模块、S5 固件热补丁、QEMU 模型、测试基础设施、文档/RE 工作流都算；地址/ABI 只是其中一类证据，不要求每条教训都映射到可 patch 地址。

本文不是 playbook 的摘要。它回答三个问题：**为什么会被烧、怎么在 30–45 分钟内证伪一个假设、下次怎么不重犯。**

---

## 1. 调试时间盒与决策树（第一目标）

### 1.1 20+ 小时是怎么花掉的：真实反模式复盘

| # | 反模式 | 本次真实例子 | 当时的错误假设 | 实际根因 | 本可更快的实验 | 建议时间盒 |
|---:|---|---|---|---|---|---|
| 1 | **无证据换地址** | 早期把 `0x06380000` 之后当“空闲 overlay”，反复搬 LUT/JPEG 缓冲；后来又在 `0x8F0E0000`、`0x8F200000` 之间试 | “读出来是 `0x00`/`0xFF`，所以可写” | `0x06360000..0x063B0000` 是官方运行期搬入/清零区；`0x06320000..0x06350400` 也是官方装入；`0x8F000000..0x8F800000` 是官方音频池 | 先做 4 KiB 页 diff + `pmemsave` 三次采样 + 写哨兵走 Save & Exit；30 min 内可否定 | 30–45 min |
| 2 | **同时改多个变量** | Phase 6 集成期同时动 BSS、JPEG 解码器、2.4 MiB cache clean、MemDiag、wallpaper、QEMU guard | “一起改完再跑 canonical” | handoff §3 列出的 6 个问题彼此独立；任何一个都能单独报错 | 每个改动单独 build + 单功能 boot；用 `luminol_cfg_t` 开关逐项禁用 | 每次 20–30 min |
| 3 | **直接跑完整 canonical** | Phase 5 全量 4 功能 + Save & Exit 每轮约 8 min；大量轮次花在“看整体过不过” | “先看整体” | 多变量耦合，失败无法归因；canonical 只适合验收，不适合定位 | 先跑最小复现：Phase 6 only / `p5_nomem` / `p5_poke_same` vs `p5_poke_hi`；再跑 canonical | 最小 5–10 min；canonical 只做验收 |
| 4 | **用截图均值猜原因** | `p5_8d` 错误时 mean 4.99、干净时 26.71；过渡帧 mean≈8 曾被冻结；带壁纸后干净值变成 61.68–64.19 | “mean 低就是 wallpaper/BSS 问题” | 均值只反映亮度；对话框、过渡帧、壁纸都会改变均值；它不能指出原因 | mean + unique colors + 关键像素 + eep/hook bytes + `diag->reserved[]`；先 dump 再断言 | 20–30 min 建立判别器 |
| 5 | **忽略 QEMU 100 s media timeout** | 长会话必现“请关闭相机，然后重新打开”，被当成 Luminol 的 bug | “Phase 5/6 把官方状态机弄坏了” | QEMU 无 SDHCI/media 模型；`0x067AFE58` 轮询 `0x08AB0EB4+1`，约 100 s 后走 `0x067B0064` 弹 UI event 8/code `0x201`（早期口述有 50 s 说法；以实测日志为准） | 同 duration、feature off 跑一次；若仍弹窗就是 QEMU，不是模块 | 2–5 min |
| 6 | **把 BSS/scratch/JPEG/cache/DMP 混在一起** | Phase 6 集成期 6 个独立问题；修一个另一个还在，看起来像“同一个内存 bug” | “都是内存问题，一起改” | 每个问题有不同证据链：BSS 越界、池别名、栈上解码、广播 cache、DMP 所有权 | 一次只保留一个 feature 的 build matrix；每项单独复现、单独记录 | 每项 30–60 min |
| 7 | **用 SVC 扫 8 MiB** | `p5_poke_free.py` 用 8,192 次 1 KiB 往返找空闲块，boot 时序被打乱，菜单打不开 | “SVC 读是只读的，应该安全” | 每次往返都耗时；读 live DMA 缓冲还有副作用；boot 时序被改变 | 用 QMP `pmemsave` 一次 dump 8 MiB，宿主侧分析 | 5 min |
| 8 | **断言在 dump 前** | `p5_wall_dump.py` 在壁纸可见性断言处中止，FB dump 代码在断言之后，一张现场都没抓到 | “先断言再存证” | 失败时最需要现场；断言会提前退出 | 所有 dump 放在 assert 前；`finally` 统一落盘 | 10 min |
| 9 | **单样本负对照** | `0x8F200000` 写 8 KiB 零只跑 1 次，无法区分“地址敏感”还是“写动作触发” | “一次报错就够了” | 需要重复 + 非零模式 + 不同地址对照 | 3 次重复 + `0xA5` 模式 + `0x8F700000` 对照 | 15–30 min |
| 10 | **硬编码符号** | Phase 5 用 `0x8637D444/0x8637D44A`，临时脚本用 `0x8637F414/0x8637F41A`；同一天两套地址 | “上次读这个地址是对的” | 重编译后 `.bss` 漂移；测试读到旧地址仍“通过” | `nm` 动态解析；符号缺失直接 fail | 5 min |
| 11 | **条件复制 flash** | `if not exists: copy`；第二次跑继承上次 eep 状态 | “/tmp 已经是私有副本” | 文件存在但状态脏；复跑不可重复 | 无条件 copy + 断言 `/tmp` + sha256 before/after | 2 min |
| 12 | **把注释/handoff 当事实** | handoff 说“pre-DMP blend”，代码 pre-composite 分支已禁用；handoff 说 `eep_ow ✅`，测试没开 `FLASH_ALLOW_WRITE`（审计后已修） | “文档写了就是实现了” | 注释/总结可能描述旧方案、意图或未落地代码 | 读执行分支 + 看 telemetry 计数器 + 跑最小实验 | 10–20 min |
| 13 | **端口冲突 / boot 期挂 GDB** | GDB `12379` 被占，`gdb_invoke` 连到旧 guest，随机断言失败；boot 期断点改变时序，菜单打不开 | “QEMU 坏了/模块坏了” | QEMU 不报端口占用；断点改变 boot 时序 | 唯一端口 + `ss -ltnp`；`-S` + QMP `cont`，导航到位后 `stop` 再 attach | 5–10 min |

**共同点**：真正浪费时间的是“没有判别器的尝试”，不是“改代码”本身。每次尝试前先问：**这个实验能证伪什么？** 如果答不上来，就不要跑。

### 1.2 强制调试协议

#### 1.2.1 每个假设先写一张卡

```text
假设：
只改的变量（一次只能一个）：
控制组（不改的那个 build/配置）：
预期结果（数值/字节/截图/计数器）：
接受判据：
拒绝判据：
最大时间盒：30–45 min
证据保存路径：/tmp/<tag>/
```

没有“接受/拒绝判据”的假设，不允许开始跑测试。没有控制组的实验，不允许得出因果结论。

#### 1.2.2 一次只改一个变量

- 一次 build 只改一个 feature/一个常量/一个 hook 站点。
- 保留上一版 known-good 二进制与配置；失败时先回到 known-good 复跑，确认环境没坏。
- 需要同时验证多个改动时，用 `luminol_cfg_t` 开关或编译期宏拆成多个 build；不要在一个 build 里“全开”。

#### 1.2.3 每次运行必须保存的证据包

缺一不可：

1. 测试完整日志（stdout/stderr、`qemu.err`、UART）。
2. 当前屏幕 PNG（必要的话保留 PPM）。
3. `p5_8d` / 目标帧的 **mean + unique colors + 关键像素**：
   ```python
   from PIL import Image, ImageStat
   im = Image.open(path).convert("RGB")
   mean = sum(ImageStat.Stat(im).mean) / 3.0
   colors = len(im.getcolors(maxcolors=1 << 24))
   px = {p: im.getpixel(p) for p in
         [(480, 300), (820, 24), (60, 355), (650, 440)]}
   print(f"mean={mean:.2f} colors={colors} px={px}")
   ```
   参考基线：错误对话框 mean≈5.0；无壁纸官方菜单≈26.7；带壁纸菜单≈61.7–64.2。**unique colors 与关键像素是防止“均值碰巧接近”的第二道判别器。**
4. `arm-none-eabi-nm -n output/luminol/mod_luminol_menu.elf` 的完整输出；至少记录 `__bss_end`、`g_slot_snap_valid`、`g_cfg`、`g_ctx`。
5. 私有 flash 证明：`sha256sum` 前后值、路径以 `/tmp/` 开头、不是 `output/qemu/flash_full.bin`；关键内存/帧缓冲做 SHA-256（eep 64 B、LUT slot、FB 采样区）。
6. eep 64 B：`read_bytes(svc, 0x862BA000, 64).hex()`；哨兵 `read_bytes(svc, 0x862BA1FE, 2).hex()`。
7. 所有相关 hook 站点字节（原始/当前），以及 `diag->status/detail/mod_rc/reserved[]`。
8. 如果涉及壁纸：`g_swap_blend_ok`、`g_present_blend_ok`、`g_swap_blend_no`、`g_swap_page74/page7c`。

#### 1.2.4 两次假设失败 → 停止改代码

连续两个假设被拒绝后，**不允许继续“换个地址/换个阈值/再跑一次”**。必须转为以下之一：

- 加 telemetry：在关键分支写计数器/最后地址/最后像素到 `0x8F300100` 或 `diag->reserved[]`。
- 做最小复现：只保留一个 feature，固定输入，缩短会话。
- 做控制实验：feature on/off、BMP vs JPEG、带/不带 wallpaper、短/长会话、same-bytes vs zero-bytes。
- 写交接：把已排除的假设、证据、下一步实验写清楚，换人/换会话继续。

#### 1.2.5 停止条件（命中即停，不要“再试一次”）

| 停止条件 | 说明 | 下一步 |
|---|---|---|
| 关掉 feature 后症状仍在 | 不是 feature 代码，是环境/测试/QEMU/官方基线 | 查 QEMU media timeout、flash 状态、boot 时序 |
| 只在约 100 s 后出现 | QEMU media timeout 的典型特征 | 同 duration、feature off 复跑；查 `0x067B0064` guard |
| 只在大 BSS/大数组后出现 | 内存所有权问题 | 查 `__bss_end`、官方运行期区、scratch 注册 |
| 只在 JPEG 路径出现，BMP 干净 | 解码器状态/栈/BSS | 把解码器状态放栈上；对比 `__bss_end` |
| 只在 wallpaper 路径出现 | DMP/FB 所有权或 cache | 查 blend 点、FB 选择、`vgFinish`、page marker；连续两次 pre-composite 失败就放弃前移，改用 page/present hook |
| 只在第二次运行出现 | flash/eep 状态污染 | 无条件私有 flash；sha256 对比 |
| 只在冷 boot/第一次运行出现 | 初始化/时序 | 有界轮询；记录 boot 时间线 |
| 只在 GDB attach 后出现 | 调试器扰动 | 改为 `-S` + QMP cont，导航后 stop 再 attach |
| QEMU 无 cache/audio/WDT 语义 | 真机才有的行为 | 标记待真机；不要用 QEMU 结果否定/确认 cache/audio/WDT 问题 |

#### 1.2.6 升级路径

```text
QEMU 最小复现（单 feature + 固定输入）
  → QEMU canonical（全功能 + Save & Exit）
    → 真机（只在有回滚路径、且 QEMU 已排除环境因素时）
      → 仍无法解释：记录 known issue + 复现命令 + 已排除假设，停止盲试
```

**不要**用“再换一个地址试试”当升级路径。

### 1.3 四类症状决策树

#### A. 功能不生效（菜单项无反应、LUT 不烘焙、SFX 不替换）

先查“有没有加载/有没有调用”，再查“调用后有没有被覆盖”。

1. **模块加载了吗？**
   - 读 `diag`：`status == 0x4C4D4F4B`、`mod_rc == 0x20261127`、`reserved[0] == 0x554E4D4C`（`"LMNU"`）。
   - 命令：测试里的 `read_diag(svc)`；真机 `S5_SVC_BACKEND=qemu python3 tools/s5_status.py`。
2. **配置生效了吗？**
   - 读 `g_cfg`（ELF `nm` 取地址）与 `diag->reserved[1..3]`；确认 `apply_settings()` 在 boot 与菜单退出都跑了。
   - 常见坑：`reserved[4]` 有双语义（进菜单 `++`，加载完成被 `cfg_loaded` 覆盖），不要拿它判断“进过几次菜单”。
3. **hook 装上了吗？**
   - 读站点字节，和 `nm` 解析出的目标地址重新编码的期望值比较；不要只看“字节变了”。
   - LUT：`0x068243C0` 原 `E92D 43F0` → B.W；`0x066AE770` 原 `D013` → `E013`。
   - Wallpaper：`0x072895F8/0x0728962E`（page compose）、`0x0728A3B8`（present）、三个 eglSwap 站点（pass-through）。
4. **hook 被调用了吗？**
   - 看命中计数器：`g_swap_hits`、`g_present_calls`、`g_present_blend_ok`、`g_swap_blend_ok`、`g_lut_*` telemetry（`0x8F300100`）。
   - 计数器为 0：站点没命中/被过滤/目标地址错；不要继续调算法。
5. **过滤条件把它挡了吗？**
   - LUT：`g_lut_enabled`、`va_mon == 1`、`va_id < 5`、`lut_ptr` 的 `0x0001BEEF`、`out_jpeg != 0x10000000`、`w/h`、NV16 条件。
   - Wallpaper：`g_bg_enabled && g_bg_ready && !g_bg_suspended`、`page+0x74/+0x7C == 0xFF010101`、`page+0x2C == surface`、双蓝线守卫。
6. **效果被覆盖了吗？**
   - 看 FB A/B 哪块被写、哪块在扫描；`surf+0x0E` 是轮转索引，不是“当前显示块”；`surf+0x10/+0x14` 固定是 B/A，不是 front/back。
   - Wallpaper 不要在 eglSwap 后写；当前代码在 page compositor `orig()` + `vgFinish()` 后写。
7. **测试本身对吗？**
   - 符号是否来自 ELF；flash 是否私有；是否冻结了过渡帧；端口是否撞了；GDB 是否在 boot 期 attach。

#### B. 系统错误（“请关闭相机，然后重新打开”）

这是官方主动弹出的错误对话框，不是看门狗/崩溃/任务挂死。先排除 QEMU，再查内存所有权。

1. **同 duration、feature off 复跑**：若仍弹窗，优先查 QEMU media timeout（约 100 s）与 flash 状态。
2. **BSS 越界？** `arm-none-eabi-nm -n ... | grep __bss_end`，必须 `<= 0x06380000`；同时看 `.text+.data` 是否已接近。
3. **scratch 撞了？** 检查 `ui_gfx.c:62-68` 注册表；SFX slot 范围是否覆盖 LUT/stack/wallpaper；`0x8F660000..0x8F800000` 文件暂存是否被分配。
4. **MemDiag 读了 live SFX/DMA？** 第二次进 MemDiag 时最容易触发；确认扫描前解析 sound table 并跳过 live 范围。
5. **cache clean 广播？** 2.4 MiB 全量 `cache_flush` 会广播 `ICIALLUIS/BPIALLIS`；确认用 `bg_dcache_clean` 的 data-only 分块版本。
6. **eep/哨兵？** 读 `0x062BA000` 64 B 与 `0x062BA1FE`；确认 `cfg_save_to_eep` 写前检查哨兵，写后也应复检。
7. **Save & Exit 顺序？** 确认当前 hook 架构对应的 suspend/repaint 顺序；不要把 eglSwap 时代的顺序套到 page/present hook。
8. **保存现场**：截图 + mean + 关键像素 + eep + hook 字节 + `diag`；不要只留一句“报错了”。

#### C. 画面黑 / 壁纸不可见 / 颜色不对

1. **blend 真的执行了吗？** 看 `g_swap_blend_ok` / `g_present_blend_ok` / `g_swap_blend_no`；计数为 0 先查 hook/guard，不要调透明度。
2. **写的是显示中的 FB 吗？** `screendump` 与 FB A/B 的 4–8 个采样点比对；A/B 内容差异大时，5/6 vs 1/6 的判别力足够。
3. **写的时间对吗？** 当前有效路径是 page compositor 调用点：`orig()` → `vgFinish()` → blend；pre-composite 分支已禁用（`feat_menu_bg.c:1053-1059`）。eglSwap 是 pass-through。
4. **guard 对吗？** `page+0x74/+0x7C == 0xFF010101`、`page+0x2C == surface`、双蓝线；Live View/深色对话框不能被误判。
5. **cache 对吗？** 写 FB 后 data-only `DCCMVAC` + `dsb sy`；每 64 KiB `ui_sleep_ticks(1)`；不要广播 I-cache invalidate。
6. **测试帧对吗？** 固定 `sleep(3.5)` 可能冻结过渡帧；用有界轮询，接受 `mean >= 60` + 两个壁纸点 + `panel` 亮 + 非错误对话框，并保存 trace。

#### D. 间歇失败 / 时序敏感

1. **先跑 3 次**，记录每次时间戳、mean、关键像素、eep `save_count`；不要用单次失败下结论。
2. **flash 是否私有且干净？** 无条件 copy、sha256 前后对比、路径 `/tmp`。
3. **会话是否超过 ~100 s？** QEMU media timeout 会让“跑得久”看起来像“功能不稳定”。
4. **按键时序是否足够？** QMP 单客户端；`--hold`/`wait` 是否跨过去抖；boot 期不要挂 GDB。
5. **端口/套接字是否撞了？** 1234/12345/12369/12379/12381 固定分配；临时探针用 12391+；`ss -ltnp` 检查。
6. **多核/cache/DMP 竞态？** 加 telemetry（最后 PC/LR、最后 FB、最后 page marker），不要靠“再跑一次”。

### 1.4 时间预算与交接

| 阶段 | 建议上限 | 硬停止 | 产出 |
|---|---:|---:|---|
| 首次定位（症状→一个可证伪假设） | 60 min | 90 min | 假设卡 + 证据包 |
| 最小复现 | 45 min | 90 min | 一条可重复命令 + 失败截图/字节 |
| 修复 + 单点验证 | 45 min | 90 min | diff + 前后证据 |
| canonical 回归 | 60 min | 90 min | 全量日志 + 通过判据 |
| **单个问题总预算** | **4 h** | **4 h** | 超过必须写交接，不再盲试 |
| 真机升级 | 只在 QEMU 最小+canonical 通过后 | — | 回滚路径 + 试拍计划 |

**4 小时到了还没定位，正确动作不是“再试一个地址”，而是写交接：**

```text
现象（一句话）：
最小复现命令：
已保存证据路径：
已排除的假设（每条写实验与结果）：
当前最可疑的 1–2 个假设：
下一步实验（最多 2 个，每个带判据/时间盒）：
回滚/安全状态：
```

---

## 2. 复发失效模式总表（Phase 5/6 实证）

> 每行都按“触发条件 → 症状 → 根因 → 快速判定 → 永久规则”组织。没有地址/ABI 的条目（测试、文档、流程）同样按这个结构执行；地址只是证据的一种。

| # | 失效模式 | 涉及位置/ABI | 症状 | 根因 | 证据 | 快速判定 | 永久规则 |
|---:|---|---|---|---|---|---|---|
| 1 | **模块 `.bss` 越过官方运行期区** | 模块 `0x06374000`；WIN0 `0x06371000..0x063B0000`；安全线 `0x06380000`；`body_ver @ 0x063B0000` | Save & Exit 后“请关闭相机，然后重新打开”；菜单本身可能仍能画 | `luminol_stub.c:244-247` 在挂载 hook 内清零 BSS；越界后覆盖官方 `0x06380000..0x063B0000`，延迟到官方消费时才炸 | 最终 `__bss_end=0x0637E1F3`、BSS 7,307 B；handoff §3.1 记录集成期曾越线；`s5_program_ram.bin` 该段全 `0x00` | `nm __bss_end`；`mk_luminol --inspect`；实验 C（待做）：把 `.bss` 人为撑到 `0x06385000` 复现 | `__bss_end <= 0x06380000`；新增静态数组先算预算；链接期 ASSERT + 运行期 self-check |
| 2 | **WIN1 `0x0F...` 与 PA `0x8F...` 别名** | `0x0F000000..0x0F1FFFFF` == `0x8F000000..0x8F1FFFFF`；`pvc03v.c:4820-4832` `low_alias` | 以为在用“独立扩展窗口”，实际覆盖 8 MiB 音频池；音频/系统错误延迟出现 | `VA 0x0F0C0000 → ram+0x0F0C0000 → PA 0x8F0C0000`；WIN1 不是独立 RAM | 别名探针：写 `0x0F0C0000` 读 `0x8F0C0000` 同字节；`luminol_api.h:22`/`mk_luminol.py:32` 的“独立窗口”注释误导 | 写 pattern 到 `0x0F0C0000`，从 `0x8F0C0000` 读回；或 QEMU `xp` 两个地址 | 永不把模块/BSS 放 WIN1；固定缓冲登记 **PA**；文档/注释同时写“别名” |
| 3 | **固定 scratch 撞 SFX/音频/栈** | SFX 池 `0x8F000000..0x8F800000`；旧 first-fit 从 `0x8F000000` 起；LUT work `0x8F0C0000`、snap `0x8F0D0000`；stack `0x8F1F0000..0x8F200000` | SFX Slot #1 覆盖 LUT/MemDiag/栈；音频异常、系统错误、栈帧被踩 | `range_conflicts()` 只认 LMXTSLOT/其他 slot/stack/diag/wallpaper，不知道 LUT/MemDiag；first-fit 从池头开始 | 修复前 Slot #1 `pa=0x8F000010 size=126,976`，PCM 结束 `0x8F1F0010`，尾 `0x8F1F0810`；覆盖 `0x8F0C0000/0D0000/0E0000` 并压栈 `0x810` B | 读 sound table `0x86E35100` entry 1 的 addr/size；与注册表/LUT/stack 区间比对 | 注册表先行；`range_conflicts()` 首条查 `lmn_region_overlaps`；SFX first-fit 从 `0x8F200000` 起；**临时文件暂存也要登记** |
| 4 | **JPEG 解码器静态状态推高 BSS** | `g_jdec`、`g_jblk[64]`、`g_jmcu_y[4][64]`、`g_jmcu_cb/cr[64]`；模块 `.bss` | BMP 壁纸正常，JPEG 壁纸报系统错误；`__bss_end` 越线 | 解码器状态是 `.bss` 静态数组，体积把 BSS 尾部推过 `0x06380000`（具体增量未保留，handoff §3.2 记录）；不是“数组本身在官方低地址” | `git show 1d6a67e^:luminol/mod/feat_menu_bg.c:166-172` 静态定义；final `feat_menu_bg.c:454-455` 改为栈上 `jpeg_dec_t j_local` | BMP vs JPEG 对照；`nm --size-sort` 看大对象；`__bss_end` 前后对比 | 大解码器/临时表优先放栈（确认栈 ≤64 KiB）或注册 scratch；不要把“BMP 干净”当成“JPEG 算法没问题” |
| 5 | **2.4 MiB cache clean 饥饿** | `960×640×4 = 2,457,600 B`；`ctx->cache_flush` 广播 `ICIALLUIS/BPIALLIS` | 壁纸加载/合成时 UI 卡顿、音频断续、看门狗/系统错误 | 全量 clean 产生约 38,400 次 DCCMVAC（按 64 B 行；handoff 写 76,800，行宽口径应以 CTR 寄存器确认【待验证】），且 I-cache/BP 广播打断所有核 | handoff §3.3；final `feat_menu_bg.c:146-162` 只做 DCCMVAC + `dsb sy`，每 64 KiB `ui_sleep_ticks(1)` | 看是否调用 `ctx->cache_flush(bg, 2.4 MiB)`；QEMU 无 cache 语义，真机才明显 | 数据缓冲只用 data-only clean；分块 + yield；不要从 UI 任务广播 I-cache invalidate |
| 6 | **MemDiag 读 live SFX/DMA** | `SOUND_TABLE_VA=0x06E35100`；8 MiB 扫描；`g_blk_kind` 旧 8 KiB @ `0x8F0E0000` | 第二次进入 MemDiag 时系统错误；扫描时音频异常 | 扫描读到正在被音频 DMA 消费的 PCM；把“只读”当成“无副作用” | handoff §3.4；final `feat_mem_diag.c:87-155` 先解析 live SFX 范围、跳过内容读取、栈上 2 KiB map、每 256 块 yield | 进 MemDiag 前读 sound table；第二次进入是否必现；扫描前后 PCM SHA 对比 | MemDiag 只扫元数据；live DMA 范围只标记不读取；扫描结果不要放回被扫描池 |
| 7 | **Save & Exit 的 suspend/repaint 顺序** | `mod_luminol_menu.c:379-385`；`feat_menu_bg_set_suspended()`；`FN_UI_REPAINT=0x0683291D` | 退出 Hub 后官方页被糊壁纸；或第一帧没有壁纸；或第二次进入状态不对 | 顺序必须匹配当前合成点：eglSwap 时代要 `repaint → 1 帧 → un-suspend`；page/present hook 时代要在返回官方菜单前 `un-suspend`（接受 settle 窗口），让后续 repaint 带上壁纸 | 旧 playbook §4.3/4.4 的 `:342-346` 已过期；final `:379-385` 是 `set_suspended(0) → ui_wait_release → ui_sleep_ticks(30)` | 看 `g_bg_suspended`、`g_settle_until`、`g_swap_blend_ok`；退出后第一帧截图 | hook 生命周期绑定合成点；换 hook 站点必须重推顺序；失败路径恢复原厂 |
| 8 | **壁纸 blend 与 DMP buffer 所有权** | page compositor `0x072890D8`；调用点 `0x072895F8/0x0728962E`；present `0x0728A3B8`；FB A `0x0DA0A800`、B `0x0DD0A800`；`surf+0x0E/+0x10/+0x14` | `g_swap_hits` 增长但截图仍黑；壁纸时有时无；Live View 被污染 | eglSwap 时 CPU blend 与 DMP 清屏/合成竞争；写错 buffer 或被同一次 swap 覆盖；`surf+0x0E` 不是“当前显示块” | playbook §5.2–5.4；final `feat_menu_bg.c:991-1091` 在 `orig()` + `vgFinish()` 后 blend；`913-924` eglSwap pass-through | screendump vs A/B 采样点；`g_swap_blend_ok/no`；`page+0x74/0x7C`；`surf+0x0E` | 不要在 eglSwap 后写 FB；在 page compositor/present 点写；严格 page marker + 双蓝线；写后 `vgFinish/vgFlush` 语义要实测 |
| 9 | **QEMU media-timeout 假错误** | `0x067AFE58` 轮询 `0x08AB0EB4+1`；`0x067B0064` → UI event 8/code `0x201`；QEMU 无 SDHCI | 长会话约 100 s 后弹“请关闭相机，然后重新打开”，与 Luminol 错误无法区分 | QEMU 未建模 media/SDHI；官方状态机超时后走统一错误 UI | handoff §3.6；`mod_luminol_menu.c:28-55, 396-398`；guard `drive==0xFF` + `0x8F300080` magic `"QEMU"` | 同 duration、feature off；看时间是否≈100 s；读 `drive` 与 staging magic | guard 必须双门控；真机 drive 0/1 绝不打补丁；QEMU-only 补丁要有注释与回滚 |
| 10 | **测试硬编码模块符号** | Phase 5 旧 `0x8637D444/0x8637D44A`；临时脚本 `0x8637F414/0x8637F41A` | 重编译后测试仍“通过”，但读的是旧 `.bss`；真正回归没被验证 | `.bss` 地址随链接变化；硬编码是某次 build 的快照 | playbook §6.1；final `luminol_phase5_qemu_test.py:222-230` `nm_symbols()`，`:497-499` 读取 | 同一符号在两次 build 的 `nm` 地址不同；grep 测试里的 `0x8637/0x8638/0x8639` | 所有模块符号从 ELF 解析；符号缺失 fail；官方固件地址放白名单 |
| 11 | **共享 flash 污染** | `output/qemu/flash_full.bin`；`/tmp/p5_verify`、`/tmp/p6_lut_verify`；`PVC03V_FLASH_ALLOW_WRITE` | 第二次跑继承上次 eep 状态；测试不可复现；严重时改坏基准镜像 | `if not exists: copy`；`s5_qemu_run.py` 默认指向共享镜像；写 NAND 的测试可能改基准 | `luminol_phase5_qemu_test.py:246-249`、`luminol_phase6_lut_qemu_test.py:613-616` 仍是条件复制；`DEV_HARNESS:461-465` | 跑前 `sha256sum`；`assert path.startswith("/tmp/")`；检查 `PVC03V_FLASH` | 无条件 copy；断言 `/tmp` 且不等于 `output/qemu/flash_full.bin`；写 NAND 用 `PVC03V_FLASH_SAVE` 单独落盘 |
| 12 | **4 B hook 半写/无 restore** | `0x068243C0` B.W；`0x072895F8/0x0728962E/0x0728A3B8` BL；`0x07290378/0x07299282/0x072994D4` BL | 极小概率取指到半条指令；关闭功能后站点未恢复；二次安装状态错 | 当前 `patch_thumb2_*` 用两次 `patch_u16` 写 4 B；`feat_menu_bg` 没有完整 restore | `feat_lut.c:755-756` 两次 patch；`feat_menu_bg.c:1113-1114` 两次 patch；`feat_menu_bg.c` 无 restore 函数 | 读站点 4 B 是否始终是合法 B.W/BL；关闭功能后逐字节对比原厂 | 4 B 站点用一次 `patch_u32` 写完整指令；安装前验原字节；install/suspend/restore 三态；restore 后读回 |
| 13 | **eep LMCF/NAND 过度声明** | `0x062BA000..0x062BA1FD`；哨兵 `0x062BA1FE=0xDF19`；commit `0x068324CB`；64 B `LMCF` | 文档说“eep_ow 持久化 ✅”，但没验证 NAND 落盘；掉电/二次启动可能丢 | QEMU 默认 `PVC03V_FLASH_ALLOW_WRITE=0`，commit 静默失败；只验证 RAM 影子/CRC/哨兵 | `luminol_cfg.h:18-24`；`mod_luminol_menu.c:124-142`；测试 grep 无 `FLASH_ALLOW_WRITE` | 开 `ALLOW_WRITE=1` + `FLASH_SAVE` 跑两次；或真机断电重启 | 写前/写后都查哨兵；CRC 覆盖 `+0x10..+0x3F`；`persist_mode==0` 才 commit；NAND 验证必须显式开写 |
| 14 | **临时暂存未登记** | `0x8F660000..0x8F800000` 文件暂存；QEMU `0x8F5/6/7xxxxx`；LUT `.cube` 临时 | 多槽 SFX/大文件时可能互相覆盖（【代码推导】，需实测高水位）；表现为“偶发”音频/解析错误 | 注册表只列 5 段，未含文件暂存/QEMU buffer；SFX first-fit 在短音效多槽时可能到达 `0x8F660000` | `ui_gfx.c:62-68` 只有 LUT/stack/diag/BG；`feat_lut.c:1039` 用 `0x0F660000`；`feat_menu_bg.c:690-697` 读文件到 `0x0F660000` | 计算 28 槽最大占用；看是否越过 `0x8F660000`；读注册表 | 所有固定/临时区都进注册表；QEMU-only 区标 transient；分配器把 transient 也当 busy |

---

## 3. 七个高频问题的正确模式

### 3.1 BSS 与官方运行期内存所有权

**内存事实（【已实测】/【代码推导】）**

| 区间 | 大小 | 归属 | 依据 |
|---|---:|---|---|
| `0x06320000..0x06350400` | 193 KiB | 官方运行期装入，**绝对禁止** | 真机 RAM 结构化数据；`0x068321F4` 从 `0x40E60000` 搬 `0x30000` |
| `0x06350400..0x06360000` | 63 KiB | 双侧全 `0xFF` 空洞 | `program.bin` 与真机 RAM 均为 `0xFF`；stub 从 `0x06351000` 起 |
| `0x06360000..0x06370000` | 64 KiB | 官方运行期区；非 Luminol | `0x068321FE` 搬运目标的前 64 KiB；不要占用 |
| `0x06370000..0x06371000` | 4 KiB | Luminol ctx（`ctx=0x06370008`） | Phase 6 日志；`luminol_api.h` |
| `0x06371000..0x06380000` | 60 KiB | WIN0 安全段（模块基址 0x06374000 起可用 48 KiB） | `mk_luminol.py` / `luminol_mod.ld` |
| `0x06374000..0x0637C568` | 34,152 B | 模块 `.text+.data` | `nm`/`size` |
| `0x0637C568..0x0637E1F3` | 7,307 B | 模块 `.bss` | `nm` |
| `0x0637E1F3..0x06380000` | 7,693 B | **唯一可增长余量** | `0x06380000 - 0x0637E1F3` |
| `0x06380000..0x063B0000` | 192 KiB | 官方运行期复用，**绝对禁止** | 真机 RAM 全 `0x00`；`0x068321FE` 搬运目标的后 192 KiB |
| `0x063B0000` | 2 B | `body_ver` | `luminol_stub.c:28` |

> WIN0 名义范围是 `0x06371000..0x063B0000` = 252 KiB；其中只有 `0x06371000..0x06380000` 是 Luminol 安全段，`0x06380000..0x063B0000` 是官方运行期区。

**错误做法**：看到 `LENGTH=0x3C000`（240 KiB）就以为 240 KiB 都能用；看到 `0x06380000` 读出来是 `0x00` 就以为空闲；新增 `static uint8_t buf[8192]` 不先算预算。

**正确模式**：

1. 链接脚本加 ASSERT（当前 `luminol_mod.ld` **没有**，只有 `LENGTH=0x3C000`）：
   ```ld
   ASSERT(__bss_end <= 0x06380000,
          "LUMINOL: .bss crossed 0x06380000 (official runtime area)");
   ASSERT(__bss_end <= 0x063B0000,
          "LUMINOL: .bss crossed 0x063B0000 (body_ver page)");
   ```
2. `luminol_main()` 首行做运行期自检：
   ```c
   extern uint8_t __bss_end[];
   if ((uint32_t)__bss_end > 0x06380000u) return -2; /* 不安装任何 hook */
   ```
3. `mk_luminol.py` 的 `addr_allowed()` 当前仍接受 `WIN0=(0x06371000,0x063B0000)` 与 `WIN1=(0x0F000000,0x0F1F0000)`；应改为：
   ```python
   WIN0 = (0x06371000, 0x06380000)  # hard ceiling for payload + bss
   WIN1 = None                      # 0x0F... aliases 0x8F..., not separate RAM
   ```
4. 新增任何静态数组前，先算：`新 __bss_end = 0x0637E1F3 + 新增字节数`；超过 `0x06380000` 就换方案（栈/注册 scratch/压缩/按需分配）。

**验证命令**：
```bash
arm-none-eabi-size output/luminol/mod_luminol_menu.elf
arm-none-eabi-nm -n output/luminol/mod_luminol_menu.elf | grep -E '__bss_start|__bss_end'
python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN
```

### 3.2 WIN1 别名、8 MiB 池与共享预留表

**事实**：`VA 0x0F0C0000` 与 `PA 0x8F0C0000` 是同一字节。`pvc03v.c:4820-4832` 的 `low_alias` 把 `0x00000000..0x3FFFFFFF` 别名到 `machine->ram` 偏移 0，而 RAM 基址是 `0x80000000`。WIN1 不是“另一块内存”。

**当前 8 MiB 池布局（【代码推导】+【已实测】）**

| 区间 | 用途 | 注册表 | 风险 |
|---|---|---|---|
| `0x8F000000..0x8F0C0000` | 池头；SFX 回绕区 | 否 | 旧 first-fit 从这里起，已改为从 `0x8F200000` 起 |
| `0x8F0C0000..0x8F0D0000` | LUT work（`g_lut_work`，10,692 B） | ✅ | 属官方音频池，真机需复测 |
| `0x8F0D0000..0x8F0E0000` | LUT snap（4×2,920 B） | ✅ | 同上 |
| `0x8F0E0000..0x8F1F0000` | 旧 MemDiag 区；**未登记，勿用** | 否 | 不要因为“MemDiag 显示 Zero”就用；该段曾被证明对写入敏感 |
| `0x8F1F0000..0x8F200000` | Luminol 栈（SP=0x8F200000） | ✅ | 64 KiB；大栈帧要核算 |
| `0x8F200000..0x8F300000` | SFX first-fit 起点 | 部分 | 分配器从这里开始 |
| `0x8F300000..0x8F301000` | diag + LUT telem + QEMU staging | ✅（整 4 KiB） | `0x8F300080` magic 只作 QEMU 第二因子 |
| `0x8F301000..0x8F400000` | SFX 继续 | 否 | 可由分配器使用 |
| `0x8F400000..0x8F660000` | wallpaper 960×640×4 | ✅ | 2,432 KiB 预留 |
| `0x8F660000..0x8F800000` | 文件暂存 / LUT `.cube` 临时 | ❌ **未登记** | 28 槽满载时 SFX 可能分配到这里 |
| `0x8F5xxxxx/0x8F6xxxxx/0x8F7xxxxx` | QEMU 测试 buffer | ❌ | 测试专用；多槽测试可能撞 |

**错误做法**：把 `0x0F...` 当独立窗口；把 LUT/MemDiag 缓冲放在池头；只登记“长期”缓冲，不登记“临时文件暂存”；用 MemDiag 的 `Free/Zero` 当空闲证据。

**正确模式**：

1. 注册表是唯一权威（当前 `ui_gfx.c:62-68`）：
   ```c
   static const lmn_region_t k_lmn_regions[] = {
       { 0x8F0C0000u, 0x8F0D0000u }, /* LUT work */
       { 0x8F0D0000u, 0x8F0E0000u }, /* LUT snapshots */
       { 0x8F1F0000u, 0x8F200000u }, /* stack */
       { 0x8F300000u, 0x8F301000u }, /* diag/telem/QEMU staging */
       { 0x8F400000u, 0x8F660000u }, /* wallpaper */
       /* TODO: 0x8F660000..0x8F800000 file staging; QEMU-only regions */
   };
   ```
2. SFX `range_conflicts()` 首条查注册表（当前 `feat_sfx.c:154` 已做）：
   ```c
   if (lmn_region_overlaps(cand_start, cand_end))
       return 1;
   ```
3. first-fit 从 `0x8F200000` 起（`feat_sfx.c:204`），回绕到池头时仍走注册表检查（`:208`）。
4. 所有固定区登记 **PA**；代码里用 `0x0F...` 时注释写明“= PA 0x8F...”。

**SFX 声表 ABI**：`0x06E35100` 是 28 项 × **32 B**；`+0x04` = PCM VA，`+0x14` = PCM size。不要沿用早期“8 B/16 B stride”的笔记；步长错会读到相邻 slot 的字段。

**验证命令/实验**：
```python
# 别名：写 VA 0x0F0C0000，读 PA 0x8F0C0000，应得到同一字节
import sys; sys.path.insert(0, "tools")
from s5svc_qemu import Service, read_bytes, write_bytes
with Service(path="/tmp/p6_lut_verify/svc.sock") as svc:
    write_bytes(svc, 0x0F0C0000, b"\xA5" * 16)
    print(read_bytes(svc, 0x8F0C0000, 16).hex())   # 期望 a5a5...
```
```bash
# 注册表重叠：宿主侧解析 ui_gfx.c，或在 QEMU 中读 lmn_regions() 返回表
# SFX 最大占用：读 sound table 0x86E35100 entry i 的 +0x04/+0x14，累加并与 0x8F660000 比较
```

### 3.3 Hook 生命周期：安装 / 挂起 / 恢复

**适用**：CDU `0x068243C0`、播放 `0x066AE770`、wallpaper page/present/eglSwap、菜单入口 `0x068A35A6`。

**错误做法**：

- 只看“字节变了”就认为 hook 正确；没有从 ELF 解析目标地址。
- 用两次 `patch_u16` 写 4 B 指令，中间存在半条指令窗口。
- trampoline 不保存 `lr`/不重放被覆盖的 prologue/返回地址错。
- 关闭功能只清 `g_enabled`，不恢复站点字节；或恢复时写错原字节。
- 没有命中计数器；hook 从未命中却以为“覆盖率足够”。

**正确模式**：

1. **先验原字节**：站点必须等于已知原厂值，否则拒绝安装。
2. **从 ELF 取目标地址**：`arm-none-eabi-nm` 取 `feat_lut_trampoline` 等；测试侧同样。
3. **B.W vs BL 不能混**：

   | 指令 | 第二半字基值 | 语义 | 典型站点 |
   |---|---:|---|---|
   | `B.W` T4 | `0x9000` | 无条件跳转，不写 LR | `0x068243C0` CDU |
   | `BL` T1 | `0xD000` | 带返回地址的调用 | `0x072895F8/0x0728962E/0x0728A3B8`、`0x07290378/0x07299282/0x072994D4` |

   playbook §6.5 说“`0x9000` 与 `0xD000` 都是合法 T4 形式”是错的：它们是不同指令类。用错会把 B.W 写成 BL 或反之。

   **当前站点原半字（代码期望值）**：

   | 站点 | 类型 | 原半字 | Patch 目标 |
   |---|---|---|---|
   | `0x068243C0` | B.W | `E92D 43F0` | `feat_lut_trampoline` |
   | `0x066AE770` | 16-bit | `D013` | `E013`（playback fix） |
   | `0x072895F8` | BL | `F7FF FD6E` | `luminol_page_composite_hook` |
   | `0x0728962E` | BL | `F7FF FD53` | `luminol_page_composite_hook` |
   | `0x0728A3B8` | BL | `F005 FFD7` | `luminol_menu_present_thunk` |
   | `0x07290378` | BL | `F633 D4AF` | `luminol_egl_swap_hook`（pass-through） |
   | `0x07299282` | BL | `F62A D52A` | `luminol_egl_swap_hook`（pass-through） |
   | `0x072994D4` | BL | `F62A D401` | `luminol_egl_swap_hook`（pass-through） |
   | `0x068A35A6` | `hook_thumb_ldr` | 菜单入口 | 菜单 hook（无简单半字表） |
4. **4 B 站点一次写完**：优先 `ctx->patch_u32(site, h0 | (h1 << 16))`，然后 `dsb sy; isb`；当前 `feat_lut.c:755-756`/`feat_menu_bg.c:1113-1114` 用两次 `patch_u16`，是【代码推导】的瞬态风险，未实测。
5. **trampoline 模板**（CDU，原 prologue `stmdb sp!, {r4-r9,lr}`）：
   ```asm
   push  {r0, r1, r2, r3, ip, lr}
   mov   r1, lr
   bl    feat_lut_cdu_hook
   pop   {r0, r1, r2, r3, ip, lr}
   stmdb sp!, {r4, r5, r6, r7, r8, r9, lr}
   ldr   pc, 1f
   .balign 4
   1: .word 0x068243C5
   ```
   返回地址是 `site + 4 + 1`（Thumb），因为 B.W 占 4 B、原 prologue 占 4 B。
6. **install / suspend / restore 三态**：
   - install：验原字节 → patch → 读回 → 置 `g_hook_installed`。
   - suspend：只清 `g_enabled`/`g_suspended`，站点保留（如果 hook 本身是 pass-through）。
   - restore：写回原半字/原字 → 读回逐字节等于原厂 → 清状态。
   - 失败路径：任何一步失败都恢复原厂，并写 `diag->status`。
7. **命中计数**：每个站点一个计数器；`g_swap_hits`/`g_present_calls` 要写清“计的是什么”。当前 `g_swap_hits` 实际在 `composite_menu_wallpaper_fb_core()` 里 `++`（`feat_menu_bg.c:909`），不是 eglSwap 命中数；命名容易误导。

**验证命令**：
```python
import sys; sys.path.insert(0, "tools")
from s5svc_qemu import Service, read_bytes
with Service(path="/tmp/p6_lut_verify/svc.sock") as svc:
    print(read_bytes(svc, 0x868243C0, 4).hex())   # 期望 2de9f043
    print(read_bytes(svc, 0x866AE770, 2).hex())   # 期望 13d0
```
```bash
# 目标地址/符号
arm-none-eabi-nm -n output/luminol/mod_luminol_menu.elf | grep -E 'feat_lut_trampoline|g_hook_installed'
```

### 3.4 Save & Exit、eep_ow、64 B LMCF

**ABI（【已实测】`luminol_cfg.h`）**

| 偏移 | 字段 | 说明 |
|---:|---|---|
| `+0x00` | `magic` | `0x46434D4C` = `"LMCF"` |
| `+0x04` | `version` | 1 |
| `+0x06` | `size` | 64 |
| `+0x08` | `save_count` | 每次保存 ++ |
| `+0x0C` | `crc32` | 覆盖 `+0x10..+0x3F`（48 B） |
| `+0x10` | `focus_beep_mute` | 0/1 |
| `+0x11` | `menu_theme` | 废弃占位，保持 v1 兼容 |
| `+0x12` | `boot_diag_badge` | 0/1 |
| `+0x13` | `persist_mode` | 0=官方 eep_ow A/B NAND，1=RAM only |
| `+0x14` | `demo_flag` | 保留 |
| `+0x15..+0x19` | Phase 5 字段 | wallpaper/SFX/spec |
| `+0x1C` | `sfx_slot_mask` | 28-bit |
| `+0x20..+0x22` | Phase 6 字段 | `lut_enable/lut_mode/lut_playback_fix` |
| `+0x23..+0x3F` | reserved | 29 B |

**存储**：`0x062BA000..0x062BA1FD`（510 B 可用，结构只用 64 B）；哨兵 `0x062BA1FE == 0xDF19`；commit `0x068324CB`。

**ABI 陷阱**：

- `ctx->drive` 实际是 `0xFF`（内存直调）；`luminol_api.h:84` 注释写 `0xFFFF`。模块判断必须同时接受 `0xFF`/`0xFFFF`。
- `diag->reserved[4]` 有双语义：进入菜单时 `++`，加载完成时被 `cfg_loaded` 覆盖；不要拿它判断“进过几次菜单”。

**错误做法**：

- 把整个 512 B 扇区当自己的；写到 `+0x1FE`。
- 先写 NAND 再查哨兵；或写完不复检。
- 把 `save_count++` 当成幂等破坏（它是有意计数器）；但失败路径也 `++` 会让“失败保存”看起来像成功。
- 在 QEMU 里没开 `PVC03V_FLASH_ALLOW_WRITE` 就宣称“NAND 持久化通过”。

**正确模式**：

```c
if (*(volatile uint16_t *)0x062BA1FEu != 0xDF19u) return -1;

c->magic = 0x46434D4Cu;
c->version = 1u;
c->size = 64u;
c->save_count++;
c->crc32 = crc32((const uint8_t *)c + 0x10u, 0x30u);

mem_copy((void *)0x062BA000u, c, 64u);

if (commit_nand && c->persist_mode == 0u)
    ((void_fn)0x068324CB)();       /* 唯一写 NAND 的一步 */

if (*(volatile uint16_t *)0x062BA1FEu != 0xDF19u)
    return -2;                     /* 当前代码缺这一步，建议补 */
```

**验证命令/实验**：
```bash
# QEMU：开写 + 单独落盘，跑两次
PVC03V_FLASH_ALLOW_WRITE=1 PVC03V_FLASH_SAVE=/tmp/p6_nand/flash_after.bin \
  python3 tools/luminol_phase6_lut_qemu_test.py
# 读 64 B + 哨兵（SVC 物理地址 0x8 前缀）
python3 - <<'PY'
import sys; sys.path.insert(0, "tools")
from s5svc_qemu import Service, read_bytes
with Service(path="/tmp/p6_lut_verify/svc.sock") as svc:
    print(read_bytes(svc, 0x862BA000, 64).hex())
    print(read_bytes(svc, 0x862BA1FE, 2).hex())   # 期望 19df
PY
```

### 3.5 DMP / EGL framebuffer 所有权与壁纸

**事实（【已实测】+【代码推导】）**：

- FB A = `0x0DA0A800`（CPU 别名 `0x8DA0A800`），FB B = `0x0DD0A800`（`0x8DD0A800`），各 1024×768×4。
- `surf+0x10` 固定 = B，`surf+0x14` 固定 = A；`surf+0x0E` 是轮转索引（0/1），**不是**“当前显示块”。
- `surf+0x04`（`0x0D758200`）不是 framebuffer，是 UI 纹理/命令数据。
- 官方 page compositor 是 `0x072890D8`；menu present wrapper 是 `0x0728A3B8` → `0x0729036A` → `0x07290378` `eglSwapBuffers`。

**当前实际执行路径（以代码为准，不以注释为准）**：

- `feat_menu_bg.c:991-1091`：page-composite hook 先 `orig(page,...)`；`pre_blended` 始终为 0，pre-composite 分支被显式禁用（`:1053-1059`）；然后 `vgFinish()`，再在 `is_official_main_menu_frame_strict()` 通过时 `composite_menu_wallpaper_fb_core()`。
- `feat_menu_bg.c:940-978`：present hook 在 `0x0728A3B8`，在调用原 present helper 前 blend，补足高亮重绘。
- `feat_menu_bg.c:920-924`：三个 eglSwap 站点保留 patch，但 hook 只是 `orig_swap()`，不 blend。

**错误做法**：

- 在 `eglSwapBuffers` 返回后写 FB，或写完不等 DMP drain；结果被覆盖/写错 buffer。
- 用 `surf+0x0E` 当“当前显示块”；`f0/f1` 两次都可能是 0。
- 只看 `g_swap_hits` 增长就认为“壁纸可见”；计数可能在 composite 函数里，不代表屏幕上真的是壁纸。
- 把 `0x0D758200` 当 FB。

**正确模式**：

```c
/* page compositor hook：先让官方提交/完成合成，再 vgFinish，再 blend */
orig(page, a1, a2, a3);
vgFinish();
if (bg_enabled && bg_ready && !suspended &&
    (page[0x74/4] == 0xFF010101 || page[0x7C/4] == 0xFF010101) &&
    page[0x2C/4] == surface &&
    is_official_main_menu_frame_strict(fb)) {
    composite_menu_wallpaper_fb_core(fb_nc, 1);
}
```

- 严格 page marker + 双蓝线；Live View/深色对话框不能通过。
- 写 FB 后 data-only `DCCMVAC` + `dsb sy`；2.4 MiB 分 64 KiB 块 + `ui_sleep_ticks(1)`；不要广播 I-cache invalidate。
- 用 `g_swap_blend_ok` / `g_present_blend_ok` / `g_swap_blend_no` 判断“是否真的 blend”，不要只看 `g_swap_hits`。
- 如果要把 blend 前移到 `orig()` 之前，必须先做“写后立即 dump 同一块”的实验，证明 DMP 不会覆盖；当前代码的 pre-composite 分支被禁用，说明之前的前移尝试失败过。**连续两次 pre-composite 失败就停止调 CPU blend，改用 page/present hook。**

### 3.6 QEMU media-timeout guard

**事实**：QEMU `pvc03v` 没有 SDHCI/media 模型。官方 media 状态机 `0x067AFE58` 轮询 `0x08AB0EB4+1`；约 boot 后 100 s 触发 `0x067B0064` 的 UI event 8/code `0x201`，显示与 Luminol 错误相同的“请关闭相机，然后重新打开”。

**错误做法**：

- 无条件 patch `0x067B0064`；真机上会掩盖真实的 media 错误。
- 只用 `0x8F300080` 的 magic `"QEMU"` 判断环境；这是共享 scratch，官方音频/其他数据可能碰巧出现同样字节。
- 在真机 drive 0/1 上保留 QEMU 分支。

**正确模式**：

```c
static void qemu_media_timeout_workaround(const luminol_ctx_t *ctx)
{
    if (!ctx || !ctx->patch_u16 || ctx->drive != 0xFFu) /* 真机 0/1，直接返回 */
        return;
    if (*(volatile uint32_t *)0x8F300080u != 0x554D4551u) /* "QEMU" 第二因子 */
        return;
    /* 0x067B0064 -> 0x067B0044，正常 cleanup 路径 */
    if (*(volatile uint16_t *)0x067B0064u != 0x6821u ||
        *(volatile uint16_t *)(0x067B0064u + 2u) != 0x2008u)
        return;
    ctx->patch_u16(0x067B0064u, 0xF7FFu);
    ctx->patch_u16(0x067B0064u + 2u, 0xBFEEu); /* b 0x067B0044 */
}
```

- `drive == 0xFF` 是主判据（真机不会用内存直调）；magic 只是第二因子。
- 注释写清“QEMU-only、真机不变、可回滚”。
- 测试里记录 `drive` 与 magic，避免把 guard 当成功能代码。

**验证**：同 duration、feature off 跑 120 s；若仍弹窗，读 `drive`/magic；真机首次上机先确认 drive=0/1 且 guard 未触发。

### 3.7 测试基础设施：符号、flash、时序、证据

**错误做法**：

- 硬编码 `.bss` 地址；测试读旧地址仍“通过”。
- `if not exists: copy` 私有 flash；第二次跑脏状态。
- 固定 `sleep(22)`/`sleep(3.5)` 当同步；慢机器假失败，快机器冻结过渡帧。
- 断言在 dump 前；失败没有现场。
- GDB 端口撞了，连到旧 guest；boot 期挂 GDB 改变时序。

**正确模式**：

```python
# 1) 符号从 ELF
def nm_symbols(elf):
    out = subprocess.check_output(["arm-none-eabi-nm", "-n", elf], text=True)
    return {p[2]: int(p[0], 16) for p in
            (line.split() for line in out.splitlines()) if len(p) >= 3}

# 2) 无条件私有 flash
shutil.copyfile(SRC, DST)
assert os.path.abspath(DST).startswith("/tmp/")
assert os.path.abspath(DST) != os.path.abspath(SRC)

# 3) 有界就绪轮询（不碰 guest，只截图）
deadline = time.monotonic() + 3.0
best = None
while True:
    shot = screendump()
    im = Image.open(shot).convert("RGB")
    mean = sum(ImageStat.Stat(im).mean) / 3.0
    colors = len(im.getcolors(maxcolors=1 << 24))
    panel, top, side = im.getpixel((480, 300)), im.getpixel((820, 24)), im.getpixel((60, 355))
    menu_like = min(panel) >= 150 and mean > 20
    wallpaper = sum(top) > 30 and sum(side) > 30
    settled = menu_like and wallpaper and mean >= 60
    if settled or time.monotonic() >= deadline:
        break
    time.sleep(0.15)
```

- 端口固定分配：1234 人工、12345 Phase 2、12369 Phase 4、12379 Phase 5、12381 Phase 6、12391+ 临时；`ss -ltnp` 检查。
- GDB：`-S` → QMP `cont` → 导航 → QMP `stop` → `target remote`；`thread 1` + `scheduler-locking on`。
- 证据：每次失败 `finally` 落盘 screenshot/mean/colors/pixels/eep/hook/nm/flash hash。

---

## 4. 测试设计教训

### 4.1 mean 26.7 vs 5.0 是判别器，不是原因定位器

- 错误对话框：mean≈4.99，`(480,300)`、`(820,24)`、`(60,355)` 都很暗。
- 无壁纸官方菜单：mean≈26.71，`(480,300)≈(220,220,220)`。
- 带壁纸菜单：mean≈61.68–64.19，`(820,24)=(20,28,70)`、`(60,355)=(19,15,34)`。
- **结论**：mean 的 5× 差距足以区分“错误 vs 干净”，但不足以定位“为什么”。必须加 unique colors、关键像素、eep/hook 字节、telemetry。
- 阈值随外观变化：带壁纸后 `mean > 20` 太松，28–55 的过渡帧也能过；Phase 5 的 poll 用 `mean >= 60` + 两个壁纸点 + `panel` 亮。**每次改 UI/壁纸都要重新基线，不要复用旧阈值。**

### 4.2 fresh private flash 必须由代码强制

- 现状：`luminol_phase5_qemu_test.py:246-249`、`luminol_phase6_lut_qemu_test.py:613-616` 仍是 `if not exists: copy`。
- 后果：第二次跑继承上次 eep 状态；`save_count`、slot 哨兵、SFX 表都可能不是“fresh”。
- 规则：无条件 copy；断言 `/tmp`；断言不等于 `output/qemu/flash_full.bin`；跑前跑后 `sha256sum`。
- 如果确实要复用（例如测 A/B ping-pong），单独建“dirty flash”测试，并在日志里打印初始 hash。

### 4.3 动态 ELF 符号是硬门禁

- Phase 5 旧代码 `0x8637D444/0x8637D44A` vs 临时脚本 `0x8637F414/0x8637F41A` 是同一天两套地址的实证。
- 规则：所有模块符号从 `output/luminol/mod_luminol_menu.elf` 解析；符号缺失直接 fail；官方固件地址放白名单；grep 禁止 `0x8637/0x8638/0x8639` 字面量（当前门禁未落地）。

### 4.4 有界就绪轮询，不要固定 sleep

- Phase 2 的 `body_ver` 轮询是正确模板；Phase 5 的 `sleep(22)`/`sleep(3.5)` 是脆弱点。
- `p5_8d` poll：150 ms 间隔、3 s 上限、只截图不碰 guest；接受 `mean>=60` + 两个壁纸点 + `panel` 亮 + 非错误对话框；保存 trace。
- 固定 sleep 只能用于“给 RTOS 完成早期清零”这种已知最短时间，且后面仍要轮询状态。

### 4.5 canonical 与最小复现都要有

- 最小复现：Phase 6 only、`p5_nomem`、`p5_poke_same` vs `p5_poke_hi`、BMP vs JPEG、带/不带 wallpaper、短/长会话。
- canonical：Phase 5 全量 + Save & Exit、Phase 6 全量、menu、45 s UI、OSD Plane A。
- 顺序：先用最小复现定位/证明因果，再用 canonical 验收；不要在定位阶段反复跑 canonical。

### 4.6 证据先于断言

- `p5_wall_dump` 的教训：断言在 dump 前，失败时没有 FB 现场。
- 统一 `finally`：screenshot、mean/colors/pixels、eep 64 B、哨兵、hook 字节、`nm`、flash hash、UART/qemu.err。
- 断言失败时打印“期望/实际/地址/符号名”，不要只打印 `AssertionError`。

### 4.7 一次只改一个变量

- `p5_poke_same`（写回相同字节，干净）vs `p5_poke_hi`（写零，报错）是教科书式单变量实验：同地址、同大小、只改内容。
- BMP vs JPEG：只改解码路径，直接指向 JPEG 静态状态/BSS。
- 带/不带 wallpaper：只改 blend，排除 wallpaper 为 BSS 错误的原因。
- 短/长会话：只改时长，分离 QEMU media timeout。

---

## 5. 工程流程与文档卫生

### 5.1 用控制实验隔离，不要“凭感觉换地址”

本次有效的控制实验：

| 实验 | 只改什么 | 结论 |
|---|---|---|
| BMP vs JPEG | 解码路径 | JPEG 静态状态推高 BSS；BMP 干净 |
| 带/不带 wallpaper | blend | wallpaper 不是 BSS 错误的必要条件 |
| 进/不进 MemDiag | 功能参与 | MemDiag 必要；`g_blk_kind` 写入充分 |
| `p5_poke_same` vs `p5_poke_hi` | 写入内容 | 改写 `0x8F0E0000` 内容是充分原因 |
| 短/长会话 | 时长 | 约 100 s 的弹窗是 QEMU media timeout |
| Phase 6 only vs Phase 5 全量 | 功能组合 | LUT 算法本身不是系统错误来源 |

**规则**：控制实验优先于“再换一个地址”；每个实验只改一个变量；结果写进交接。

### 5.2 保留 known-good build/CRC

`output/` 是 gitignore，二进制没有 git 历史。必须保留一份 known-good 清单：

| 产物 | 大小 | 身份 | 备注 |
|---|---:|---|---|
| Phase 5 `LUMINOL.BIN` | 23,116 B | CRC32 `0xc0e1a907` | Phase 5 验收基线 |
| Phase 6 `LUMINOL.BIN` | 34,216 B | CRC32 `0x03f3209e` | 当前 HEAD；payload 34,152 + BSS 7,307 |
| `S5___V20_luminol.bin` | 27,166,208 B | CRC32 `0x3d402b2f` | 真机已验收 UPD（Phase 4 时点） |
| `qemu/pvc03v.c` | — | SHA-256 `c5854abe…59a921` | 必须与 `tools_re` 逐字节一致 |

建议每次交付追加：`__bss_end`、测试日志 hash、关键截图 hash、flash 初始 hash。回归失败时先跑 known-good，确认环境没坏。

### 5.3 不要为了让测试通过而弱化断言

- 壁纸可见性断言失败时，正确动作是改架构/加证据，不是删断言。
- 如果行为**有意**改变（例如带壁纸后 mean 从 26.7 变 61.7），可以重基线，但必须同时记录：旧断言、新断言、旧/新证据、为什么这是行为变化而不是回归。
- 永远不要在同一 commit 里“改代码 + 放宽阈值”而没有控制组；这会让回归失去意义。

### 5.4 文档必须区分“历史值/最终值/未落地”

本次审计 37 条不一致（完整逐行表见 [`LUMINOL_DOCS_AUDIT_2026-11-29.md`](LUMINOL_DOCS_AUDIT_2026-11-29.md) §2）。审计时最高风险的 6 条（行号为审计时；处置状态见审计 §6）：

| 文件:行 | 问题 | 建议 |
|---|---|---|
| `notes/LUMINOL_PHASE6_HANDOFF.md:19` | 把 `eep_ow` 标 ✅，但未开 `FLASH_ALLOW_WRITE`，只验证 RAM 影子 | 改成“RAM 影子/CRC/哨兵已验证；NAND 落盘待实验” |
| `notes/LUMINOL_PHASE6_HANDOFF.md:78` | 说“pre-DMP blend”，代码 pre-composite 已禁用，实际是 `orig()`+`vgFinish()` 后 blend | 改成“post-composite after vgFinish” |
| `notes/LUMINOL_STABILITY_PLAYBOOK.md:1199` | 说 Phase 5 测试“当前会失败”，实际 3/3 PASS | 改成 canonical 3/3、mean 61.68/61.70/64.19 |
| `notes/LUMINOL_PHASE6_LUT_PLAN.md:47,50` | 仍把 `g_lut_work` 写进 `.bss`，称“58 KiB/240 KiB 极其充裕” | 改成 PA `0x8F0C0000`、BSS 余量 7,693 B |
| `HANDOFF.md:27,41` / `notes/INDEX.md:24` | 把 Phase 4 3,640 B 写成“当前”，与 Phase 6 34,216 B 混排 | 分开写“真机安装版”与“仓库 HEAD” |
| `notes/LUMINOL_STABILITY_PLAYBOOK.md:1153,1182` | 引用不存在的 `tools/precommit_luminol.sh` | 已修复：改为 `make doctor`（`tools/luminol_test_doctor.py`） |

**文档规则**：
- 历史章节开头写 `【历史·Phase X】`；最终值写 `【final 1d6a67e】`。
- 不要用“已验证”覆盖“只验证了 RAM/只验证了 QEMU/只验证了单样本”；写清验证边界。
- 注释与 handoff 是“假设”，执行代码 + telemetry 才是“事实”；发现矛盾时以代码为准并修文档。

### 5.5 提交/交接纪律

- 本地 commit，不 push；不碰 `official_firmware/`、`output/decrypted/`、`qemu/pvc03v.c` 双份一致性。
- 每个 feature 一个 commit；集成修复单独 commit，便于 bisect。
- 交接必须包含：最终构建号/CRC、`__bss_end`、测试命令与结果、未验证项、回滚路径、已知文档偏差。
- 临时脚本不要提交；探针放 `scratch/` 或 `/tmp`，并去掉硬编码。

---

## 6. 仍待真机验证 / 未决风险

> 这些项 **QEMU 绿了也不能算通过**。每项都要有实验、判据、回滚。

| # | 项目 | 为什么 QEMU 覆盖不了 | 实验/判据 | 优先级 |
|---:|---|---|---|---|
| H1 | 24 MP Fast/Lossless 实际耗时/看门狗 | QEMU 无真实 WDT、无真实 JPEG/DMA 带宽 | `RAW+FINE` 各拍 5 张，Fast/Lossless 各 3 次；记录快门到存储灯灭；无 System Error/卡顿 | 最高 |
| H2 | eep_ow NAND A/B commit/掉电 | QEMU 默认不写 NAND；写也是内存镜像 | 开 `FLASH_ALLOW_WRITE` 跑两次；真机连续 Save & Exit 10 次 + 断电重启；哨兵/设置不丢 | 最高 |
| H3 | LUT scratch 在官方音频池的共存 | QEMU 音频只建模寄存器，不消费 PCM | 真机同时开 LUT + 自定义 SFX，录 10 分钟；无音频异常/系统错误 | 高 |
| H4 | SFX 28 槽满载 vs `0x8F660000` 文件暂存 | QEMU 只测 1 槽 | 28 槽满载，计算高水位；确认不越 `0x8F660000`；或把暂存登记进注册表 | 高 |
| H5 | DMP post-composite 时序 / `vgFinish` | QEMU DMP 同步化，`irq surf` 清屏在同一次 swap | 真机连续进出菜单/高亮移动 50 次；壁纸不闪、不糊到 Live View | 高 |
| H6 | wallpaper hook 完整 restore | 当前没有 restore 函数 | 关闭 wallpaper 后读 6 个站点字节（2 page + 1 present + 3 eglSwap）== 原厂；或明确接受“重启恢复” | 高 |
| H7 | QEMU guard 在真机 drive 0/1 不触发 | QEMU 测试都用 drive=0xFF | 真机 boot + 长会话 10 min；确认 `0x067B0064` 原字节未变 | 高 |
| H8 | `0x8F200000` 写敏感（仅 1 样本） | QEMU 单次实验 | 重复 3 次 + `0xA5` 非零模式 + `0x8F700000` 对照 | 中 |
| H9 | `0x06380000..0x063B0000` 官方复用 | QEMU 只能观察，不能证明真机 | 真机写 `0xAA` 哨兵走 Save & Exit，读回；决定是否能把窗口扩到 `0x063B0000` | 中 |
| H10 | 真实 SD `.cube` 读取/33³ 临时缓冲 | QEMU 文件路径是内存 staging | 真机 33³ `.cube` 加载计时；确认 `0x0F660000` 暂存不撞 SFX | 中 |
| H11 | `0x07299282/0x072994D4` 真机是否命中 | QEMU 从未命中 | 真机 live view/playback 各 5 次，读站点 hit 计数 | 中 |
| H12 | body_ver `0x0200` 真机验收/回滚 | QEMU 只验证加载 | 真机官方菜单刷入后冷启/拔电池；Q.MENU 跳过；官方 `S5___V29.bin` 回滚 | 最高 |

---

## 7. 最重要的 10 条结论

1. **`0x06380000` 是 BSS 真红线**；模块窗口 `0x06374000..0x063B0000` 总长 240 KiB（WIN0 从 `0x06371000` 算是 252 KiB），实际从 `0x06374000` 到红线只有 48 KiB，当前只剩 7,693 B。
2. **`0x0F...` 就是 `0x8F...`**；WIN1 不是独立内存，固定缓冲登记 PA，模块/BSS 不要放 WIN1。
3. **8 MiB 池是官方的**；注册表先行，分配器第二；临时文件暂存也要登记，MemDiag 的 Free/Zero 不是所有权证据。
4. **Hook 不是“改 4 个字节”**：验原字节、ELF 取目标、B.W/BL 分清、trampoline 保 `lr`、install/suspend/restore、命中计数，一个都不能少。
5. **Save & Exit 的核心是哨兵 + CRC + 幂等**：写前/写后查 `0x062BA1FE==0xDF19`；`+0x10..+0x3F` CRC；只有 `persist_mode==0` 才 commit；没开 `FLASH_ALLOW_WRITE` 就不要说 NAND 通过。
6. **壁纸不要在 eglSwap 后面写**：当前有效路径是 page compositor `orig()` + `vgFinish()` 后 blend，eglSwap pass-through；`surf+0x0E` 不是“当前显示块”。
7. **QEMU media timeout 只能双门控**：`drive==0xFF` + `0x8F300080=="QEMU"`；真机 drive 0/1 必须走原厂。
8. **测试要能证明自己测到了**：ELF 符号、无条件私有 flash、有界轮询、mean+unique colors+关键像素、断言前 dump。
9. **两次假设失败就停手**：加 telemetry 或做最小复现；单问题 4 小时硬停止，写交接，不换地址盲试。
10. **文档是代码的一部分**：历史值标 `【历史】`、最终值标 `【final】`、未落地标 `【未落地】`；37 条审计见 `LUMINOL_DOCS_AUDIT_2026-11-29.md`。

---

## 8. S5/Luminol 二次开发提交前检查清单（一页版）

> 打印/复制这一节，逐项打勾。任何一项不能给出证据，就不算完成。

### 8.0 60 秒版（先过这 10 条）

- [ ] `__bss_end <= 0x06380000`；记录余量（当前 `0x0637E1F3`，7,693 B）。
- [ ] `mk_luminol --inspect` 的 load/payload+BSS/CRC 全部正确。
- [ ] 所有固定/临时 scratch 都在 `ui_gfx.c` 注册表里，且无重叠。
- [ ] 每个 hook 站点原字节已验、目标地址来自 ELF、restore 后逐字节等于原厂。
- [ ] B.W 用 `0x9000`、BL 用 `0xD000`；没有混用。
- [ ] eep 写前/写后 `0x062BA1FE == 0xDF19`；只写 `0x062BA000..0x062BA1FD`。
- [ ] QEMU 私有 flash 无条件复制、路径 `/tmp`、跑前跑后 sha256 一致（除预期写入）。
- [ ] QEMU media guard 只在 `drive==0xFF` + `"QEMU"` magic 下启用；真机 drive 0/1 不触发。
- [ ] 关闭 feature 能恢复原厂字节；拔 SD/Q.MENU/官方 UPD 回滚路径可用。
- [ ] Phase 6 + Phase 5 canonical + menu + 45 s UI + OSD Plane A + `pvc03v.c` 一致全部有日志。

### 8.1 构建与内存

- [ ] `make -C luminol/mod clean all` 零警告（`-Wall -Wextra -Werror`）。
- [ ] `arm-none-eabi-size output/luminol/mod_luminol_menu.elf` 记录 text/data/bss。
- [ ] `__bss_end <= 0x06380000`；记录余量。当前基线：`0x0637E1F3`，余量 7,693 B。
- [ ] `python3 tools/mk_luminol.py --inspect output/luminol/LUMINOL.BIN`：load `0x06374000`、payload+BSS 正确、CRC 正确。
- [ ] 新增静态数组已算过 BSS 预算；超过 7,693 B 的改动必须换方案。
- [ ] 链接脚本有 `ASSERT(__bss_end <= 0x06380000)`（当前没有，新增 feature 前补）。
- [ ] `mk_luminol.py` 的 `WIN0` 上限是 `0x06380000`、`WIN1=None`（当前仍接受 `0x063B0000`/WIN1，需修）。

### 8.2 Scratch / 8 MiB 池

- [ ] 每个固定/临时缓冲都进了 `luminol/mod/ui_gfx.c:k_lmn_regions`（PA，不是 VA）。
- [ ] 注册表无重叠；LUT work/snap、stack、diag、wallpaper、文件暂存、QEMU-only 区都覆盖。
- [ ] SFX `range_conflicts()` 首条查 `lmn_region_overlaps()`；first-fit 从 `0x8F200000` 起。
- [ ] 没有把元数据（块图/位图/索引）放进 8 MiB 池；MemDiag 结果在栈/`.bss`，不在被扫描区。
- [ ] 没有把 `0x0F...` 当独立内存；所有 `0x0F...` 注释写明 `= PA 0x8F...`。

### 8.3 Hook 生命周期

- [ ] 每个站点安装前验原字节；不匹配就拒绝安装并写 `diag->status`。
- [ ] B.W 用 `0x9000`、BL 用 `0xD000`；目标地址从 ELF `nm` 解析，不硬编码机器码。
- [ ] 4 B 站点用一次 `patch_u32` 写完整指令（或证明两次 `patch_u16` 不会被执行到）。
- [ ] trampoline 保存 `r0-r3/ip/lr`、重放被覆盖 prologue、返回 `site+4+1`。
- [ ] install / suspend / restore 三态齐备；restore 后逐字节等于原厂。
- [ ] 每个站点有命中计数器；计数器为 0 时不能宣称“功能已覆盖”。
- [ ] 关闭功能/失败路径能回到原厂行为；wallpaper 当前没有完整 restore，必须标注 known gap。

### 8.4 eep_ow / LMCF

- [ ] `sizeof(luminol_cfg_t)==64`、`LUMINOL_CFG_VER==1`、`magic=="LMCF"`。
- [ ] CRC 覆盖 `+0x10..+0x3F`；`save_count` 语义明确（失败路径不要假装成功）。
- [ ] 写前 `0x062BA1FE==0xDF19`；写后复检（当前代码缺，建议补）。
- [ ] 只写 `0x062BA000..0x062BA1FD`；绝不碰 `+0x1FE`。
- [ ] 只有 `persist_mode==0` 才调 `0x068324CB`；`persist_mode==1` 只写 RAM。
- [ ] QEMU 验证 NAND 必须显式 `PVC03V_FLASH_ALLOW_WRITE=1` + `PVC03V_FLASH_SAVE=/tmp/...`；否则只写“RAM 影子已验证”。

### 8.5 QEMU 测试与私有 flash

- [ ] 无条件 `copyfile(output/qemu/flash_full.bin, /tmp/<tag>/flash_full.bin)`；不是 `if not exists`。
- [ ] `assert path.startswith("/tmp/")` 且 `path != output/qemu/flash_full.bin`。
- [ ] 跑前跑后 `sha256sum`；记录初始/最终 hash。
- [ ] 符号全部来自 `arm-none-eabi-nm`；grep 无 `0x8637/0x8638/0x8639` 硬编码（官方地址白名单除外）。
- [ ] 端口唯一：12345/12369/12379/12381/12391+；`ss -ltnp` 无冲突。
- [ ] 时序：有界轮询，不靠固定 `sleep`；记录 poll trace。
- [ ] 证据：screenshot + mean + unique colors + 关键像素 + eep 64 B + hook 字节 + `nm` + flash hash + UART/qemu.err。
- [ ] 断言前先 dump；失败也能留下现场。

### 8.6 真机 drive 分支 / QEMU guard

- [ ] `qemu_media_timeout_workaround()` 只在 `ctx->drive == 0xFF` 且 `0x8F300080 == "QEMU"` 时启用。
- [ ] 真机 drive 0/1 路径完全没有 QEMU patch；代码 review 确认 early-return。
- [ ] QEMU guard 注释写明“仅 QEMU、真机不变、可回滚”。
- [ ] 真机首次上机先确认 drive=0/1、无 `"QEMU"` magic、`0x067B0064` 原字节未变。

### 8.7 回滚路径

- [ ] 关闭 feature：站点字节恢复原厂（`0x068243C0=E92D43F0`、`0x066AE770=D013`、page/present/eglSwap 原半字）。
- [ ] 拔 SD / 开机按 `Q.MENU` 能跳过加载。
- [ ] 保留官方 `S5___V29.bin` 回滚包；不刷 NAND boot 分区。
- [ ] 真机试拍前有“如何回到原厂”的一页步骤。
- [ ] 已知无法 restore 的 hook（wallpaper page/present/eglSwap、menu entry）在文档中标注。

### 8.8 回归与文档

- [ ] Phase 6：`python3 tools/luminol_phase6_lut_qemu_test.py` → `PHASE6_LUT_TEST_PASS`。
- [ ] Phase 5 canonical：3 次 fresh flash（手动删 `/tmp/p5_verify`）→ `p5_8d` mean 61.68/61.70/64.19、`p5_9` 壁纸可见、Live View `(22,25,30)`、无系统错误。
- [ ] Menu：`python3 tools/luminol_menu_qemu_test.py` PASS。
- [ ] 45 s UI：rc=0、screendump=true、uart_bytes=0、stderr_bytes=0。
- [ ] OSD Plane A：`cmp` 逐字节一致。
- [ ] `cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c` = 0。
- [ ] 更新 `notes/INDEX.md`、`HANDOFF.md`、`luminol/README.md`；历史值标 `【历史】`，最终值标 `【final】`。
- [ ] 文档中的“已验证”写明验证边界（RAM/QEMU/单样本/真机）。

---

