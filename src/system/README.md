# /work/src/system — ThreadX 系统服务层（UART 驱动 + EVM 工程菜单 + 服务画像）

**一句话职责**：重建 program.bin（V29, VA 基址 0x06280000）的系统服务横切面——
16 位寄存器 UART 驱动族、辅助串行命令通道、定时器/延时原语、EVM 工程菜单
（参数表 + 机型默认值 + 消息层），并给出 ThreadX API 封装簇清点。

## 核心发现

1. **【2026-12-10 勘误实证】`0x08AB4E00` 实为 5 路轮询 I²C 基址表、`0x08AB472C` 实为 7 路 PL022 SPI 表（均非 UART）**：
   `ROM 0x070D57B8` 逐字证明 `0x08AB4E00 = {0x7F058000..0x7F058400}`，由 `FUN_0644dc42/FUN_0644db7c` 在 `dram_sleep` 关机链（`FUN_0644f9be`）中向 PMIC/充电器 I²C 地址 `0xD0` (`reg 0x0C`) 与 `0xD6` (`reg 0x0C`) 写关机寄存器；`0x08AB472C` 实为 7 通道 PL022 SSP/SPI（`0x7F040000..6000`），而 5 路 PL011 UART 位于 `0x7F050000..4000`。详见 `notes/SOC_HARDWARE_AND_MMIO_MANUAL.md` §7。
2. **两张表均为 `03_program.bin` `.data` 初始化段（`0x070879B8..0x070DC95C`）开机 scatter-load 拷贝至 RAM**：平台外设表 `0x070D5030`、定时器表 `0x06EE6734` 等均可静态解析（完整映射见 `notes/SOC_HARDWARE_AND_MMIO_MANUAL.md`）。
3. **EVM 工程菜单破冰**：evm_menu_info.c 的 3 个菜单参数 getter（其中
   0x06455398/0x06455512 是 Ghidra 未索引的 TBB 29 项分发，本模块首次完整
   解码）读 0x062AF000 参数表——15 u32 字 × 6 个有符号 5 位槽 = 90 个参数，
   文件镜像全零（BSS）；evm_sysconf.c FUN_06829cbe 是机型化出厂默认值
   初始化器（~0x1B18 字节设置结构，全文重建）。
4. **【2026-12-10 勘误】隐藏功能菜单分发已找到静态消费链**：COLOR_BAR/TEST_TONE/
   FORMAT_SD_CARD/SET_OSD* 等名字位于真实按键事件表 **`0x06F1003C`**（旧误记 `0x06F10040`），静态字面量池 **`0x0664C04C`** 直引该表，消费者 **`0x0664BF94`** 遍历 `[0..124]` 并向队列 `0x115` 投递 `0x0011F002`（详见 `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §1.5）。
5. ThreadX 应用侧不裸调 tx_*：~20 个 OSAL 薄封装（memset 921 处、memcpy
   895 处、临界区 107 处、资源 get/put 176 处、tget_mpf 内存池 9 处…），
   详见 system_services.md §2 清点表。

## 文件/函数清单

| 文件 | 内容 |
|---|---|
| `uart_driver.c` | 串行层全文重建：定时器读取 FUN_0644d958、忙等延时 FUN_0644dc94、辅助串行状态机 FUN_0644db7c/0644dc42（0x08AB4E00 表）、16 位 UART 全家 FUN_0642c0c8~0642c43c（0x08AB472C 表：setup/波特率/纯发/全双工/GIC 使能 FUN_0642c1e0）、通道管理层 FUN_06423222/0642327e、静态表 4 张逐项解析 |
| `evm_menu.c` | EVM 全家：门控（FUN_06455378 shading_cor/06452d4e mode_sel）、3 个参数 getter（含 2 个未索引 TBB 分发全 case 表）、消息层 FUN_067f0dda/067ea590（tget_mpf 池 + 定时投递）、evm_aspect.c FUN_067e6962、evm_sysconf.c FUN_06829cbe 机型默认值全文、隐藏功能名+事件码 dump、负结果排查面 |
| `system_services.md` | ThreadX API 封装簇清点表（20 项带调用面计数）、延时服务清单、RAM 全局区粗地图、"死数据→RAM 装载"模式 4 新例、中断体系 |
| `README.md` | 本文件 |

## 数据结构

```c
/* 辅助串行命令 ctx（0x08AB4DF4，位于 0x08AB4E00 指针表前 0xC 字节） */
typedef struct { uint8_t state, hdr, cmd; uint16_t len, idx;
                  const uint8_t *buf; } s5_auxserial_ctx_t;
/* 16 位寄存器 UART：+0x00 行控(波特率高8位|校验|字长-1)、+0x04 控制
   (bit1 TX 使能, bit2 中断)、+0x08 数据、+0x0C 状态(bit0 握手, bit1 TX 空,
   bit2 RX 就绪, bit3 与 bit1 组合)、+0x10 波特率低 16 位 —— 非 PL011 布局 */
typedef struct { uint8_t ch, word_len; int32_t mode; uint8_t irq_en; } s5_uart_cfg_t;
/* EVM 参数表 0x062AF000：每 u32 打包 6 个有符号 5 位参数（bit0/5/10/15/20/25），
   getter 按 (word_off, lsb) 取数；item 0..28，default 项回落 RAM 默认 */
```

## 【自定义固件开发要点】

1. **串口输出**：配置槽 0x09112628+ch*0x14（7 通道，波特率 msg[4]）→
   FUN_0642c28a 计算分频（时钟常量 0x0337F980）→ FUN_0642c43c 发送；
   通道使能位图 0x08AB4768。不要碰 PL011 假设——ThreadX 侧是 16 位寄存器核。
2. **延时节拍**：FUN_0644dc94(值,拍) 是"延时后产值"惯用法，驱动寄存器
   写入节拍全靠它；粗延时用 FUN_066c23e8(ms)。
3. **EVM 参数表改值**：直接改 0x062AF000 的 RAM（静态镜像全零），或 hook
   搬运者；机型默认值改 evm_sysconf 分支表（S5=0x117 家族/0x70D5 型号码）。
4. **隐藏功能复活**（COLOR_BAR/TEST_TONE/FORMAT_SD_CARD…）：ThreadX 静态
   代码里没有菜单入口（负结果），走键事件码注入（evm_menu.c §7 已列码表）
   或 psm 侧 NET_EVT_SERVICE_MENU_*（DEV_ASSIST §3.4）。
5. **RAM 表勿静态改**：0x08AB472C/0x08AB4E00/0x062AF000/0x06F10040 等运行时
   装载，改镜像无效；须运行时写 RAM 或 hook postboot/loader 搬运点。
6. **型号门**：FUN_066c1958()==0x70D5（S5）分支散布 3+ 处；FUN_066c1c72
   返回 0x104..0x131 变体码（evm_sysconf 主分发）——移植/伪装机型双开关。
