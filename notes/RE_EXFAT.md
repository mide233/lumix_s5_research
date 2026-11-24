# SD 侧载 exFAT 方案（RE_EXFAT）

> 目标：SD 卡侧载用户二进制只支持 **exFAT**（不再要求 FAT32）。
> 结论：相机 RTOS 固件**原生带 exFAT 驱动**（program 0x0642xxxx 区），exFAT-only
> 在固件层完全成立；侧载 payload 改用 `exfat_load.c`（1.5 KiB，ABI/内存/标记契约
> 与 fat_load 完全一致），并已用 Unicorn 跑真实 ARM 代码通过 7 个离线用例。
> 日期：2026-11-24。相机未参与（全离线）。

---

## 1. 固件原生 exFAT 驱动（program 0x0642xxxx）

### 1.1 区域归属

| 区域 | 身份 | 证据 |
|---|---|---|
| 0x0640xxxx | FAT32 **格式化器** | `FUN_0640d368` 逐字节构造 BPB，并在 +0x52 写 `"FAT32   "` |
| **0x0642xxxx** | **FAT/exFAT 文件系统驱动** | VBR 校验、挂载、字段解析、目录/簇访问全家 |

### 1.2 `FUN_06429db2` — EXFAT VBR 合法性校验

- `param_1` = 挂载控制块（ushort*）；`param_2` = 引导扇区缓冲（传 0 时按
  `DAT_06429fa4 + *param_1 * DAT_06429fa0 * 0x10 + 0x40` 计算）。
- `FUN_066878ba(param_2+3, "EXFAT   ", 8) == 0` 命中 FSName；
- 检查 VBR+0xB..+0x3F（53 字节保留区）全零；
- `*(char*)(param_2+0x5C) == 0 && FUN_065b9798(param_2+0x5D) == 0` →
  **ClusterCount == 0 判非法**；
- 失败：`param_1[0x76D] |= 1`，返回 **0xA602**（未识别文件系统）；成功返回 0。

### 1.3 `FUN_06429e1c` — 挂载：主/备引导扇区双尝试

- 清 `param_1[0x768]`（文件系统类型位）与 `[0x780]`（引导扇区来源）；
- 从描述符 +0x1C6/+0x1C7 取 16 位扇区号，边界比对 `*(uint*)(param_1+0x76A)`；
- `FUN_06687472(..., uVar4, ...)` 读该扇区；失败 `[0x76D] |= 2` → **0xA004**；
- 先 `FUN_06429052(param_1, param_3, 1)`（FAT 解析尝试），成功则
  `[0x768] |= 0xB, [0x780] = 1` → 0；
- 否则 `FUN_06429db2`（EXFAT 校验），成功同样 `|= 0xB`；
- 主引导全败 → 清位后对**备用引导**再做 `FUN_06429052(param_1, 0, 1)` +
  `FUN_06429db2(param_1, 0)`：成功 `[0x768] |= 0x14, [0x780] = 2`；
- 全败 `[0x76D] = 1` → 0xA602。

→ **挂载层就是“先 FAT 后 exFAT”，主/备引导双保险**。exFAT 不是附加功能，
而是与 FAT 平级的内建文件系统。

### 1.4 `FUN_0642978a` — exFAT VBR 字段解析

- 每盘缓冲 `iVar4 = DAT_06429a80 + DAT_06429a7c * *param_1 * 0x10`；
  `iVar4+0x43` 对应 VBR+3 的 FSName：
  - `"EXFAT   "` → `*(u8*)(param_1+0x3C) = 8`（exFAT 类型码）
  - 否则 → 10（FAT 类型码）
- 字段（VBR 偏移 → 控制块字段）：
  | VBR | 含义 | 控制块 |
  |---|---|---|
  | +0x40..0x47 | PartitionOffset (u64) | +0x40/+0x42 |
  | +0x48..0x4F | VolumeLength (u64) | +0x44/+0x46 |
  | +0x50 | FatOffset | +0x48 |
  | +0x54 | FatLength | +0x4A |
  | +0x58 | ClusterHeapOffset | +0x4C |
  | +0x5C | ClusterCount | +0x4E |
  | +0x60 | FirstClusterOfRootDirectory | +0x50 |
  | +0x64 | VolumeSerialNumber | +0x24 |
  | +0x68 | FileSystemRevision | +0x33 |
  | +0x6A | VolumeFlags | +0x52 |
  | +0x6C | BytesPerSectorShift | → `1 << shift` 存入 +0x10 |
  | +0x6D | SectorsPerClusterShift | → `1 << shift` 存入 +0x12（+0x77E 缓存） |
  | +0x6E | NumberOfFats | +0x19 |
  | +0x6F | DriveSelect | +0x53（0xFF 特殊处理） |
- `+0x14 = 每簇扇区数 × 每扇区字节数` = 簇字节数；
- 簇字节数 - 0x200 < `DAT_06429a98` → 清字段、`[0x768] |= 0x28`、返回 0；
  否则 `[0x76D] |= 1`、返回 0xA602（几何非法）。

### 1.5 对侧载的意义

- 相机自己格式化 SD 卡就是 exFAT，侧载不再需要用户改卡；
- 但 payload 直接复用固件 VFS 需要挂载态/锁/服务上下文，且要跨文件句柄 ABI，
  因此仍选择 **payload 内最小 exFAT 读取器**（只依赖已实证的 SDD_Read 扇区原语）。

---

## 2. `exfat_load.c` 设计

源码：`notes/repos/Lumix_Tool/payloads/exfat_load.c`（约 1.5 KiB Thumb）。

### 2.1 继承的契约（与 fat_load 完全一致）

- 加载地址 0x86370000，naked `_start` 保存 r0-r3/ip/lr，`bl body`，返回恢复。
- `SDD_Read(r0=ctx, r1=&SDParam, r2=扇区数, r3=LBA)`，函数指针 0x863C0505；
  `SDParam = { u32 DMA 缓冲; u8 unit=1; u8 pad[3] }`，DMA 缓冲 bit31=0。
- ctx 扫描：`card_info = *(u32*)(0x88AB0774+0x30)`，在 0x88AB0000..0x88AB1000
  找 `[W]==card_info && [W+4]==1`。
- 内存：SEC 0x86371000（DMA 0x06371000）；OUT 0x86382000（DMA 0x06382000，
  最大 0x2E000）；标记 0x8F300040；调试槽 0x8F300050..0x06C。
- 状态：B1B1 启动、B2B2 VBR 解析完、B0B0 已加载跳转。

### 2.2 exFAT 读取流程

1. **卷定位**：读 LBA0；若 +3 == `"EXFAT   "` 且 +510 == 0xAA55 → superfloppy
   （part_lba=0）；否则按 MBR 4 个分区项逐个读起始 LBA，**直接看 FSName**，
   不依赖分区类型字节（exFAT 常标 0x07）。
2. **VBR 解析**：`BytesPerSectorShift`（只支持 9..12 = 512..4096 B）、
   `SectorsPerClusterShift`（簇 ≤32 MiB）、FatOffset/FatLength/
   ClusterHeapOffset/ClusterCount/FirstClusterOfRootDirectory。
   逻辑扇区换算成 512 B LBA：`× 2^(bps-9)`。
3. **目录扫描**：不再使用簇缓冲。根目录每簇按 512 B 逐扇区读入 SEC，
   32 B 目录项状态机跨扇区/跨簇保持：
   - `0x00` 目录结束；`0x85` 文件项（开始新集合）；
   - `0xC0` 流扩展：flags(+1) 的 bit1 = NoFatChain、NameLength(+3)、
     FirstCluster(+20)、DataLength(+24, u64)；
   - `0xC1` 文件名项：+2 起 15 个 UTF-16LE 字符，与目标名大小写不敏感比较；
   - 其它 EntryType（0x81 位图/0x82 大写表/0x83 卷标/删除项）重置状态。
   - 目录簇用 FAT 链串联（根目录没有 NoFatChain 概念）。
4. **文件拷贝**：按簇链或连续簇推进；每簇内按 ≤64 扇区（32 KiB）分块
   直读 `OUT_DMA + copied`，不做整簇缓冲；越界/断链 → E009。
5. **交棒**：`mark[0]=B0B0`，调用 `(OUT_PHYS|1)`。

### 2.3 目标文件名与两个变体

编译期宏 `TARGET_NAME`（默认 `"LUMIX.BIN"`）：

| 产物 | 目标名 | 用途 |
|---|---|---|
| `exfat_load.bin`（1518 B） | `LUMIX.BIN` | 通用用户二进制 |
| `exfat_load_sfx.bin`（1522 B） | `LUMIX_SFX.BIN` | 音效替换 payload（sfx_patch + PCM） |

构建：`payloads/build_exfat.sh`（Linux）或 `payloads/build.ps1`（Windows）。

### 2.4 错误码

| 值 | 含义 |
|---|---|
| E001 | 读扇区 0 失败 |
| E002 | 找不到 exFAT 卷（superfloppy + 4 个 MBR 分区都试过） |
| E003 | VBR 坏（签名/FAT 长度/根簇/簇数非法） |
| E004 | 根目录没有目标文件 |
| E005 | 文件空 / >184 KiB / 64 位长度超限 |
| E006 | 目录或数据扇区读失败 |
| E007 | SD ctx 无效 |
| E008 | 不支持的扇区/簇几何（bps 非 9..12 或簇 >32 MiB） |
| E009 | 簇链非法（越界/断链） |

---

## 3. 离线验证（真实 ARM 代码 + 合成 exFAT 镜像）

- 工具：`notes/repos/Lumix_Tool/tools/test_exfat_emul.py`
- 方法：Python 构造 MBR/superfloppy + VBR + FAT + 目录项 + 文件数据；
  Unicorn 2.1.4 加载 `exfat_load.bin` 到 0x86370000，真实执行 Thumb 代码；
  在 0x863C0504 用 hook 模拟 SDD_Read（写 DMA 地址与 +0x80000000 CPU 镜像）。
- 用例（全部 PASS）：
  1. MBR + NoFatChain + 目录项集合跨 512 B 扇区边界 + 150000 B 文件；
  2. superfloppy + 碎片 FAT 链（4→7）+ 根目录跨两簇（3→6）；
  3. 文件不存在 → 0xE004；
  4. 文件 200000 B 超 OUT_MAX → 0xE005；
  5. FSName 错误 → 0xE002；
  6. 4096 B 逻辑扇区（bps_shift=12）+ 128 KiB 簇 → 成功；
  7. `exfat_load_sfx.bin` + `LUMIX_SFX.BIN` → 成功。
- 覆盖点：128 KiB 簇、目录项跨扇区、跨簇状态机、FAT 链与连续簇、
  两个编译期目标名。

---

## 4. 待真机验证与已知边界

1. **真机 exFAT 卡尚未跑**（等用户 FAT32 卡改为任意 exFAT 卡即可，无需专门格式化
   成 FAT32）。预期判据不变：0x8F300040 = B0B0/0/文件大小/首簇。
2. 只读主引导扇区，不尝试 exFAT 备份引导（VBR+12 扇区）；主 VBR 损坏的卡会
   E002/E003。固件自身支持备份引导，必要时可补。
3. 文件名比较只做 ASCII 大小写折叠，不加载 exFAT UpCase 表；`LUMIX.BIN` /
   `LUMIX_SFX.BIN` 均为 ASCII，够用。
4. OUT 上限仍为 184 KiB；更大用户程序需要扩大 OUT 或分块执行。
5. 128 KiB 簇下目录扫描是逐扇区读，首次读根目录约 256 次 SDD_Read；
   实测耗时可接受，如过慢可加 4 KiB 小缓冲。

---

## 5. 相关文件

| 路径 | 内容 |
|---|---|
| `notes/repos/Lumix_Tool/payloads/exfat_load.c` | exFAT 加载器源码 |
| `notes/repos/Lumix_Tool/payloads/build_exfat.sh` / `build.ps1` | 构建（两个目标名变体） |
| `notes/repos/Lumix_Tool/tools/test_exfat_emul.py` | Unicorn 离线仿真（6 用例） |
| `notes/repos/Lumix_Tool/docs/SD_TEST_RUNBOOK.md` | v3.0 exFAT-only 操作手册 |
| `notes/repos/Lumix_Tool/payloads/README.md` | payload 说明 |
| `output/decompiled/program/06429db2_FUN_06429db2.c` | 固件 EXFAT VBR 校验 |
| `output/decompiled/program/06429e1c_FUN_06429e1c.c` | 固件主/备引导挂载 |
| `output/decompiled/program/0642978a_FUN_0642978a.c` | 固件 VBR 字段解析 |
