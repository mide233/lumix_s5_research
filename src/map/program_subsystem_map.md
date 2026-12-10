# program.bin 子系统导航地图（Panasonic LUMIX DC-S5，官方 V29 解密版）

> 产出目录：`/work/src/map/`（方法与脚本说明见同目录 `README.md`）
> 对象：`output/decrypted/program.bin`，16,674,816B（0xFE7000），AES-CBC 5 轮解密产物，47/47 SHA 复验（notes/DECRYPTED_WORKLOG）
> **VA 换算：file 偏移 = VA − 0x06280000；物理 = VA + 0x80000000**
> 函数数据源：`output/decompiled/program/_index.csv`（24,162 个导出函数）
> 置信度三级：
> **实证** = 字节级/反汇编级直接验证，或 notes/ 已验证结论（权威）；
> **强推测** = 多重独立证据链交叉支持；
> **弱推测** = 单一间接证据（仅作导航起点，深挖前需逐函数定性）。
> 所有推断性表述均带 NOTE(推测) 标记。日期：2026-11-24。

---

## 0. 三层总览（全镜像 0x06280000..0x07260000）

| 层 | VA 范围 | file 范围 | 大小 | 性质 |
|---|---|---|---|---|
| **RAM 头区** | 0x06280000..0x063B0000 | 0x0..0x130000 | 1.19MB | ARM 向量头 + 0xFF/0x00 洞 + EEPROM 参数镜像（无函数） |
| **代码区** | 0x063B0000..0x06900000 | 0x130000..0x680000 | 5.44MB | Thumb 代码主体，**24,160 个导出函数**（实证：直方图） |
| **数据区** | 0x06900000..0x07260000 | 0x680000..0xFE7000 | 9.41MB | 表/串/PCM/图形资源 + 0xFF 尾部预留（无函数） |

> ⚠️ **对 notes 的一处表述修正（实证）**：notes/DECRYPTED_PRODUCTS_ANALYSIS §3.2 的"0x200000..0xFE6FFFF 零差异（**资源区**完全一致）"——零差异事实不变，但该区间内含 file 0x200000..0x680000 的约 2.1 万个函数（直方图实证），宜表述为"0x200000+ 代码+数据两 build 不变区"。
> ⚠️ **Ghidra 假函数注记（实证）**：_index.csv 中 0x07084964/0x07084978 两项位于字符串簇内，反编译体为 `halt_baddata`（bad instruction），系对字符串数据的误判；代码区真实终点 = file 0x680000。

---

## 1. RAM 头区明细（file 0x0..0x130000，无函数）

| 起 VA | 止 VA | file 区间 | 内容 | 置信度 |
|---|---|---|---|---|
| 0x06280000 | 0x0628015A | 0x0..0x15A | ARM 向量表 + 跳转 stub（首字 `70 f0 9f e5` = `ldr pc,…` 向量头） | 实证 |
| 0x0628015A | 0x06290000 | 0x15A..0x10000 | 0xFF 填充 | 实证 |
| 0x06290000 | 0x062A0000 | 0x10000..0x20000 | 0xFF 填充 | 实证 |
| 0x062A0000 | 0x06300000 | 0x20000..0x80000 | 近全零；512B 周期小标记结构两份（0x20000 间隔重复，NOTE(推测)：NAND 页/坏块表镜像或装载记录）；**0x062A9000 = 系统全局控制块**（42 处池引用跨全代码区，+0x288 版本比较字段实证，镜像内近全零=运行时填充） | 实证（引用）/弱推测（标记结构） |
| 0x06300000 | 0x06320000 | 0x80000..0xA0000 | **EEPROM 参数镜像：与 eep_fix.bin 逐字节一致（sha256 实证）**；含 `DMC-G7`/`FZ(<K_FZ2`/`KZ2d2<` 串、音效增益表 0x0631ACB0（notes 实证）；**VA 0x06318000 更新控制/签名开关槽落在此段内**（镜像内为稀疏模板字节 `01 00…04 00…02 00`，RAM 态见 notes VERIFIED/DEV_ASSIST） | 实证 |
| 0x06320000 | 0x063B0000 | 0xA0000..0x130000 | 0xFF 填充；**内含 payload 空洞 VA 0x06370000..0x063B0000（物理 0x86370000..0x863B0000，256KB，notes 实证）** | 实证 |

> 头区整体定性：**RAM 装载段模板**（向量 + EEPROM 副本 + 运行时填充的洞），绝大部分内容在启动后被运行时数据覆盖。0xFF 头区正是装机 RAM dump 与 V29 文件镜像差异主体的物理来源（notes §3.2 差异结构自洽）。

---

## 2. 代码区区间表（file 0x130000..0x680000，24,160 函数）

> 函数数合计 24,160（+2 假函数 = _index 全量 24,162，对账闭合）。
> "证据串"均出自本区间的 ADR/LDR 字面量引用（`04_scan_refs.py` 扫描，机制分布 ADR 4071 / ADR− 43 / LDR16 88 / LDRW 1）。

| # | 起 VA | 止 VA | file 区间 | 函数数 | 推断子系统 | 证据串样例（截选） | 置信度 |
|---|---|---|---|---|---|---|---|
| 1 | 0x063B0000 | 0x063D0000 | 0x130000..0x150000 | 172 | SD 驱动 ioctl/入口层（SDD_*） | `SDD_Init DevNo=%d`、`<Sdd_IocRead w_ret=%ld`、`<Sdd_IocSetUhs2Cfg w_ret = %ld` | 实证 |
| 2 | 0x063D0000 | 0x06400000 | 0x150000..0x180000 | 336 | 无串底层服务（NOTE(推测)：SD/存储协议状态机+DMA） | 零调试串；BL 实证：被 #1/#3 区高频调用 | 弱推测 |
| 3 | 0x06400000 | 0x06430000 | 0x180000..0x1B0000 | 670 | FAT 文件系统 | `FAT12`/`FAT16`/`FAT32`/`EXFAT`、`NO NAME` | 实证 |
| 4 | 0x06430000 | 0x06450000 | 0x1B0000..0x1D0000 | 546 | AAC 族音频编解码器 + 轮询 I²C/延时驱动 | `dfpe: memory reuse map exceeds buffer allocation`、`xcall: usedbits not equal to fixedbits`；**【勘误】`0x08AB4E00` (`0x0644DB7C`) 实为 5 路轮询 I²C 基址表 (`0x7F058000..400`)，非 UART** | 实证 |
| 5 | 0x06450000 | 0x06460000 | 0x1D0000..0x1E0000 | 826 | EVM 工程菜单（evm_menu_info） | `evm_menu_info.c`、`%s::%s(%d) : invalid value(%d).` | 实证 |
| 6 | 0x06460000 | 0x06470000 | 0x1E0000..0x1F0000 | 734 | AVIO 视频输出格式/电源管理 | `AVIO_VFMT_FLG_LCD_VD_READY`、`avio_video_power(ext:%d)` | 实证 |
| 7 | 0x06470000 | 0x06480000 | 0x1F0000..0x200000 | 336 | **音效播放链** + 网络初始参数 | `AUDIO_soundplay_task receive(command:%d id:%d vol:%d)`、`AUDIO_PlaySound(id:%d vol:%d)`、`192.168.0.1` | 实证 |
| 8 | 0x06480000 | 0x064C0000 | 0x200000..0x240000 | 1668 | LCD/EVF 驱动 + 音频录放/功放 + SD 中层(Sdds) + HDMI CEC + I2C（混合带） | `avio_lcd_driver_powerctl_on_direct1`、`audio_hpamp_drc_set(samplefreq:%d)`、`Sdds_SendCommand:ResEnd=%lX`、`cecsys_SndKeyPressCommand key:%02x`、`arm_i2c.c` | 实证 |
| 9 | 0x064C0000 | 0x064F0000 | 0x240000..0x270000 | 804 | DMP GPU 图形栈 + 帧缓冲 + 内存分配 | `Digital Media Professionals Inc.`、`OpenVG`/`OpenGL_ES`、`/dev/fb0`、`ER tkmalloc SIZE:%d` | 实证 |
| 10 | 0x064F0000 | 0x06510000 | 0x270000..0x290000 | 647 | C/C++ 运行时（异常/堆/算术） | `SIGFPE: Arithmetic exception`、`SIGRTMEM: Out of heap memory`、`SIGABRT` | 实证 |
| 11 | 0x06510000 | 0x06520000 | 0x290000..0x2A0000 | 260 | XLR 音频手柄 | `XLR_Audio_ChangeState()`、`XLR_Task() call on_callback[i:%d]` | 实证 |
| 12 | 0x06520000 | 0x06540000 | 0x2A0000..0x2C0000 | 571 | sfw_front 静止画/HRS 引擎 + 音频滤波 | `sfw_front_module_still.c`、`ip->sHrsRawMeta.psBuffer:`、`AVIO_AUDIO_SetFilter(index:%x cond:%x)` | 实证 |
| 13 | 0x06540000 | 0x06560000 | 0x2C0000..0x2E0000 | 316 | 无串底层 + 外设定时器 | `peri_timer.c`（0x2d 段实证）；0x2c 段零串、被 UHS2 区(#B)调用 130 次（BL 实证，NOTE(推测)：SD UHS2 服务） | 强推测 |
| 14 | 0x06560000 | 0x065B0000 | 0x2E0000..0x330000 | 1159 | 产线调校/断言/USB 挂载/AVSYNC（混合带） | `%c:\FR_%s_%02d.CSV`、`*** assertion failed:`、`USBMNT`、`AVSYNC_HdmiStart()`、`avio_audio_src_conv_24Bto16B` | 实证 |
| 15 | 0x065B0000 | 0x065C0000 | 0x330000..0x340000 | 210 | 音频产线测试 + IPU WBM 参数 | `vAUDIO_EEMonitor(mode: %d)`、`ipu_in->OutSmallImage_alignment_byte:` | 实证 |
| 16 | 0x065C0000 | 0x065D0000 | 0x340000..0x350000 | 323 | P2/AVC XML 元数据 writer | `<P2Main`、`<AcquisitionMetadata xmlns="urn:schemas-Professional-Plug-in:P2:CameraMetadata…` | 实证 |
| 17 | 0x065D0000 | 0x065E0000 | 0x350000..0x360000 | 445 | 自检/机型显示 | `SELF CHECK RESULT`、`MODEL : ` | 实证 |
| 18 | 0x065E0000 | 0x06620000 | 0x360000..0x3A0000 | 814 | 零串算法区（NOTE(推测)：图像/画质处理计算密集段） | 零调试串；被 #5 EVM 区调用 412 次、#14/#15 区大量调用（BL 实证） | 弱推测 |
| 19 | 0x06620000 | 0x06630000 | 0x3A0000..0x3B0000 | 442 | 画风格/伽马档案（照片风格/胶片模拟） | `V-LogL`、`CINELIKE_D`、`FILM-REC`、`V-LOOK_V406060`、`L.MONOCHROME` | 实证 |
| 20 | 0x06630000 | 0x06640000 | 0x3B0000..0x3C0000 | 203 | UI 菜单事件 | `UIEventOtherMenu.c` | 实证 |
| A | 0x06640000 | 0x06650000 | 0x3C0000..0x3D0000 | 275 | 零串（NOTE(推测)：属性/状态机引擎一部） | 零串；BL 实证：被 #20 与 UI 带(#34)调用 382/371 次 | 弱推测 |
| B | 0x06650000 | 0x06660000 | 0x3D0000..0x3E0000 | 358 | SD UHS2 低层寄存器/状态 | `Uhs2Dev.CfgReg.uw_PhyCapaReg[0]=0x%08x`、`uw_CardSize=%d`、`uw_SectorSize=%d` | 实证 |
| C | 0x06660000 | 0x06670000 | 0x3E0000..0x3F0000 | 438 | 环境数据/SEPENV 访问 | `SEPENV.DAT`、`%c:\%s` | 实证 |
| D | 0x06670000 | 0x06690000 | 0x3F0000..0x410000 | 968 | 网络应用层（app_m_net/app_net）+ SDMA 窗口校验 | `app_m_net_ap_search`、`app_net_netapl_favorite_get`、`MenuDispSet.c`；**SDMA 窗口表校验 0x06680838/0x066808D8→0x06FF11B0（notes VERIFIED §4 实证）** | 实证 |
| E | 0x06690000 | 0x066C0000 | 0x410000..0x440000 | 1820 | **零串引擎核心**（NOTE(推测)：参数存取/状态分发层，被 EVM、UI、网络多层共用） | 零串；BL 实证：A 区调用本区 899/766/689 次；枢纽 FUN_066472EC 读全局状态表 DAT_06647454/06647460 | 弱推测 |
| 21 | 0x066C0000 | 0x066D0000 | 0x440000..0x450000 | 310 | NETMW 网络中间件 | `NETMW_get_scan_ap_all()-->`、`NETMW_request_upload()-->`、`NETMW_check_picmate_password()` | 实证 |
| 22 | 0x066D0000 | 0x066E0000 | 0x450000..0x460000 | 210 | 录像公共参数（rec_cmn_prm） | `rec_cmn_prm->sFileInfo.ucTitleSelect:`、`1001/24000`、`1/48000` | 实证 |
| 23 | 0x066E0000 | 0x06740000 | 0x460000..0x4C0000 | 2028 | P2/AVC XML 元数据 writer 带（含蓝牙 Netmw_bt@0x06700000 子段） | `<ClipMetadata>`、`<CameraMasterGainAdjustment>`、`DV25_411`/`AVC-Intra2K_444`、`Netmw_bt_write_picm_id--->` | 实证 |
| 24 | 0x06740000 | 0x06770000 | 0x4C0000..0x4F0000 | 1222 | 处理管理文件 + 色域伽马 + 产线调校 | `\PRIVATE\PANA_GRP\PAVC\LUMIX\PROC_MNG\GOT_RSLT.DAT`、`BT.2020`/`V-Gamut`/`CaptureGamma`、`%c:\LINADJ.csv`、`%c:\APU_DATA.csv` | 实证 |
| 25 | 0x06770000 | 0x06790000 | 0x4F0000..0x510000 | 533 | **koutei/DYC 解析器** + ccd_rec raw dump | `A:\koutei.dyc`（**解析器锚点 FUN_06771864 实证**）、`A:\TV_PIC2\%08d.DYC`、`ccd_rec.c` | 实证 |
| 26 | 0x06790000 | 0x067B0000 | 0x510000..0x530000 | 366 | IPU/CCD 输入输出参数整备 | `ipu_in->unInputRawLineoffset:`、`ccd_mon_out->sMonAdjView.sSize.ulIMAGE_x:` | 实证 |
| 27 | 0x067B0000 | 0x067E0000 | 0x530000..0x560000 | 749 | 蓝牙 app 层（0x540000 子段零串） | `app_m_net_bt_init`、`app_net_bt_netapl_remote_start_for_auto_upload_result` | 实证（零串子段弱推测） |
| 28 | 0x067E0000 | 0x06800000 | 0x560000..0x580000 | 681 | app_net 接口/回调 + kaosvc/evm_aspect | `app_net_if_init`、`app_net_cb_got:status`、`kaosvc_main.c`、`evm_aspect.c` | 实证 |
| 29 | 0x06800000 | 0x06830000 | 0x580000..0x5B0000 | 727 | 处理管理 WAT + raw dump 工具 + evm_sysconf | `PROC_MNG\WAT_RSLT.DAT`、`dump_address_Y (cpu):`、`evm_sysconf.c`、`MY PHOTO STYLE` | 实证 |
| 30 | 0x06830000 | 0x06840000 | 0x5B0000..0x5C0000 | 198 | 零串（NOTE(推测)：属性引擎子层） | BL 实证：被 E 区调用 441 次 | 弱推测 |
| 31 | 0x06840000 | 0x06850000 | 0x5C0000..0x5D0000 | 202 | CAMSET 设置数据读写 | `\AD_LUMIX\CAMSET`、`%s\%s.DAT` | 实证 |
| 32 | 0x06850000 | 0x06860000 | 0x5D0000..0x5E0000 | 148 | 零串（NOTE(推测)：同 #30） | BL 实证：调用 #33 更新器带 | 弱推测 |
| 33 | 0x06860000 | 0x06870000 | 0x5E0000..0x5F0000 | 168 | 🔥 **官方更新器**（容器解析/AES/ECDSA/flash 编程三步） | `loader1`/`loader2`/`loader3`/`program`/`storage`、`USBCHARGE`、`eep_ow_a`…`history`（48 表项名族，notes 实证） | 实证 |
| — | 0x06870000 | 0x06880000 | 0x5F0000..0x600000 | 125 | 零串（NOTE(推测)：更新器/引擎支撑） | — | 弱推测 |
| 34 | 0x06880000 | 0x06900000 | 0x600000..0x680000 | 1152 | UI 菜单带（Aspect/QMenu/TabMenu）+ 序列号/激活 + 镜头更新 + C++ 异常收尾 | `UIEventAspect.c`、`UIQMenu.c`、`UITabMenuCommon.c`、`LENS-UPDATE-FILE-EOH:`、`\PRIVATE\PANA_GRP\PAVC\LUMIX\ACTV\SERIAL.LST`、`https://club.Panasonic.jp/r/?v=1&h=`、`bad_alloc: out of memory` | 实证（0x630000/0x670000 子段零串弱推测） |

> ⚠️ **更新器主函数不在 Ghidra 导出索引中（实证）**：0x0686749E 本体缺位于 _index.csv（仅 FUN_0686740E/FUN_06867B4E 等辅助函数在列）；其完整反编译用 notes 的 seed 产物（RE_PROGRAM §3）或直接 capstone（本地图 §5 池判定即用 capstone 完成实证）。

---

## 3. 数据区区间表（file 0x680000..0xFE7000，无函数）

| # | 起 VA | 止 VA | file 区间 | 内容 | 置信度 |
|---|---|---|---|---|---|
| D1 | 0x06900000 | 0x06980000 | 0x680000..0x700000 | 小幅 s16 数据流 + 长 `0xFFFFFFF9` 重复段（512B 周期×10 处实证）+ 灰度样字节（NOTE(推测)：波形/图形类资源） | 弱推测 |
| D2 | 0x06980000 | 0x06A00000 | 0x700000..0x780000 | 稀疏表区（非零 ~25%，近零段 @0x7C0000） | 弱推测（画像实证、身份未定） |
| D3 | 0x06A10000 | 0x06A30000 | 0x790000..0x7B0000 | 大指针表区（每 64KB 约 2000 个入镜像 u32 指针；NOTE(推测)：索引/分发表） | 强推测 |
| D4 | 0x06A80000 | 0x06BBDC80 | 0x802500..0x93DC80 | **音效 PCM 采样区**（28 项×表驱动，**48 kHz** s16 单声道；表项 +0x14=字节长实证；采样 VA 0x06A82500..0x06BB8500+0x5780） | 实证 |
| D5 | 0x06D90000 | 0x06DF0000 | 0xB10000..0xB70000 | 对称钟形波形表（`63 0d 87 18 97 25…` 上升-下降对称，实证字节形态；NOTE(推测)：合成提示音/测试音） | 弱推测 |
| D6 | 0x06E30000 | 0x06E40000 | 0xBB0000..0xBC0000 | **音效表体 0x06E35100**（28×32B 实证锚点）+ 音效/EVF 调试串簇（`audio_soundplay_get_data…`） | 实证 |
| D7 | 0x06EC0000 | 0x06F00000 | 0xC40000..0xC80000 | ISP/OIS 调校串表（`ISP_FRONT_STREAM_SOURCE_PICT_CH0`、`A1 Kmc,A1 LPF1 fc…`、`Temp/YawDC/PitDC…` CSV 头） | 实证（串）；用途 NOTE(推测) |
| D8 | 0x06F10000 | 0x06F20000 | 0xC90000..0xCA0000 | **按键事件表 0x06F1003C..0x06F10444**（129 项 8B `{u32 code, const char* name}`，静态池引用 `0x0664C04C` → 消费者 `0x0664BF94`；旧 `0x06F10040` 错位 4B）+ `evm_menu_shading_cor_movie_enable` + `otherSetInit/qmenuInit/InitAfLight/InitPeaking…` 名称簇 | 实证 |
| D9 | 0x06F30000 | 0x06F49000 | 0xCB0000..0xCC9000 | 高熵块（熵≈7.55、99.8% 非零、无结构；NOTE(推测)：压缩/加密资源） | 弱推测 |
| D10 | 0x06F50000 | 0x06F54000 | 0xCD0000..0xCD4000 | 高熵小段 ×3 + **ECDSA 公钥 0x06F53764（实证锚点，notes 实证更新器引用）** | 实证（公钥位置） |
| D11 | 0x06F80000 | 0x07000000 | 0xD00000..0xD80000 | 中熵数据表区（含 **0x06FDCAF0 起 211 项连续指针表**，扫描实证；用途未定） | 强推测（表结构）/弱推测（用途） |
| D12 | 0x07020000 | 0x07080000 | 0xDA0000..0xE00000 | u16 对命令序列样数据 + 渐变/抖动类图形模式（NOTE(推测)）；**0x0703E000 = 更新器缺省来源参数（实证，见 §5）** | 混合 |
| D13 | 0x07080000 | 0x070DC95C | 0xE00000..0xE5C95C | **字符串/名称簇 0x0708xxxx**：96 名称表（file 0xE04C60..0xE052E0，notes 实证）+ 按键名指针目标（`FORMAT_SD_CARD`@0x07084D5E 等）+ 4263 入镜像指针；**key 模板区 0x070D5700..0x070D59FF（实证锚点，file 0xE55700..0xE55900）** | 实证 |
| D14 | 0x070DC95C | 0x07260000 | 0xE5C95C..0xFE7000 | 0xFF 填充尾（≈1.66MB；NOTE(推测)：RAM 预留/运行时工作区余量） | 实证（填充）/弱推测（用途） |

---

## 4. 已知锚点归属核对（全部任务锚点已入图）

| 锚点（VA） | 身份 | 归属区间 | 置信度 |
|---|---|---|---|
| 0x063C0505 | SDD 读原语 | 代码区 #1（SD 驱动层） | 实证（锚点+notes VERIFIED §4） |
| 0x06479E5E | 音效表读取函数 | 代码区 #7（音效播放链） | 实证 |
| 0x0647994C | 音效播放包装（hook 点） | 代码区 #7 | 实证 |
| 0x0686749E | 官方更新器主函数 | 代码区 #33 | 实证（⚠️不在 Ghidra 导出索引） |
| 0x06771864 | koutei 解析器 | 代码区 #25 | 实证 |
| 0x06F1003C | 按键事件表（129 项 8B `{code, name_ptr}`；旧误记 `0x06F10040`） | 数据区 D8（消费 `0x0664BF94`） | 实证 |
| 0x08AB4E88 | slot88 容器 AES key 槽 | RAM（物理 0x88AB4E88），池字 @0x6867750（代码区 #33 内） | 实证 |
| 0x0644DB7C / 0x08AB4E00 | **5 路轮询 I²C 驱动与基址表** (`0x7F058000..400`，旧误记 UART) | 代码区 #4（file 0x1CDB7C）/ RAM `.data` (`ROM 0x070D57B8`) | 实证 |
| 0x070D5700..0x070D59FF | key 模板区 | 数据区 D13（file 0xE55700..0xE55900） | 实证 |
| 0x0708xxxx | 按键/功能名串簇 | 数据区 D13 | 实证 |
| 0x06E35100 | 音效表体（28×32B） | 数据区 D6（file 0xBB5100） | 实证 |
| 0x06F53764 | ECDSA 公钥 | 数据区 D10（file 0xCD3764） | 实证 |

---

## 5. 更新器池指针身份判定（任务专项）

| 指针 | 身份 | 证据 | 置信度 |
|---|---|---|---|
| **0x062A9000** | **系统全局控制块**（跨子系统共享的相机状态结构；更新器取 +0x288 作版本比较字段） | 全文件 42 处 4 对齐池引用、38 个消费函数横跨 SD/EVM/音效/UI/更新器各带；`*(short *)(DAT_06867744+0x288)` 版本门实证（FUN_0686740E）；镜像内近全零=运行时填充 | 实证（引用关系）；NOTE(推测)：字段语义为"初始化/版本/状态汇总" |
| **0x08AA700C** | **V29 签名跳过开关字节的 RAM 地址**（物理 0x88AA700C，ThreadX 全局区；同区还有 0x08AAA7C0 SD init 标志、0x08AA6E28 SD state——notes VERIFIED） | 反汇编实证：`068674A4 ldr r0,[pc,#0x2a0] →池@0x6867748=0x08AA700C；068674AC ldrb r0,[r0]；068674AE cbz r0` → uStack_108 传入签名验证 FUN_06867CC4 | 实证 |
| **0x0703E000** | **更新器"缺省来源"参数**：`param_1[7]==0`（flash 路径）时 r6=0x0703E000，与 flash 基址 0x0FC00000 一起传入开容器 FUN_066C1AE8，随后作 FUN_068C69CE(ctx, 容器句柄, r6) 第三实参 | 反汇编实证（068674B4..068674C4、0686751C..06867522）；文件内容为小差值字节流且全解密产物中独一无二（16 字节签名全分区检索零重复，实证） | 实证（用途）；NOTE(推测)：容器 staging/工作区基址，USB/SD 路径时被 param_1[8] 实际缓冲地址替代 |

> 与 notes 的衔接：notes/RE_PROGRAM §3 将 0x6867748 称为"签名跳过开关（V29 版全局地址）"——本判定保持其语义、精确化地址表述：**0x6867748 是池字位置，开关字节本体在 RAM 0x08AA700C**。

---

## 6. 【导航建议】要改 X 功能 → 去哪段找

| 目标功能 | 首选区间 | 入口锚点 | 已有工具 / notes 对应 |
|---|---|---|---|
| 自定义快门/对焦音 | 数据区 D4+D6、代码区 #7 | 0x06479E5E（读表）/0x0647994C（hook 包装） | `output/LUMIX_SFX.BIN`、VERIFIED §7（改 RAM 表即时生效）、DEV_ASSIST §2.4 |
| SD 侧载 / 自定义 bootloader | 代码区 #1..#3（SD+FAT） | SDD_Read 0x063C0505、SDD_Ioctl 0x063BFE17（VERIFIED §4 ABI） | `tools/s5_load_program.py`、fat_load v6、VERIFIED §4/§9 |
| 伪造/免验签更新容器 | 代码区 #33（更新器） | 主函数 0x0686749E、池区 0x6867724..0x6867790、ECDSA 0x06F53764、slot88 0x08AB4E88、签名开关 0x08AA700C | `tools/s5_5round_scan.py`、DECRYPTION_WORKLOG §5.1、RE_PROGRAM §3 |
| 按键模拟 / 遥控 / DOOM 输入 | 数据区 D8+D13 | 按键表 `0x06F1003C`（129 项 `{code, name_ptr}`，消费 `0x0664BF94`） | `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §1.5 |
| EVM 工程菜单/工厂测试 | 代码区 #5（evm_menu_info）+#29（evm_sysconf/kaosvc） | 826 函数密集段 | DEV_ASSIST §2.3 |
| WiFi/蓝牙/网络遥控 | 代码区 #D/#21/#27/#28 | app_m_net / NETMW / app_net_bt 三层 | DEV_ASSIST §2.1 网络串清单 |
| 画风格/伽马/LUT | 代码区 #19（V-Log 族）+#24（色域伽马串） | `V-LogL/CINELIKE_D` 串区 | — |
| 图像管线（IPU/CCD/raw） | 代码区 #15/#26、零串算法区 #18 | ccd_mon.c/ipu_in 参数族 | DEV_ASSIST §2.1 roster |
| koutei.dyc / DYC 测试图攻击面 | 代码区 #25 | 解析器 0x06771864 | RE_PROGRAM §6、DEV_ASSIST §2.2 路径清单 |
| OSD/UI 菜单改版 | 代码区 #20/#34，支撑层看零串引擎 A/E | UIEvent*/UIQMenu/UITabMenu | notes/repos/Lumix_Tool OSD 文档、VERIFIED §10 OSD 观察 |
| 镜头固件更新文件 | 代码区 #34 | `LENS-UPDATE-FILE-EOH:` 串 | — |
| 产线调校 CSV 读写 | 代码区 #14+#24 | `FR_%s_%02d.CSV/LINADJ.csv/APU_DATA.csv` | DEV_ASSIST §2.2 装具清单 |
| XML/元数据（P2/AVC） | 代码区 #16/#23 | `<P2Main`/`<AcquisitionMetadata` | DEV_ASSIST §2.1（expat+XML 参数） |

**/work/src/ 重建模块落位对应**（现状：src/ 下暂只有 `map/`，本表为后续模块的约定建议）：

| 建议目录 | 对应区间 | 建议目录 | 对应区间 |
|---|---|---|---|
| `src/sd/` | 代码区 #1..#3、#B | `src/sfx/` | #7 + 数据区 D4/D6 |
| `src/updater/` | #33 + §5 池判定 | `src/keys/` | D8+D13 |
| `src/evm/` | #5、#29 | `src/net/` | #D/#21/#27/#28 |
| `src/isp/` | #15/#26/#18 | `src/koutei/` | #25 |
| `src/ui/` | #20/#34（引擎 A/E 备查） | `src/runtime/` | #9/#10 |

---

## 7. 与 notes 的差异/修正清单（供 notes 维护者核对）

1. **实证**：代码区实际范围 = file 0x130000..0x680000（24,160 函数）；DECRYPTED_PRODUCTS_ANALYSIS §3.2 "0x200000+ 资源区"宜改"0x200000+ 代码+数据不变区"。
2. **实证**：签名开关字节本体 = RAM 0x08AA700C（池字 0x6867748 的内容），notes RE_PROGRAM §3 的语义结论不变、地址表述精确化（§5）。
3. **实证提案**：RE_PROGRAM §1 的"koutei 缓冲 0x00F00140 为 movw/movt 型引用"——FUN_06771864 函数体内 7 处 movw 全为小数值常量（0x140=320 与 0xF0=240 出现在 `sdiv` 画幅比例运算）、0 处 movt、函数域内无 0x00F00140 池字；Ghidra 伪码 `local_fc = 0xf00140`（:192）的构造来源需另行核实。**0x00F00140 作为 koutei 解析缓冲的语义本身（DECRYPTED_PRODUCTS §3.8）不受影响。**
4. **算术修正**：DEV_ASSIST §2.6 "VA 0x06318000（file 0x908000）"应为 **file 0x98000**（=0x06318000−0x06280000）；且 V29 文件镜像该处在 EEPROM 镜像内为稀疏模板字节（`01…04…02`），"BSS 运行时填充"结论以装机 RAM 态为准（notes 实证，本图 §1 采纳）。
5. **实证（新）**：file 0x80000..0xA0000 == `eep_fix.bin` 逐字节一致（sha256）→ V29 program 内嵌 EEPROM 参数副本，音效增益表 0x0631ACB0 实为该副本内的字节。

## 8. 已知局限

- 区间按 64KB bin 划分，混合带（#8/#14/#23 等）内部模块交错，精细切分需逐函数定性；
- 零串区（#2/#13/#18/A/E/#30/#32 等）身份依赖 BL 调用图+画像推断，均标弱推测；BL 扫描含少量数据误译码噪声（趋势级可信）；
- 更新器主函数 0x0686749E 缺于 Ghidra 导出索引，本图 §5 靠 capstone 直读完成；
- 高熵区（D9/D10 一部）与 D1/D5/D12 图形类数据身份未定；
- 字符串引用机制以近距 ADR 为主（4071/4203），远距串簇（0x0708xxxx 等）的消费者按 notes 判定为运行时指针传递（按键表零静态引用结论维持）。
