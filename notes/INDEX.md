# S5 研究仓库文档索引（精简 10 篇）

> 最后更新：2026-12-10 ｜ **总入口 [`START_HERE.md`](../START_HERE.md)**（分工 / 铁律 / 基线 / 待办 / 任务路由）
> 校验：`make docs-check`（断链 / 孤儿文档）已并入 `make doctor`。**新增 `notes/*.md` 必须在本文登记，否则 doctor FAIL。**
> 正式固件与 `.s5p` 插件开发文档见 [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)（本地 `playground/Luminol/docs/`）。

## 1. 活跃文档目录（共 9 篇专题 + 本索引）

冲突仲裁优先级：**[`VERIFIED_FACTS.md`](VERIFIED_FACTS.md)**（实机与反汇编交叉实证，含 §13 最新同步）> 其它专题文档。

| 文件 | 定位 | 何时读 / 关键章节 |
|---|---|---|
| [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) | 权威实证总账 | 真机与反汇编实证结论；**§13–§14 同步了 `LumiMod/Luminol` 阶段性验收实证与 6 处历史误判勘误** |
| [`DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`](DC_S5_FIRMWARE_KNOWLEDGE_MAP.md) | 固件全景图 | §0 排障、§4–§5 内存所有权与安全区、§8 & **§16**（最新同步）子系统地址索引 |
| [`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md) | 防砖与救砖手册 | 刷机/改固件前**必读**：四级故障边界、四条救砖通道（含通道 4 盲刷）、不可刷分区红线 |
| [`NAND_CONTROLLER_AND_LAYOUT.md`](NAND_CONTROLLER_AND_LAYOUT.md) | NAND 与 FTL | 控制器寄存器、稀疏 FTL、`lens_hist` 簇、读写擦路径 |
| [`OFFICIAL_SETTINGS_PERSISTENCE.md`](OFFICIAL_SETTINGS_PERSISTENCE.md) | 官方持久化机制 | `eep_ow` RAM 影子、关机刷盘、FTL 64 页整块写放大实证 |
| [`QEMU.md`](QEMU.md) | `pvc03v` 仿真指南 | 全启动链架构、DMP OpenVG GPU、按键/定时器/服务通道回归说明 |
| [`QEMU_HW_MODEL_FACTS.md`](QEMU_HW_MODEL_FACTS.md) | 硬件建模事实库 | `pvc03v` 内存图、GPU 寄存器/opcode、ADC·GPIO 按键映射逐项实证 |
| [`RE_SUBSYSTEMS.md`](RE_SUBSYSTEMS.md) | 子系统逆向合集 | 合并原 boot 链、`03_program`、exFAT、PSM/CGI、Core-3 Linux (`vmlinux`) 五篇逆向笔记 |
| [`DECRYPTED_PRODUCTS_ANALYSIS.md`](DECRYPTED_PRODUCTS_ANALYSIS.md) | 48 分区结构表 | 官方 V2.90 全部解密分区逐项分析与映射 |

其它入口文档：[`../README.md`](../README.md)、[`../START_HERE.md`](../START_HERE.md)、[`../tools/README.md`](../tools/README.md)、[`../qemu/README.md`](../qemu/README.md)、[`../src/README.md`](../src/README.md)。

---

## 2. 关键本地只读取证数据（`output/` 与 `official_firmware/`，已 gitignore）

| 路径 | 内容 | 保护等级 |
|---|---|---|
| `official_firmware/S5___V29.bin` / `G100_V13.bin` | 官方原始固件包（`S5___V29.bin` SHA-256 `b2ec4aee…`） | **严格只读** |
| `output/decrypted/` | 官方 V2.90 全 48 分区明文 + `manifest.json`（47/47 SHA 复验） | **严格只读** |
| `output/s5_*_ram.bin` / `output/s5_flash_*.bin` | 相机实机 RAM 与 NAND boot/flash 转储（**唯一不可再生数据**） | **永久保留** |
| `output/mmu_l1_table.bin` / `output/s5_aes_key_region.bin` | 真机 L1 页表（16 KiB）与 5 轮 AES 密钥槽区取证 | **永久保留** |
| `output/qemu/` | 132 MiB QEMU 全链 NAND 镜像（`flash_full.bin`）与 567 块真实资源分区/FTL 映射 | **保留** |

---

## 3. 高频固件地址速查（V2.90 `03_program` + `postboot`）

```text
program 虚拟基址          0x06280000    (物理 0x86280000；硬件忽略 bit31)
L1 页表 (TTBR0)           0x86270000    (4 GiB 平铺恒等映射，XN=0；Bank-1 仅 0xC0000000+)
签名开关 / 机身版本       0x8631801A / 0x863B0000
容器 5 轮 AES key 槽      0x88AB4E88    (5 轮 AES-128-CBC)
官方 1.75 GiB DRAM 分配器 0x067E2E80(alloc) / 2F40(free) / 30C8(addr) / 310C(size)
  就绪标志 / 句柄表(1000) 0x08AB0F98 (==1) / 0x090504A8 (tag=1 -> Bank-0 0x0FC00000..0x3FFFFFFF)
RTOS 任务退出 / ter_tsk   0x0640308A (DORMANT 封装) / 0x0658E419 (Thumb ter_tsk)
电源热待机 (dram_sleep)   0x0644F9BE
CDU 硬件 JPEG 编码调用点  0x06890D38 (BL 0x068243C0)
USB-C PTP 派发调用点      0x07F6943E (09_postboot5: BL 0x07F81578)
07_postboot3 核验尾洞     0x079FC000..0x07EE6FFF (4.53 MiB 堆兜底 + 384 KiB s5_net SHM, 0x07707000 == "LOAD")
官方 FDL 矢量字库引擎     0x072A09B6 / 09BE / 09F0 (05_postboot1, 守卫 0x0B14BF4C)
DMP SMAPH-H GPU / FB0/1   0x7C168000 / 0x8DA0A800 / 0x8DD0A800 (960x640, stride 1024)
声音表 (28 项, 48 kHz)    0x06E35100 (SP804 Timer #3 @ 0x064C034A)
按键事件表 / 硬件映射表   0x06F1003C ({code, name}, 129 项) / 0x08AA89E4
机械快门 MSHUT 状态对象   0x08AB0EB4 (非 SDHCI; 控制 0x0657A54E / 0x0657A618 / 0x067B0A18)
官方 VFS 文件 API         0x0685C661(open) / C813(close) / C821(read) / C851(write) / C881(seek) / C905(size) / 0x065C6CD2(unlink)
官方底层 FS API           0x06426DA6(parse) / 0x067DC0D4(open, rd=0x0001) / 0x06432F00(read) / 0x067DA160(close)
非阻塞信号量 / RTOS 信号量 0x0677BAE2(twai_sem) / 0x066C23AC(wai_sem) / 0x066C2558(sig_sem)
```
