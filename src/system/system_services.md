# S5 ThreadX 主固件 系统服务层画像（system_services.md）

> 范围：program.bin（VA 基址 0x06280000）中 ThreadX 之上的"系统服务"横切面：
> RTOS API 封装簇、定时/延时、日志、内存池、中断登记、RAM 全局区布局、
> "静态死数据 → RAM 运行时装载"模式。产出者为 /work/src/system/ 模块，
> 与 uart_driver.c / evm_menu.c 互为上下文。

---

## 1. ThreadX 概况

- 版本串：`ThreadX SMP/Cortex-A7/RVDS Version G5.6.1.5.1 / v2.0rel2.6`
  @VA 0x070D57D0（file 0xE557D0）。
  **该串零字面量引用**——与按键表/平台表同款"死数据"模式（见 §6）。
- ThreadX 内核数据尾区 0x070D5000..0x070D8000：
  - 0x070D5030 平台外设基址表（GPIO/定时器/UART，已解析入 uart_driver.c §1）
  - 0x070D57B8 附加外设基址表 {0x7f058000..0x7f058400}（**【勘误】实为 5 路 I²C 控制器，非串口**）
  - 0x070D57D0 版本串
  - 0x070D58E4..0x070D7A3C：**EGL/GL ES 函数名→地址分发表**（egl*/gl*/vg*DMP
    名串池引用密集区 = ThreadX 侧 OpenGL ES 1.x + OpenVG 库的 loader 表）
- WFE×11 / SEV×15 散布于各驱动自旋（无集中调度器忙等）——SMP 空转由 GIC 事件驱动。

## 2. ThreadX/T-Style API 封装簇清点表（按调用面排序，非逐个重建）

| 封装入口 | VA | 调用面 | 语义（依据） |
|---|---|---|---|
| FUN_066c261c | 0x066c261c | 921 | **【已实证】ARM32 NEON 两参 `__aeabi_memclr(dst, n)`**（Thumb 侧调用须 `BLX`） |
| FUN_066c259c | 0x066c259c | 895 | memcpy(dst,src,n)（FUN_06423222 实证 (槽,msg,0x14)） |
| FUN_066c22b4 | 0x066c22b4 | 466 | memcpy 变体（RE_PROGRAM：更新器 INT 条目应用同签名） |
| FUN_066c1958 | 0x066c1958 | 128 | **【2026-12-10 重大勘误】实为 `uint16_t gui_get_screen_state(void)`**（读 `*(u16*)0x08A9288C` `OSDMD` 屏态：`0x1001`=LiveView、`0x3001`=回放、`0x7000`=主菜单、`0x70D5`=特定子菜单页，**并非相机机型码**！真正 `MC801` 机型 getter 在 `0x067FF130`） |
| FUN_066c1c46 | 0x066c1c46 | 59 | 全局标志查询（evm_sysconf 默认块 iVar7==1 分支门） |
| FUN_066c2284 | 0x066c2284 | 63 | sprintf 族（FUN_067f0dda 实证 (buf,fmt,a,b)） |
| FUN_066c23e8 | 0x066c23e8 | 81 | 毫秒级延时/睡眠（更新器收尾 FUN_066c23e8(1000)） |
| FUN_066c23ac | 0x066c23ac | 269 | **【已实证】RTOS 无限等待信号量 `wai_sem(sem_id)`**（配对 `sig_sem @ 0x066c2558`；非阻塞/超时版为 `twai_sem @ 0x0677bae2`） |
| FUN_0668076c / FUN_066807e4 | 0x0668076c/0x066807e4 | 176 / 176 | 资源号 get/put 配对（0x11 号资源＝显示/OSD 会话锁样式） |
| FUN_068f8cb4 / FUN_068f8d44 | 0x068f8cb4/0x068f8d44 | 107 | 进/出临界区配对（tx_interrupt_control 型；FUN_0642c528 实证包裹链表操作） |
| FUN_0672923e | 0x0672923e | 92 | **【已实证】μITRON `get_tid(ID *p_tskid)`** |
| FUN_066c1c72 | 0x066c1c72 | 33 | 机身变体码读取（返回 0x103..0x131 族，evm_sysconf 默认分发主开关；与 0x70D5 型号码是两套编码）NOTE(推测) |
| FUN_0677581c | 0x0677581c | 9 | **tget_mpf**：内存池块获取（T-Kernel 命名；EVM 消息层 FUN_067f0dda 实证，错误码 -0x32=超时） |
| FUN_065a2be8 | 0x065a2be8 | 28 | 内存池块归还（FUN_067ea590 失败路径配对） |
| FUN_066f2716 | 0x066f2716 | 4 | **【勘误已实证】标准 μITRON `tsnd_dtq(dtqid, data, tmout)`**（校验 `max_dtqid=293`，无 ×10 缩放，非 `mbf`） |
| FUN_0644cacc / FUN_0644caa6 | 0x0644cacc/0x0644caa6 | 2 | 信号量 get/put（超时 30000；FUN_0644d072 文件会话等待） |
| FUN_067076d4 → FUN_06554d72 | 0x067076d4 | 18 | 计数器/节拍读取（FUN_0644fc52 延时基） |
| FUN_06549c14 | 0x06549c14 | 9 | **【勘误已实证】PMIC GPIO 设置 `s5_fw_pmic_gpio_set`**（非事件标志置位，Luminol 用于控制 MT6630 无线电源引脚） |
| FUN_066f0f74 / FUN_066f0fe2 | 0x066f0f74/0x066f0fe2 | 16 / 11 | 日志通道服务（FUN_0644d988 实证：通道使能检查 + 条目入链） |
| FUN_065529e2（经 thunk 0x06576224） | 0x065529e2 | — | 中断登记分发（FUN_0642c214 实证 {irq,0x31}；内部走 FUN_0654fb2c/FUN_06552060/FUN_06550066 框架） |
| FUN_06680708 | 0x06680708 | 4 | 挂起/电源状态请求（{0x200} 参数，FUN_066bfe16 关机链） |
| FUN_068604fe | 0x068604fe | — | 进度/日志（RE_PROGRAM §3 更新器已定性） |

> 结论：应用侧并不直接调 ThreadX `tx_*` 原语，而是经由上表 ~20 个薄封装
> （"service 层"）；命名风格混有 T-Kernel 味（tget_mpf），说明 Panasonic
> 在 ThreadX 之上保留了自家 OSAL。写自定义固件时应 link 这些封装而非
> 裸 tx_ API（地址都在表内）。

## 3. 定时器与延时服务清单

| 服务 | VA | 时基 | 用途 |
|---|---|---|---|
| FUN_0644d958 | 0x0644d958 | MMIO 表 0x06EE6734 → 0x7f020024（sp804 型 TimerValue，8 组双定时器 0x7f020000..0x7f027000 各 +0x20） | 读计数器 |
| FUN_0644dc94 | 0x0644dc94 | 同上 | 忙等延时（"delay_then(值,拍)" 惯用法，驱动寄存器节拍） |
| FUN_0644fc52 | 0x0644fc52 | FUN_067076d4(1) → FUN_06554d72 | 忙等延时（0x698 拍步进，关机轮询用） |
| FUN_066c23e8 | 0x066c23e8 | 系统节拍 | 毫秒级睡眠 |
| 定时器周期配置表 | 0x06FF2A00 | — | {(0x1e0,9,0x2d0),(0x1e0,0xa,0x4b0),(0x258,0xb,0x2c0),(0x240,0xc,0x2d0),0x240} |
| 定时器/串口 IRQ 表 | 0x06FF2A34 | — | {0x116,0x115,0x114,0x113,0x112}（5×UART）；0x120/0x11f（系统定时器）NOTE(推测) |

dtb 交叉验证：Linux 侧只用 sp804 @0x7f02a000（27MHz）；0x7f02xxxx 8 组为
ThreadX 私用（不入 dtb）——与 DEV_ASSIST §1 "负空间由 ThreadX 裸驱动接管"互证。

## 4. RAM 全局区粗地图（0x08AB0000..0x08AB6000，按池引用聚类）

| RAM 区段 | 主要引用函数簇 | 内容（NOTE(推测) 除已实证外） |
|---|---|---|
| 0x08AB02F0..0x08AB043E | 0x070ccxxx-0x070cfxxx（密集） | 帧缓冲/显示参数区（步进 4 的 u32 表） |
| 0x08AB09xx..0x08AB0Bxx | 0x674xxxx/0x680xxxx/0x660xxxx | AVIO/显示上下文 |
| 0x08AB1210 / 0x08AB1BA4 | 0x0644db48/db44（FUN_0644d988 日志） | 日志服务配置 + 条目链（实证：槽 0x090CD850+0x34+id*0x48、链头 0x08AB1BA0-4） |
| 0x08AB472C / 0x08AB4768 | 0x0642cxxx 串行族 | **【勘误】7 路 PL022 SPI 控制器** MMIO 基址表 / 使能位图（非 UART） |
| 0x08AA7DD8 / 0x08C9A198+0x3E0 | 0x0642c0c8-0x0642c0fa | 串行服务标志结构 / 全局状态（实证） |
| 0x08AB4DF4 / 0x08AB4E00 | 0x0644db7c/0644dc42（池 0x644dcb4 唯一） | **【勘误已实证】5 路轮询 I²C 基址表**（`ROM 0x070D57B8 = {0x7F058000..400}`，用于 `dram_sleep` 关机写 PMIC/充电器 `0xD0`/`0xD6`，非 UART） |
| 0x08AB4E88 | 0x06867750（更新器主循环） | **slot88 容器 AES key**（RE_PROGRAM §3 权威） |
| 0x08AB4E98 / 0x08AB4EF8.. | 0x068c75b4 / 0x64cff94..0x6501b94 | 更新器 ctx 族 / 设置存档簇 |
| 0x09112628 | 0x06423222（通道管理层） | 7×0x14 UART 通道配置槽（实证） |
| 0x08CB0EF0 / 0x08CB0EF6 / 0x08CC0DA0 / 0x08CC58E6 / 0x08CA9888 | 0x06452d4e/0x06455378/0x06455356 | EVM 状态/参数 RAM（evm_menu.c 实证） |
| 0x062AF000..（BSS） | evm getter 族 | EVM 菜单参数表（15 字×6 槽 5 位参数） |

## 5. "静态死数据 → RAM 运行时装载"模式汇总（本模块新增 4 例）

| 数据 | VA | 静态引用 | 结论 |
|---|---|---|---|
| 按键事件表 129 项 | 0x06F1003C（旧误记 0x06F10040） | **存在直接静态池引用 `0x0664C04C`** | `{u32 code, const char* name}`；消费者 **`0x0664BF94`** 遍历 `[0..124]` 并投递 `0x0011F002` 至队列 `0x115` |
| 平台外设基址表 | 0x070D5030 | 属 `.data` 初始化镜像 | 开机由 `0x06280090` scatter-load 成片拷贝至 RAM `0x08AB4678`+ |
| EVM 菜单参数表 | 0x062AF000 | 池引用存在但镜像全零 | 落于 `eep_ow_a` 活体镜像区（运行时由 NAND 载入） |
| ThreadX 版本串 | 0x070D57D0 | 属 `.data` 初始化镜像 | 开机 scatter-load 拷贝至 RAM `0x08AB4E18` |
| （对照）更新控制结构 | 0x06318000 | 池引用多处 | 落于 `eep_fix` 活体镜像区（`0x06300000..0x0631FFFF`） |

→ **2026-12-10 破案**：上述 `0x070Dxxxx` 静态区均为 `03_program.bin` 的 `.data` 初始化镜像（`0x070879B8..0x070DC95C`），开机由 `0x06280090` RVDS scatter-load 成片搬运至 `0x08A67000..0x08ABBFA4`（详见 `notes/RTOS_KERNEL_TASKS_AND_IPC.md` §1.1；且 `postboot1..5` 并非压缩体）。

## 6. 中断体系

- GIC distributor @0x70001000（dtb 双窗 cpu-offset 0x8000 一致）：
  使能封装 FUN_0642c1e0（MPIDR→per-CPU ISENABLER @+0x180+(irq>>5)*4，
  irq<0x1C0 门，已重建入 uart_driver.c §6）。
- 中断登记框架：FUN_065529e2（thunk 0x06576224）← FUN_0654fb2c(2,..)/
  FUN_06552060(irq 表)/FUN_06550066(轮询对象)。
- ThreadX 侧 UART IRQ 编号 {0x112..0x116}（0x06FF2A34 表）≠ dtb PL011
  SPI {53,54,262,263,264}——两核中断号映射独立，跨核开发需各自查表。

## 7. 对自定义固件的要点（详见 README.md 汇总）

1. 延时/轮询用 FUN_0644dc94（硬定时器）或 FUN_066c23e8（节拍），别自己掐循环。
2. 串口输出走 0x08AB472C 通道表：先 FUN_06423222 式配置（波特率表见
   uart_driver.c §7），再 FUN_0642c43c/0642c2f8 收发；寄存器为 16 位访问。
3. 服务调用一律走 §2 封装表入口，勿裸调 tx_*（封装即文档）。
4. 屏态判定：`FUN_066c1958()` 实为读取 `0x08A9288C` GUI 屏态 `OSDMD`（非机型码；真机型 `MC801` getter 为 `0x067FF130`，详见 `notes/CAMERA_STATE_TELEMETRY_AND_TOUCH.md` §4）。
