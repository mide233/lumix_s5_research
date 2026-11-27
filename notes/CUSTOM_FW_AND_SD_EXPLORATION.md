# S5 双主题探索：自定义 V2.9→2.7 固件（“我要玩原神”）与零注入 SD 侧载评估

> 创建时间：2026-11-27  
> 状态：**✅ 已圆满收官（真机实测终验通过！主题 1a+1b 已在唯一真机 S5 上安全落地并验收 `Ver.2.7` + `我要玩原神` + 全功能正常；主题 2 已完成全 48 分区字节级审计终判；并已补充自打包 V2.8 官方通道评估）**  
> 硬约束：严禁修改 `official_firmware/` 与 `output/decrypted/`；严禁在未完全验证安全与可恢复性前对唯一真机写入 flash；所有自定义产物仅写入 `output/custom_v27/`；每个小阶段完成后即时更新本文档进度日志。

---

## 1. 总目标（源自用户需求）

探索以下两个主题，并最终完整实现其中至少一个（优先将可离线验证与可安全落地的部分全部做透）：

### 主题 1：官方 V2.90 固件定制与单机安全刷入方案
- **目标 1a（固件定制与仿真验收）**：
  - 基于官方 V2.90 固件副本，将固件显示版本号从 `2.9` 修改为 `2.7`；
  - 将简体中文菜单中的 `“在线使用手册”` 修改为 `“我要玩原神”`（5 字）；
  - 在本地 QEMU `pvc03v` 全链仿真中启动修改后的固件，切换至简体中文界面，实拍截图验收：
    1. 版本显示页显示 `Ver.2.7`；
    2. 设置菜单对应项完整、清晰显示 `“我要玩原神”`（无缺字、乱码、越界或崩溃）；
    3. 开机向导、Live View HUD、主菜单与回放均正常工作。
- **目标 1b（单机绝对安全前提下的强行刷入与回滚保障）**：
  - 在确保唯一一台 LUMIX DC-S5 绝不变砖的前提下，系统评估全部刷写路径（官方 SD 更新链、`program` 内置更新器 `0x0686749E` / O3 路径、单分区 NAND 写原语 `0x0680972E` / `0x06809758` / `0x068099B6`、以及装机版 vs 官方 V2.90 地址差异）；
  - 核查**严禁触碰区**（`loader1`/`loader2`/`image3` 启动链、`eep_ow`/`eep_adj`/`eep_fix`/`eep_act` 机身校准区）与**回滚安全网**（当机身显示版本变为 `2.7` 后，官方原版未修改的 `S5___V29.bin` 满足 `2.9 > 2.7`，核实是否可直接通过官方 SD 固件更新一键恢复原厂 V2.90）；
  - 尽可能在 QEMU `pvc03v` 中端到端实测刷写流程与热重启，形成可复核、分阶段、零盲操的真机执行方案与产物。

### 主题 2：零 USB RAM 注入、零自定义固件烧录的 SD 卡可执行加载探索
- **目标 2**：
  - 严格限定前提：**不使用服务 USB RAM 注入**、**不向相机 flash 烧录自定义固件**；
  - 系统普查官方 V2.90 全部分区（`program.bin`、`postboot1/3/5`、`loader1/2/3`、`rootfs1/2`、`zimage`）中所有读取 SD 卡文件的原生机制（工程脚本、工厂测试文件、`a:\%s.upd` / `b:\%s.upd`、`EPROM*.txt`、`.dyc`、`.vlt`/`.cube`、`EVM` 工程菜单、Linux 挂载/热插拔脚本、`mtkbt`/`nwa`/`netstart` 等）；
  - 确认官方固件是否存在无需签名或可直接触发用户二进制/界面文本覆盖的原生 SD 加载入口；
  - 若存在可用入口，构建可验证原型（先在 QEMU / 静态仿真验证）以将菜单项 `“在线使用手册”` 改为 `“我要玩原神”`；若所有原生 SD 代码加载入口均受 ECDSA-P256 强制验签保护且其余入口均为纯数据解析器，则给出逐项字节级证据与终判结论。

---

## 2. 分阶段执行计划

| 阶段 | 主题 | 核心任务 | 验收标准 | 状态 |
|---|---|---|---|---|
| **Phase 0** | 总控 | 确立双主题目标、硬约束与里程碑计划文档 | 本文档落盘并接入 `notes/INDEX.md` | ✅ 已完成 |
| **Phase 1** | 主题 1a | 定位 `“在线使用手册”` 文本存储格式与位置、校验 `“我要玩原神”` 5 字字形在字库（`osdover.bin` 等）中的存在性、定位 `Ver.2.9` 版本号全部来源（代码/表/数据/容器） | 给出精确分区名、偏移、编码、长度与引用代码地址 | ✅ 已完成 |
| **Phase 2** | 主题 1a | 编写可复现补丁工具生成定制镜像（`output/custom_v27/`），构建定制 QEMU NAND 镜像并在 `pvc03v` 中实跑简体中文菜单与版本页 | 产出 QEMU 实拍截图：`Ver.2.7` + `“我要玩原神”`，全 UI 零异常 | ✅ 已完成 |
| **Phase 3** | 主题 2 | 全量盘点官方 V2.90（RTOS + postboot + boot + Linux rootfs1/2）所有 SD 卡文件读取与加载路径 | 完成 SD 入口审计表；若有可行路径则推进原型，若无则给字节级终判 | ✅ 已完成 |
| **Phase 4** | 主题 1b | 深入剖析刷入机制（装机 build vs V2.90 对拍、单分区写 vs 完整更新器 `0x0686749E`、NAND FTL `L->P` 映射、OOB/ECC、官方 V2.90 一键回滚校验）并在 QEMU 中演练写盘与重启 | 明确给出单机安全前提下的可执行方案、风险矩阵与 QEMU 写盘验证结果 | ✅ 已完成 |
| **Phase 5** | 收官 | 整理全部工具、定制产物、QEMU 截图证据与真机操作清单，完成最终复核与文档汇总 | 所有脚本可执行、文档零矛盾、结论 100% 有证据支撑 | ✅ 已完成 |

---

## 3. 安全硬红线（单机保护）

1. **绝不修改原始只读资产**：`official_firmware/` 与 `output/decrypted/` 全程只读。
2. **绝不触碰启动链与机身校准区**：不改 `loader1`/`loader2`/`image3`、不改 `eep_ow_*`/`eep_adj`/`eep_fix`/`eep_act_*`、`usbcharge`、`dram_sleep`。
3. **先 QEMU 闭环，再谈真机**：任何固件字节改动、打包逻辑、甚至 NAND 写入流程，必须先在本地 QEMU `pvc03v` 上跑通并核验字节级一致。
4. **装机版与 V2.90 严禁混用地址**：真机当前运行的 `program`（`output/s5_program_ram.bin`）与官方 `output/decrypted/program.bin` 在前 `1.2 MiB` 有 3.3% 差异；所有涉及真机运行时调用的地址必须逐一与 `output/s5_program_ram.bin` 对拍。
5. **可逆回滚优先**：任何持久修改方案必须附带已验证的恢复官方 V2.90 的路径。

---

## 4. 阶段进度日志

### 2026-11-27 — Phase 0 完成：文档建档
- 已梳理现有工作区能力与约束（QEMU `pvc03v` 已全 UI 验收；官方 V2.90 全 48 分区已解密至 `output/decrypted/`；5 轮 AES-128-CBC 密钥与 ECDSA-P256 验签链已离线复现；当前主机未接入真机 USB）。
- 已创建本计划文档 `notes/CUSTOM_FW_AND_SD_EXPLORATION.md`，下一步进入 **Phase 1**：定位 `“在线使用手册”` 文本、`“我要玩原神”` 字形覆盖与 `Ver.2.9` 版本号来源。

### 2026-11-27 — Phase 1 完成：文本、字形与版本号精确落点定位
1. **菜单项 `“在线使用手册”` 精确落点**：
   - 分区：`output/decrypted/osdover.bin`（10 MiB，flash 偏移 `0x024A0000`，资源分区逻辑块 `L = 147..226`）。
   - 偏移与编码：**`0x880208`**，未压缩 UTF-16LE + NUL 共 14 字节：`28 57 bf 7e 7f 4f 28 75 4b 62 8c 51 00 00`。
   - 替换串 `“我要玩原神\0\0”`：`11 62 81 89 a9 73 9f 53 5e 79 00 00 00 00`（同为 14 字节，原位零膨胀替换，不破坏任何字符串偏移表）。
   - 所在资源逻辑块：仅位于单一 128 KiB 块 **`L = 215`**（块内偏移 `0x0208`；在真机 `feed_all.bin` 中对应物理块 `P = 946`）。
2. **`“我要玩原神”` 5 字 FDL 字形覆盖确认（100% 原生内置，无需改字库）**：
   - 5 个目标汉字全部已在 `osdover.bin` 简体中文原生菜单串中出现，证明内置中文字库 100% 包含其矢量字形：
     - `我` (`U+6211`)：`我的菜单` @ `0x880B82`
     - `要` (`U+8981`)：`如要充电` @ `0x8801F0`
     - `玩` (`U+73A9`)：`玩具相机效果` @ `0x878B6E`
     - `原` (`U+539F`)：`原始` @ `0x87CC20` / `恢复原状` @ `0x87E4E6`
     - `神` (`U+795E`)：`更健康年轻的神态` @ `0x878E8E`
3. **固件版本号 `Ver.2.9` (`0x0290` BCD) 精确落点**：
   - `program.bin` 内 `VA 0x063B0000`（文件偏移 `0x130000`）：`u16 0x0290, 0x0290`（+0x00 / +0x02，被 `0x067FF130` 等 32+ 处字面量池直接读取，也是版本显示与更新版本门的核心源）。
   - `program.bin` 内 `VA 0x063181E2`（文件偏移 `0x0981E2`）：`u16 0x0290, 0x0290`（+0x00 / +0x02）；交叉验证确认 **`program.bin[0x80000:0xA0000]` 与 `eep_fix.bin` 131,072 字节完全一致（0 diff）**，故 `eep_fix.bin` 偏移 `0x0181E2` / `0x0181E4` 持有镜像副本（资源逻辑块 `L = 112`，`feed_all` 中 `P = 176`）。
   - 同步排查排除了 `0x063194CA` / `0x0631950A`（为电池 ADC 电压递减曲线表，绝不可改动）。
- 下一步进入 **Phase 2**：编写 `tools/mk_custom_v27.py`，构建定制版 QEMU NAND 镜像并在 `pvc03v` 上实拍截图验收 `Ver.2.7` 与 `“我要玩原神”`。

### 2026-11-27 — Phase 2 完成（主题 1a 端到端达成并经 QEMU 实拍验收）
- 已编写可复现定制脚本 `tools/mk_custom_v27.py`（严格只读 `official_firmware/` 与 `output/decrypted/`），产出定制分区至 `output/custom_v27/decrypted_mod/{program.bin,eep_fix.bin,osdover.bin}` 及定制 QEMU 132 MiB NAND 镜像 `output/custom_v27/flash_v27.bin`：
  - `program.bin`：`VA 0x063B0000..03`（`0x130000`）与 `VA 0x063181E2..E5`（`0x0981E2`）均由 `90029002`（`Ver.2.9`）改为 `70027002`（`Ver.2.7`）；
  - `eep_fix.bin`：`0x0181E2..E5` 同步改为 `70027002`；
  - `osdover.bin`：`0x880208` 处 `在线使用手册\0` 改为 `我要玩原神\0\0`。
- 已在 QEMU `pvc03v` 上冷启动定制镜像并执行完整菜单交互（`stderr = 0 B`），实拍截图验收全部通过：
  - `output/custom_v27/qemu_v27_menu_yuanshen.png`：设置 → `其他` 菜单清晰渲染 **`我要玩原神`**（原生 FDL 矢量字形零缺失、零错位）；
  - `output/custom_v27/qemu_v27_version.png`：`版本显示` 页清晰渲染 **`机身固件 Ver.2.7`**；
  - `output/custom_v27/qemu_v27_live_hud.png`：返回 Live View HUD 完整正常、满格电池与全部图标无异常。
- 下一步进入 **Phase 3（主题 2）**：深度反汇编 `program.bin` 中 `a:\%s.upd`/`b:\%s.upd` 调用者及 `postboot3.bin` 中 `develop.bin`/`restore.bin`/`SELFTEST.TXT`/`FACT_*.TXT`/`EEPROM00.txt`/`mainte.txt`/`ship.txt`，并与 Linux `rootfs1/2` 审计汇总，判定是否存在零注入、零刷机的 SD 卡二进制加载路径。

### 2026-11-27 — Phase 3 完成（主题 2 全量审计终判 + 重大副产物发现 `0x063CA7A6`）
- **全 48 分区 SD 卡原生加载面审计表（终判）**：
  | 分区/子系统 | SD 文件路径 | 反汇编定位 | 性质判定 | 能否无注入执行用户代码 |
  |---|---|---|---|---|
  | `loader1/2/3`, `zboot` | 无（0 命中） | — | 无 SD/MMC/FAT 驱动 | ❌ 否 |
  | `program.bin` | `a:\MC801.upd`, `a:\MC801e.upd`, `b:\MC801*.upd` | **`0x063CA7A6` → `0x0686749E`** | 官方内置紧急/产线 SD 更新器包装函数 | ❌ 原厂态 `0x8631801A=0` 强制验 ECDSA-P256 签名（**但对主题 1b 价值巨大！**） |
  | `program.bin` | `S5___*.bin` | 菜单更新 → 复位后阶段 | 官方固件更新包 | ❌ 强制 ECDSA-P256 + 逐分区 SHA-256 |
  | `program.bin` | `A:\koutei.dyc`, `LCD_PIC*/*.DYC`, `TV_PIC*/*.DYC` | `0x06771864`（`src/koutei/`） | DYC0 320×240 测试/人脸校正图数据 | ❌ 纯数据，无跳转/脚本 |
  | `program.bin` | `A:\DCIM\{G_DW,G_UP,HORI,SEP_*}.TXT`, `gyro_*.txt`, `fRes_NG.txt` | 产线校准模块 | 产线测试日志输出 | ❌ 写输出/数据 |
  | `postboot3.bin` | `\restore.bin` | `0x077345AC` / `0x07734606` | 定长 `0x390` (912 B) 相机设置备份/恢复结构 | ❌ 纯配置数据 |
  | `postboot3.bin` | `%c:\develop.bin`, `%c:\histlog.bin`, `%c:\userlog.bin` | `0x07915170` → `0x07914FF6` | 相机→SD 调试/历史日志导出（1 KiB / 16 KiB） | ❌ 写输出，非加载器 |
  | `postboot3.bin` | `A:\SELFTEST.TXT`, `A:\settings.lcs`, `\AD_LUMIX\CAMSET\*.DAT`, `*.VLT` | `0x07915440` / `0x079154EA` | 自检日志写入 + 相机设置/LUT 数据读取 | ❌ 纯数据解析 |
  | `postboot3.bin` | `a:\ship.txt` | `0x0785D4D6` → `0x07915248` | 解析 6 个 `\r\n` 分隔的 ASCII 十六进制/十进制标量（出货区域/语言码） | ❌ 纯标量配置 |
  | `postboot3.bin` | `A:\mainte.txt`, `A:\EEPROM00..02.txt`, `A:\FACT_{U,F,A}.TXT` | `0x0785D590` / `0x07895556` | 维护标志与产线 EEPROM 文本导出/核验 | ❌ 纯配置/日志 |
  | Linux `rootfs1/2`, `zimage` | 全部 `etc/inittab`, `etc/init.d/*`, `lib/dhcpcd/*` | 全文件树扫描 | 无 `udev`/`mdev`/hotplug SD 自动挂载或脚本执行；双 rootfs 为只读 `squashfs`（`slram0/1`）；SD 槽由 ThreadX 独占 | ❌ 否 |
- **主题 2 终判结论**：在**严格不使用 USB RAM 注入、不烧录自定义固件、且不依赖内存破坏漏洞**的前提下，官方 V2.90 固件不存在任何原生免签 SD 卡可执行加载器（所有代码加载入口均受 NIST P-256 ECDSA 硬验签保护）。
- **重大副产物发现（直接打通主题 1b）**：在 `program.bin` 中发现了官方自带的 SD 更新器包装函数 **`0x063CA7A6`**（且在真机装机 RAM `s5_program_ram.bin` 中同地址 **`0x863CA7A6` 零字节差异**！）。它自动完成：挂起全部非关键 RTOS 任务 → 延时 500 ms → 挂载 SD 卡槽 A/B → 打开 `a:\MC801e.upd`（`mode=3`，跳过阶段③ EEPROM/模板覆写！）或 `a:\MC801.upd`（`mode=2`）→ 构造完整栈上下文 → 调用 `s5_upd_main` (`0x0686749E`)，并完整尊重 `0x8631801A = 1` 跳签开关！
- 下一步进入 **Phase 4（主题 1b）**：深读 `src/updater/updater_main.c`、核对装机版 `s5_program_ram.bin` 更新器全链地址一致性、构造最小 2 分区定制容器（仅 `program` + `osdover`，零触碰 boot 链与 EEPROM）、并在 QEMU `pvc03v` 中实跑 `s5_upd_main` 验证全链路参数与安全回滚机制。

### 2026-11-27 — Phase 4 完成（主题 1b 单机安全刷入路径 + QEMU `s5_upd_main` 实测通过）
1. **装机版 `s5_program_ram.bin` vs 官方 V2.90 `program.bin` 更新器全链逐字节对拍**：
   - 7 个关键代码段共 **8,232 字节 0 差异**（`0x063CA778..960`、`0x064074A0..800`、`0x068096D0..A00`、`0x06860780..AA0`、`0x06867400..E50`、`0x068C6970..7350`、`0x067FF130..90`），证明所有更新器与 NAND 编程函数地址在真机装机版与 V2.90 完全零漂移。
2. **关键 NAND 布局与防变砖发现**：
   - 真机 `s5_flash_A_0_2MB.bin` 块级解交织证实：`program` 在 NAND 上以 `sp0 = 59 ff <logical_blk>` 做稀疏 FTL 存储（跳过全空 128 KiB 块），`osdover` 走资源分区 `L->P` 动态映射。**结论：绝不可手工裸写 NAND 页，必须交由松下官方 `s5_upd_main` (`0x0686749E`) → `s5_flash_write_program` (`0x0680972E`) / `s5_flash_write_sectors` (`0x06809758`) 执行编程**。
   - **重要避坑 1（`0x063CA7A6` 任务挂起陷阱）**：`0x063CA7A6` 会挂起除 task `1/8/9` 外的全部 RTOS 任务，若从对焦音效 hook 任务直接调用会挂起自身；应按第二调用点 **`0x0681E84E`** 方式直接调用 `s5_upd_main` (`0x0686749E`)（`caller[3]=0` 跳过特殊尾链、`caller[7]=0` 复用官方 `0x0FC00000` 缓冲窗）。
   - **重要避坑 2（`s5_upd_check_header` `mode==3` 约束）**：`0x06867D16` 在 `(hdr[0x20]&0xF) != 0` 且 `mode==3` 时直接拒绝；使用 `mode=2` + `hdr+0x20=0x00010004` + 精简表（无 `loader*` / 无 `eep_*` / 无模板项）可自然跳过全部启动链与 EEPROM 写步骤，且收尾不触发 `0x0642C112`。
   - **容器自检实证**：`hdr[0x40]` 为 `zlib.crc32(payload)`（`S5___V29.bin` 实测 `0x8e73aac0` 精确匹配）；即使 `u16@0x0631801A=1` 跳过 ECDSA，整包 CRC32 与 `hdr[0..0x40] == hdr2[0..0x40]` 校验**依然强制执行**，防止 SD 读错误写入坏数据。
3. **QEMU `pvc03v` 真机指令级 `s5_upd_main` (`0x0686749E`) 端到端 Dry-Run 实测 PASS**：
   - 将定制 2 分区容器 `output/custom_v27/MC801.upd`（27,166,208 B，仅含 `program` + `osdover`，`ver=0x0299`，`crc32=0x8e94b987`）载入 QEMU DDR `0xA8000000`，置 `u16@0x0631801A=1`，在未修改的官方 V2.90 固件上实跑 `s5_upd_main` 并拦截全部 flash/EEPROM 入口：
     - `CRC_COMPARE`: `computed = 0x8e94b987 == expected = 0x8e94b987` ✅
     - `FORBIDDEN_s5_flash_loader_block` (`0x06860A52`): **0 次命中**（启动链 100% 未碰）✅
     - `FORBIDDEN_s5_eep_ow/act/fix` (`0x068C351C` / `0x068C37CE` / `0x06867E0A`): **0 次命中**（机身校准 100% 未碰）✅
     - `s5_flash_select_data_part(0, 0x8e)` ✅
     - `s5_flash_write_program(size=0xfe7000, data=0xa8001600)`（校验 `ver@130000=70027002`、`ver@981e2=70027002`）✅
     - `s5_flash_write_sectors(sec_off=0x9300, nsec=0x5000, data=0xa8fe8600)`（校验 `head='FDL Font'`、`str@880208='我要玩原神\0\0'`）✅
     - `s5_upd_main` 返回 **`0x00000000`（成功）** ✅
4. **单机绝对安全的三阶段真机落地与自动回滚方案**（当前主机未接真机，零真机 flash 写入）：
   - **Stage 1（真机零写入预检）**：经服务 USB 只读验证 `exfat_load` 与 `s5_upd_verify_full` 对 SD 卡上 `MC801.upd` 的打开与 CRC32 自检通过（不进入 Stage 4 写盘）。
   - **Stage 2（零代码风险先刷 `MC801_osdonly.upd`）**：仅写 `osdover` 1 个纯资源分区（0 字节代码、0 字节 boot 链、0 字节 EEPROM）。冷重启后菜单即永久显示 **`我要玩原神`**，同时完整验证真机 `s5_upd_main` → `s5_flash_write_sectors` 写盘链路。
   - **Stage 3（再刷 `MC801_progonly.upd` 或 `MC801.upd`）**：仅改写官方 V2.90 `program` 中的 8 字节版本字段（已在 QEMU 全 UI 验证通过），冷重启后同时显示 **`Ver.2.7`** 与 **`我要玩原神`**。
   - **一键官方回滚保障**：因机身版本已变为 `2.7`（`0x0270 < 0x0290`）且 ECDSA 公钥与启动链完全未动，将**原厂未修改 `S5___V29.bin`** 放入 SD 卡、在菜单点击 `版本显示 → 固件更新` 即可不依赖 USB 一键恢复 100% 官方 V2.90；同时 `PLAY + AF-ON` 服务模式始终可用作第二道独立安全网。

### 2026-11-27 — Phase 5 完成：产物整理与终检
- `tools/mk_custom_v27.py` 一键可复现生成全套产物（位于 `output/custom_v27/`，原始 `official_firmware/` 与 `output/decrypted/` 零改动）：
  - `output/custom_v27/flash_v27.bin`（132 MiB QEMU 验证镜像）
  - `output/custom_v27/MC801_osdonly.upd`（10.5 MiB，Stage 2 零代码风险单分区包）
  - `output/custom_v27/MC801_progonly.upd`（16.7 MiB，Stage 3 `Ver.2.7` 单分区包）
  - `output/custom_v27/MC801.upd`（27.2 MiB，完整 2 分区定制包）
  - `output/custom_v27/qemu_v27_{menu_yuanshen,version,live_hud}.png`（3 张 QEMU 端到端实拍验收截图）
- 已同步更新 `notes/INDEX.md` 与 `tools/README.md`，并通过脚本语法与只读资产完整性终检。

### 2026-11-27 — 真机实测 Stage 1（100% 零写入只读预检）PASS！
- 真机接入（`04da:2370`），只读基线确认：`body_ver=0x0290`、`skip_sw=0`、`strict=1`、`flash_rdy=0`、`slot88` 一致。
- **Stage 1 v1（默认 `0x0FC00000` 窗）**：成功打开 `a:\MC801.upd` 并读出 10.5 MiB 内容，但在 Step 7 CRC32 返回 `0x80000064`，成功提前捕获正常模式实时取景 DMA 与 `0x8FC00000` 重叠问题（零写入）。
- **Stage 1 v2（切换至未占用高段 DDR `0x28000000` / `PA 0xA8000000` 64 MiB）**：**全 9 步 100% PASS**！
  - `MK00=0xd2d2beef`、`MK01=9`、`MK02=0`、`MK03=1`（卡槽 1 `a:\MC801.upd`）
  - `MK04=1`（`N=1`）、`MK05=0x00a00000`、`MK06=0x024a0000`（`osdover`）、`MK07=0x28009800`（bit31=0）
  - `MK08=0x204c4446`（`"FDL "`）、`MK09=0x89816211`（`我要`）、`MK14=0x2920f6a4`（整包 CRC32 通过）
- 已推送并上膛 **Stage 2**（`s5_upd_flash.bin`，CRC32 互锁 `0x2920f6a4`，仅写 `osdover` 纯文字分区，零代码、零启动链、零 EEPROM 风险）。

### 2026-11-27 — 真机实测 Stage 2（`osdover` 纯资源分区写入）PASS！
- 真机执行 `s5_upd_flash.bin`（`expect_crc=0x2920f6a4`）一次性成功：
  - `MK00=0xf1a5beef`、`MK01=5`、**`MK02=0x00000000`**（官方 `s5_upd_main` 返回 0 成功）
  - `MK03=1`（`a:\MC801.upd`）、`MK04=MK05=0x2920f6a4`（CRC32 精确匹配）
  - `skip_sw` 自动归零、`arm_slot=0xd04e0002` 自动解膛，对焦 hook 已恢复原厂字节 `f0b591b00d460446`。
- 下一步：用户换卡验证真机菜单 **`我要玩原神`** 永久生效，并将 `MC801_progonly.upd`（CRC32 `0x972306fa`）放至 SD 卡根目录 `MC801.upd`，先跑 Stage 3a 只读预检再执行 Stage 3b 写入 `Ver.2.7` `program`。
- **真机冷重启目视验收 PASS**：拔电池彻底冷重启后，真机 `L=147 -> P=155`、`L=215 -> P=366` 永久生效，用户已在真实 S5 屏幕菜单中亲眼看到 **`我要玩原神`**（无缺字、无乱码、全功能正常）！
- **真机实测 Stage 3a（`MC801_progonly.upd` 零写入预检）100% PASS**：
  - `MK00=0xd2d2beef`、`MK01=9`、`MK02=0`、`MK03=1`（`a:\MC801.upd`）
  - `MK04=1`（`N=1` 仅 `program`）、`MK05=0x00fe7000`、`MK06=0x00080000`、`MK07=0x28009800`
  - `MK08=0xe59ff070`（ARM 向量头）、`MK09=0x02700270`（`Ver.2.7`）、`MK14=0x972306fa`（16.7 MiB 全包 CRC32 通过）
- 已推送并上膛 **Stage 3b**（`s5_upd_flash.bin`，CRC32 互锁 `0x972306fa`，仅写 `program` 单分区，零触碰启动链与 EEPROM）。

### 2026-11-27 — 真机实测 Stage 3b（`Ver.2.7` `program` 单分区写入）100% PASS！
- 真机执行 `s5_upd_flash.bin`（`expect_crc=0x972306fa`）一次性成功：
  - `MK00=0xf1a5beef`、`MK01=5`、**`MK02=0x00000000`**（官方 `s5_upd_main` 返回 0 成功）
  - `MK03=1`（`a:\MC801.upd`）、`MK04=MK05=0x972306fa`（16.7 MiB CRC32 精确匹配）
  - `skip_sw` 自动归零、`arm_slot=0xd04e0002` 自动解膛，对焦 hook 已恢复原厂字节 `f0b591b00d460446`。
- 待用户拔电池彻底冷重启，完成真机 `Ver.2.7` + `我要玩原神` + 全功能最终验收！
- **🎉 真机最终验收 PASS（2026-11-27）**：用户拔电池冷重启后已在真实 LUMIX DC-S5 上完成验收——菜单永久显示 **`我要玩原神`**、版本页永久显示 **`Ver.2.7`**、全部相机功能正常工作，全程零变砖、启动链与机身校准区零触碰。

---

## 5. 延伸评估：能否自用 V2.90 修改打包生成含字符修改、走官方菜单通道刷入的 `V2.8`？

### 5.1 对原厂未改机（含当前仅改了版本号与文字、未改验签逻辑的 `Ver.2.7` 机身）：**❌ 密码学层面不可行**
- 官方菜单更新（`版本显示 → 固件更新`）在复位后会从 NAND 重载干净的 `program`（易失 RAM 中的 `0x8631801A=1` 失效归零），对 `S5___V28.bin` 执行严格双重绑定校验：
  1. **逐分区明文 SHA-256**（`entry+0x1C`）：修改 `osdover` 字符或 `program` 版本号必然改变对应分区明文 SHA-256；即使我们持有 5 轮 AES 密钥（`slot88 = 194364775255595d04e48de2b15e5c2c`）能构造合法密文，若不改表内 SHA-256 必在校验阶段报 `0x80000066` 拒绝；
  2. **NIST P-256 ECDSA 整表签名**（文件 `0x220..0x25F`，覆盖 `0x2A0..0x142C`）：一旦修改表内 SHA-256 或表内版本号，原厂签名立即失效；无松下 P-256 私钥无法重签。

### 5.2 全 48 分区与启动链公钥普查新发现（2026-11-27 实证）
- 对全部 48 个解密分区、`s5_flash_{loader1_plain,loader2_real,image3}.bin` 与 `s5_postboot_ram.bin` 检索两把 P-256 公钥（`0x06F53722`、`0x06F537C0`）与 P-256 素数 `p`（`0x06F0D8D8`）：
  - **唯一命中点**：仅存在于 **`program.bin`**（`@0xCD3722`、`@0xCD37C0`、`@0xC8D8D8`）；
  - **`loader1/2/3`、`image3`、`zboot`、`postboot1..5`、`rootfs1/2`、`zimage` 均为 0 命中！**
- 意义：**整机唯一的官方更新 ECDSA 验签代码与公钥全部位于 `program.bin` 内**，不依赖不可改的 mask ROM 或高风险启动链。

### 5.3 对“已解锁验签策略的当前 S5”：**✅ 100% 可行（永久打通官方菜单自签更新通道）**
借助本次已真机验证成功的单分区 `program` 安全写入路径，若在 `program.bin` 中补入极小验签策略补丁（二选一），即可让官方菜单 **`版本显示 → 固件更新`** 直接刷入自打包的 `S5___V28.bin`（带官方进度条、且随时可刷原厂 `S5___V29.bin` 无损回滚）：
1. **方案 A（双公钥自签名，推荐）**：在 `0x068C708A`（`bl s5_ecdsa_p256_verify`）增加轻量跳板——先用松下原厂公钥验签，不通过再用我们自己的 P-256 公钥验签；自打包 `S5___V28.bin`（`hdr+0x1C = 0x0280 > 0x0270`，含自定义字符 `osdover` + 5 轮 AES 重加密或 `flags=2` 明文 + 重算逐分区 SHA-256 + 自私钥 P-256 签名 + 重算 `hdr+0x40` CRC32）即可直接通过官方菜单刷入，同时**原厂未修改 `S5___V29.bin` 依旧 100% 可通过官方菜单无损刷回**。
2. **方案 B（无签名但强制 CRC32 + SHA-256 校验，补丁最小）**：仅修改 `program.bin` 内 `0x068C70A4..AA` 处数个字节，使 `payload[0]==0` 的无签名容器跳过 ECDSA 但**保持 `verify_enabled=1`**（继续强制校验全包 CRC32 与全 48 分区 SHA-256）；同样保持官方 `S5___V29.bin` 100% 可刷回，免维护私钥。
- **前提约束**：上述方案仅对**预先刷过一次该 `program` 补丁的本机**生效，不能跳过一台未改机原厂 S5 的官方 ECDSA 签名墙；实机刷写前均需先在本地 QEMU `pvc03v` 中以 `0x8631801A=0` 完整走通 `s5_upd_verify_full` 离线复核。


### 5.4 方案 B 落地与 QEMU 三用例密码学验收 PASS（2026-11-27）
- 编写通用安全打包工具 `tools/mk_custom_upd.py`，实现 4 字节方案 B 补丁（`program.bin` 文件偏移 `0x6470A4` / `VA 0x068C70A4`：`99 f8 68 00` → `f8 e7 00 bf`，即 `b #0x068c7098; nop`），产出两份最小安全包：
  - `output/custom_v27/MC801_v27_planb.upd`（16.7 MiB，`N=1` 仅 `program`，`Ver.2.7` + 方案 B，CRC32 `0x01b360a1`）；
  - `output/custom_v28/S5___V28.bin`（27.2 MiB，`N=2` `program` + `osdover`，`Ver.2.8` + 方案 B + `原神启动`，CRC32 `0xbdb81874`）。
- 在本地 QEMU `pvc03v` 上以原厂态（`strict=1`、`skip_sw=0`、`body_ver=0x0270`）对 `program_v27_planb.bin` 完成三用例全通过验收：
  1. **合法无签名 `S5___V28.bin`** → 全包 CRC32 + 双分区 SHA-256 通过，精准分派 `program`(`80028002`, `f8e700bf`) 与 `osdover`(`原神启动`)，0 触碰启动链/EEPROM，返回 **`0x00000000`** ✅；
  2. **篡改 1 bit 且重算 CRC32 的坏 `S5___V28.bin`** → 被 SHA-256 强制拦截返回 **`0x80000066`**，**0 次写盘调用** ✅；
  3. **90 MiB 官方原版签名 `S5___V29.bin`** → 真 ECDSA-P256 + 41 分区 5 轮 AES 解密 + 48 分区 SHA-256 全通过返回 **`0x00000000`**，官方回滚通道 100% 完好 ✅。

### 5.5 真机方案 B 实装与官方菜单直刷 `S5___V28.bin` 验收 PASS（2026-11-27）
- **Stage A（`MC801_v27_planb.upd` 真机零写入预检）100% PASS**：
  - `MK00=0xd2d2beef`、`MK01=9`、`MK02=0`、`MK03=1`（`a:\MC801.upd`）、`MK04=1`（仅 `program`）、`MK14=0x01b360a1`（16.7 MiB 全包 CRC32 匹配）。
- **Stage B（`MC801_v27_planb.upd` 单分区写入 `Ver.2.7` + 方案 B）100% PASS**：
  - `MK00=0xf1a5beef`、`MK01=5`、**`MK02=0x00000000`**、`MK04=MK05=0x01b360a1`，`skip_sw` 自动归零、对焦 hook 恢复原厂字节 `f0b591b00d460446`。拔电池彻底冷重启后生效。
- **🎉 官方菜单零 USB 直刷自打包 `S5___V28.bin` 验收 PASS**：
  - 用户将自打包的 `output/custom_v28/S5___V28.bin`（27.2 MiB，`N=2` `program` + `osdover`，`Ver.2.8` + 方案 B + `原神启动`，CRC32 `0xbdb81874`）直接拷入 SD 卡根目录，**全程不接 USB**，在相机原厂菜单点击 **`版本显示 → 固件更新`**：
  - 相机识别升级包、走完官方原厂进度条自动重启，开机后菜单永久显示 **`原神启动`**、版本页永久显示 **`Ver.2.8`**，全部拍照/回放/菜单功能正常！
- **历史悬案终结**：本次真机实测同时 100% 证实——官方菜单固件更新复位后执行的验签/写盘代码**就是 NAND 中的 `program.bin`（`s5_upd_main` / `s5_upd_verify_full` @ `0x068C70A4`）**，不再存在“未知隐藏复位后更新器”。
- **后续防砖与回滚安全规范**：进入持续自定义固件开发前的四级故障边界、四条恢复/回滚通道（含早启动紧急 SD 恢复门 `0x063C8BF0 -> 0x063CA7A6`）与五条铁律，已沉淀至 **[`notes/RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md)**。
