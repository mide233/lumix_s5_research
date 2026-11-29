# Luminol 使用与真机测试指南

> 面向:**使用者 / 真机测试者**(不需要读源码)。每个功能给出:怎么准备文件 → 怎么操作 → 应该看到什么 → 出问题怎么办。
> 验证状态标签:**【QEMU 已验证】**= 自动化回归覆盖;**【真机待测】**= 还没在真机上确认,测试时请重点留意并把现象反馈。
> 配套:真机分批测试清单与停止条件见 [`REAL_HARDWARE_TEST_PLAN.md`](REAL_HARDWARE_TEST_PLAN.md);出问题的诊断卡片见 [`DEBUG_CARDS.md`](DEBUG_CARDS.md)。
> 当前版本:`output/luminol/LUMINOL.BIN`(以 [`START_HERE.md`](../START_HERE.md) 顶部 facts 为准)。

---

## 0. 安全须知(先读)

- Luminol 只是**从 SD 卡加载的模块**:拔掉 SD 卡,或开机时**按住 `Q.MENU`**,相机立刻回到原厂行为。更换 `LUMINOL.BIN` 只需拷文件,**不需要刷机**。
- 本版**没有任何路径会直接写 NAND**(默认保存到 SD 文件 + 官方内存影子);最坏情况是设置没保存,不会损坏相机校准数据。
- 如果相机死机:**先别急着拔电池**,记下死机前的最后操作和画面,再拔电池;把现象告诉开发者(见 §8 反馈模板)。
- 一次只测一个功能;每测完一项先**退出菜单、用相机正常拍几张/开关机一次**,确认没有异常,再测下一项。

## 1. 文件准备

SD 卡根目录(`a:\` 即卡槽 1;卡槽 2 为 `b:\`):

```
\LUMINOL.BIN                      ← 模块本体(必需)
\LUMINOL\                         ← 首次保存会自动创建
    LUMINOL.CFG                   ← 设置文件(自动生成,64 字节;不要手改)
    MENU_BG.JPG                   ← 菜单壁纸(可选,见 §4;BMP 请勿使用,超 1.6 MiB)
    REPORT.TXT                    ← 调试报告导出(第 5 行按 SET 生成)
    SFX\00.WAV … 27.WAV           ← 自定义提示音,文件名 = 槽位编号(可选)
    SFX\CUSTOM.WAV                ← 通用回退音(某槽没有专属 WAV 时使用)
    LUT\SET1.CUBE … SET4.CUBE     ← 自定义 LUT(.CUBE/.CUB/.VLT 均可)(可选)
```

> 建议用 FAT32/exFAT 格式化的卡;文件名用**大写**最稳妥。

## 2. 进入 Luminol 控制中心

1. 正常开机(`LUMINOL.BIN` 在卡根目录)。
2. 按 **MENU/SET** 打开官方主菜单 → **设置(扳手)→「其他」→「原神,启动!」**(在「版本显示」下面)→ 按 **SET**。
3. 进入 960×640 的 **LUMINOL CONTROL CENTER**。

按键:

| 按键 | 作用 |
|---|---|
| 上 / 下 | 选择行 |
| 左 / 右 / SET | 切换开关、循环选项或进入子页面 |
| BACK(或 Q.MENU / 半按快门) | 返回上一级 / 退出控制中心 |
| 电源开关 | 任何时候立即退出 |

主页 8 行:

| 行 | 名称 | 说明 |
|---|---|---|
| 0 | Focus Beep Mute | 静音对焦滴滴声(立即生效) |
| 1 | Menu Wallpaper | 官方主菜单半透明背景(§4) |
| 2 | Custom SFX | 28 个提示音自定义(§5) |
| 3 | Spec Unlocker | 6K / 5.9K / 不限时录像(§6) |
| 4 | 3D LUT Direct | 机内 3D LUT 直出(§7) |
| 5 | Debug Report | 状态快照 + 导出 `REPORT.TXT`(§8) |

标题栏 `SD SAVES: N` 是保存次数,`[UNSAVED]` / `[SYNCED]` 表示当前设置是否已落盘。

## 3. 设置保存在哪(SD 卡,永不写 NAND)

**Luminol 只写 SD 卡,不写相机 NAND。** 设置文件是 `\LUMINOL\LUMINOL.CFG`(64 字节),兼容旧路径 `\LUMINOL.CFG`。

- **退出即保存**:按 `BACK`、`Q.MENU`、或直接关电源开关——只要这次进来改过东西,退出时都会写 SD。**Hub 里没有"保存"按钮了**,退出本身就是保存。
- **不写 NAND,也不碰官方设置影子**:Luminol 连 `eep_ow` 内存影子(`0x062BA000`)都不改写,因为官方关机流程会把那块区域整块刷进 NAND。这是保证零 NAND 磨损的唯一做法。
- **启动顺序**:先读 SD 上的 `\LUMINOL\LUMINOL.CFG`;读不到或 CRC 不对时,**只读**一次旧版留下的 RAM 影子(让升级不丢设置);再没有就用出厂默认。从旧固件升级后,第一次退出就会把设置落到 SD。
- 没有 SD 卡:设置只在内存生效,界面提示 `No SD card: kept in RAM only`,关机即丢。
- 确认保存成功:把卡插到电脑看 `\LUMINOL\LUMINOL.CFG` 是否为 64 字节;或进第 5 行调试报告页看 `SAVES=` 是否递增。

> 旧的三种模式(`SD + AUTO` / `RAM ONLY` / `EEP LITE`)与 Hub 的 `Persistence Backend` 行都已取消。记录里的 `persist_mode` 字段只为兼容旧布局而保留。

## 4. 官方菜单壁纸(第 1 行)

给官方主菜单加半透明照片背景;**只影响官方主菜单,不影响 Live View/回放/拍摄**。

**准备图片(推荐:一条 ffmpeg 命令)**

> **相机端解码器的硬限制**:文件必须 ≤ **1.6 MiB**;只支持 **Baseline JPEG**(SOF0)或 24/32 位 BMP;**不支持渐进式 JPEG**。ffmpeg 默认输出的 JPEG 是 `yuvj444p`(三个分量都是 1×2 采样),旧固件会解成乱码 —— 已修复,但仍建议按下面命令转,兼容性最好。

```sh
# 任意图片 -> 960x640、4:2:0 Baseline JPEG(覆盖方式居中裁剪,不拉伸)
ffmpeg -y -i input.heic -vf "scale=960:640:force_original_aspect_ratio=increase,crop=960:640,format=yuvj420p" -q:v 3 MENU_BG.JPG
```

- `-q:v 3` 是质量(2 最好、31 最差);成品应只有几十到两百 KB,远低于 1.6 MiB。
- 想保留更多画面就调大画布,例如 `scale=1440:960:...` 再 `crop=1440:960`(仍会自动 Cover 到 960×640,不会变形)。
- 不喜欢裁剪、宁可留黑边:用 `scale=960:640:force_original_aspect_ratio=decrease,pad=960:640:(ow-iw)/2:(oh-ih)/2`。
- HEIC/RAW/TIFF 等 ffmpeg 不认的格式,先用系统看图工具或 `convert input.heic input.png` 转成 PNG 再跑上面命令。
- **验证转换结果**(可选):`ffprobe -v error -show_entries stream=pix_fmt,width,height -of csv=p=0 MENU_BG.JPG` 应输出 `960,640,yuvj420p`。
- BMP 也可以,但 960×640 的 24 位 BMP 有 1.84 MB,**超过 1.6 MiB 上限**,所以基本不可用;请优先用 JPEG。

放置:`\LUMINOL\MENU_BG.JPG`(或 `.BMP`,JPEG 优先)。

**操作**
1. 控制中心第 1 行 → 进入子页面。
2. **Enable Menu Wallpaper**:ON(会自动从 SD 载入图片;OFF 会把官方画面挂钩恢复为原厂)。
3. **Overlay Opacity**:左/右循环 **25% → 15% → 35% → 50%**(默认 25%)。
4. **Blend Mode**:`BG-BLEND`(保留白色文字、蓝色图标、黄色选中条的清晰度,只把背景换成照片)/ `UNIFORM`(整屏均匀叠加)。
5. **Reload Photo from SD**:换了图片后按 SET 重新载入。
6. 页面上方显示 `Loaded: JPEG/BMP … → 960x640`、`Hook: PageComp (6/6 OK)`,并有缩略图预览。
7. **BACK 返回,再退出控制中心,**回到官方主菜单即可看到背景(控制中心里看不到效果)。

**应该看到**:官方主菜单背景是你的照片(半透明),文字/图标仍清晰;按 MENU 回到 Live View 后**画面完全正常,没有照片渗出**。【QEMU 已验证 / 真机待测】

**常见状态**
| 提示 | 含义 |
|---|---|
| `NO IMG`(橙色) | 已启用但没找到图片 → 检查路径与文件名 |
| `Progressive JPEG unsupported` | 用图像软件另存为 Baseline JPEG 或 BMP |
| `Decode failed` | 图片损坏或格式不是 24 位 BMP / Baseline JPEG |

**必测项**:① ON → 退出 → 主菜单有背景;② 进入 Live View 无渗透;③ OFF → 主菜单恢复原厂;④ 换一张图 → Reload → 生效;⑤ 四档透明度各看一眼;⑥ 开着壁纸连按方向键翻几个菜单页,无卡顿/花屏。

## 5. 自定义提示音(第 2 行)

把相机的 28 个提示音(对焦音、电子快门、连拍、自拍倒计时等)替换成自己的 WAV。

**准备 WAV**:16-bit PCM,单声道或立体声,8–96 kHz;会自动混成单声道并重采样到 44.1 kHz;**最长 3 秒**(超出会被截断)。
放置:`\LUMINOL\SFX\NN.WAV`,`NN` 是**槽位编号 00–27**(列表里每行显示 `#NN`);没有专属文件时回退到 `\LUMINOL\SFX\CUSTOM.WAV`。

> 槽位**显示顺序**是常用优先(对焦音 #01、电子快门 #20–22…),但文件名永远按槽位编号。

**页面结构**
- 顶部 3 个动作行(左/右在三者间切换,SET 执行):
  1. `开机自动加载: ON/OFF`
  2. `应用已勾选项 (SD)`:把所有已勾选槽位从 SD 载入
  3. `全部恢复原厂`
- 下面是 28 个槽位行:**左 = 勾选/取消勾选(用于批量与开机加载),右 = 试听,SET = 载入该槽的 WAV 并立即生效(已是自定义的槽再按 SET = 恢复原厂)**。

**操作示例**:选 `#01 对焦提示音 1` → 把 `01.WAV` 放进 `\LUMINOL\SFX\` → SET → 提示 `Custom WAV loaded & applied immediately!` → 右键试听;半按快门应听到新声音。要开机自动生效:勾选该槽(左键)并保证顶部「开机自动加载」为 ON,然后保存。

**注意**:自定义音占用 8 MiB 暂存池,空间不足会提示 `Insufficient scratch RAM`,可到「Debug Report」→ SOUND TABLE 查看占用;**Focus Beep Mute 与自定义音同时存在时,静音优先**(取消静音会恢复你的自定义音)。【QEMU 已验证 / 真机待测】

## 6. 规格解锁(第 3 行)

解锁 **6K 3:2 开放式光圈(5952×3968)**、**5.9K 16:9(5888×3312)** 以及**不限时录像**。纯内存补丁(不写 NAND),重启即恢复,也可随时手动恢复。

页面 3 行:① **UNLOCK / RESTORE**(SET 应用或恢复);② **开机自动解锁** ON/OFF(需保存才会持久);③ **CHECK**(校验 13 个固件锚点是否全部匹配 V2.90)。

**操作**:先 CHECK → 应显示 `All 13/13 MC801 V2.90 anchors verified OK`(**不是 13/13 就不要解锁**)→ UNLOCK → 退出菜单,在相机录像画质菜单里应出现 6K/5.9K 选项,拍摄后检查文件。若锚点不匹配,程序会安全中止,不会改动任何内容。【真机待测】

## 7. 3D LUT 直出(第 4 行)

在相机内对 V-Log 的 JPEG(或 RAW+JPG 的 JPEG)直接套用 3D LUT(机内烘焙);RAW 文件不受影响。

页面 5 行:
| 行 | 含义 |
|---|---|
| 0 | LUT Direct 总开关 |
| 1 | 引擎:`FAST`(快速 YUV,24 MP 约 0.8 s)/ `EXACT`(精确 RGB 四面体) |
| 2 | 回放修正(Playback Fix):避免回放时二次叠加 LUT,默认开 |
| 3 | 目标槽位:左右选 `SET1…SET4`(页面顶部显示相机当前 View Assist 的槽位) |
| 4 | 来源:左右选 `SD FILE / CINEWARM / BW_HC / RESTORE`,按 **SET 执行** |

来源含义:`SD FILE` = 读取 `\LUMINOL\LUT\SETn.CUBE`(或 `.CUB/.VLT`)写入目标槽;`CINEWARM` / `BW_HC` = 内置预设(青橙电影感 / 高反差黑白);`RESTORE` = 恢复该槽 Luminol 修改前的原样。

**操作**:准备 `\LUMINOL\LUT\SET1.CUBE`(33 点 `.cube` 最稳)→ 目标槽 `SET1`、来源 `SD FILE` → SET(应提示 `Loaded SD .CUBE/.VLT -> 0xBEEF slot OK!`)→ 打开总开关 → 在相机里**开启 V-Log View Assist 并选用该槽**,拍一张 V-Log JPEG,回放对比;关闭总开关应恢复原厂行为。【QEMU 已验证(像素级对拍) / 真机待测:24 MP 实拍耗时与观感】

## 8. 调试报告(第 5 行)

出问题时要远程判断,最快的是这一页:**把我需要的信息集中在一处,并能一键存成文件发给我。**

- **STATUS 标签**:构建标识、模块加载地址/大小、来源盘、机身版本、保存次数、全部设置项、LUT 状态(开关/模式/回放修正/槽位/已烘焙张数)、规格解锁锚点校验、壁纸状态、重入抑制遥测。
- **SOUND TABLE 标签**:哪些音效槽指向 Luminol 内存,以及对应地址与长度(排查自定义音效用)。
- **SET**:导出到 `\LUMINOL\REPORT.TXT`(纯文本十几行),把文件发我即可。
- 左/右切标签,BACK 返回。

> 这一页取代了旧的"8 MiB 内存诊断"。旧页显示暂存池碎片热力图,主要服务开发者调内存分配,对"相机出了什么问题"类反馈帮助有限。

## 9. 推荐测试顺序与反馈模板

**建议顺序**(每步都先退出菜单正常使用相机一会儿):
1. 进入/退出控制中心 3 次(应每次都能再次进入)。
2. Focus Beep Mute:开→按键→关→**按 BACK 退出**(应不死机、不弹系统错误);再开→BACK 退出→拔电池冷启动→半按快门确认静音。
3. SD-only 保存:改一项 → BACK 退出 → 卡上应出现 64 B `\LUMINOL\LUMINOL.CFG`(见 §3)。
4. 壁纸(§4)。
5. 自定义提示音(§5)。
6. 调试报告(§8):进页面 → SET 导出 → 确认 SD 上出现 `REPORT.TXT`。
7. 规格解锁(§6)、LUT(§7)最后测。

**反馈时请带上**:操作步骤(第几行 → 做了什么)、期望 vs 实际、是否死机/能否正常关机、屏幕提示文字(原样抄)、`LUMINOL.BIN` 的大小(文件属性)。如能用 Service USB,读取 `0x8F300000` 起 96 字节(其中 `+0x38`/`+0x3C` 是重入抑制遥测)更好。

## 10. 已知限制

- 壁纸、LUT 的效果在控制中心里看不到,必须**退出后**在官方菜单 / 拍摄回放中观察。
- 在 QEMU 里没有 SD 卡硬件模型,所有 SD 读写在回归测试中用内存 VFS 桩验证;**真实 SD 行为以真机为准**。
- 官方正常关机时是否把设置影子刷入 NAND 尚未在真机确认;SD 文件才是最新值的可靠来源。
