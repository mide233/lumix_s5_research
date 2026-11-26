# QEMU `pvc03v` 真机级能力扩展计划与进度

> 建立：2026-11-27（分支 `qemu-fidelity`）  
> 目标：让 QEMU `pvc03v` 从“能跑官方 UI 的展示模型”逐步变成可用于固件开发、更新流程验证和故障注入的参考平台。  
> 原则：官方固件与解密产物只读；所有写入先经过 QEMU 覆盖层；每一阶段都有可复现的验收命令和产物。

---

## 0. 总目标与验收口径

最终希望做到：

- 不改官方 `loader1/loader2/image3/program`，从 NAND 冷启动完整 UI。
- 在 QEMU 里用官方更新器读取虚拟 SD 卡中的 `.upd`，真实地擦写 NAND；冷重启后版本号/菜单文本变化。
- 能回滚官方 V2.90，能拒绝损坏包、错签名包、断电中断的包。
- 能通过 QEMU 版服务 USB 传输读取状态、加载易失 RAM payload、导出内存/NAND。
- 能注入完整按键/拨盘/快门/电池/卡门状态，能录音频，能模拟关机/休眠/掉电。
- 基线镜像哈希在全部实验后保持不变。

每个里程碑的验收都必须留下：

1. 自动化脚本或固定命令；
2. 机器可读结果（JSON/日志）；
3. 人类可读截图或 dump；
4. 文档中的“已验证/未验证”边界。

---

## 1. 里程碑与状态

| 里程碑 | 内容 | 状态 | 验收关键点 |
|---|---|---|---|
| **M0** | 基线、分支、计划文档 | ✅ 完成 | 分支建立；基线回归可复现 |
| **M1a** | NAND 可写/可擦/持久化 | ✅ 完成 | `tools/nand_selftest.py`：擦除全 `0xFF`、写页回读一致、干净退出保存后冷进程仍在；基线哈希不变 |
| **M1b** | NAND 坏块/OOB/ECC/掉电语义 | ✅ 完成 | `tools/nand_selftest.py`：坏块 `0x00` 标记擦除后保留；spare/OOB 可写回读；ECC 不可纠正位；SIGKILL 后不落盘 |
| **M1c** | SDHCI + 虚拟 SD 卡 | ⚠️ 部分完成 | 裸机 SDHCI 自检全通过（CMD0/8/55/41/2/3/7/16/17、MBR `0xaa55`）；基线启动不受影响。固件正常启动不访问控制器，FAT32 挂载/读取 `.upd` 被未建模的 RTOS media/SD 服务阻塞 |
| **M1d** | 官方更新闭环 | ⚠️ 部分完成 | `s5_upd_main` 已能跑完并返回 0，45 项完整写入；但更新后镜像仍不能启动到 UI（见进度日志），冷启动/激活映射与 M4 相邻 |
| **M2** | QEMU 服务 USB / 调试传输 | ✅ 完成 | `PVC03V_SVC` + chardev 承载 0x5C/0x9B/0x9C；`s5_status.py`/`s5_load_program.py` 经 `S5_SVC_BACKEND=qemu` 原样可通；`tools/s5_svc_selftest.py` PASS |
| **M3a** | 完整输入矩阵/拨盘/快门/卡门/电池 | ✅ 完成 | `tools/input_selftest.py`：时区/时钟/弹窗/主菜单导航；新增 ISO/Fn1/Fn5/摇杆键位；模式/驱动拨盘、电池、AUX、卡门、电源杆 ADC/GPIO 全部可读写 |
| **M3b** | 音频捕获 | ✅ 完成 | `tools/audio_selftest.py`：官方 UI 音效队列消息（{id=1,variant=1}）→ 队列 #17 → 消费线程 → 声音表 → AVIO/DMA，捕获 44.1 kHz 单声道 s16le WAV（14,464 帧，非零样本 4,957）；PCM 音频覆盖层与基线保护通过。首次开机向导本身不产生提示音，故测试注入 UI 事件同款队列消息 |
| **M3c** | 电源/休眠/掉电 | ✅ 完成 | `tools/power_selftest.py`：QMP stop/cont 休眠/唤醒（帧缓冲与 UART 冻结、服务仍可读、唤醒后按键继续）；虚拟电源杆 bit1 触发固件关机（960×640 黑屏、QEMU 保持存活）；新进程冷上电回到向导；`--nand` 复跑写入中 SIGKILL 掉电测试，断言不落盘、无假成功 |
| **M4** | 无 `-device loader` 的冷启动 | ⚠️ 部分完成 | M4a 基线通过：`PVC03V_NAND_BOOT=1` 从 NAND page 256 预载 program，并恢复 image3 真实 NAND 扫描；`tools/nand_boot_selftest.py` 无 host loader 启动到 960×640 UI；M4b 自建 V2.7 镜像冷启动通过（版本字 `0x0270`），但官方更新器产物仍被 M1d 的 program 槽激活/坏块映射阻塞 |
| **M5** | Live View 帧注入与 Linux/Core-3 | ⚠️ 部分完成 | M5a 取景测试图：`PVC03V_LIVEVIEW_TEST_PATTERN=1` 在 DMP alpha=0 背景绘制彩条+灰阶，`tools/liveview_selftest.py` PASS（960×640，456,064 个彩条像素，官方 HUD 保留）；真实 sensor/IPU 帧流和 Core-3 Linux 仍未开始（非 M1-M4 阻塞项） |

状态图例：✅ 完成；🚧 进行中；⏳ 待开始；⚠️ 有已知限制；❌ 失败/回退。

---

## 2. M1 详细计划

### M1a NAND 可写/可擦/持久化

现状：`pvc03v` 的 NAND 控制器只实现了读命令，flash backing 是从 `PVC03V_FLASH` 载入的 RAM，进程退出即丢失。

实施步骤：

1. 给 NAND 控制器补写命令解码和页编程/块擦除状态机。
2. 所有写入只落到 QEMU 的 RAM backing；增加显式保存入口（进程退出或 QMP/HMP 命令）。
3. 增加 `PVC03V_FLASH_SAVE` 或等价机制，保存为新文件，绝不覆盖基线。
4. 写保护：默认拒绝写官方基线路径；只有显式 `PVC03V_FLASH_ALLOW_WRITE=1` 才允许。
5. 加 `PVC03V_NAND_TRACE=1` 的命令/地址/数据摘要日志。

验收：

- 用一个小 payload 直接操作控制器：擦除块 → 读回全 `0xFF`；写页 → 读回一致；保存镜像 → 新进程加载 → 内容仍在。
- `sha256sum output/qemu/flash_full.bin` 前后一致。
- 断电/异常退出不产生“已保存”的假象。

### M1b 坏块/OOB/ECC/掉电

- 擦除块写坏块标记；读坏块表；OOB/spare 可读写。
- ECC 目前可以先生成/校验简单 syndrome；至少要能标记“不可纠正”。
- 掉电注入：在页编程/块擦除的多个阶段终止，重启后能通过状态/标记判断未完成。

### M1c SDHCI + 虚拟 SD

- 在 `0x7C300000`/`0x7C302000`/`0x7C304000` 挂 `TYPE_SYSBUS_SDHCI`，分别接 GIC INTID 55、57、59（DTB IRQ 55/56、57/58、59/60）。
- 先用 FAT32 镜像；把 `MC801.upd` 放进根目录。
- 裸机侧先验证卡检测、CMD0/8/55/41/2/3/7/16/17、单块读与 MBR。
- 固件侧验证 `s5_sd_ensure_open`/`s5_sdd_read`；若固件要求 Panasonic vendor 寄存器，再加最小 shim 并记录寄存器轨迹。

### M1d 官方更新闭环

- 通过官方更新入口（菜单或 `0x063CA7A6`/`0x0681E84E` 调用路径）读取 SD 上的 UPD。
- 让 `s5_upd_main` 的 NAND 写真正落到 backing。
- 冷重启（QEMU 重新加载保存后的 NAND）验证版本与菜单文本。
- 用原厂 V2.9 包回滚。
- 损坏 CRC、错误签名、截断包必须被拒绝且 NAND 不变。
- 写入中断电，重启后必须仍能启动或明确进入恢复路径。

---

## 3. M2-M5 验收草案

### M2 服务 USB

- QEMU 暴露 `pvc03v-svc` chardev/socket，帧格式与真机一致（16/1030 字节，opcode `0x5C/0x9B/0x9C`）。
- `tools/s5_status.py` 等现有工具只改 transport 即可读取。
- 只读内存、半字读写、受控 payload 加载；所有写操作有地址白名单。
- QMP/HMP：pause/resume、`pmemsave`、NAND dump、screendump。

### M3 输入/音频/电源

- 23 项 raw→cooked 表逐项注入并截图/日志确认。
- 模式拨盘、驱动拨盘、快门半按/全按、MOVIE、AF-ON、摇杆、LCD/EVF、卡门、电池电压。
- 音频：捕获声音表播放的 PCM 到 WAV；至少覆盖 UI 提示音。
- 电源：关机/休眠/唤醒；写入中掉电。

### M4 冷启动

- M4a 基线：移除 `-device loader,file=program.bin`，只给 `loader1 + NAND`。
  - 真实硬件由 boot ROM 把 `program` 预置到 DDR，image3 只负责扫描/校验并跳转；
    QEMU 用 `PVC03V_NAND_BOOT=1` 模拟这一步：从 NAND page 256 按
    `4×(512+8)` 解包 `0xFE7000` 字节到 `0x86280000`。
  - 同时恢复 image3 的原始 NAND probe 入口（当前 bring-up shim 是
    flash `0x13F6C` 的 `00207047`，测试在私有副本中还原 `2de9f041`），
    让 image3 真实扫描路径运行。
  - 验收：`python3 tools/nand_boot_selftest.py`，无 host loader 到
    960×640/20 色时区向导，UART 129,689 B，基线哈希不变。
- M4b 更新/回滚冷启动：自建 `output/custom_v27/flash_v27.bin`
  （基线资源 + page 256 的 V2.7 program）已能无 host loader 冷启动，
  `tools/custom_boot_selftest.py` 读到版本字 `0x0270`。
  官方更新器直接产出的镜像仍不能启动：M1d 的 program 槽激活、
  坏块逻辑映射和真实资源分区 staging 尚未闭环，故 M4 总体仍为“部分完成”。

### M5 长期

- M5a 取景测试图：已实现 `PVC03V_LIVEVIEW_TEST_PATTERN=1`，在 DMP
  alpha=0 背景和 OSD 回退路径绘制 SMPTE 彩条 + 底部灰阶；官方 HUD 仍叠加
  在上层。验收 `python3 tools/liveview_selftest.py`，960×640 截图中
  456,064 个彩条像素，基线哈希不变。
- 后续：真实 sensor/IPU 帧流、JPEG/RAW；Core-3 Linux + IPC + 网络。
- 不作为 M1-M4 的阻塞项。

---

## 4. 测试与回归命令

```sh
# 基线哈希（实验前后必须一致）
sha256sum output/qemu/flash_full.bin

# 官方 UI 基线回归
./tools/s5_qemu_run.py --tag m0_baseline --seconds 25

# 源文件镜像一致性（每次改 qemu/pvc03v.c 后）
cmp qemu/pvc03v.c tools_re/qemu-8.2.2/hw/arm/pvc03v.c

# 重建
./qemu/build_qemu.sh

# NAND 写/擦/持久化自检（M1a/M1b）
python3 tools/nand_selftest.py

# SDHCI + 虚拟 FAT32 卡（M1c）
python3 tools/sdhci_selftest.py

# 服务协议 + 状态/加载工具（M2）
python3 tools/s5_svc_selftest.py

# 输入矩阵/拨盘/卡门/电池（M3a）
python3 tools/input_selftest.py

# 音频队列/声音表/AVIO PCM 捕获（M3b）
python3 tools/audio_selftest.py

# 休眠/唤醒、关机/上电与写入中掉电（M3c）
python3 tools/power_selftest.py --nand

# 无 host program loader 的 NAND 冷启动（M4a）
python3 tools/nand_boot_selftest.py

# 自建 V2.7 镜像冷启动并验证版本字（M4b）
python3 tools/custom_boot_selftest.py

# Live View 取景测试图（M5a）
python3 tools/liveview_selftest.py
```

新增测试脚本统一放在 `tools/`，命名 `s5_qemu_*.py`，输出 JSON 到 `output/qemu/` 或 `/tmp`，并在本文档登记。

---

## 5. 进度日志

### 2026-11-27 — M0 完成

- 从 `main` 新建分支 `qemu-fidelity`；未删除任何未跟踪文件。
- 建立本计划文档。
- 基线：`qemu/pvc03v.c` 与 `tools_re/qemu-8.2.2/hw/arm/pvc03v.c` 一致；`output/qemu/flash_full.bin` 132 MiB。
- 已知限制：真机未连接；所有真机侧写入保持只读/易失原则。

### 2026-11-27 — M1a 完成

- 控制器新增数据口页编程缓冲（`+0x1c/+0x1d`）、块擦除（`0x1b2`，64 页/块）、RMW 四段写收尾（`0x7830`）、状态位 `+0x08`。
- 写路径默认关闭：未设 `PVC03V_FLASH_ALLOW_WRITE=1` 时，擦/写按原只读行为“成功但忽略”，避免官方启动扫描误入恢复路径。
- `PVC03V_FLASH_SAVE=<path>` 仅在显式写开关下启用，干净退出时落盘；拒绝保存到 `PVC03V_FLASH` 输入文件本身。
- 新增 `tools/nand_selftest.S` + `tools/nand_selftest.py`，自动完成：私有副本、擦除验证、写页/回读、冷进程持久化、基线哈希保护。
- 实测：擦除结果 `0x4e535433`；写页结果 `0x4e53543f`（无失配）；冷进程 `0x4e535439`（无失配）；基线 SHA256 前后均为 `64a4b904…92b0b`。
- 基线 UI 回归 25 s：`rc=0`、stderr 0 字节、时区向导正常。此前“写禁用即报错”会导致黑屏，已修正为忽略但成功。
- 已知边界：官方启动本身会发起 312 次块擦除/2 次页写（合成资源分区交互）；启用真实写入跑完整 UI 会擦掉合成资源。M1d 需要运行时/范围写使能，避免更新前启动阶段破坏资源。
- 测试命令：`python3 tools/nand_selftest.py`。

### 2026-11-27 — M1d 部分完成（官方更新器可跑完，镜像尚未启动到 UI）

已打通：

- `tools/upd_payload.S`：在官方启动后通过 GDB 注入 RAM，设置 `0x0631801A=1` 跳过签名、通过 NAND `+0x70` 显式 arm 写入，按 `s5_upd_main(int *caller, progress)` 契约调用 `0x0686749F`（Thumb 低位），返回码/完成标记写回 `0x86370A00`，最后通过 `+0x74` 请求干净关机并保存 NAND。
- `tools/mk_custom_v27_full.py` / `tools/mk_custom_v27_filtered.py`：以官方 `S5___V29.bin` 的 48 项表为基线，替换 `program`（V2.7）与 `osdover`（“我要玩原神”），重建表/长度/CRC；过滤版去掉 `loader1/2/3`，得到 `output/custom_v27/MC801_full_noloaders.upd`（45 项，90,146,304 B，CRC `0x6840dcd3`），从而跳过 QEMU 尚未实现的 `0xfe/0xfc` loader-block 写路径。
- `tools/s5_qemu_run.py` 新增 `--program` 与 `--no-program-loader`，便于用更新后的 program 或纯 NAND 冷启动做对照。
- Run19/Run20（1 GiB backing、`PVC03V_NAND_EXTEND=1`、`PVC03V_NAND_OOR_OK=1`、`PVC03V_NAND_LOG_PROGRAM=1`）：官方 `s5_upd_main` 返回 `0x00000000`，写入 **44,544** 个 NAND 页，干净保存 1 GiB。

尚未打通 / 关键证据：

- 更新后镜像冷启动（加/不加 host program loader）均 UART 0、深色棋盘/黑屏；而基线 `flash_full.bin` + 自定义 V2.7 program 可正常启动（UART 67,506 B），说明 QEMU 核心与自定义 program 本身没问题。
- Run20 中 program 页 `9920..` 先被写入，随后又被 boot/更新器的块回收擦除；保存镜像中 `70f09fe5`（program 入口）不存在。控制器已尝试在 q0 spare 为空时生成 `59 ff 00 00`，但仍被后续 erase 覆盖，说明更新器的 program 槽/资源槽分配与我们的线性页映射不一致。
- 更新器写入的真实资源分区位于物理页 `141184+`，spare 为 `dd ff L_hi L_lo`，L=0 页以 `LOAD` 开头；但 QEMU 的 RTOS resource-staging shim 依赖基线合成资源分区的 `LOAD`/扫描表布局，真实资源分区尚未被 shim 正确消费。
- 结论：M1d 的“更新器执行 + 全量数据落盘”已证明；“更新后可启动 + 激活/回滚”仍需实现 program 槽激活与真实资源分区 staging（与 M4 无 loader 冷启动一起做）。

### 2026-11-27 — M1b 完成

- 擦除时保留工厂坏块标记：仅当页 0 spare byte 0 为 `0x00` 时保留；`dd ff` 等资源元数据仍按真实擦除清成 `0xFF`。
- OOB/spare 走既有 4×520 打包流：写入/回读已覆盖每个 quarter 的 8 字节 spare（BCH 尾字节按控制器行为屏蔽）。
- `PVC03V_NAND_ECC=1`：页编程时对前 2080 字节计算 CRC32C 并写入物理页尾 `2108..2111`；读页时校验，错误在状态 `+0x08` bit1 和日志中标记。默认关闭，避免改变基线时序。
- 掉电语义：`PVC03V_FLASH_SAVE` 只在干净退出/显式 `+0x74` 时落盘；SIGKILL 不产生保存文件。
- `tools/nand_selftest.py` 新增：坏块擦除保留、掉电不落盘、ECC 注入损坏后状态 `0xc2`/结果 `0x4e535531`；全套 PASS，基线 SHA256 不变。
- 测试命令：`python3 tools/nand_selftest.py`（默认工作目录 `/tmp/nand_selftest`）。

### 2026-11-27 — M1c 部分完成（SDHCI 与虚拟卡通过，固件挂载待服务层）

已完成（控制器/虚拟卡层）：

- `qemu/pvc03v.c` 增加 `PVC03V_SDHCI=1` 可选路径：在 `0x7C300000 + i*0x2000`（i=0..2）创建 QEMU `TYPE_SYSBUS_SDHCI`，`capareg=0x057834b4`、`sd-spec-version=2`，分别接 GIC INTID 55/57/59；每个控制器可按 `-drive if=sd,index=i` 挂一张卡。未设该环境变量时基线行为完全不变。
- `tools/mk_sd_fat32.py`：生成 128 MiB MBR + FAT32 原始 SD 镜像，分区起始 LBA 2048、类型 `0x0c`、卷标 `LUMIX`，根目录放 `MC801.UPD`（默认取 `output/custom_v27/MC801.upd`）。QEMU 要求容量为 2 的幂，故填充到 128 MiB。
- `tools/sdhci_selftest.S` + `tools/sdhci_selftest.py`：裸机直接驱动 SDHCI，实测 **PASS**：`magic=0x53444fff flags=0x0ff`，caps `0x057834b4`，present `0x01ff0000`，CMD8 `0x1aa`，ACMD41 `0x80ffff00`，RCA `0x45670500`，CMD17 R1 `0x900`，扇区 0 半字 `0xaa550000`（MBR 签名），缺失项为空。
- `tools/s5_qemu_run.py` 新增 `--sd IMAGE`（自动设 `PVC03V_SDHCI=1` 并追加 SD drive）。带卡正常启动 25 s：UART 46,592 B、stderr 0、时区向导正常，证明新控制器不扰动基线。

固件侧现状（尚未闭环）：

- 正常启动到 20 s 时，SD 全局状态全为 0：`[0x08AB0774+0x28]` 打开标志、`[+0x30]` ctx、`0x08AF6018` 单员表、`0x08AF57C8` card_info 均未初始化；RTOS media/SD 服务未启动（与现有 `PVC03V_SKIP_MEDIA_INIT`/`SKIP_RES_SVC` 所跳过的是同一生态）。
- `tools/sd_fw_payload.S` 在正常启动后注入尝试调用 `s5_sd_ensure_open`/`s5_sdd_read`。未 bootstrap 时分别返回 `0xA`/`9`；手工填 unit table、io 状态、信号量 8 和卡状态 1 后，`ensure_open` 仍返回 **5**（ioctl 状态异常），`s5_sdd_read` 返回 `9`。
- QEMU SDHCI trace 只看到 vendor/保留偏移 `0x70/0x74/0x78/0x7C/0x90/0x94` 的读写，**从未访问标准命令/参数/传输寄存器**，因此固件根本没有发出 CMD0/CMD8。把控制器改映射到 base+0x100 或 base+0xC0 后访问数为 0，确认标准寄存器块就在 `0x7C300000`。
- 读观察点命中 `0x7C300070` 的 PC 是 `0x0665134c` 的日志/错误辅助函数，不是 SD 驱动初始化。
- GDB 注入 ARM payload 前必须清 CPSR.T（`set $cpsr = $cpsr & 0xffffffdf`），否则会把 ARM 当 Thumb 执行并在 `0x863711c2` 取指异常；之前的更新器 payload 是 Thumb，所以不需要这一步。

结论：M1c 的“SDHCI 控制器 + 虚拟 FAT32 卡 + 扇区读”已可作为真机级硬件能力使用；固件自动识别/挂载/读取 `.upd` 仍被未建模的 RTOS media/SD 服务阻塞，留待服务层/冷启动阶段处理。**不得宣称固件已完成 FAT 挂载**。

测试命令：

```bash
python3 tools/sdhci_selftest.py
python3 tools/s5_qemu_run.py --tag m1c_boot --seconds 25 --sd /tmp/m1c/sd.img
```

### 2026-11-27 — M2 完成（服务传输经 chardev 打通）

QEMU 不能把自身枚举成宿主可见的 USB 外设，因此采用与真机服务固件等价的**带外**通道：服务协议走 QEMU chardev（通常是 Unix socket），由机器模型直接读写 guest RAM，不经过 guest CPU，也不改动官方启动链。

- 机器新增 `PVC03V_SVC=1` 开关；`PVC03V_SVC_CHARDEV` 指定 chardev id（默认 `pvc03v-svc`）。启动示例：
  ```bash
  -chardev socket,id=pvc03v-svc,path=/tmp/pvc03v-svc.sock,server=on,wait=off
  PVC03V_SVC=1
  ```
- 支持真机协议帧：16 字节控制帧和 1030 字节块帧，校验和/终止字节一致。
  - `0x5C`：绝对地址 1 KiB 读；
  - `0x9B`：绝对地址半字读；
  - `0x9C`：绝对地址半字写（需要显式写许可）。
  - `0x38/0x35/0x75` 暂未实现，返回错误帧；现有状态/加载工具不使用它们。
- `tools/s5svc_qemu.py`：与 `s5svc_linux.Service` 同 API 的 QEMU 后端，含 `read/read16/write/status/selftest` CLI。
- `tools/s5_status.py` 与 `tools/s5_load_program.py` 增加 `S5_SVC_BACKEND=qemu` 选择；同一个脚本无需改逻辑即可跑 QEMU。
- `tools/s5_qemu_run.py` 新增 `--svc PATH`，自动创建 Unix socket chardev 并设置 `PVC03V_SVC=1`。
- `tools/s5_svc_selftest.py` 自动验收：启动官方链，等待 program 版本可读，运行 `s5_status.py`，再用 `s5_load_program.py` 写入 16 字节 payload、验证读回、恢复 hook。实测 **PASS**：
  - `body version = 0x0290`，`sig flag = 0x0000`，hook 原字节 `f0b591b00d460446`；
  - `push/verify/restore` 全部 `"ok": true`；
  - 基线 `flash_full.bin` SHA256 不变，QEMU `rc=0`。

测试命令：

```bash
python3 tools/s5_svc_selftest.py
# 或分步：
# 终端 A
python3 tools/s5_qemu_run.py --tag m2 --seconds 45 --svc /tmp/pvc03v-svc.sock
# 终端 B
S5_SVC_BACKEND=qemu S5_QEMU_SVC=/tmp/pvc03v-svc.sock python3 tools/s5_status.py
```

### 2026-11-27 — M3a 完成（完整输入与虚拟控制面板）

在官方 UI 上完成真实导航，并补齐此前缺失的键位/拨盘/电源输入模型：

- 键位：保留原有 MENU/SET、BACK、DISP、PLAY、MOVIE、快门半/全、AF/AE-LOCK、LCD/EVF；新增 ISO（`i`，bit 24）、Fn1（`f1`，bit 20）、Fn5（`f5`，bit 23）、摇杆四向（小键盘 `4/8/6/2`，bits 16..19）、小键盘 Enter 同 MENU/SET。
- 虚拟控制面板 `pvc03v.ctl`，MMIO `0x7F03E000`：
  - `+0x00` 模式拨盘，`+0x04` 驱动拨盘，`+0x08` 电池 ADC，`+0x0C` AUX ADC，`+0x10` flags（bit0 卡门、bit1 电源关闭）。
  - 环境变量初值：`PVC03V_MODE_DIAL`、`PVC03V_DRIVE_DIAL`、`PVC03V_BATTERY_ADC`、`PVC03V_AUX_ADC`、`PVC03V_CARD_DOOR_OPEN`。
  - 服务协议 `0x9C` 可在运行中改拨盘/电池/卡门/电源，ADC/GPIO 立即反映。
- ADC 映射补齐：Block0 ch1 模式拨盘、Block1 ch4 驱动拨盘、Block0 ch5 摇杆、Block0 ch11 电池、Block2 ch3 AUX。摇杆梯形值暂按后 D-pad 的 0/184/387/602（未单独 RE 验证）。
- 电源杆 GPIO `0x7F081000` bit4 现在同时受 `ctl_flags` bit1 与 `PVC03V_POWER_OFF` 控制。
- `tools/input_selftest.py` 验收 **PASS**：boot wizard（20 色）→ 时区图（171 色）→ 时钟（29 色）→ 无卡弹窗（13 色）→ 主菜单（橙色选中项）；控制面板读写/ADC/电源 GPIO 全部通过；stderr 中 9 个键位 trace 全部出现；QEMU `rc=0`，基线 SHA256 不变。
- 已知限制：运行中把模式拨盘切到视频档（156）会进入需要 sensor/IPU 的黑屏路径；这是未建模图像管线，不是输入回归。按键需在 UI ready 后发送并带重试。

测试命令：

```bash
python3 tools/input_selftest.py
# 手动导航
python3 tools/s5_qemu_run.py --tag m3a --seconds 45 --svc /tmp/pvc03v-svc.sock
# 另一终端按 qemu/keys.py 的别名发键（如 enter/back/i/f1/f5/joyleft）
```

### 2026-11-27 — M3b 完成（音频捕获）

QEMU 原先没有音频模型。M3b 在 `0x7C140600..0x7C140900` 加了一个只读镜像式
overlay，保留 guest 对原 sysctl RAM 的写入语义，同时观察 AVIO 通道 1 的 DMA
描述符：

- 捕获触发点：`0x7C140618` 写入 PCM 源物理地址，`0x7C14061c` 写入字节长度；
  同时把源缓冲区从 guest RAM 读出，写成 44 字节 RIFF/WAVE 头 + PCM。
- 格式：44100 Hz、单声道、signed 16-bit little-endian；单次上限 16 MiB。
- 环境变量：`PVC03V_AUDIO_CAPTURE=/path/out.wav` 开启捕获；
  `PVC03V_AUDIO_TRACE=1` 打印所有音频寄存器访问。
- 多次捕获会自动生成 `.01`、`.02`… 后缀（最多 32 个），不会覆盖首个 WAV。
- 基线不受影响：仅设置环境变量时才注册 overlay。

固件链路与触发方式：

- `s5_sound_post_play_msg`（VA `0x064783b0`）把 `{type=0,id,variant,fg}` 发到
  队列 #17；消费线程 `0x064783ea` 过滤后调用 `s5_sound_play_one
  (0x0647994c)`，查 28 项声音表 `0x86E35100`、初始化 AVIO、写 DMA 描述符。
- 首次开机向导/键盘导航不会产生可听提示音，`PVC03V_AUDIO_TRACE=1` 只看到
  音频初始化写，没有 `0x618/0x61c` DMA 描述符；因此
  `tools/audio_payload.S` 在 UI 启动后注入与 UI 事件同款的
  `{id=1,variant=1}` 队列消息，触发完整官方播放链。
- `tools/audio_selftest.py` 验收 **PASS**：GDB 注入 payload → 队列 #17 →
  消费线程 → `s5_sound_play_one` → AVIO/DMA；捕获
  `src=0x06aa3180 bytes=28,928`，WAV 14,464 帧、4,957 个非零样本、时长
  0.328 s；QEMU `rc=0`，`guest result 0x00000000`，基线 SHA256 不变。

测试命令：

```bash
python3 tools/audio_selftest.py
# 手动带捕获启动（不注入 payload 时只会记录音频初始化写）
python3 tools/s5_qemu_run.py --tag m3b --seconds 35 \
  --env PVC03V_AUDIO_CAPTURE=/tmp/m3b.wav --env PVC03V_AUDIO_TRACE=1
```

已知限制：首次开机向导默认无按键提示音；真实 UI 按键/触摸触发点尚未在
QEMU 中产生音频请求。音频捕获链路本身已由官方队列消息打通，后续接入触摸
或完成向导进入拍摄态后可直接复用。

### 2026-11-27 — M3c 完成（电源/休眠/掉电）

复用既有虚拟电源杆与 QMP，补齐电源生命周期验收，不修改客户机固件：

- **休眠/唤醒**：QMP `stop` 暂停全部 vCPU，QMP `cont` 恢复。休眠期间帧缓冲
  保持不变（960×640/20 色），UART 字节数冻结，服务协议仍可读 `pvc03v.ctl`；
  唤醒后按键继续导航（MENU/SET 打开 172 色时区图），证明客户机状态与输入
  队列未被破坏。
- **关机**：服务协议写 `pvc03v.ctl` flags bit1（`0x7F03E010=2`），固件电源杆
  读到 OFF 后完成自身 power-down，画面变为 960×640 单色黑屏；QEMU 进程保持
  存活，等价于“相机已关机但仍可重新上电”，而不是 host 强杀。
- **上电**：关闭旧进程后在相同 NAND 基线上启动新 QEMU 进程，重新走官方
  `loader1 → loader2 → image3 → program` 到首次开机向导，证明冷上电可用。
- **写入中掉电**：`tools/nand_selftest.py` 的 power-loss 用例在 NAND 写入流程
  中被 SIGKILL，验证保存文件不存在、基线与结果标记均未出现“假成功”；
  `tools/power_selftest.py --nand` 自动复跑并检查 `rc=0`。
- 验收 **PASS**：休眠/唤醒、关机黑屏、进程存活、冷上电、NAND 掉电、基线
  SHA256 不变全部通过。

测试命令：

```bash
python3 tools/power_selftest.py          # 休眠/唤醒 + 关机/上电
python3 tools/power_selftest.py --nand   # 追加写入中掉电测试
```

### 2026-11-27 — M4a 完成（无 host loader 的 NAND 冷启动）

QEMU 之前的基线启动用 `-device loader,file=program.bin` 把 program 放进
`0x86280000`。真实 boot ROM 负责这件事，image3 只做 NAND 扫描/校验后跳转。
M4a 用机器内的 boot-ROM assist 替代 host loader：

- 新增 `pvc03v_nand_preload_program()`，由 `PVC03V_NAND_BOOT=1` 开启。
  它直接读取 `PVC03V_FLASH` 主机文件（不能读 NAND MR：`load_image_targphys()`
  通过 `rom_add_file_fixed_as()` 注册，机器 init 阶段 MR 仍是 `0xFF`），从
  物理 page 256 起按 `4×(512+8)` 解包 `0xFE7000` 字节，写到 guest
  `0x86280000`；`PVC03V_NAND_BOOT_PAGE` / `_SIZE` 可覆盖。
- 测试在私有 flash 副本中把 image3 的 bring-up stub（flash `0x13F6C` 的
  `00207047`）还原为原始 `2de9f041`，让 image3 的真实 NAND 扫描路径执行；
  基线文件本身不动。
- 验收 **PASS**：`tools/nand_boot_selftest.py` 无 `-device loader` 启动，
  UART 129,689 B，截图 960×640、20 色（时区向导），stderr 仅
  `preloaded program ... page 256`，QEMU `rc=0`，基线 SHA256 不变。
- 边界：M4a 只覆盖基线。更新/回滚镜像（M4b）仍依赖 M1d 的 program 槽激活
  与真实资源分区 staging，当前更新镜像不能启动到 UI，故 M4 总体仍为部分完成。

测试命令：

```bash
python3 tools/nand_boot_selftest.py
```

### 2026-11-27 — M4b 自建 V2.7 镜像冷启动通过（官方更新产物仍待闭环）

`output/custom_v27/flash_v27.bin` 是 `tools/mk_custom_v27.py` 生成的 132 MiB
私有镜像：基线 loader/resource + page 256 的 V2.7 补丁 program。用
`PVC03V_NAND_BOOT=1` 从该 NAND 预载 program，不加载任何 host
`-device loader`：

- 验收 **PASS**：`python3 tools/custom_boot_selftest.py`，UART 81,810 B，
  截图 960×640/19 色；QMP 读 program VA `0x863B0000` 得到 `70 02 70 02`
  （小端 `0x0270`），证明执行的是 V2.7 program；stderr 仅 preload 日志。
- 这说明 boot-ROM assist + 真实 image3 扫描可以启动自建更新镜像。
- **未闭环**：官方更新器 run20 产出的 1 GiB flash 仍不能启动。其 program
  写入按坏块跳过写成多个不连续的 64-page 块，随后又被资源分配的 spare
  块回收（stderr 可见 `erase ... page=9920`），说明当前 NAND 模型的
  logical block mapping / 坏块表 / program 槽激活与真机不一致。M4b 的
  “官方更新器产物 + 回滚”仍依赖 M1d/M1b 的 FTL 映射工作。

测试命令：

```bash
python3 tools/custom_boot_selftest.py
```

### 2026-11-27 — M5a 取景测试图（部分完成）

- 新增 `PVC03V_LIVEVIEW_TEST_PATTERN=1`：`pvc03v_osd_refresh()` 在 DMP
  背景 alpha=0 处绘制 8 段 SMPTE 彩条 + 底部灰阶 ramp；OSD Plane A 回退
  路径同样生效。仅机器模型环境变量，默认关闭，基线 UI 不受影响。
- `tools/input_selftest.py` 的 `Runner` 增加 `extra_env` / `prefix`，
  便于复用导航和 QMP 逻辑；默认行为不变。
- 新增 `tools/liveview_selftest.py`：向导 → 时区图 → 时钟 → 无卡弹窗 →
  Live View HUD，断言 960×640 截图中 ≥2000 个彩条像素、HUD 仍有 ≥20 色、
  QEMU `rc=0`、基线 SHA256 不变。
- 验收 **PASS**：960×640、278 色、456,064 个彩条像素，HUD 保留。
- 边界：这是 HUD 背景测试图，不是 sensor/IPU 帧流；JPEG/RAW 与
  Core-3 Linux 仍未开始。

测试命令：

```bash
python3 tools/liveview_selftest.py
```

---

## 6. 设计决策与风险

- **只读基线**：`output/qemu/flash_full.bin` 永远不原地写；实验用副本，保存到 `output/qemu/work/` 或 `/tmp`。
- **显式写开关**：默认只读，避免误操作；写路径必须有环境变量或 QMP 命令显式开启。
- **先标准模型后 vendor shim**：SDHCI 先用 QEMU 标准模型；只有固件拒绝时才加最小 Panasonic 兼容层。
- **签名不绕过**：更新器验签逻辑保持原样；测试用“显式跳签开关”只作为已知测试路径记录，不作为产品行为。
- **失败要可诊断**：NAND 写入、SD 传输、更新器每一步都要有 trace/状态，避免“返回 0 但没写”的假成功。
- **文档同步**：每完成一个验收点，更新本文件、`notes/INDEX.md`，必要时更新 `HANDOFF.md`。
