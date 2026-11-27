# QEMU 方案对比：`playground/s5-emulator` vs `pvc03v`

> 对比日期：2026-11-27  
> 对象 A：本仓库 `qemu/pvc03v.c`（QEMU 8.2.2，4× Cortex-A7，`panasonic,pvc03v`）  
> 对象 B：`playground/s5-emulator`（QEMU 9.2.4，自定义机器 `s5-rtos`）

---

## 1. 结论

两套模拟器不是同一层面的替代品：

| 维度 | 本仓库 `pvc03v` | `playground/s5-emulator` |
|---|---|---|
| 目标 | 完整运行原厂相机固件与 UI，作为 Luminol/自定义固件的离线验收环境 | 研究 S5 的 RTOS + Linux 双系统启动与外设协议 |
| 启动链 | `loader1 → loader2 → image3 → program` 全链 + 567 个 NAND 资源块 | 原厂 RTOS + Core-3 Linux 启动；未完成完整交互式相机菜单 |
| 显示 | 自制 DMP SMAPH-H OpenVG/2D 硬件光栅器，直接执行原厂命令流 | Host 侧 OpenVG 软件 HLE（`display/openvg_backend.py`） |
| 输入/UI | 完整 ADC/GPIO 按键矩阵，官方菜单、回放、时区向导可交互 | 菜单/按键仍在调试 |
| 外设保真 | 以“能跑完整 UI”为优先，保留若干 bring-up shim | 以“不伪造未知硬件”为优先，未识别外设会停住并报告 |
| 可观测性 | 环境变量 trace + SVC + GDB | QOM JSON 状态、未建模 MMIO 记账、逐设备状态导出 |

**取舍原则**：保留我们的完整启动链、DMP 光栅器和官方 UI 能力；只吸收对方可验证、低风险、能提高硬件保真度的模型；不引入对方的 Host OpenVG HLE、Linux-only 启动路径和“遇未知硬件即停”的调试策略。

---

## 2. 对比中发现的问题与处理

### 2.1 已修复

| # | 问题 | 证据 | 处理 |
|---|---|---|---|
| 1 | Bank 1 低地址别名错误 | 原厂内存表 `0x06FF11B0` 的 Bank 1 行含 `0x0000dead`，表示无低地址别名；旧模型把 `0x40000000..0x6FFFFFFF` 映射到 Bank 1，错误访问会被静默折叠 | 默认不再映射该区间；`PVC03V_BANK1_LOW_ALIAS=1` 可恢复旧行为用于对比 |
| 2 | SSP 使用简化字节锁存 `fwuart` | 原厂 SSP 使用 PL022 寄存器语义；旧模型固定 `SR=0x0003`、TX 恒回 0，且没有 RTC peer | 默认改为 7 路真实 `TYPE_PL022`；SSP3 挂 3 字节 RTC/备份寄存器 peer；`PVC03V_SSP_FWUART=1` 回退旧模型 |
| 3 | 没有 I2C 控制器模型 | 原厂 ISR 会检查 status bit3 并走 generic-controller-error 清理/重试路径；旧模型返回全零，错误路径从未被覆盖 | 增加 5 路控制器（`0x7F058000 + i*0x100`，GIC INTID `282..286`）；START 置 status bit3/control bit4，`(ctrl&0x30)==0x30` 时触发 IRQ；`PVC03V_I2C_NO_ERROR=1` 关闭错误注入 |
| 4 | SP804 one-shot 只写 LOAD 不会重装 | 原厂启动阶段只写 LOAD 重装已到期的 one-shot；QEMU ptimer 到期后内部停止，即使 guest ENABLE 仍为 1 | 给 QEMU 8.2.2 `arm_timer.c` 增加 opt-in `load-rearms-oneshot` 属性，并在 26 路 SP804 上启用；补丁已同步到 `qemu/patches/0003` |
| 5 | UART GIC ID 看似“偏移 32” | 原厂绝对 INTID 为 `85/86/294/295/296`，SPI 输入号为 `53/54/262/263/264`；QEMU `qdev_get_gpio_in()` 会对输入号加 32 | **不是 bug**；常量是正确的 SPI 输入号，仅命名容易误解。文档已标明两层编号 |

### 2.2 明确不采纳

| 项目 | 原因 |
|---|---|
| Host 侧 OpenVG 软件 HLE | 会绕过我们的 DMP 硬件寄存器/命令流验证；我们的 DMP 光栅器已能渲染完整官方 UI，保留硬件路径更有验收价值 |
| QEMU 9.2.4 / `s5-rtos` 机器 | 与现有 8.2.2 工具链、补丁和 `pvc03v` 地址模型不兼容；迁移成本高，且对方尚未完成完整相机 UI |
| Core-3 Linux 完整启动与 IPC | 对相机 UI/Luminol 验收不是必需；我们已有 `PVC03V_LINUX_HS_STUB` 报告 IPC 离线并触发资源加载 |
| 遇未建模 MMIO 即停 | 会阻断完整官方链；我们保留显式命名的 bring-up shim，并用 trace 记录，而不是静默伪造成功 |
| 直接采用 27 MHz SP804 | 27 MHz 试验会在 Core-3 触发 UDEF；当前保持 1 MHz 默认，27 MHz 仅作 opt-in 实验 |
| 把 RTC 冷复位值当成已识别硬件 | 当前 RTC peer 的三字节协议有原厂调用证据，但寄存器冷复位值是实验假设；文档中已明确标注，不宣称已识别物理芯片 |

### 2.3 仍存在的差距

1. **QOM/JSON 状态导出**：对方提供 `ram-layout-json`、`i2c-state-json`、`spi-state-json`、`module-state-json`、`software-status-state-json`、`unmodeled-mmio-json`、`gic-state-json` 等；我们主要依靠环境变量 trace、SVC 和 GDB。后续可按需增加，优先级低于功能回归。
2. **SDHI / 虚拟 SD 卡**：双方都未完整建模原厂 `0x7C300000` SDHI；对方仅部分覆盖。当前不影响内置 NAND 启动与 UI 验收。
3. **Core-3 Linux 全链**：我们只保留 IPC 离线 stub，不运行完整 Linux 用户态。
4. **传感器/IPU 图像帧注入**：Live View 背景仍以测试图案/固件自身渲染为主，未接入真实图像帧。
5. **非 RTC SSP 通道 peer**：通道 0..2、4..6 仍是空总线（MISO=0）；原厂启动和 UI 已证明可接受，但并非完整外设级保真。
6. **RTC 冷复位数据**：协议与访问路径已建模，寄存器默认值仍是实验假设，需真机抓取才能最终确认。

---

## 3. 本仓库保留的优势

- **完整官方链**：`loader1 → loader2 → image3 → program`，567 个资源块，首次开机时区/时钟向导、Live View HUD、全分类菜单、回放均可交互。
- **DMP SMAPH-H 硬件光栅器**：`cmd1` 几何（MOVE/LINE/QUAD/CUBIC）、`cmd2` 着色/合成、纹理 stride、裁剪、渐变、掩码目标过滤、`irq surf` 清屏、双缓冲 1024×768；离屏纹理 V-flip 已修复。
- **硬件输入路径**：3 块 ADC + 10 路 GPIO 按键焊盘，固件自己的轮询器 `0x06544974` 读取，不是直接注入 UI 事件。
- **Luminol 验收**：`tools/luminol_menu_qemu_test.py` 可验证 Control Center、`eep_ow` A/B 持久化、CRC 与 `0x062BA1FE == 0xDF19` 哨兵。

---

## 4. 回归结果（2026-11-27）

| 回归 | 结果 |
|---|---|
| 默认 PL022 + RTC 正常启动 45 s | `rc=0`，`stderr=0`，截图与基线逐像素一致（仅电池动画区差异） |
| 工厂 OSD 自检 | `rc=0`，`stderr=0`，Plane A 前 2,949,120 B 与 `output/qemu/osd_final_planeA.bin` **逐字节一致** |
| Luminol Control Center | 第二次运行 PASS；`eep_ow` magic `LMCF`、CRC `0xd989cfbf`、`saves=1`、mute/theme/badge 均正确，哨兵 `0xDF19`，`beep0_size=0` |
| Bank 1 无别名启动 | `rc=0`，无 fault；截图与基线仅电池动画区差异 |
| I2C 错误路径 | 46 次 START 进入 generic-controller-error 路径；`rc=0`，无 fault |
| SP804 LOAD 重装 | 1 MHz 下 `rc=0`，无 UDEF；27 MHz 试验出现 16 次 Core-3 UDEF，故不作默认 |

> Luminol 测试对菜单绘制时序敏感；首次运行若菜单尚未画完会失败，重试即可，不属于代码回归。

---

## 5. 相关开关速查

| 开关 | 默认 | 作用 |
|---|---|---|
| `PVC03V_BANK1_LOW_ALIAS=1` | 关 | 恢复旧 `0x40000000..0x6FFFFFFF` Bank 1 别名，仅用于对比 |
| `PVC03V_SSP_FWUART=1` | 关 | 回退到旧字节锁存 SSP 模型 |
| `PVC03V_SSP_PL022=0` | 开 | 等价于回退旧模型；显式 `=1` 仍启用 PL022 |
| `PVC03V_RTC_TRACE=1` | 关 | 打印 RTC 三字节帧与 CS 桥访问 |
| `PVC03V_I2C_NO_ERROR=1` | 关 | 关闭 I2C generic-controller-error 注入 |
| `PVC03V_I2C_TRACE=1` | 关 | 打印 I2C 访问 |
| `PVC03V_SP804_27MHZ=1` | 关 | 试验 27 MHz SP804；当前会触发 Core-3 UDEF |

---

## 6. 参考

- 本仓库技术细节：[`notes/QEMU.md`](QEMU.md)
- 构建与运行：[`qemu/README.md`](../qemu/README.md)
- 对方仓库：`playground/s5-emulator`（本地副本，未入库）
  - `README.md`、`qemu/s5-rtos.c`、`qemu/s5-rtc-peer.c`
  - `serial/uart-evidence.json`
  - `display/openvg_backend.py`、`display/graphics_hle.py`
