# DEBUG_CARDS — 症状 → 根因 → 动作(一卡一事)

> 用法:在下表找到你的**症状**,只读那一张卡。每卡的根因都是**已经踩过**的;标签:【已实测】/【代码推导】/【待验证】。
> 通用前置:`make doctor` 必须全 PASS;失败现场在 `/tmp/luminol_failures/<ts>_<suite>_<rc>/`(先看 `SUMMARY.md` → `key_lines.txt` → `guest/*/guest_state.json` → `images/`)。
> 通用禁忌:**不要靠重跑掩盖偶发失败**;连续两次假设失败就停手,加 telemetry。更多工作流见 [LUMINOL_DEV_HARNESS_AND_ASSETS.md](LUMINOL_DEV_HARNESS_AND_ASSETS.md) §1、§4。

| 症状 | 卡片 |
|---|---|
| `make doctor` 某项 FAIL | [C1](#c1-doctor-fail) |
| `gdb_call` 超时 / PC 在 `0x17cxxxxx` 或全零内存里滑行 | [C2](#c2-gdb_call-超时或跑飞) |
| 进不了 Luminol Hub / 停在错误的行 | [C3](#c3-进不了-hub-或导航错位) |
| 退出 Hub 后壁纸不见 / `diag.menu=2` | [C4](#c4-退出-hub-后被立即重入) |
| `phase6 live N bright=0` 全黑 | [C5](#c5-phase6-画面全黑) |
| 出现"请关闭相机,然后重新打开"对话框 | [C6](#c6-系统错误对话框) |
| 设置没保存 / 哨兵坏 / 真机保存后重启 | [C7](#c7-持久化问题) |
| SD 上建不出 `LUMINOL.CFG` / `REPORT.TXT` | [C8](#c8-sd-写文件失败) |
| 卡在 `1024×720` / QEMU 起不来 / 端口占用 | [C9](#c9-qemu-起不来) |
| 测试全绿但怀疑什么都没验证 | [C10](#c10-假通过) |
| 想知道 QEMU 绿了真机是否也行 | [C11](#c11-qemu-绿--真机绿) |
| 改了「对焦滴滴声静音」后退出菜单死机、只能拔电池 | [C12](#c12-音效表半静音导致死机) |
| Luminol 菜单卡顿 / 残影 / 某行没刷新 | [C13](#c13-hub-刷新卡顿或残影) |
| 壁纸导入后乱码 / 解码失败 / 很久没反应 | [C14](#c14-壁纸乱码或解码失败) |
| 要向开发者提供现场信息 | [C15](#c15-怎么提供现场信息) |
| 退出 Hub 后画面停在 Hub / 官方菜单不刷新 | [C16](#c16-退出-hub-后画面停在-hub--官方菜单不刷新) |

---

## C1 doctor FAIL
按 `[FAIL] <name>` 找:
- `tests.no_hardcoded_bss` → 测试里写了 `0x0637xxxx`/`0x8637xxxx` 字面量;改成 `elf_symbols(MOD_ELF)` 动态解析(或 `__bss_end` 之上动态计算)。
- `bss.margin`/`load.redline` → `__bss_end ≥ 0x06380000`;缩小模块或移出大缓冲(见 [PLAYBOOK](LUMINOL_STABILITY_PLAYBOOK.md) §2.1)。
- `scratch.registry` → 新固定 scratch 没登记或与别的功能重叠(PLAYBOOK §2.2/§3)。
- `persist.no_legacy_commit` → 代码里出现 `0x068324CB`;删掉。唯一允许的持久化路径是 `cfg_save_to_sd_store()`(SD 卡),不得写 NAND,也不得写 `eep_ow` 影子。
- `qemu.pvc03v_sync` → `cp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c`(或反向,以你改的那份为准),并重建 QEMU。
- `notes.phase5_readonly` → 该文件被 `git add` 了;`git restore --staged notes/QEMU_PHASE5_READONLY.md`。
- `docs.integrity` → 跑 `make docs-check` 看具体是断链、孤儿文档还是 START_HERE facts 过期。
- `artifacts.*` 缺失 → `make module`(程序镜像缺失则 `make package`)。

## C2 gdb_call 超时或跑飞
【已实测】根因有三类,按概率排:
1. **测试夹具放在了固件活跃内存里**:`0x8F000000..0x8F800000`(= VA `0x0F000000..`)是官方 8 MiB 音频/暂存池,固件会随时改写。把 mock/桩放这里会被改坏 → 表现为 `blx` 后 PC 落到 `0x17c8xxxx` 并在全零内存里滑行(`andeq r0,r0,r0`)。**修法**:夹具放在 `__bss_end` 之上、`0x06380000` 之下的 WIN0 空闲区,位置由 `elf_symbols()["__bss_end"]` 动态算(见 `luminol_commit_lite_qemu_test.py`)。
2. **互斥锁陷阱**:`scheduler-locking on` 冻结其他核,被调函数若在等另一任务释放锁(启动期 FTL/NAND 锁)就卡死。→ 先 `wait_ui_ready()` 再调用。
3. `gdb_call` 保存/恢复不全:现在会保存恢复 `r0..r4, r12, sp, lr, pc, cpsr` 并清 `CPSR.IT`;若你改它,**不要漏 `r12`**(被打断线程的 `ip` 会被污染)。

现场取证(超时后立刻跑,换成你的 gdb 端口):
```sh
gdb-multiarch -q -batch -ex 'set architecture arm' -ex 'target remote 127.0.0.1:PORT' \
  -ex 'thread 1' -ex 'info reg r0 r1 r2 r3 r4 r12 sp lr pc cpsr' -ex 'x/16wx $sp' -ex 'x/8i $pc' -ex detach
```
看 `lr` 指向哪个函数(`arm-none-eabi-objdump -d output/luminol/mod_luminol_menu.elf`),再 dump 被调用的函数指针/桩代码字节是否还完整。

## C3 进不了 Hub 或导航错位
- 官方菜单光标可能回绕到顶部 `卡/文件` 子页签;`QemuSession.enter_luminol_hub()` 已处理(检测 `(177,108)` 蓝图标 → 按 `up`)。自写导航时**按像素找标签,不要数 `down` 次数**。
- 高亮 `在线使用手册` 后要等 ~0.5 s 再按 `ret`,并重试(已内置 5 次)。
- 判断是否进入 Hub:读 `read_diag(svc)["reserved"][4] != 0`。
- Hub 内选行用 `vm.hub_select_row(n)`(像素校验)。

## C4 退出 Hub 后被立即重入 / 或再也进不去
两个方向的故障,同一处代码(`luminol_menu_enter()` 开头的重入抑制):
- 【已实测·QEMU】**被立即重入**:退出 Hub 后壁纸不显示,`diag.menu=2`、`g_bg_suspended=1`。官方 UI 队列里残留的 `SET` 在返回后又打开了 Hub。→ 需要抑制。
- 【真机报告·已修复】**再也进不去**:SD+AUTO 保存一次后点「原神,启动!」没反应,拔电池才恢复,且每次保存后复现。根因(代码推导):旧的抑制纯靠 `CNTVCT`/`CNTFRQ` 计时,这两个寄存器在真机上从未验证过;若计数器冻结/过慢/与 `CNTFRQ` 不匹配,"1 秒冷却"会变成永久冷却,状态存在 RAM(`g_has_exited`)里,所以只有重启模块才解除。
- **现行设计(fail-safe)**:官方按键管线会把 Hub 里按过的**每一次** SET 都排队并在退出后回放,所以必须吞多个(上限 `LUMINOL_REENTRY_SUPPRESS_MAX=32`)——曾误设为 2,导致 phase5 壁纸消失(QEMU 实测)。时间窗口按**退出时实测**:在 `ui_sleep_ticks(30)` 前后读计数器,若**没走动 → 判定计时器冻结,关闭抑制**;窗口取 `min(CNTFRQ≈1 s, 实测×64)`,因此冻结/过慢/与 `CNTFRQ` 不符都不会锁死。遥测 `diag.reserved[7]` = `(退出自检 ticks>>4)<<16 | 累计吞掉次数`。
- 回归:`make test-commit-lite` Case 5(只吞 2 次、不进入 Hub)。若真机仍异常,用 Service USB 读 `0x8F300000+0x3C`(reserved[7]):低 16 位=累计吞掉次数,高 16 位=退出自检时计数器走过的 ticks/16(**为 0 = 计时器冻结**)。

## C5 phase6 画面全黑
【已实测】根因:用固定 `sleep` 等 UI,而此时屏幕仍是 `1024×720` 预 UI 棋盘格。**修法**:用有界轮询等 `(960, 640)` 分辨率(`wait_ui_ready()`)。测试里**禁止新增固定 `time.sleep(≥5)` 等就绪**。

## C6 系统错误对话框
截图 `mean_all ≈ 5.0`。先看出现时间:
- **约 100 s 后** → QEMU 缺 SDHI 媒体事件(`0x067AFE58 → 0x067B0064`);仅 `drive==0xFF` 且 `QEMU` staging 时由模块绕过。**不是 Luminol bug**,真机不会有。
- 立即出现 → `__bss_end` 越过 `0x06380000`,或未登记 scratch 写坏官方池;跑 `make doctor`,逐个关闭功能做对照。

## C7 持久化问题
**存储模型(2026-11-30 起):只写 SD 卡,永不写 NAND。** 设置文件 `\LUMINOL\LUMINOL.CFG`(64 B)。
- 想证明"真的没写 NAND":`make test-commit-lite`,所有用例都应 **0 PROGRAM / 0 ERASE**,且 `0x062BA000` 影子**逐字节不变**。
- **为什么连 `eep_ow` 影子都不能写**:官方关机路径 `0x066BFE9A` 会把整个 640 KiB 影子区刷进 NAND。写影子 = 间接写 NAND,且由官方流程在关机时执行,时机无法控制。
- **旧版迁移**:启动时读不到合法 SD 文件,会**只读**一次旧影子(`cfg_load_legacy_shadow`),升级不丢设置;退出时再写成 SD。优先级:SD → 旧影子 → 出厂默认。
- **保存时机**:BACK / `Q.MENU` / 电源开关,三条退出路径在 `dirty` 时都写 SD;Hub 里没有"保存"行。
- 无 SD 卡:只在内存生效,提示 `No SD card: kept in RAM only`,关机丢失(预期)。
- 哨兵 `0x062BA1FE == 0xDF19` 保持;Luminol 只做只读检查,不改写。

## C8 SD 写文件失败
官方 `0x0685C660(f, path, disp, mode)` 的第 3 参是 **`disp`**:`1=CREATE_ALWAYS`(写)、`2=OPEN_EXISTING`(读)、`3=OPEN_ALWAYS`(追加)。写文件传 `2` 会在文件不存在时失败(旧 bug,已修,见 `ui_sd_open()`)。建目录用 `ui_sd_mkdir()`(仅 `ctx->drive <= 1`)。QEMU 无 SD 硬件 → 只能用 `commit-lite` 里的 VFS mock 验证调用约定,**真实 SD 行为必须真机测**。

## C9 QEMU 起不来
- `pgrep -a qemu-system-arm` 有残留就 `pkill`;`make ports` 看端口表。
- 卡 `1024×720` → 多半在 `PVC03V_FLASH_ALLOW_WRITE=1`/`NAND_EXTEND=1` 下;追踪 NAND 写请用 `PVC03V_NAND_TRACE=1`(只记录,不改盘)。
- 用 `wait_ui_ready()`,别用固定 sleep。冷启动 + UI 就绪约 20–60 s。

## C10 假通过
- 测试读了旧的 `.bss` 地址 → doctor 的 `tests.no_hardcoded_bss` 会拦;一律 `elf_symbols()`。
- 断言前必须先落盘 guest 状态(`capture_state()` 在 `finally`)。
- 测 NAND 行为必须开 `PVC03V_NAND_TRACE=1` 并读 `PROGRAM page=`/`ERASE block` 行,而不是看 RAM。

## C11 QEMU 绿 ≠ 真机绿
QEMU 无真实 NAND 时序/ECC/掉电、无看门狗、无 SDHI、无真实 cache 脏行、显示是近似光栅器。QEMU 结论只能写"QEMU 层通过";真机项一律标【待验证】并写入 [REAL_HARDWARE_TEST_PLAN.md](REAL_HARDWARE_TEST_PLAN.md)。详表见 HARNESS §4.3。

## C12 改「对焦滴滴声静音」后退出菜单死机
【真机复现 2 次 + 反汇编定论】症状:开/关静音后回官方菜单死机、只能拔电池;其它功能不出现。
- **第一次尝试(错)**:只把 `entry.size` 清零,`entry.addr` 仍有效 → 官方声音任务发起长度 0 的 PCM DMA,永不完成 → 卡死。
- **第二次尝试(仍错)**:把 `addr` 和 `size` 都清零 → 更糟。反汇编 `0x0647994C` 播放包装器可见:表里的 VA 经 MMU(`0x064A1F88`)翻译后**直接写进 DMA 描述符**,`addr = 0` 等于让 DMA 从物理 0 搬运 → 总线错误。
- **现行做法(必须满足的不变量)**:静音条目必须**完全有效**——`size` 保持原值,`addr` 指向真实的、全 0 的 PCM。这样 DMA 照常完成,只是播出一段静音。实现:`feat_sfx_apply_mute()` 把条目 0/1 的 `addr` 改为 `0x0F1E0000`(64 KiB 全 0 缓冲,已登记进 `k_lmn_regions`,位于栈下方),取消静音时逐字节还原;改表后按 64 B 行做数据 cache clean(不做 ICIALLUIS 广播,那会触发系统错误)。
- 表的最大条目是 28,928 B(id 1..3 播放长度是表内长度的 2 倍),64 KiB 静音缓冲足够覆盖。
- **教训**:改官方表/指针时,"整条有效"比"整条无效"安全;凡是会被 DMA 消费的地址,绝不可能是 0 或未映射。
- 回归:`make test-commit-lite` Case 6:静音后条目 0/1 的 `addr == 0x8F1E0000` 且 `size` 不变、其余字段不变、静音缓冲全 0;取消静音后整表逐字节还原。

## C13 Hub 刷新卡顿或残影
- **性能原理**:旧实现每次按键整屏重画(清空两块显存 ≈123 万次写 + GPU 画约 25 段矢量字 + 整屏 61 万像素复制)。现在 `render_main_menu(sel, dirty, msg, prev_sel)`:`prev_sel<0` 或未知 GPU 目标缓冲时**整屏重画**(进入 Hub、子页面返回后);否则**增量重画**——只重画标题状态条、底部提示条、`sel` 与 `prev_sel` 两行,并只把这几块矩形镜像到另一块显存(`ui_fdl_end_sync_rects`),写入量约减少 85%,GPU 文字约 8 段。
- **残影/某行没更新**:说明增量矩形没覆盖受影响区域(例如新增了会改变其它行的逻辑)。修法:把该行加入 `rows[]`,或在该操作后置 `need_full = 1`(子页面返回后已强制整屏)。
- **增量与整屏必须逐像素一致**:改了 Hub 绘制代码后跑 `python3 tools/luminol_hub_render_ab.py <旧 BIN> [新 BIN]`(见 [tools/README.md](../tools/README.md)),期望每一步差异像素为 0。
- 子页面(壁纸/音效/规格/LUT/调试报告)目前仍是整页重画(已把顶栏/底栏之外的整屏清空减少约 25%);若真机体感仍慢,按 Hub 的方式给子页面也做增量矩形。

## C14 壁纸乱码或解码失败
【已实测·QEMU 对拍】按现象分:
- **乱码(能载入但画面花)**:JPEG 采样因子组合不被旧解码器支持。旧代码只按"亮度可能 2×2、色度各 1 块"读取,而 **ffmpeg 默认输出 `yuvj444p` 把三个分量都写成 1×2**,比特流立即错位(实测平均误差 95/255)。现已按每个分量各自的 H/V 解码,`yuvj420p/422p/444p`、灰度、1×2 全部逐像素正确(误差 ≤1.2)。
- **`Decode failed`**:① 非 Baseline JPEG(渐进式返回 `-8`)、非 24/32 位 BMP;② 截断/损坏(`-3`)。
- **`File too big`**:超过 1600 KiB。**960×640 的 24 位 BMP 就有 1.84 MB**,别用 BMP,用 `ffmpeg ... -q:v 3`。
- **以前"卡很久"**:截断 JPEG 会让熵解码器无限消费 0 比特,把整幅 MCU 空转完(实测 >90 s)。现在越界超 8 字节即 `-13`,并在 MCU 循环内提前中止。
- **回归**:`make test-wallpaper`(4:2:0/4:2:2/4:4:4/灰度/24 位 BMP + 渐进式 `-8` + 截断 `-3`),已并入 `make test-qemu`;夹具 `tools/fixtures/wallpaper/`,重建命令见用户指南 §4。

## C15 怎么提供现场信息
不要靠截图猜现象,用 Hub 第 5 行 **Debug Report**:
1. 进页面看 STATUS(或按右切到 SOUND TABLE);
2. 按 **SET** 导出到 `\LUMINOL\REPORT.TXT`;
3. 把该文件连同"做了什么 → 期望 → 实际"一起反馈。

报告已含:构建标识、模块加载地址/大小/来源盘、机身版本、保存次数、全部设置项、LUT 状态与烘焙计数、规格解锁锚点校验、壁纸状态、重入抑制遥测(`reentry`/`win`)、`diag.status`、`mod_rc`。这些正是排查"退出后进不去""保存后异常""某功能无效"所需的第一手数据。

## C16 退出 Hub 后画面停在 Hub / 官方菜单不刷新
【已实测·QEMU】根因:**退出路径里有长时间的 `ui_sleep_ticks()`**。
- `ui_sleep_ticks()` 是 RTOS 任务 sleep,参数是 **ticks(≈10 ms/tick)**,不是毫秒。曾为让"无 SD 卡"警告醒目而写 `ui_sleep_ticks(1200u)`(≈12 s),结果整个 UI 任务被挂起 12 s:官方菜单无法重绘,截图一直停在 Hub 最后一帧;`phase5` 因此在 `p5_10` 误报"壁纸渗透进 Live View"(其实是根本没退出菜单)。
- **规则**:退出/保存路径里**禁止**任何 ≥100 ms 的阻塞等待。要提示用户就先画一帧,再用**有界**循环(如 30×`ui_sleep_ticks(2u)` ≈ 0.6 s),或干脆不等待、由调用方重绘。
- 判断方法:退出后连抓两张截图,若**逐字节相同**且 mean 不变,说明 UI 任务没在跑,而不是渲染错误。
- 回归:`make test-phase5` 的 `p5_8d`/`p5_10`;`p5_8d mean` 应为 61–64(带壁纸的干净官方菜单),`p5_10 center` 应≈`(22,25,30)`。
