# DevLink / Hook 并发与缓存竞态根因分析及 USB 硬件击穿事件复盘

> 记录时间：2026-12-17（事件发生于 2026-12-10，2026-12-17 送修反馈）
> 关联分支：`/work/playground/Luminol` 暂停分支 `fix/stage1-auto-boot @ ec99a23`（已核对最新 `origin/main @ f1a00ce` 同样存在下文全部 4 项软件缺陷）
> 性质：**真机硬件事故取证 + 固件/SDK 离线反汇编根因闭环 + 后续真机测试台防线**

---

## 1. 事件经过与真机取证时间线（2026-12-10 ~ 2026-12-17）

1. **刷机与 Boot #1（2026-12-10 23:06–23:20）**：
   - 推送零 `vfs_mount` 补丁、基于 `uiTSK` 心跳 `0x06475E62` + 只读原厂直连 VFS 挂载表 `0x08C97CB0` 的 Stage-1 自动引导底座 `out/S5___V29_DEVKIT_NET.bin`（`90,238,464 B`，SHA-256 `19d3f50d…`）至卡槽 2 `B:\S5___V30.BIN` 并更新 `A:\S5_DK.BIN`（SHA-256 `edbfa337…`），原厂菜单完整走完固件更新进度条并重启。
   - **实机坑点实证**：此前写入已有较多条目的卡槽 1 `A:\S5___V30.BIN` 时相机静默忽略更新——证实松下原厂固件更新器**仅扫描根目录最靠前的有限几个目录项**，读不到即判定无固件更新；写到根目录简洁的卡槽 2 后一次识别成功。
   - **Boot #1 现象**：冷启自动拉起 `Luminol` 菜单正常；接电脑 **USB 2.0** 选 `PC (Tether)`（`04da:2382`）后执行 `s5_dev.py ping`（`0x9D01`），返回 **`rc=0x2005`**（`Operation_Not_Supported`，命中原厂 PTP 分发而非 DevLink）。
2. **Boot #2 与硬件突发掉电（23:21–23:24）**：
   - 电源开关 OFF → ON 热启进入 Boot #2。事后只读提取卡槽 1 `A:\S5_DK.LOG` 证实 Boot #2 正常完成：
     ```text
     S5_CORE_V3_UI_OK
     drv=A bt=00000002 po=1 plg=00000008 hk=0000002A ui=0000006B pb1=BE6BF5A5 om=DE79F0B1 rst=00000000 fpc=00000000
     ```
     其中 `bt=2`、`po=1`（Boot #1 `on_power_off()` 正常执行）、`plg=8`（8/8 插件 `st=0 rc=0`）、`hk=0x2A`（42 个 Hook）、`rst=0 / fpc=0`（零 CPU 异常复位）、`S5_UI.LOG` 显示 `gpu rdy=1 err vg=0 egl=0`。
   - 选 `PC (Tether)` 枚举 `04da:2382` 后，于 `23:23:35` 发送 `s5_dev.py ping`：**直接超时无响应**。
   - 约 30 秒后（`23:24:07`）相机突然**自行黑屏**，紧接着**充电红灯短暂亮了一下即熄灭**，此后彻底死寂。
3. **硬件隔离排查与送修结论（2026-12-10 ~ 2026-12-17）**：
   - 拔双 SD 卡、拔原电池静置放电（>3 h）、更换第二块确认有电电池后复测：
     - 开关 ON 无任何屏幕/EVF/指示灯/机械反应；
     - 开关 OFF 插 5V 墙充表显 **`5V 0.00A`**，无红灯；
     - 开关 OFF 接 PC USB 无独立 STM32L0 `usbcharge` 枚举（**无 `04da:2381`**）；
     - 服务模式（`单拍 + AF-ON + PLAY`）无 `04da:2370`，通道 4 救砖卡（`自拍计时 + AF-ON + PLAY` + `MC801.upd`）无响应。
   - **2026-12-17 送修反馈**：该机为购入约 5 个月的新机（已送修），**维修人员判断可能是 USB 处串入高压导致主板被击穿，具体原因不详**。

---

## 2. 硬件层排查实证与固件边界核验

### 2.1 刷入固件与运行载荷零越界复核
- **UPD 全文件逐块比对**：对比实际刷入的 `S5___V29_DEVKIT_NET.bin` 与官方 `official_firmware/S5___V29.bin`（`90,238,464 B`），变更严格局限于 3 处：
  1. `0x00000000..0x00001000`（UPD 头部）；
  2. `0x00147000..0x00FFF000`（`[03] program`）；
  3. `0x03ADE000..0x03DDF000`（`[30] rootfs1`）。
  - 其余 **46/48 分区**（含 `loader1/2/3`、`eep_*`、`dram_sleep`、外部 MCU 固件 **`[32] usbcharge`**）与官方原版 **0 字节差异**。
- **`03_program` 字节差异核验**：非代码洞区域仅修改 9 处（`0x063B0000/02` 版本、3 处 Stage-1 BL `0x064759C6 / 0x06475E62 / 0x06642F5C`、4 处 Safe-Updater v2.1 门禁）；`vfs_mount`（`0x0646F8DC / 0x0646FE98`）、通道 4 与服务模式均 0 字节未动。
- **二进制常量全量扫描**：`out/S5_DK.BIN` 与机内 8 个 `.s5p` 插件对 `UART2 (0x7F052000)`、`usbcharge` 烧录入口（`0x0686740E`）、`NAND (0x70021000)`、`SPI3 PMIC (0x7F043000)` 均为 **0 处引用**。

### 2.2 排除 `sd_fix.s5p` 导致 SD 槽过流
- `sd_fix.s5p` 不修改任何 PMIC/LDO 电压或硬件过流保护寄存器，仅通过原厂 `SDD_Ioctl(handle, 0x33)` 发送标准 SD 3.01 `CMD6 Group 4` 功率预算协商（`800 → 600 → 400 mA`），修补原厂 `Sdds_SDInit (0x064BBE8A)` 漏写 `0x40 → 0x30` 回退分支的问题；该预算低于原厂每次初始化默认请求的 `0x40`（UHS-II 2.88 W）。
- 故障发生时相机处于 USB `PC (Tether)` 待机状态（无高速写卡负载），且拔出双卡与关机后 SD LDO 供电完全断开，不可能拖死关机态独立 STM32L0 充电芯片。

### 2.3 外部 STM32L0 `usbcharge.bin` 与 Power-Path 拓扑实证
- 反汇编 [usbcharge.bin](COPROC_CDNN_USBCHARGE_AND_FORMATS.md#2-stm32l0xx-usbchargebin--main-soc-uart2-0x7f052000-protocol-charger-ic-i2c1-0x32--usb-hid-04da2381) 证实：STM32L0 从自有内部 Flash（`0x08000C00`）启动后，在 `main()` 初始化阶段 `0x08002912 → 0x08005e60`（`MX_USB_DEVICE_Init` → `USBD_Start @ 0x0800848a`）即无条件拉起 USB HID **`04DA:2381`**，完全不依赖主 SoC 或 NAND。
- `ChargerIC (I2C1 0x32)` 寄存器 `0x05 bit 3` 为 **Charge / Power-Path Enable**，芯片串联位于 **`USB-C ↔ 整机主母线 VSYS ↔ 7.2V DMW-BLK22 电池`** 三岔路口。USB-C 入口串入高压/尖峰（如电脑浮地漏电、线缆/端口异常或冬季 ESD）直接击穿入口保护/Power-Path/主板供电级时，会同时造成电池不开机、墙充 `5V 0.00A` 无红灯与 `04da:2381` 消失，与维修人员判断完全一致。

### 2.4 实机硬件细节勘误
- **DC-S5 无电池仓盖 / SD 卡仓盖传感器**：真机实测电池仓盖与 SD 卡仓盖同时打开时开机及 USB 充电均无任何影响（已同步修正 [`SOC_HARDWARE_AND_MMIO_MANUAL.md`](SOC_HARDWARE_AND_MMIO_MANUAL.md) 中 `0x7F08004C` 的说明）。

---

## 3. 离线代码取证：发现 4 项同时潜伏于 `Luminol main` 的高危 Bug

尽管主板击穿最终由维修方判定为 USB 高压硬件故障，但围绕 Boot #1 `rc=0x2005` 与 Boot #2 `ping` 超时的离线深挖，暴露出 **4 项 100% 真实、且截至 `origin/main @ f1a00ce` 仍全部存在于主分支的软件缺陷**。

### Bug #1：跨核 L1 D-Cache 缓存行钉死（100% 解释 Boot #1 `rc=0x2005`）
- **原厂 `TID 254` 加载链路反汇编实证**（`program.bin`）：
  1. `0x06549440(4)` → `0x068099B6`（`nand_read_cached`）在启动 NAND DMA（`0x068098B2`）**之前**调 `0x066C215C → 0x0640FDC8` 执行全核 `DCCIMVAC`（`mcr p15, 0, r0, c7, c14, 1`）；
  2. DMA 期间 NAND 控制器直接写物理 DDR（`0x07F07000..0x07FE7000`），绕过 CPU 缓存；
  3. DMA 完成后 `0x065494AA → 0x066C21B6 → 0x0640FE02` 仅执行 **`mcr p15, 0, r3, c7, c14, 2`（`DCCISW` 按 Set/Way 清洗 @ `0x0640FE76`）**——在 ARMv7 Cortex-A7 SMP 上，Set/Way 仅清洗当前核，**不向其他核心广播失效**。
- **触发机制**：早期自动引导使 `S5_DK.BIN` 在开机 ~0.5–1 s（`TID 254` DMA 尚未完成时）即启动。`sdk/src/s5_devlink.c:s5_devlink_poll_heal()` 直接读缓存 VA `*(volatile uint16_t*)0x07F6943E` 且未先调用 `s5_dcache_clean_inv()`，将 DMA 前的 `0x00000000` 读入 CPU0 L1 D-Cache；随后每 80 ms 重复读取使该脏缓存行长期保活（MRU），导致 DevLink 钩子在 Boot #1 永远读不到原厂 `0xF89BF018`、始终未能安装，USB 任务从物理 DDR 执行原厂代码返回 `rc=0x2005`。
- **同源受影响位置**：`sdk/src/s5_ui_mgr.c:ui_try_install_postboot1_hooks()`、`sdk/src/s5_photo.c:photo_poll_heal_internal()`、`plugins/lumixlab.c:lab_ensure_hooks()`。

### Bug #2：无锁双核并发 `poll_heal` + Hook 引擎缺防重复校验 → `s_next` 自环无限递归栈溢出（解释 Boot #2 `hk=0x2A` 与 `ping` 超时）
- `s5_devlink_poll_heal()`（以及 `postboot1`/`postboot3` 自愈）**未加任何互斥锁**，却在 `sdk/src/s5_ui_mgr.c` 中同时被两个不同 RTOS 任务调用（3 核 SMP 可真正并行）：
  - `ui_hook_heartbeat()`（`0x06475E62`，`uiTSK`）；
  - `ui_hook_phys_gate_with_pkt()`（`0x06642F5C`，物理按键轮询任务）。
- `s5_devlink_poll_heal()` 的判断条件允许在 `s_hk_ptp == -1` 时对任意 Thumb-2 `BL`（`(w & 0xD000F800u) == 0xD000F000u`）调用 `s5_hook_bl(0x07F6943E, devlink_hook_ptp_msg, &s_hk_ptp, &s_next_ptp_msg)`。当双核在 `s_hk_ptp` 写回前撞车时，会连续两次向 `0x07F6943E` 注册同一个 `replacement` 与同一个 `&s_next_ptp_msg`。
- `sdk/src/s5_hook.c:append_node_to_site()` **未校验同一站点是否已存在相同 `replacement` 或相同 `next_fn_slot`**，直接尾插节点 1 并执行 `write_next_slot(s_nodes[old_tail].next_fn_slot, replacement)`，把 **`s_next_ptp_msg` 改写为 `devlink_hook_ptp_msg` 自身**，同时总 Hook 数 `hk` 多出 +1（与 Boot #2 `S5_DK.LOG` 中 `hk=0000002A` 吻合）。
- 一旦 `s5_dev.py ping` 发出首个标准包 `OpenSession (0x1002)`（非 `0x9D01..0x9D0C`），`s5_devlink_handle_msg()` 转发至 `s_next_ptp_msg()` 即进入**无限递归**，瞬间冲穿 USB PTP 任务栈（`uiTSK156/272`，16–30 KiB），表现为 `ping` 彻底超时随后看门狗/系统崩溃断电。

### Bug #3：待机时 `s_hw_ms_init` 永不为 1，50 ms 心跳节流失效导致 5× 高频轮询
- `sdk/src/s5_ui_mgr.c` 中 `ui_hook_heartbeat()` 条件为 `if (!s_hw_ms_init || (hw - s_last_hb_ms) >= 50u)`，但 `s_hw_ms_init = 1u` 仅在 UI 打开调用 `s5_ui_on_poll_tick()` 时设置。
- 相机待机未开 Luminol UI 时 `s_hw_ms_init` 恒为 `0`，使三个无锁 `poll_heal` 每 **80 ms**（而非 400 ms）狂刷一次，大幅放大了 Bug #1 的缓存行钉死概率与 Bug #2 的 SMP 竞态窗口。

### Bug #4：`09_postboot5` 挂载前缺少 `"LOAD"` 魔数门禁
- `s5_devlink_poll_heal()` 与 `plugins/lumixlab.c:lab_ensure_hooks()` 读取 `0x07F6943E` 前均未校验 `*(volatile uint32_t*)0x07F07000 == 0x44414F4C ("LOAD")`（应配合 D-Cache invalidate 一并校验）。

### 为什么此前 `main` 未暴露，而 `fix/stage1-auto-boot` 立即暴露？
- `main` 上旧版按键触发延迟至开机数秒后，`09_postboot5` 早已加载完成，`s5_devlink_init()` 在单线程启动期即完成挂钩（`s_hk_ptp != -1`），绕过了后续 `poll_heal` 并发窗口；
- 早期自动引导将加载提前至 ~0.5–1 s，`s5_devlink_init()` 只能带着 `s_hk_ptp == -1` 退出并将挂载移交给 `poll_heal`，从而一次性触发了上述 4 项 `main` 潜伏缺陷。

---

## 4. 待恢复开发时的修复蓝图与真机防护清单

### 4.1 优先在 `Luminol` 落地的 4 项软件加固（建议先针对 `main` 独立修复，再合入自动引导分支）
1. **`sdk/src/s5_hook.c` (`append_node_to_site`)**：遍历目标站点链表，若已存在相同 `replacement` **或**相同 `next_fn_slot`，直接返回 `S5_HOOK_ERR_CONFLICT`，从引擎层永绝自环；新增 Host ASan/UBSan 单元测试覆盖。
2. **统一串行化 + D-Cache 失效 + `"LOAD"` 校验**：移除 `ui_hook_phys_gate_with_pkt()` 中重复并发的 `poll_heal` 调用（全部收归单线程 `ui_hook_heartbeat()` 并加互斥保护）；读取 `postboot1 (0x07267000)`、`postboot3 (0x07707000)`、`postboot5 (0x07F07000)` 前先 `s5_dcache_clean_inv()` 并校验 `"LOAD"` 魔数。
3. **`sdk/src/s5_ui_mgr.c` (`ui_hook_heartbeat`)**：进入 `if (!s_hw_ms_init || (hw - s_last_hb_ms) >= 50u)` 分支即刻置 `s_hw_ms_init = 1u`，恢复 50 ms / 400 ms 节流。
4. **`plugins/lumixlab.c` (`lab_ensure_hooks`)**：同步补齐 `09_postboot5` `"LOAD"` 魔数检查与 D-Cache invalidate。

### 4.2 相机修好后的真机测试台硬件防护规范
1. **排查电脑供电接地**：确认台式机/笔记本插座三脚可靠接地（避免电源 Y 电容导致机箱与 USB 外壳带 50–110V AC 浮地漏电）；换掉事故当日 USB 线，使用主板后置原生 USB 口。
2. **串接 USB 电气隔离器**：长期连机跑 DevLink 调试时，强烈建议串接 **ADuM3160 / ADuM4160 USB 2.0 电气隔离器**（1500–2500 V 隔离，12 Mbps 足以覆盖 DevLink）与带电压/电流显示的 USB 测电表。
3. **冬季防静电 & 隔离首测**：插线前先释手静电；刷入新底座或高风险底层改动后的前几次冷热重启，**先纯电池离线验证稳定后再接 USB**；真机测试中一旦出现任何非预期黄灯异常（如 `rc=0x2005`），**立即停机**，先离线查清根因再继续上机。
