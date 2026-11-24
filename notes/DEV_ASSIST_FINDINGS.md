# S5 开发辅助信息挖掘汇总（DEV_ASSIST_FINDINGS）

> 生成：2026-11-24（纯离线：`output/decrypted/` + `output/decrypted_extracted/` 深挖）。
> 目的：为二次开发 / 打包 / 功能扩展提供**可直接引用的资源地图**（地址、格式、API 面、工具）。
> 素材来源：主线自挖 + rootfs/dtb/program 三路专项深挖（关键事实均已抽查实证，openssl 位置已修正）。
> VA 换算：program 文件偏移 + 0x06280000 = VA，VA + 0x80000000 = 物理。

---

## 0. Top 发现速览

| # | 发现 | 价值 |
|---|---|---|
| 1 | **音效表精确结构 + 28 项 PCM 基准**（§2.4） | 自定义对焦/快门音的直接工程路径（LUMIX_SFX.BIN） |
| 2 | **按键事件表 96 个键/功能名全枚举**（§2.5，含 `FACTORY_WIFI_TEST`、`FORMAT_SD_CARD`） | 隐藏功能复活 / 事件注入 |
| 3 | **cam.cgi 完整链路无 HTTP 认证 + MC801 菜单 XML 参数字典**（§3.3/§3.4） | psm 侧功能扩展最短路径 |
| 4 | **串口免密 root**（§3.6） | 硬件接线即得 Linux 侧 shell |
| 5 | **vmlinux kallsyms 全解（28401 符号，sys_call_table@0xc000db64）**（§3.1） | 内核态开发/提权研究基座 |
| 6 | **rootfs2 自带 strace/curl/openssl/cgi-fcgi**（§3.7） | 运行时调试零外挂 |
| 7 | **CDNN/AI 检测网络权重分区可替换**（§2.7） | AI 功能扩展入口 |
| 8 | **dtb 硬件资源地图**（§1：UART0 控制台/SDIO/USB/GIC/时钟） | 裸机与驱动开发基准 |
| 9 | **EVM 工程菜单模块 + 产线工装 CSV 全套路径**（§2.2/§2.3） | 工程模式功能面 |
| 10 | **更新控制结构 = RAM/BSS 运行时填充**（§2.6，静态镜像全零） | 解释 key/签名开关为何只在 RAM 找得到 |

---

## 1. 硬件与启动资源（dtb = `output/decrypted/dtb.bin`）

- **SoC 平台**：`panasonic,pvc03v`（FDT v17，totalsize=3081；Linux mach 名 `pvc`）。
- **bootargs 原文**（chosen）：
  `root=/dev/mtdblock0 slram=slram0,0x83100000,+0x00300000,slram1,0x83400000,+0x00A00000 console=ttyAMA,115200 lpj=6213632`
  → rootfs 是 slram 内存盘（0x83100000+3M、0x83400000+10M）；控制台 UART0 115200-8N1。
- **UART**：5 个 PL011（0x7f050000~0x7f054000 各 0x1000；SPI 53/54/262/263/264），**仅 0x7f050000 status=okay** = 唯一使能串口。
- **SDIO**：3 个 `panasonic,sdhci` @0x7c300000/0x7c302000/0x7c304000（各 +0x2000；int 55/56、57/58、59/60；max-frequency=49.5MHz），**仅 0x7c304000 okay** = SD 卡槽；0x7c302000 疑 WiFi SDIO 位。
- **USB**：`panasonic,pvc03v-dwc3` 节点名 0x7C100000 但 reg=**0x02680000**+0x10000（⚠️ 不符，写代码按 reg）；子节点 `synopsys,dwc3` @0x7c200000+0x70000，dr_mode=peripheral，int SPI 119。status=disabled（寄存器全在，理论上可复活设备模式）。
- **GIC**：arm,cortex-a7-gic，reg=0x70001000+0x19000 与 0x70002000+0x19000 双窗，**cpu-offset=0x8000**，#irq-cells=3。
- **定时器/时钟**：sp804 @0x7f02a000（SPI 24/25），tim_clk=27MHz、pclk=13.5MHz（fixed-clock）→ 裸机计时基准与主时钟树锚点。
- **memory**：Linux 核仅 **47MiB @0x80200000..0x83100000**（网络/媒体副核，非主控）。
- **negative space（同样重要）**：无 NAND、无 crypto/AES、**无任何 I2C/SPI 总线节点**、无 DMA/PWM/LCD/EVF/RTC/看门狗 → 传感器/PMIC/EEPROM/音频 codec 全部由 ThreadX 主固件裸驱动接管，不进 DT。I2C 驱动 `arm_i2c.c` 在 program 侧（§2.1）。
- 装机 dtb vs V29 dtb：差异只在 **0x800..0xFFF 单个 2KB 段**（前 2KB 与其余全同；装机版该段节点树不同、totsize 更大）。

---

## 2. RTOS 侧（program 16MB）开发资源

### 2.1 编译画像与模块 roster
- RTOS：`ThreadX SMP/Cortex-A7/RVDS Version G5.6.1.5.1 / v2.0rel2.6`（@0xE557D0）。
- **无**编译器版本/日期/Windows 工程路径串（断言只留裸文件名）——负结论。
- 断言泄漏源文件名 20 个（内部模块清单）：evm_menu_info/evm_aspect/evm_sysconf（**EVM=工程菜单**）、arm_i2c、peri_timer、sfw_front_module_still、sfw_front_processing_seq_hrs、hireso_shot_mid_ddw、xmlparse、UIEventOtherMenu/UIEventAspect/UIQMenu/UITabMenuCommon、MenuDispSet、ccd_mon/ccd_rec、kaosvc_main、MT5.h、plp.s、gles_vertex_shader000.asm。
- 调试串前缀统计 = 模块规模排序：app_net/app_m_net 427、ieee80211 侧 NETMW_ 262、ccd_ 350（图像）、rec_ 334（录像）、Sdds_/Sdd_ 183（SD 驱动）、AVIO_ 112、AUDIO_ 69、xlr_ 7（XLR 手柄）。
- 内嵌 **expat XML 解析器**（参数/配置走 XML，如 `<CameraMasterGainAdjustment>`、`LastUpdatePerson/Date`）+ OpenGL ES 1.x 图形栈（GL_OES_* @0xD9F042）。
- 网络串：直连 IP `192.168.0.1`/`192.168.0.2`（@0x1FA724/0x1FA718）；`NETMW_make_ssid_from_macaddr()`（SoftAP SSID 由 MAC 生成）；`NETMW_request_samba_mount()`；菜单 URL 两个 https。**无** ftp/rtsp 服务串（网络栈在 Linux 核）。

### 2.2 相机运行时文件路径全量清单（盘符串）
- 固件更新：`a:\%s.upd`/`a:\%se.upd`、`b:\%s.upd`/`b:\%se.upd`（%s=模块名；走格式串拼接）。
- 工程数据：`A:\koutei.dyc` @0x4F2D0C；`A:\TV_PIC2\%08d.DYC`；`%c:\{TV_PIC1,LCD_PIC1,LCD_PIC2}\%08d.DYC`（测试图 DYC 族）。
- 产线判定：`A:\DCIM\{G_DW,G_UP,HORI,SEP_NG,SEP_OK}.TXT`。
- 工装 CSV（动态盘符）：`PRM/RTF/BIMC_%s.CSV`、`*_HRS.CSV`、`*_PGC.CSV`、`Fra%s%02d.csv`、`LOWREL/HIREL%02d.csv`、`DCTest%02d.csv`、`FR_%s_%02d.CSV`、`LINADJ.csv`、`APU_DATA.csv`。
- 其它：`%c:\%08d.jpg`、`%c:\fRes_NG.txt`、`%c:\gyro_{yaw,pit}.txt`。

### 2.3 工程菜单与工厂测试
- **EVM 模块=工程菜单**（evm_menu_info/aspect/sysconf.c；`evm_menu_shading_cor_movie_enable`）。
- 工厂测试事件名：`DSC_FACT_TEST_%d`、**`FACTORY_WIFI_TEST`**（在按键/事件名表内，可由按键触发）、`AVIO_Audio_Factory_*`、`avio_lcd_driver_fact_wb_*`、`EEPa_FACT_MON_WB_{R,G,B}_{GAIN,CORRECT}`。
- koutei_kao 分区：magic **DYC0**（u32 LE 0x30435944）+0x0C=**0x00F00140**（scratch 解析缓冲 VA，program 内 2 处字面量引用 @VA 0x06830B17/0x06830F17 实证）+0x14=0x12C00=320×240 → 疑 320×240 测试图。

### 2.4 音效表（VA 0x06E35100，file 0xBB5100）
- 28 项 × 32B，`id<<5` 索引；字段（u32×8）：`+0 id；+4 采样VA(+8/+C/+10 辅助地址)；+0x14 PCM字节数；+0x18 配置指针；+0x1C 标志(=1)`。
- entry0 例：id0→采样 VA 0x06A97580，0x5E00=24064B≈0.27s@44.1kHz/16bit/mono；+0x18→0x0631ACB0 指向按 id*2 步进的 16bit 参数表（疑增益/解码系数，@file 0x9ACB0）。
- **双音源体系**：program 28 项 = signed 16-bit LE PCM 44100Hz 单声道；**music 分区 3.5MB = unsigned 8-bit PCM（0x80=静音中点）**——两套并存，替换时不可混淆。
- id01=对焦音（7232 点=164ms、基频≈1854Hz、12 个短促发声段、峰值 4035/32767）；id20 证伪非快门音；id8==id24 同地址。
- 展开产物：`output/decrypted_extracted/audio/sfx/sfx_id00..27.pcm`（编辑基准）。

### 2.5 按键事件表（VA 0x06F10040，file 0xC90040）
- ≥64 项 × 8B：`{char* 键名(VA 0x0708xxxx), u32 事件bit}`。
- 事件位：WAIT=0x20000000, KEY_DOWN=1, LEFT=2, POWER_OFF=4, UP=8, RIGHT=0x10, CENTER=0x20, PLAY=0x40, DISPLAY=0x80, DELETE=0x100, **SHUTTER_HALF=0x200**, MOVIE=0x400, **SHUTTER_FULL=0x800**, AF_AE_LOCK=0x2000, Q_MENU=0x4000。
- 名称表 @0xE04C60-0xE052E0 共 **96 个**：KEY_*×46、MODE_DIAL_*×11、GRIP_JOYSTICK_*×9、DRIVE_DIAL_*×7、RING_/FUNCTION_/ZOOM_/REMOCON_*、LED_* + **隐藏功能名**：CAPTURE_SCREEN、COLOR_BAR、TEST_TONE、TRIGGER、**FORMAT_SD_CARD**、**FACTORY_WIFI_TEST**、NOTIFY_OVERHEAT、SYSTEM_FREQUENCY。
- 消费链实证：音效表 VA 0x06E35100 在 program 仅 1 处引用 @VA 0x06479EEC（播放函数 0x06479E40/E5E 簇）——官方/实机同源交叉验证。

### 2.6 更新控制结构 = RAM/BSS（负结论解释 key 布局）
- VA 0x06318000（file 0x908000）256B±16KB **文件镜像全零** → 结构是 BSS 运行时填充（loader/postboot 写入），静态镜像不可见。
- 佐证全链：+0x1A 签名开关、+0x34 16B AES key 槽均只在 RAM 可见（slot88 常驻值即 V29 容器真 key）。

### 2.7 协处理器固件与 AI 网络
- 容器头：48B 近零 + @0x0C `0x92A0C000`（疑装载 VA）+ @0x2A `c0 3c` + @0x2C `a092`(rc/nr/hm_c/hr_c)或 `0030`(ipu)；hm_c_prog 与 hr_c_prog 头完全相同；data 系列头各异（rc_data 表结构、nr_data 递增、hm_c_ddr/hr_c_ddr 高熵记录含 `c0fd 07bc` 疑时间戳）。
- hm_d_ddr strings：`proposal0`、`C:/Users/4034139/Desktop/MC891_100/trunk/hudet/src/detect.c`、`CDNNManager`、`UserInputBuffer` → MC891=内部工程代号、hudet=human detect。
- **hm_d_nw / hm_d_nw_sng = CDNN 网络权重**（magic `CDNN`）：PVANET-lite，6 类 `__background__ person person_face animal animal_face bird_face`（_sng=单人版）→ **AI 检测网络可替换/重训**。
- 这些 VA 字面量（0x92A0C000 等）在 program/postboot/boot 全零静态引用 → 消费者为运行时指针传递或 Linux 侧（request_firmware 链）。

### 2.8 其它分区头破冰
- **osddata**（11MB）：+0x08=**0x13=19 条目**、+0x10=0x07FE7084（疑自装载 VA）、+0x14/18/1C 三组像素格式/BPP 簇、**+0x20..0x3C=8×float32**（8.275/15.991/6.896/8.363/7.848/7.752/6.800/7.884，色彩增益类）。
- **osdover**：magic `FDL Font` → OSD 字体库。
- **usbcharge**：magic `USBCHARGE` + **0x0800xxxx VA 指针表约 30 个** + **0xD0 起内嵌 Thumb 代码** → 代码+数据混合镜像，非纯参数表。
- **postboot1-5 = LOAD 容器**：明文 Thumb 装载器（头部 0x30 起）+ 压缩主体（熵≈6.2-6.5；文件远大于头宣称段大小，0x400000 后零填充）。头 7 个 u32：magic+f1 段起+f2 段止+f3 base+f4=f1+f5 入口+**f6=0x079F78E8/f7=0xBFB1F1B1**（新字段）。
- **dram_sleep**：Thumb 微码（0xb51f push 起手）→ 睡眠态 DDR 保持。

---

## 3. Linux 侧（vmlinux + rootfs1/2）开发资源

### 3.1 vmlinux 符号表（kallsyms 全解，可复现）
- 文件：`output/decrypted_extracted/kernel/vmlinux_from_zimage.bin`（4851232B，raw Image 基址 0xc0008000；zimage gzip@0x406f）。
- 版本串：`Linux 3.18.18 (img.yamashita.seiya@imglinux125) (gcc 4.8.5 Buildroot 2017.02) #1 SMP Thu Jun 12 14:54:26 JST 2025`。
- kallsyms 复现配方：addresses@0x369680（**num_syms=28401** @0x385250）、names blob@0x385260（324626B）、markers@0x3D4680、token_table@0x3D4840、**token_base 为 u16 数组**@0x3D4BD0。
- 类型分布：T 9212 / t 8097 / r 5974 / R 4987 / W 131（无 d/b ⇒ CONFIG_KALLSYMS_ALL 未开）。
- 关键符号：**sys_call_table=0xc000db64**、vector_swi=0xc000daa0、do_fork=0xc0018cf8、commit_creds=0xc0030f80、prepare_kernel_cred=0xc0031304、call_usermodehelper=0xc0029468、kallsyms_lookup_name=0xc006c2a4、do_execve=0xc00b845c、sys_execve=0xc00b8ac4、printk=0xc0343ebc、panic=0xc0343744、**request_firmware_direct=0xc01af630（厂商回流移植，非主线 3.18）**、_etext=0xc044cde4。
- 平台符号（mach=`pvc`）：pvc_init_early/pvc_map_io/pvc_smp_boot_secondary/pvc_board_dt_compat；gic_handle_irq=0xc00084c4。**无 i2c/spi core 符号**（与 dtb 负空间互证：I2C/SPI 全在 ThreadX 核）。
- 内核配置面（按符号计数）：CIFS 365（SMB 网络直连）、cfg80211 378+ieee80211 758+ath 159（Atheros WiFi）、mmc 364、input 228、squashfs 56、watchdog 14、rtc 26、gpio 44。rootfs=squashfs4.0+lzo。
- request_firmware 用途实例交叉：rootfs2 `btdevstart` 加载 `mt6630_patch_e3_0_hdr.bin -p /lib/firmware -d /dev/stpwmt`（WiFi/BT combo 固件）。

### 3.2 双 rootfs 架构与启动链
- rootfs1（171 文件）= 根；rootfs2（384 文件）= 挂载包：`netstart` 第 4 行 `mount -t squashfs -n -r /dev/mtdblock1 /mnt/rfs2`（注释 `# added for debug 20150423`）；rootfs1 `usr/pvc/bin` 27 项=1 实体+26 符号链接→/mnt/rfs2。
- rcS 顺序：S02-mount（含 **tmpfs 挂 `/usr/pvc/etc`** 可写配置区）→ S03-modules（仅 cpu_iccdrv/cpu_icsmdrv=与机身 ICC/ICSM 通道）→ **S10-ifup：`./nwa&`（唯一 rcS 直拉守护）** → S20urandom。
- nwa=网络总管：执行 netstart/mediastart/mfgdevstop、控制 `/sys/power/state` 挂起与 `/dev/pvc_pci_power`。
- 诊断脚本族：btdevstart/btteststart（MT6630 量产测试）、netdevstart、usbgadget（USB composite，idVendor 0x04DA/idProduct 0x2372，支持 test_packet）；mediastart 引用的 dfs/usbd 二进制缺失（遗留）。

### 3.3 Web 面：cam.cgi 完整链路
- `lighttpd(mod_fastcgi)` → `/etc/www/cam.fcgi`（唯一 Web 文件，10.6KB；**无任何 HTML/JS**——UI 在手机 App）→ unix socket `/tmp/unix_sockstream_psm_cgi` → psm。
- lighttpd.conf：docroot /etc/www/、server.tag="Panasonic"、**mod_auth 全注释（无 HTTP 层认证）**、`cgi.assign` 残留老款网络摄像机 `aw_cam`/`aw_ptz` 接口（S5 未用）。
- cam.fcgi：校验 HTTP_REFERER/REMOTE_ADDR==127.0.0.1，否则 302；multipart 上传；`X-LIGHTTPD-send-file` 大文件直发；flock /tmp/camcgi{1,2}.lock；固定 XML 错误 err_critical/err_param/err_busy。认证实由 psm `PsmUtil_CheckPassword`+`NET_EVT_HTTPD_AUTH_SETTING`（含免密模式分支）。

### 3.4 psm API 面（二次开发字典）
- HTTP mode 簇：`camcmd camctrl getinfo getsetting getstate setsetting recstart recstop startsenddata startstream stopstream`；URL 样板：`cam.cgi?mode=camcmd&value=recmode`、`mode=setsetting&type=liveviewinfo&value=15fps&value2=wirelesstwin`、`mode=startstream&value=%d`。
- 模式切换词：`pictmode/playmode/recmode`；**参数字典=`rootfs1/etc/menuxml/MC801_allmenu.xml`（307KB、menuset model="S5" version="2.0"、每项带 cmd_mode/cmd_type/cmd_value）**。
- 符号面：~170 个 `PsmCmd_*`、246 个 `NET_EVT_*`（含 **17 个 NET_EVT_SERVICE_MENU_***：工厂设置/调整备份/版本/设备测试）、30 个 err_*。
- 端口模型：动态协商（`Circuit open request Type/MyPort/RmtIp/RmtPort`、Src/DstPortVideo/Audio）；HTTP 端口由 libnetutil `NETUTIL_GetHttpdPort` 从 NVRAM 读。
- **ServiceMode 调试开关**：lighttpd init 检查 `/tmp/NETUTIL_Config_ServiceMode==1` 切换 `/etc/lighttpd_servicemode.conf`（未随镜像发布）。
- psm 还是多守护父进程：execl dlna/ptpip/overnat/ust/ipdiagDup、重跑 lighttpd、写 dhcpd.conf。

### 3.5 守护画像（usr/pvc/bin 27 项）
- 核心四件：psm（API/流核心）、nwa（rootfs1 实体，总管）、lvdp（liveview JPEG/音频环形缓冲，/dev/mem）、picm（LUMIX CLUB 云）。
- 网络栈：hostapd/wpa_supplicant v2.5-devel（AP `interface=ap0, ssid=test-dsc`）、link（C++ Wi-Fi STA/AP）、dlna/ptpip、net/linuxutil（openssl EVP AES-256-CBC+PBKDF2 辅助，socket `unix_sockstream_nwa`）、nws（停止器）。
- BT 栈：bt/bt_drv/mtkbt（1.5MB，内置 coredump/sniffer→/mnt/sda1）/hci_cmd（**HCI 命令注入工具**，socket hcicmd_socket）。
- MT6630 combo 工具：wmt_launcher_sdio/wmt_tool（/dev/stpwmt）；wifitest（iwpriv 全套）、get_noise（bash 脚本）。
- **unix socket 全家桶**（/tmp/，全部可挂钩）：psm_cgi、psm_inside、psm_lvdp、psm_dlna、psm_ptpip、psm_ustream、psm_overnat、psm_picmate、psm_lldpd、psm_fugu、unix_sockstream_nwa、unix_sockstream_nws_psm、hcicmd_socket。

### 3.6 后门/调试通道
- **串口免密 root**（最强）：inittab `AMA0::respawn:/sbin/getty -L ttyAMA -s vt100` + shadow `root::`（空密码）+ pam nullok → UART0 接线即 root shell。
- 无 telnet/sshd/dropbear 二进制。
- 机身↔网络核 IPC：仅 cpu_iccdrv/cpu_icsmdrv 模块 + libicc/libicsm/libpvc → **逆向 psm 即可向机身发命令**（`PVC_NetEvt_*` 过滤器）。

### 3.7 rootfs2 自带开发工具链（零外挂调试）
- `rootfs2/usr/bin/`：**strace**(376364B)、**curl**(98544B)、**openssl**、**cgi-fcgi**(13896B，可独立 spawn FCGI 测试进程)、iperf、top/vmstat/pmap/watch、lspci/setpci、bzip2、pgrep/pkill、su。
- `sbin/`：ifconfig/route/sysctl/tc/arping/dhclient/dhcpd。
- 大件库：libcrypto 1.3MB、libstdc++ 667KB、libcurl 320KB、libssl 312KB、libnl 五件套、libfcgi(+fcgi++)、xtables ~150 扩展、lighttpd 全部 mod_*.so（status/webdav 可启用）。
- `usr/pvc/lib` 实体四件：**libnetutil.so**（40+ NETUTIL_ API：GetHttpdPort/GetRtspPort/GetConfigServiceMode/UpdateNvRam/SetConfigServiceModeEnable）、libicc/libicsm/libpvc。

---

## 4. 对主线的意义（功能扩展最短路径排序）

1. **自定义音效**（下游第一目标）：28 PCM 基准 + 表结构 + 双格式警告全在手（§2.4）→ LUMIX_SFX.BIN。
2. **隐藏功能复活**：按键表隐藏名（FORMAT_SD_CARD/FACTORY_WIFI_TEST/COLOR_BAR/TEST_TONE）（§2.5）→ hook 键事件或经 psm `NET_EVT_SERVICE_MENU_*` 触发工厂功能。
3. **psm 侧开发**：cam.cgi 无 HTTP 认证 + MC801 XML 参数字典 + socket 全家桶（§3.3-§3.5）→ 替换/旁路 cam.fcgi 注入自定义 FCGI（`/tmp` 可写 + cgi-fcgi 现成）。
4. **串口 shell**：UART0 115200 + 免密 root（§3.6）——需拆机接线，候选通道。
5. **DOOM/大程序**：scratch 0x8F000000 8MB 可写可执行（MMU 已破）+ dtb 裸机资源（§1）。
6. **AI 网络替换**：CDNN 权重分区可重打包（§2.7）——功能增强远期入口。
7. **网络配置**：SoftAP SSID=MAC 派生、直连 IP 192.168.0.1/2、hostapd ap0 模板（§2.1/§3.5）。

---

## 5. 方法论与坑

- **压缩容器字面量扫描假阳性**：postboot LOAD 主体是压缩流，随机命中假线索；必须先 4KB 熵分区（<5.3 才是明文区）再扫（明文区重扫 7 字面量全部零命中 → koutei 消费者确认为 program 仅 2 处）。
- capstone：`Cs(CS_ARCH_ARM, CS_MODE_ARM)` 双参数。
- unsquashfs 偶发失败勿 `>/dev/null 2>&1` 静默（rootfs2 首跑吞错）。
- kallsyms token_base 是 **u16 数组**（不是 u8）。
- 静态镜像中 BSS 区全零（§2.6）→ “文件里找不到 key/开关”的正解是运行时填充，不是不存在。
- agent 报告须抽查实证（本次 6/6 通过 + openssl 路径微偏差修正：rootfs2/**usr/bin**/openssl）。

---

## 6. 开放问题

1. postboot LOAD 压缩体算法与 f5 入口/新字段 f6/f7 精确语义（反汇编头部明文装载器）。
2. osddata 19 条目表结构/条目偏移字段含义；osdover FDL Font 条目化。
3. music 分区采样索引（头 0x1000 全 0x80，无可见目录）。
4. 协处理器头 `0x92A0C000` 语义与装载流程消费者；hm/hr 全称确认（推测 hudet 相关）。
5. `lighttpd_servicemode.conf` 内容（未随固件发布——ServiceMode Web 面真面目）。
6. `request_firmware_direct` 厂商回流符号的完整用途清单（已知 MT6630 combo 一例）。
7. 装机 dtb 0x800..0xFFF 差异段的节点内容（近亲版本差异点）。
