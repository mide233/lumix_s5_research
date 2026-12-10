# DC-S5 固件 / RAM 知识地图（Luminol 与衍生项目共用）

> 维护日期：2026-12-10（已按正式仓库 `LumiMod/Luminol` 阶段性验收实证完成勘误与基线同步）  
> 同步基线：`LumiMod/Luminol main @ cfb5296`（ABI v3 + Safe-Updater v2.1 + 16 插件套件）  
> 第一目标：**让下一个 S5 modder 不必靠 20 小时试错。**  
> 第二目标：把“完整理解官方固件”与“可直接用于 patch/hook/增强的知识”并列记录，不强行给每个子系统编造 mod 价值。  
> 阅读顺序：§0 排障 → §4 内存所有权 → §5 危险区 → §6 子系统 → §10 下一批实验。  
> 相关文档：`notes/VERIFIED_FACTS.md`、`notes/PROGRAM_RAM_IMAGE_DELTA.md`、`notes/LUMINOL_STABILITY_PLAYBOOK.md`、`notes/LUMINOL_LESSONS_LEARNED.md`（Phase 5/6 复盘与 4 h 时间盒）、`notes/LUMINOL_DOCS_AUDIT_2026-11-29.md`（37 条文档不一致）、`notes/LUMINOL_DEV_HARNESS_AND_ASSETS.md`、`notes/QEMU.md`、`notes/RE_*.md`。

---

## 0. 10 分钟排障清单（先看这里）

遇到“写了没效果 / 黑屏 / 系统错误 / 重启 / 数据不对”，按顺序排除。每一条都对应后文一个章节。

| # | 先问自己 | 如果答错会怎样 | 正确做法 | 详见 |
|---:|---|---|---|---|
| 1 | 我读的是 `program.bin` 还是 `s5_program_ram.bin`？ | 把镜像当运行时真相；`0x06320000`、eep 影子、构建戳全错 | 代码地址看 `program.bin`；**运行期数据看 `s5_program_ram.bin`**；两文件 182/4071 页不同 | §2.3、§4.2、§7 |
| 2 | 地址是否落在 `0x06320000..0x063B0000`？ | 覆盖官方运行期数据/清零区，延迟崩溃 | 该段一律视为官方所有；`0x06380000` 是硬红线 | §4.3、§5.1 |
| 3 | 是否把 `0x0F000000..0x0F9FFFFF` 当成可用 Scratch RAM？ | 实为 `20_osdover.bin` 实时映射（`0x0F300000` 为英文 OSD 指针表），写入必致 UI 崩溃 | **严禁写入 `0x0F000000..0x0F9FFFFF`**；动态内存走官方 `0x067E2E80` (`tag=1`, Bank 0) | §4.4、§7、§16 |
| 4 | 是否在 QEMU 里把 `eep_ow commit` 当成了 NAND 落盘？ | 只写了 RAM 影子，重启丢失；测试假通过 | 必须显式 `PVC03V_FLASH_ALLOW_WRITE=1` + `PVC03V_FLASH_SAVE=...` | §6.5、§7 |
| 5 | 是否被 QEMU 的 `0x067B0064` 超时假错误误导？ | 早期误认作 SDHCI 超时，**实为机械快门 MSHUT 驱动超时**（`0x08AB0EB4`） | QEMU 无物理机械快门硬件反馈；约 100 s 的 `0x067B0064` 是 QEMU 特有，真机不走该门控 | §6.3、§7 |
| 6 | 是否依赖 `0x07299282` / `0x072994D4` 两个 eglSwap 站点？ | 以为壁纸/overlay 全覆盖，实际只有 `0x07290378` 命中 | 先用 hit 计数确认；不要用“同名三站点”推断覆盖率 | §6.1、§7 |
| 7 | 是否还在 eglSwap 后写 FB，或以为当前是“pre-DMP blend”？ | 合成了又被 `irq surf`/DMP 重绘盖掉，表现为“写了但黑” | 当前有效路径是 page compositor hook：`orig()` → `vgFinish()` → blend（`0x072895F8/0x0728962E`；pre-composite 分支已禁用）；eglSwap 是 pass-through | §6.1、§7 |
| 8 | 是否只改了一块 framebuffer？ | 另一块被扫描输出时黑屏/闪烁 | 不猜 front/back；两块都处理，或用 screendump 多点比对确认扫描源 | §6.1、§7 |
| 9 | 是否忘记 D-Cache clean？ | CPU 写入了，DMP/JPEG DMA 读到旧数据 | 写后按范围 `DCCMVAC` + `DSB`；大 buffer 分块并让出 | §6.1、§6.7 |
| 10 | SDMA 缓冲是否带 bit31？ | `SDD_Read` 直接返回 `0xA`，不碰卡 | DMA 缓冲用 `0x06xxxxxx/0x07xxxxxx` 形式（bit31=0） | §6.3、§7 |
| 11 | 是否把“读出来是 0”当成空闲？ | `0x06380000` 运行期全 0，但官方随时复用 | 用写哨兵 + 走完整 UI + 复查，或查官方装载器字面量 | §4.3、§5.3、§7 |
| 12 | 是否把 OnlineManual 当长驻会话？ | 菜单替换后约 1 分钟内被官方退出/重绘 | 进入前 hook，退出时恢复；用计时器实测会话上限 | §6.1、§7、§10 |

### 0.1 四小时停止规则（来自 Phase 5/6 复盘）

> 详细版见 `notes/LUMINOL_LESSONS_LEARNED.md §1`；这里只留最能省时间的四条。

1. **一次只改一个变量**：一个 build 只改一个 feature/常量/站点；保留 known-good 二进制与配置；多变量一起改，失败无法归因。  
2. **每个假设先写卡**：假设、控制组、预期结果、接受/拒绝判据、30–45 min 时间盒、证据保存路径；没有判据不要跑。  
3. **两次假设失败 → 停止改代码**：转 telemetry（`diag->reserved[]`/`0x8F300100`）、最小复现、控制实验（feature on/off、同 duration）或写交接；不要“再换一个地址试试”。  
4. **单问题总预算 4 小时**：超过就写交接（现象、最小复现命令、证据路径、已排除假设、下一步最多 2 个实验），不要继续盲试。  
5. **先排除环境**：长会话约 100 s 的“请关闭相机”优先查 QEMU media timeout；只在大 BSS/JPEG/第二次运行时出现，优先查内存所有权/flash 污染。

---

## 1. 使用约定：证据、真相层级、地址换算

### 1.1 证据等级（全文统一）

| 标签 | 含义 | 典型来源 |
|---|---|---|
| **【已实测】** | 真机、QEMU 实跑或字节级 dump 直接观测 | 服务 USB 读回、`cmp`、`sha256sum`、QEMU 内存 dump、真机验收 |
| **【代码推导】** | 反汇编/反编译/字面量池/链接脚本推导，未直接运行验证 | Ghidra、capstone、`src/` 重建、字面量池解析 |
| **【推测】** | 有间接证据但未闭环；**不得当结论使用** | 地址相邻、字符串语义、行为类比 |
| **【待验证】** | 明确未知，已列出验证实验 | 需要 GDB/QEMU/真机只读实验 |

> 规则：**没有标签的句子只能是背景叙述，不能作为 patch 依据。** 旧笔记中“已确认/终判”若与本图冲突，先看 §7 的勘误与 §9 的冲突表。

### 1.2 真相层级（从高到低）

1. **真机运行期 dump**（`output/s5_*_ram.bin`、服务 USB 读回）——回答“现在是什么”。
2. **官方容器内明文**（`output/decrypted/*.bin`）——回答“官方发布的是什么”，但**不等于**真机运行期数据。
3. **NAND/flash dump**（`output/s5_flash_*.bin`）——回答“装机器里存了什么”，注意 2112 B 物理页/OOB/FTL 映射。
4. **反汇编/反编译**（`output/decompiled/`、`src/`）——回答“代码想做什么”，可能因 build 差异偏移。
5. **笔记/推测**——只作线索。

### 1.3 地址换算（必须背下来）

```text
program 镜像 VA 基址        0x06280000
program 镜像物理基址        0x86280000
program 文件偏移            VA - 0x06280000
Bank 0 RAM 物理地址         VA + 0x80000000（VA < 0x80000000 时）
MMU                         4 GiB 平铺恒等映射；TTBR0 = 0x86270000；XN=0
```

- **不是** `virtual = phys - 0x80000000` 的“减法映射”。硬件忽略 bit31：`0x0xxxxxxx` 与 `0x8xxxxxxx` 是同一块 RAM 的两个地址形式；MMU 又做了恒等映射，所以 `VA == PA` 在数值上也可直接当物理地址用（Bank 0 低半区尤其如此）。
- MMIO 例外：`0x7C000000`、`0x7F000000`、`0x70000000` 等是外设窗，不要加 `0x80000000`。
- `0x8xxxxxxx` 已经是物理形式，不要再加。

### 1.4 高价值 patch 面 Top 5（按“已验证程度 × 可复用性”排序）

| 排名 | Patch 面 | 代表站点 | 已验证程度 | 能做什么 |
|---:|---|---|---|---|
| 1 | **模块加载 / VFS** | `0x0646F8DC`、`0x0646FE98`、`0x065D3FBA`、`0x0685C661..C905` | 真机验收 | 开机从 SD 加载 `LUMINOL.BIN`、文件读写、日志、配置 |
| 2 | **UI / DMP 合成** | `0x072890D8`、`0x072895F8/0x0728962E`、`0x068A35A6` | QEMU + 真机（控制中心） | 自定义菜单、壁纸、HUD、覆盖层、截图 |
| 3 | **CDU / JPEG / LUT** | `0x068243C0`、`0x066AE770` | QEMU 指令级；真机待测 | 机内 LUT 直出、JPEG 前后处理、缩略图 |
| 4 | **音频 / SFX** | `0x06E35100`、`0x06479E5E`、`0x0647994C` | 真机（Focus Beep Mute）；QEMU 自定义 SFX | 自定义提示音、静音、音频可视化 |
| 5 | **eep_ow 持久化** | `0x062BA000..0x062BA1FD`、`0x068324CB` | 真机验收 | 模块配置、LUT 槽位、A/B 持久化 |

> 第 6 个“持久化固件 patch 面”是**更新器签名入口**（早期 Plan B 为 `0x068C70A4`，正式仓库 Safe-Updater v2.1 已升级至 `0x068C704E` 并硬锁 `0x068C70A4`），它改的是 NAND 中的 `program`，风险等级高于上面 5 个运行时 patch。见 §6.6 与 [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) §13。

### 1.5 子系统分类（双轨，不强行给每个子系统编 mod 价值）

| 分类 | 子系统 | 说明 |
|---|---|---|
| **直接 mod 面（已有真机/QEMU 闭环）** | 模块加载/VFS、UI/DMP、音频/SFX、eep_ow | 有明确 hook 点、恢复手段、已验证产物；优先投入 |
| **条件 mod 面（高风险/需额外验证）** | 更新/解密（Plan B）、Media/SDHCI、USB/Service、启动链/加载器、字体/OSD、CDU/LUT（QEMU 闭环、真机待测） | 能改，但要么需要刷 NAND，要么依赖未建模硬件，要么只用于实验 |
| **通用 RE / 背景知识** | 协处理器 `ipu/rc/nr/hm/hr`、Linux rootfs/vmlinux、psm/cam.fcgi、dtb/时钟/UART、按键表、`dram_sleep`/`usbcharge` | 完整理解本身是有效成果；当前没有安全、直接、可复用的 patch 接口。不要为了“能 patch”硬造入口 |

> 这张表是阅读路由：先看“直接 mod 面”，需要底层依据时再下钻“条件/通用”层。

---

## 2. 产物清单：镜像真相 vs 运行时真相

### 2.1 官方固件包（只读）

| 文件 | 大小（B） | SHA-256 | 用途 | 证据 |
|---|---:|---|---|---|
| `official_firmware/S5___V29.bin` | 90,238,464 | `b2ec4aeec209693b874df8dfdf11fc85b38fa4675b44ec554b7a167f430827e1` | S5 官方 V2.90 UPD 容器；48 分区、5 轮 AES、ECDSA-P256 | 【已实测】`sha256sum`；`DECRYPTION_WORKLOG §2` |
| `official_firmware/S5___V29.zip` | 87,765,879 | `bfba5856b8c8997e671d3a8ccdaeb443cabccc3057fc2baddcad63d18684a471` | 官方 zip 外壳；解压后为上述 bin | 【已实测】`sha256sum` |
| `official_firmware/G100_V13.bin` | 105,410,048 | `6c726fe0278a2a4a31a5c4f21f7f05915dfbb435579f5241259f85e3dc91492c` | G100 参考固件；**不是 S5**，不可套地址/分区 | 【已实测】`sha256sum`；项目说明 |
| `official_firmware/G100_V13.zip` | 58,933,998 | `16ec5cf8879f0aa3ac4ecc0473c7496424fe78572ca542ba7e67d5f0c50c7b17` | G100 zip 外壳 | 【已实测】`sha256sum` |

**容器结构（S5）**：`UPD\0` @0；512 B 块；model `MC801`；CRC32 @0x40（覆盖 `d[0x200:]`）；48 表项、stride 92、表基址 0x2DC、名字 0x2EC、表尾 0x142C；payload 基址 0x1600。表项字段：`+0x00 name[12]`、`+0x0C tag32`、`+0x10 size`、`+0x14 flash offset`、`+0x18 flags`（bit0=加密）、`+0x1C SHA-256(plaintext)`、`+0x3C IV`。〔DECRYPTION_WORKLOG §2；DECRYPTED_PRODUCTS_ANALYSIS §1〕

### 2.2 `output/decrypted/`：官方 V2.90 明文（48 表项 / 47 文件 + 1 空）

- 41 个加密条目 + 6 个明文条目 + `storage` 空项（size=0）。**47/47 SHA-256 与容器签名表一致**；41 个加密条目用 **5 轮 AES-128-CBC** 解出。  
- `manifest.json` 中 `storage` 的 `encrypted: null` 表示“无数据”，不是“明文/密文未知”。`sha_match: true` 是 manifest 自身与磁盘文件的自检，不是独立签名验证。  
- 下表 SHA 为明文 SHA-256 前 12 位；完整值见 `manifest.json`。

| 分区 | 大小（B） | 加/明 | SHA-256（前 12） | 用途/判定 |
|---|---:|---|---|---|
| `loader1` | 4,096 | E | `e009d688fb15…` | boot 一级（NAND 读原语/多核 bring-up） |
| `loader2` | 38,912 | E | `4a925f2e0193…` | boot 二级（DDR/PMIC/装载 image3） |
| `loader3` | 49,152 | E | `67d44d7c2bb2…` | boot 三级（MMU 页表/交棒 program） |
| `program` | 16,674,816 | E | `fc496d62a91f…` | ThreadX 主固件（UI/媒体/更新器） |
| `storage` | 0 | 空 | — | 空占位（size=0） |
| `postboot1` | 4,718,592 | E | `e14b32e80c50…` | Linux 侧 LOAD 容器（UI/字体上下文） |
| `postboot2` | 131,072 | E | `76a627dc8136…` | 空占位（0x40 后 FF） |
| `postboot3` | 8,257,536 | E | `435f3b6a4f2f…` | Linux 侧 LOAD 容器（媒体/日志） |
| `postboot4` | 131,072 | E | `a328d5508102…` | 空占位（FF） |
| `postboot5` | 917,504 | E | `8912a67ac38c…` | Linux 侧 LOAD 容器（更新 worker） |
| `dram_sleep` | 6,144 | E | `d2bc9022b49f…` | 深睡 DDR 保持微码 |
| `eep_ow_a` | 131,072 | E | `6c4be51bd4c8…` | EEPROM 模板 A（与 B 解密后相同） |
| `eep_ow_b` | 131,072 | E | `6c4be51bd4c8…` | EEPROM 模板 B（异 IV 同内容） |
| `eep_adj` | 131,072 | E | `3a611abac244…` | EEPROM 调整模板（近零） |
| `eep_fix` | 131,072 | E | `725b5876e987…` | EEPROM 固定参数（含 DMC-G7 残留） |
| `eep_act_a` | 2,048 | E | `59aa79d1fdaa…` | EEPROM 动作模板 A |
| `eep_act_b` | 2,048 | E | `59aa79d1fdaa…` | EEPROM 动作模板 B（同内容） |
| `history` | 262,144 | P | `8a39d2abd399…` | 用户数据模板（全 0） |
| `lens_hist` | 393,216 | P | `a6619f482fee…` | 镜头历史模板（全 0） |
| `music` | 3,538,944 | E | `5dcc34ae10f9…` | unsigned 8-bit PCM 音效库 |
| `osdover` | 10,485,760 | E | `f0305598ea9c…` | FDL Font 矢量字库/OSD overlay |
| `osddata` | 11,010,048 | E | `9581b1d535c8…` | OSD 主图形资源 |
| `fileinfo` | 917,504 | P | `03cdeacb6a28…` | 文件信息模板（全 FF） |
| `ninsho_db` | 655,360 | P | `ff6335069b6e…` | 认证/配对数据库模板（全 0） |
| `koutei_kao` | 114,688 | E | `0fb19aef2e26…` | DYC0 校正/测试图 |
| `wifi_info` | 131,072 | P | `fa43239bcee7…` | WiFi 信息模板（全 0） |
| `menu_save` | 131,072 | P | `b5a41c375876…` | 菜单保存模板（全 FF） |
| `zboot` | 2,048 | E | `014dad699b15…` | core3 多核重聚跳板 |
| `dtb` | 4,096 | E | `f1a4d16edaad…` | FDT 设备树（pvc03v） |
| `zimage` | 2,621,440 | E | `72b6633d7f20…` | Linux 3.18.18 zImage |
| `rootfs1` | 3,145,728 | E | `4a41552e007d…` | squashfs root A |
| `rootfs2` | 10,485,760 | E | `4121e7d7503c…` | squashfs root B（psm 实体） |
| `usbcharge` | 131,072 | E | `fc6d177cdc31…` | USB 充电 MCU 固件 |
| `ipu_data` | 262,144 | E | `8a39d2abd399…` | IPU 协处理器数据（全 0） |
| `ipu_code` | 65,536 | E | `c8958782feff…` | IPU 协处理器代码 |
| `rc_data` | 262,144 | E | `736424438c98…` | RC 协处理器数据 |
| `rc_code` | 65,536 | E | `fc306a4463c9…` | RC 协处理器代码 |
| `nr_data` | 262,144 | E | `e235e3885648…` | NR 协处理器数据 |
| `nr_code` | 65,536 | E | `2553aa1d7cc2…` | NR 协处理器代码 |
| `hm_c_prog` | 65,536 | E | `06e44fbb2c38…` | HM 协处理器程序 |
| `hm_d_prog` | 262,144 | E | `dc4064303a8e…` | HM 协处理器程序 |
| `hm_c_ddr` | 3,145,728 | E | `b26f3b3d07c4…` | HM DDR 代码/数据 |
| `hm_d_ddr` | 1,048,576 | E | `e9688a52f437…` | HM DDR 代码（CDNN/hudet 串） |
| `hm_d_nw` | 4,194,304 | E | `d74e1f38fa7c…` | CDNN 检测网络权重（6 类） |
| `hm_d_nw_sng` | 4,194,304 | E | `b510989f1e12…` | CDNN 单人精简网络 |
| `hr_c_prog` | 65,536 | E | `79ea2664e742…` | HR 协处理器程序 |
| `hr_d_prog` | 262,144 | E | `805be6894a09…` | HR 协处理器程序 |
| `hr_c_ddr` | 524,288 | E | `d4478e26b8b7…` | HR DDR 代码 |

> **注意**：`eep_ow_a/b` 解密后字节相等（异 IV 同内容），这是 5 轮 AES 解密正确性的强旁证；但**不**代表两者在真机是同一份运行期影子。运行期分别映射到 `0x062A0000` 与 `0x062C0000`。〔DECRYPTED_PRODUCTS_ANALYSIS §3.6；LUMINOL_DEV_HARNESS §3.4〕

### 2.3 真机 RAM dump（运行时真相）

| 文件 | 大小（B） | 基址/覆盖 | 内容 | 证据/备注 |
|---|---:|---|---|---|
| `output/s5_program_ram.bin` | 16,777,216 | `0x06280000`..`0x07280000` | 真机 program 段 | SHA `1bcf6929d8f7008d45c2538d88e877bd327143f1a6460cd124128337ed95a1da`；与 `program.bin` 182/4071 页不同〔PROGRAM_RAM_IMAGE_DELTA〕 |
| `output/s5_postboot_ram.bin` | 13,631,488 | 笔记称 `0x87267000`，**基址未独立复核** | postboot1..5 缓存 | 内容偏移确认：postboot1@0、2@0x480000、3@0x4A0000、4@0xC80000、5@0xCA0000；与 LOAD 头 f3 装载址不一致，可能是 staging 副本【待验证】 |
| `output/s5_scratch_8m.bin` | 8,388,608 | `0x8F000000`..`0x8F800000` | 8 MiB 音频/暂存池 | SHA `924edf175dc5095df30bcf2c8e061690e94fca8e32bf231b0e86a5d83c43013e`；未扫到 AES schedule/明文〔DECRYPTION_WORKLOG §6.2〕 |
| `output/s5_loader_region_ram.bin` | 1,048,576 | `0x80000000` 起 | loader3、zboot、dtb 等 | SHA `e52de31bc4f8aaab377a07081fa3e912fa22cee60e984281a036c2c221a6fe2e`；loader3 与官方 V29 相同〔DECRYPTED_PRODUCTS_ANALYSIS §1.1〕 |
| `output/s5_boot23_ram.bin` | 1,048,576 | **未知基址** | 未知 | SHA `7919d6271dd0b969b66a8545c4819427d8f3e96cb925ce92991454d568848b1d`；首 64 KiB 熵 6.72，无 gzip/squashfs/LOAD/FDT/CDNN magic；**不可当已知镜像使用** |
| `output/s5_boot_region_ram.bin` | 196,608 | 推测 `0x80000000` 起 | zboot@+0x20000、dtb@+0x20800 | zboot 与 `dec/zboot` 逐字节相同；首 128 KiB 身份未定（非明显代码头）；基址/用途【待验证】 |
| `output/s5_loader_gap_ram.bin` | 262,144 | 未知基址 | 未知 | SHA `3ba6a75baa6e54c339a9bde43ffc18918cf4413a71b01e4d20df0f48421c9509`；高熵，无已知 magic；**不可用** |
| `output/s5_low_ram.bin` | 3,145,728 | `0x0C000000`..`0x0C300000` | 低 RAM/更新上下文 | SHA `66c23b6e106bdeefdc7270ac8ee70f015b11130595b9a60c64d3da03a316cf50`；未扫到 AES schedule〔DECRYPTION_WORKLOG §6.2〕 |
| `output/s5_loader3_ram.bin` | 49,152 | `0x80000000` | loader3 | SHA `67d44d7c2bb2091b7a56ca5118345e0ee604e6b2c6c31769cd6de06ae752d838`；== `dec/loader3` |
| `output/s5_rootfs1_ram.bin` | 3,145,728 | 运行期 rootfs1 | 装机旧版 squashfs | SHA `229830738097534c5131984ae81593df0e308e1fd0f60a23aac0dea43fd496b5`；与官方表不同 |
| `output/s5_rootfs2_ram.bin` | 10,485,760 | 运行期 rootfs2 | 装机旧版 squashfs | SHA `3711b05449caa1a5de598feb15e9b177f4133e1ee39abf3155086b31cb5a6eb4`；与官方表不同 |
| `output/mmu_l1_table.bin` | 16,384 | `0x86270000` | L1 页表 | SHA `d5ccd3e7eb5171677dae62a78c021285134f1f48f20e198eb94adb84ba585fd5`；4096 项全 section |
| `output/s5_aes_key_region.bin` | 256 | `0x88AB4E00` 附近 | ThreadX 全局区/密钥槽取证 | SHA `2f6130cd53981dee877996c49bff4c5df45e2eed5bc8a11843315241092a7fed`；含版本串与 slot88 |

> **运行期 dump 不是“官方镜像的副本”**：`s5_program_ram.bin` 的 `0x06320000..0x06350400`、`0x06360000..0x063B0000`、eep 影子、构建戳都与 `program.bin` 不同。`s5_postboot_ram.bin` 的基址也没有被独立证明。涉及这些区域时必须标注“运行时真相”。

### 2.4 NAND / flash dump

| 文件 | 大小（B） | 覆盖/内容 | 证据/用途 |
|---|---:|---|---|
| `output/s5_flash_A_0_2MB.bin` | 2,164,224 | A 区前 ~2 MiB；含 loader1 四副本、loader2、image3、program@页256 | SHA `16fe439af20a490ece1a9358eb3c5dfada5db9e4c0cde5ac18a224f84151865b`；装机 boot 链实证 |
| `output/s5_flash_B_3B0000.bin` | 135,168 | 64 页窗口（0x3B0000 区） | SHA `2466272c6e1bf2f914a7ca58150ef88b71939bf68289a111dd52d72f095a179e`；高熵；旧 zboot/3B0000 探索，**不是** `dec/zboot` |
| `output/s5_flash_C_3B00000.bin` | 135,168 | 64 页窗口（0x3B00000 区） | SHA `bc0c483bea4365c2bfdb98b2a5b0bb72e9f596adeda4cf8018261cdfdd8f6c83`；高熵；用途未知 |
| `output/s5_flash_image3.bin` | 40,960 | image3 boot 程序 | SHA `17b4cc52e1d36f109884f4f36ab057520f7a953797b502e11a56895d0c341aa9`；建 MMU/装 program 的旧说见 §3 冲突 |
| `output/s5_flash_loader1_plain.bin` | 4,096 | flash 页 0 的 loader1 明文 | SHA `0293b5e4b95e785d4bbdfa03e79d88fffeb7685c4250da8cf66859d3448fb717`；与 `dec/loader1` 差 1513 B（装机旧版） |
| `output/s5_flash_loader2_real.bin` | 20,480 | flash 0x5800 起 loader2 本体窗口 | SHA `3ce5d06b7b6e4b8a7e2d451541985d9ed695211b9c44849babe3bc8441300416`；≠ 容器 loader2（容器 38,912 B） |
| `output/s5_flash_loader3_plain.bin` | 49,152 | 历史文件名误导：**实为 image3 区** | SHA `aa39eaa4b54214e99a3d552a8c7af1857f0afa38e56827c6ac713f093c51c4b3`；与 `dec/loader3` 差 44,184 B〔DECRYPTED_PRODUCTS_ANALYSIS §1.1〕 |

### 2.5 QEMU 派生镜像（可重建，不是官方真相）

| 文件 | 大小（B） | 用途 | 证据 |
|---|---:|---|---|
| `output/qemu/flash_full.bin` | 138,412,032（132 MiB） | QEMU 全链 NAND；567 个 128 KiB 资源块 | SHA `64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b`；由 `qemu/mk_flash_full.py` 合成 |
| `output/qemu/resource_real.bin` | 21,626,880 | 真机资源分区只读转储 | SHA `6590e8fbeecfd9f1640eda64f6e82b1f4067f8785aff6c1bb0f7dc58cd1d2436` |
| `output/qemu/stage6_pairs.bin` | 1,622,016 | `L->P` 物理块映射/配对 | SHA `1b06960951f2d8c0ce4f72fa4c6fbca3e579e40a4226adeadfe2921b0c96cbc1` |
| `output/qemu/feed_all.bin` | 3,508 | 资源块喂入表 | 用于 `mk_flash_full.py` |

> QEMU 镜像含 3 处 bring-up 补丁（loader2 `beq`→nop、平台探测死循环→nop、image3 NAND probe→`movs r0,#0; bx lr`），**不能反推真机字节**。〔QEMU.md §2.1〕

### 2.6 当前构建 vs 真机安装版（必须分开写）

| 产物 | 大小/值 | 状态 | 证据 |
|---|---|---|---|
| `output/luminol/LUMINOL.BIN` | 34,488 B；payload 34,420 B；BSS 9,575 B；`__bss_end=0x0637EB03`；CRC32 `0xc8eddded` | **仓库 HEAD(Phase 6+ / SD+AUTO)**；QEMU 验证；**尚未上真机** | 【已实测】docs audit §4；Phase 6 handoff |
| 真机安装版 `LUMINOL.BIN` | 3,640 B；CRC32 `0x7f225f4c` | **真机 Phase 4**（2026-11-27 @ `104d994`）；不是仓库 HEAD | 【已实测】HANDOFF/INDEX；docs audit A02/C01 |
| `output/luminol/program_v20_luminol.bin` | 16,674,816 B | Luminol QEMU 测试加载这个，不是 `decrypted/program.bin` | 【代码推导】测试脚本 |
| `output/luminol/S5___V20_luminol.bin` | 27,166,208 B；CRC32 `0x3d402b2f` | 真机已验收的 UPD（Ver.2.0） | 【已实测】真机 |

> 引用“当前”时必须注明是**仓库 HEAD** 还是**真机安装版**；Phase 6+ 的 34,488 B 模块还没有真机验收。〔docs audit X05〕

---

## 3. 启动链：loader1 → loader2 → image3 → loader3 → program → postboot*

### 3.1 总图（以代码推导为主，关键点已实测）

```text
NAND（2048 B 逻辑页；dump 物理页 2112 B = 2048 + 64 OOB）
  页 0..7    loader1 ×4 冗余副本（4 KiB/副本；另有 stub/记录页）
  页 8..10   loader2 头 6 KiB
  页 11..26  loader2 本体（file 0x1800..0x97FF；32 KiB 窗）
  页 27..46  image3（40 KiB；装载级）
  页 256..   program（16 MiB）

RAM / 执行流
  loader1 @ 0（VA0 引导窗；reset 0x4C）
    └─ NAND 读 3 页（页 8..10）→ 0x70028000（loader2 头 6 KiB）
    └─ 发布 mailbox/trampoline → 0x70029D00
  loader2 头 @ 0x70028000
    └─ 自读 32 KiB（页 11 起）→ 0x7B100000，跳入
  loader2 本体 @ 0x7B100000
    └─ PMIC/DDR/模块训练；条件装载 image3（页 27，48 KiB）→ VA0 窗
    └─ 握手 0x104，重入 VA0
  image3 @ VA0 窗
    └─ 装载 loader3/zboot 等（细节见 §3.3 冲突）
  loader3 @ 0x80000000（48 KiB）
    └─ 建页表 0x86270000、TTBR0/DACR、开 MMU/cache
    └─ core0..2 → 0x06280004（program reset）
    └─ core3 → 0x80128000 等最终入口
  zboot @ 0x80120000（2 KiB）
    └─ core3 重聚 → 0x82300000（上下文 0x822ff000）
  program @ VA 0x06280000 / PA 0x86280000
    └─ ThreadX；运行期装载 postboot1/3/5 到 0x0B/0x0C RAM
```

### 3.2 各级职责与证据

| 级 | 位置/大小 | 关键地址 | 已知职责 | 证据/置信 |
|---|---|---|---|---|
| **loader1** | flash 页 0..7；4 KiB/副本 | reset `0x4C`；NAND 原语 `0x31A`；trampoline `0x70029D00`；mailbox `0x70029CE4/E8/EC`；flags `0x70029CF0`；stage `0x70029CF4`；GO `0x7C160148` | 多核 bring-up、清 mailbox、从 NAND 读 loader2 头到 `0x70028000`、发布入口、跳 SRAM trampoline | 【已实测】flash dump + 真机 boot；【代码推导】RE_BOOTCHAIN §2、src/boot/loader1.c |
| **loader2 头** | flash 页 8..10；6 KiB | `0x70028000` | 自读 32 KiB 到 `0x7B100000` 并跳入；DDR/PMIC 前导 | 【代码推导】RE_BOOTCHAIN §3；`0x7B100000` 的真实映射【待验证】 |
| **loader2 本体** | flash 页 11..26；file `0x1800..0x97FF` | 入口 file `0x1800`；装载 image3 调用 `0x1B,0xC000,0`；握手 `0x104` | PMIC/DDR/双通道模块训练；条件装载 image3；重入 VA0 | 【代码推导】src/boot/loader2.c；装机 dump 20,480 B 是截断窗 |
| **image3** | flash 页 27..46；40 KiB | 旧笔记 `0x15800`；代码推导逻辑页 27=`0xD800`；孪生 `0x2E800` | 装载级：把 loader3/zboot 等搬入 RAM；**不**负责最终页表（见 §3.3） | 【代码推导】src/boot/README、loader2.c；flash 偏移 `0x15800` 与页号算术冲突【待验证】 |
| **loader3** | RAM `0x80000000`；48 KiB | reset `0x80000050`；page table `0x86270000`；TTBR0 setup `0x800004B0`；dispatch `0x80000330`；core3 slot `0x80128000` | 建 4 GiB 平铺页表、开 MMU/cache、PINCTRL/NAND/通道引擎就位；core0..2 交棒 `0x06280004` | 【已实测】RAM==官方；【代码推导】src/boot/loader3.c（字节级修正） |
| **zboot** | RAM `0x80120000`；2 KiB | `0x80120000`；core3→`0x82300000` | core3 多核重聚跳板 | 【已实测】RAM==官方；【代码推导】src/boot/zboot.c；`0x82300000` 是 Linux 守护进程堆，不是更新器〔VERIFIED_FACTS §8〕 |
| **program** | flash 页 256 起；16 MiB | VA `0x06280000`；reset `0x06280004` | ThreadX 主固件；UI/媒体/更新器/驱动 | 【已实测】flash 明文 + RAM dump 首字一致 |
| **postboot1/3/5** | program 运行期装载 | 0x0B147000 / 0x0B3C9000 / 0x0C11B000；入口 `0x075BDE50` / `0x079EC6C4` / `0x07FB3DD0` | Linux 侧 LOAD 容器（UI/字体、媒体、更新 worker） | 【代码推导】LOAD 头；QEMU TCB#253 装载 5 段资源【已实测 QEMU】；f1/f2/f5 语义【待验证】 |
| **postboot2/4** | 空 slot | — | 0x40 后全 FF | 【已实测】DECRYPTED_PRODUCTS_ANALYSIS §3.3 |

### 3.3 已知冲突与当前判据

1. **谁建 MMU 页表？**  
   - 旧 `notes/RE_BOOTCHAIN.md §1` 与 `VERIFIED_FACTS §0` 说 image3 建 `0x86270000` 并装 program。  
   - `src/boot/loader3.c` 按字节反汇编修正：**loader3 reset 路径 `bl 0x800004CC` 建表，`bl 0x800004B0` 设 TTBR0/DACR**；image3 是 loader3 之前的装载级。  
   - 当前判据：**以 `src/boot/loader3.c` 为准**（有明确指令地址与池字 `0x86270000`）；旧笔记未更新。  
   - 快速验证：QEMU/GDB 在 `0x800004CC` 断点，看是否写 `0x86270000`；或在 image3 中搜索 `0x86270000` 字面量（旧说应有）。

2. **image3 的 flash 偏移**  
   - 代码推导：页 27 × 2048 = `0xD800`，且 loader2 读 32 KiB（`0x5800..0xD800`）后正好接 image3。  
   - 旧笔记写 `0x15800`（页 43），与 32 KiB 窗不衔接。  
   - 当前判据：**逻辑页 27 / `0xD800` 更自洽**；`0x15800` 可能是旧 dump 窗口/OOB 偏移混淆。使用前用 `s5_flash_A_0_2MB.bin` 页号核对。

3. **loader2 的 32 KiB 目标 `0x7B100000`**  
   - 代码推导明确写 `0x7B100000` 并 `ldr pc` 同址。  
   - QEMU 在 `0x7B000000` 建模 1 MiB Media DSP 窗（DSP#0 `0x7B004000`、DSP#1 `0x7B044200`）；`0x7B100000` 紧邻该窗之外。  
   - 该目标是普通 DRAM、DSP 代码 RAM 还是其他别名【待验证】；不要在 payload 中假设 `0x7B100000` 是普通可写 DRAM。

4. **postboot 的装载者**  
   - LOAD 头给出段界/入口；`program` 内 TCB#253 在 QEMU 中经 `*0x06F498B4=0x1F` 触发 5 段 NAND 资源装载〔QEMU.md §2.2〕。  
   - 但 `program` 内静态 BL 调用点未定位；postboot 也可能由 Linux/资源服务加载。标为【代码推导 + QEMU 观察】，不是完整闭环。

### 3.4 对二次开发的意义

- **不要改 boot 链**：loader1/2/3、image3、zboot 不含 SDHCI/USB 恢复路径；刷坏只能拆机/盲刷。所有软件恢复通道都在 `program`。〔VERIFIED_FACTS §12〕
- **最早的可控执行点**是 `program` 的早期恢复门（`0x063C8A58 → 0x063C8BE2 → 0x063CA7A6`），不是 loader。
- **常驻模块**应挂在 `program` 的存储任务挂载点（`0x0646F8DC/0x0646FE98`），不要试图在 boot 链注入。
- **postboot** 是 UI/媒体/更新服务的主要宿主；想改 UI 字体上下文、更新 worker，优先在 postboot/program 层找，而不是 boot 链。

---

## 4. 内存地图与所有权

### 4.1 2 GiB DDR、Bank 与别名

| 区域 | 物理范围 | 大小 | 别名/说明 | 证据 |
|---|---|---:|---|---|
| DDR Bank 0 | `0x80000000..0xBFFFFFFF` | 1 GiB | 低别名 `0x00000000..0x3FFFFFFF` | 【已实测+代码推导】内存表 `0x06FF11B0`；QEMU `pvc03v.c` |
| DDR Bank 1 | `0xC0000000..0xFFFFFFFF` | 1 GiB | **无低别名**；表中带 `0x0000dead` | 【代码推导】QEMU_COMPARISON §2.1；旧 `0x40000000..0x6FFFFFFF` 别名是错的 |
| 低 SRAM | `0x00000000` 起 1 MiB | 1 MiB | 覆盖 Bank 0 低别名最低 1 MiB；异常向量/loader 低拷贝 | 【代码推导】QEMU.md §1.1 |
| 系统 SRAM | `0x70000000..0x703FFFFF` | 4 MiB | 从核邮箱 `0x70029CE0`、引导窗 `0x70028000`、消息环 | 【代码推导】QEMU.md |
| Media DSP 窗 | `0x7B000000..0x7B0FFFFF` | 1 MiB | DSP#0/#1 启动握手 | 【代码推导】QEMU.md；与 loader2 目标关系【待验证】 |
| DMP GPU | `0x7C168000..0x7C16AFFF` | 0x3000 | SMAPH-H OpenVG/2D | 【已实测】QEMU+真机 |
| 外设窗 | `0x7F000000..0x7F1FFFFF` | 2 MiB | 定时器/ADC/GPIO/SSP/I2C/UART | 【代码推导】QEMU.md |

> **bit31 硬件镜像**：写 `0x0F3000B0` 可在 `0x8F3000B0` 读回，反向亦然；`0x0C000000 == 0x8C000000`。这是硬件行为，不是 MMU 别名。〔VERIFIED_FACTS §2〕

### 4.2 program 低 16 MiB 的所有权（重点）

| 区间 | 大小 | Owner | 状态/用途 | 证据 |
|---|---:|---|---|---|
| `0x06280000..0x0628015B` | ~348 B | 官方 | program 向量表/头 | 【已实测】`program.bin` 首字 `e59ff070` |
| `0x0628015C..0x06280383` | ~552 B | 官方运行期 | 24 B 记录链表（启动期填充） | 【已实测】RAM 有记录，镜像 FF〔PROGRAM_RAM_IMAGE_DELTA §4.1〕 |
| `0x062A0000..0x062C0000` | 128 KiB | 官方 eep_ow_a 影子 | 运行期被 eep 驱动改写 | 【已实测】RAM vs 镜像差异簇 |
| `0x062C0000..0x062E0000` | 128 KiB | 官方 eep_ow_b 影子 | 同上 | 【已实测】同上 |
| `0x062E0000..0x06300000` | 128 KiB | 官方 eep_adj 影子 | 同上 | 【已实测】同上 |
| `0x06300000..0x06320000` | 128 KiB | 官方 eep_fix 影子 | 与 `eep_fix` 仅差 5 B（版本戳附近） | 【已实测】LUMINOL_DEV_HARNESS §3.4 |
| **`0x06320000..0x06350400`** | **193 KiB** | **官方运行期装入** | 镜像全 FF；RAM 结构化数据；语义未知 | 【已实测】最后一个非 FF 字节 `0x063503FF`〔PROGRAM_RAM_IMAGE_DELTA §3〕 |
| `0x06350400..0x06351000` | 3 KiB | 官方/安全带 | 双侧全 FF；Stub 起点前缓冲 | 【已实测】 |
| `0x06351000..0x0635F000` | 56 KiB | Luminol Stub | 常驻 1,382 B；其余 FF | 【已实测】真机 |
| `0x0635F000..0x06360000` | 4 KiB | 官方空洞 | 双侧全 FF | 【已实测】 |
| **`0x06360000..0x063B0000`** | **320 KiB** | **官方运行期清零/装入** | 镜像 FF；RAM 全 00；`0x06380000` 红线在其中 | 【已实测】`set=={0}`；搬运字面量 |
| `0x06370000..0x06371000` | 4 KiB | Luminol 运行时 | `luminol_ctx_t`；**跨 dram_sleep 可能保留** | 【已实测】Phase 6 日志 `ctx=0x6370008` |
| `0x06371000..0x06380000` | 60 KiB | Luminol 可用窗口 | 当前模块 `.text/.data/.bss`；BSS 末 `0x0637E1F3` | 【已实测】ELF/readelf |
| `0x06380000..0x063B0000` | 192 KiB | **官方共享** | 运行期被读写；**绝对禁止** | 【已实测】镜像 FF / RAM 00 |
| `0x063B0000..0x063B1000` | 4 KiB | 官方版本页 | `u16 0x0290,0x0290`；构建戳紧随 | 【已实测】`s5_program_ram` |

### 4.3 `0x06320000..0x063B0000` 深挖（最容易踩的区域）

**4.3.1 `0x06320000..0x06350400`：官方运行期装入区**

- 精确边界：RAM 侧最后一个非 `0xFF` 字节 = `0x063503FF`；数据末端（开区间）= `0x06350400`。  
- 内容：非零 70,372 / 196,608（35.8%），熵 3.61 bit/B；`0x06320400` 起是 0x10 B 步长记录阵列；`0x0634C000` 是 8 字段 ×0x10 B 记录；**不含** `DMC-G7`/`DC-S5`/`FZ(<K_FZ2`/ZIP 头，**不是 eep 分区**。  
- 装载者：`0x068321B2` 的 `tbb [pc,r0]` 8 路分发器；`0x068321F4` 路显式 `dst=0x06320400`、`src=ap 0x40E60000`、`len=0x30000`，精确落到 `0x06320400..0x06350400`。  
- 语义：对象表/描述符阵列（推测），消费者未知。  
- 证据：`PROGRAM_RAM_IMAGE_DELTA §3.1-3.3`【已实测边界 + 代码推导装载】；`0x06809784` 是带边界检查的 flash 窗口写（RAM→flash），合法源窗 `[0x40000000,0x46AC0000)`。

**4.3.2 `0x06360000..0x063B0000`：官方清零/装入区**

- 镜像全 `0xFF`；真机 RAM 全 `0x00`（196,608 B，`set == {0}`）。  
- 官方 `0x068321FE` 路：`dst=0x06360000`、`src=ap 0x40EA0000`、`len=0x50000`，精确覆盖 81 页。  
- 源侧 `L=263` 在 QEMU 合成镜像里是 `0xFF`，落 RAM 后是 `0x00` → 可能源就是 0，也可能搬运后清零；这不影响“官方运行期写过”的结论。  
- `0x06380000` 是**经验硬红线**：它不是架构边界，但目前没有任何实验证明可安全复用。  
- 证据：`PROGRAM_RAM_IMAGE_DELTA §3.4`、`LUMINOL_STABILITY_PLAYBOOK §1.2`【已实测 + 代码推导】。

**4.3.3 为什么不能把 `0x06380000` 当独立 overlay**

- `program.bin` 中 `0x06350400..0x063B0000` 全 `0xFF`；真机 RAM 的 `0x06360000..0x063B0000` 全 `0x00`。  
- 全镜像 124,522 条 `ldr` 字面量解引用中，只有 3 条命中 `0x06350000..0x063B0000`，且都精确等于边界 `0x06360000`（`0x064A23BA`、`0x06832204`、`0x0683234A`），用法是“搬运目标”，不是逐字段读写。  
- 结论：它是**官方 BSS/运行期复用区的一部分**，不是留给 Luminol 的扩展。  
- 证据：playbook §1.2【已实测 + 代码推导】。

### 4.4 `0x0F000000..0x0F9FFFFF` 禁写红线与早期 8 MiB 暂存池勘误

> **【真机实证勘误 2026-12-10】**：正式仓库 `LumiMod/Luminol` 真机实证确认 **`0x0F000000..0x0F9FFFFF`（10 MiB）是 `20_osdover.bin` 的实时映射区（`0x0F300000` 为英文 OSD 指针表），严禁当作 Scratch RAM 写入（写入必致 UI 崩溃）**！早期 Luminol v1 对 `0x8F000000..0x8F800000` 的静态切分表仅保留作历史记录；现代开发应统一调用官方 1.75 GiB DRAM 分配器 `0x067E2E80`（`tag=1`，Bank 0 Cached `0x0FC00000..0x3FFFFFFF`，见 §16），且 `0x0xxx`（Cached WBWA）与 `0x8xxx`（Uncached）不可随意混用。

| 子区 | 大小 | Owner | 用途 | 可分配 |
|---|---:|---|---|---|
| `0x8F000000..0x8F0C0000` | 768 KiB | 官方音频 + Luminol SFX 池头/回绕区 | 旧 first-fit 从这里起；**当前改为从 `0x8F200000` 起**，回绕时才回到池头并查注册表 | ⚠️ 仅经分配器 |
| `0x8F0C0000..0x8F0D0000` | 64 KiB | Phase 6 LUT `g_lut_work` | 9×9×33 预烘焙表（10,692 B） | ✅ 已登记；仍属官方池，真机复测 |
| `0x8F0D0000..0x8F0E0000` | 64 KiB | Phase 6 LUT `g_slot_snap` | 4 槽 ×2,920 B 快照 | ✅ 已登记；同上 |
| `0x8F0E0000..0x8F1F0000` | ~1.06 MiB | 旧 MemDiag 区，现空闲 | `g_blk_kind` 已改为栈上 2 KiB map，不再固定占用 | ❌ 未登记；不要当空闲 |
| `0x8F1F0000..0x8F200000` | 64 KiB | Luminol 栈 | Stub `SP=0x0F200000` | ❌ |
| `0x8F200000..0x8F300000` | 1 MiB | SFX first-fit 起点 | 当前分配器从这里开始；官方音频也可能使用；写 8 KiB 零曾触发系统错误 | ⚠️ 仅经分配器 |
| `0x8F300000..0x8F301000` | 4 KiB | 诊断/telem/QEMU staging | `luminol_diag_t` + LUT telem + `qemu_stage_ext_t` | ✅ 已登记 |
| `0x8F301000..0x8F400000` | ~1 MiB | SFX 继续 | 分配器可继续使用 | ⚠️ 仅经分配器 |
| `0x8F400000..0x8F660000` | 2,432 KiB | Wallpaper | 960×640 RGBA 解码缓冲 | ❌ 已登记 |
| `0x8F660000..0x8F800000` | 1.6 MiB | 文件暂存 / LUT `.cube` 临时 | 大文件读入临时区；**未登记**，28 槽满载时可能撞 | ⚠️ 用完即弃，必须登记 |
| `0x8F5xxxxx/0x8F6xxxxx/0x8F7xxxxx` | 测试区 | QEMU 测试专用 | NV16/描述符/`.cube`/WAV/JPEG 暂存 | ❌ 仅 QEMU |

> **别名实测**：`0x0F0C0000 → 0x8F0C0000`、`0x0F0D0000 → 0x8F0D0000`、`0x0F660000 → 0x8F660000` 均为同一字节；负对照 `0x06374000 → 0x0F374000` 不同。〔LUMINOL_STABILITY_PLAYBOOK §1.4；QEMU `pvc03v.c:4820-4832`〕

### 4.5 栈、诊断、壁纸、模块窗口

- **Stub 栈**：`SP=0x0F200000`（PA `0x8F200000`），64 KiB 向下；进入模块前保存原任务 SP，返回恢复。〔SD_MODLOADER_PLAN §2.1〕
- **诊断槽**：`0x8F300000..0x8F30007F`，128 B，服务 USB/QEMU SVC 直接可读；`LMOK=0x4C4D4F4B`、`LSKP`、`LNOF` 等状态码见 `luminol_api.h`。
- **壁纸**：`0x8F400000..0x8F660000` 2.4 MiB，960×640 RGBA；由 `feat_menu_bg.c` 解码/裁切，不是通用堆。
- **模块窗口**：名义 `0x06371000..0x063B0000`（240 KiB），但**实际安全分配只到 `0x06380000`**；从 `0x06371000` 算是 60 KiB，从当前模块基址 `0x06374000` 算只有 48 KiB。当前 `.text+.data` 34,152 B + `.bss` 7,307 B，BSS 末 `0x0637E1F3`，距红线仅 7,693 B（0x06380000−0x0637E1F3）。`mk_luminol.py`/链接脚本仍有 `WIN0=(0x06371000,0x063B0000)` 的名义范围，必须靠门禁拦截越线。〔playbook §1.1、§2.1；lessons §3.1；docs audit B03/E02〕

### 4.6 MMU 与可执行性

- TTBR0 = `0x86270000`；TTBCR=0；DACR=`0xFFFFFFFF`；4096 项全 section，4 GiB 平铺恒等映射，**XN=0 处处**。  
- 低半区 TEX=5 AP=1（priv rw），高半区 TEX=1 AP=3（全 rw）。  
- 结论：全 RAM 可执行；scratch 可执行；payload 可直接用物理地址调用固件函数。  
- 证据：`output/mmu_l1_table.bin` 全解码 + 真机 MRC 直读〔VERIFIED_FACTS §1〕。

### 4.7 所有权五条铁律

1. **镜像 FF ≠ 空闲**：只说明“官方镜像没写”，不说明运行期不用。  
2. **RAM 00 ≠ 空闲**：`0x06380000` 就是反例。  
3. **严禁写 `0x0F000000..0x0F9FFFFF` 且不可混用缓存别名**：`0x0F000000..0x0F9FFFFF` 实为 `20_osdover.bin` 映射；`0x0xxx`（Cached WBWA）与 `0x8xxx`（Uncached）不可随意混用，且 Bank 1 无 `0x40000000` 低地址别名。  
4. **DMP/JPEG/DMA 的 buffer 有生命周期**：CPU 写完必须 cache clean，且不能在 DMP 取走前被重绘。  
5. **NAND 写入只走官方更新器**：`s5_upd_main` / `s5_flash_write_program` / `s5_flash_write_sectors`；不要裸写 FTL/页。

---

## 5. 危险区 / 安全区 / 未知区

### 5.0 三条最高红线

1. **NAND boot/校准分区**：`loader1/2/3`、`image3`、`zboot`、`eep_*`、`dram_sleep`、`usbcharge`。刷坏即可能无法启动；只能靠通道 3/4 或拆机。  
2. **`0x06320000..0x063B0000`**：官方运行期装入/清零区；写入会延迟崩溃，且不一定立刻报错。  
3. **`0x8F000000..0x8F800000`**：官方音频与 Luminol 共用池，不是 8 MiB 自由堆；未登记写入会静默破坏音频。

### 5.1 绝对不可写（除非你就是官方更新器）

| 区域 | 原因 | 证据 |
|---|---|---|
| `0x06320000..0x06350400` | 官方运行期数据，语义未知；最后非 FF 字节 `0x063503FF` | 【已实测】PROGRAM_RAM_IMAGE_DELTA §3 |
| `0x06360000..0x063B0000` | 官方清零/装入；`0x06380000` 硬红线 | 【已实测+代码推导】 |
| `0x063B0000..0x063B1000` | 版本页/构建戳；stub 读 `body_ver` | 【已实测】 |
| `0x06351000..0x0635F000` | Luminol Stub 常驻区；只允许 Stub 自己 | 【已实测】 |
| `0x06351FF0..0x06352000` | Stub 启动锁存；只能由 Stub 写 | 【代码推导】`luminol_api.h` |
| `0x8F200000..0x8F300000` | SFX first-fit 起点；官方音频也可能使用；写 8 KiB 零曾触发系统错误 → 只能经分配器，不能手工写 | 【已实测】playbook §4.1 实验 E；lessons §3.2 |
| `0x8DA0A800..0x8DD0A800` | DMP 双 framebuffer；只能经 DMP/已知合成协议写 | 【已实测】QEMU/真机 |
| `0x8DC00000` / `0x8DF00000` | OSD Plane A/B；与 DMP buffer 有重叠 | 【代码推导】QEMU.md / INDEX |
| `0x0D758200` 附近 | 不是 framebuffer，是 UI 纹理/命令数据 | 【已实测】QEMU_PHASE5_READONLY §3.5 |
| `0x7C000000`/`0x7F000000`/`0x70000000` MMIO | 外设寄存器；误写会复位/挂死 | 【代码推导】QEMU.md |
| NAND `loader*`/`eep_*`/`dram_sleep`/`usbcharge` | 启动/校准/电源固件 | 【已实测】VERIFIED_FACTS §12 |

### 5.2 条件安全（有明确 owner、边界、恢复手段）

| 区域 | 条件 | 证据 |
|---|---|---|
| `0x06371000..0x06380000` | 只给 Luminol 模块；payload+BSS < `0x06380000`；链接脚本 + 打包器 + 加载器 + 运行时四道门禁 | 【已实测】Phase 6 |
| `0x06370000..0x06371000` | 只放 `luminol_ctx_t`；**禁止放跨 dram_sleep 锁存** | 【已实测】真机 |
| `0x06350400..0x06351000` | 只作 Stub 安全带/缓冲；不分配 | 【已实测】 |
| `0x0635F000..0x06360000` | 4 KiB 空洞；可读，不建议分配 | 【已实测】 |
| `0x8F0C0000..0x8F0E0000` | 只给已登记的 LUT work/snap；仍属官方 8 MiB 池，真机需复测 | 【代码推导】playbook §1.3；lessons §3.2 |
| `0x8F300000..0x8F301000` | 只给诊断/telem/QEMU staging（整 4 KiB 登记） | 【代码推导】 |
| `0x8F400000..0x8F660000` | 只给壁纸 feature；用完释放/退出清理 | 【代码推导】 |
| `0x8F301000..0x8F400000` | 只经 SFX 分配器；不要手工占用 | 【代码推导】 |
| `0x062BA000..0x062BA1FD` | 只给 LMCF 64 B 配置；可用 510 B（0x1FE），不写 `0x062BA1FE=0xDF19`；经 `0x068324CB` 提交 | 【已实测】真机 |
| `0x062B6000..0x062B9C00` | 只给 LUT 槽 1..4；每槽 ≤2,920 B；保留 `+0xBFE` 哨兵；槽 0 只读 | 【已实测】QEMU |
| `0x0646F8DC`、`0x0646FE98`、`0x068A35A6`、`0x068243C0`、`0x066AE770`、`0x072895F8/0x0728962E`、`0x0728A3B8` | 只做**精确字节**热补丁；装/卸必须可逆；先校验原字节；4 B 站点优先一次 `patch_u32` | 【已实测】真机/QEMU |
| `0x8F000000..0x8F0C0000` | 池头/回绕区；只经 SFX 分配器（1 KiB 对齐、2 KiB 零尾、不覆盖 live slot）；当前 first-fit 从 `0x8F200000` 起 | 【已实测】Phase 5 + 代码推导 |

### 5.3 未知区（不要猜，先做实验）

| 区域/问题 | 已知 | 需要什么实验 | 关联 |
|---|---|---|---|
| `0x06320000..0x06350400` 语义 | 官方装入、结构化、边界精确 | GDB 读观察点 + 消费者 PC 定位（EXP-01） | §4.3 |
| `0x06380000..0x063B0000` 谁清零/谁复用 | RAM 全 0；官方搬运字面量 | 写观察点 + 走完整 UI（EXP-08） | §4.3 |
| `0x8F0E0000..0x8F1F0000` / `0x8F200000..0x8F300000` | 旧 MemDiag 空闲区/ SFX first-fit 起点；官方音频也可能使用 | QEMU 音频 DMA 写范围跟踪（EXP-03） | §4.4 |
| `s5_boot23_ram.bin` / `s5_loader_gap_ram.bin` | 高熵、无已知 magic | 需要原始采集命令/基址；否则不可用 | §2.3 |
| `0x7B100000` loader2 目标 | 代码明确；QEMU 建模为 DSP 窗 | 真机只读 dump 或 loader2 断点 | §3.3 |
| image3 / loader3 精确分工 | loader3 建表已由字节修正 | 在 image3 中搜 `0x86270000`；追踪 flash 读 | §3.3 |
| postboot LOAD f1/f2/f5 | 头字段已读；语义未定 | 反汇编 postboot1 明文装载器（EXP-10） | §3.2 |
| OnlineManual 会话上限 | 工程线索称约 50 s；**notes 无实测记录** | hook `0x068A35A6` 计时 + 空闲/按键（EXP-07） | §6.1、§7 |
| CDU 描述符完整布局 | 过滤字段部分已知 | 多变体日志（EXP-05） | §6.7 |
| eep commit 返回值/NAND 语义 | `0x068324CB` 无参调用；QEMU 有静默失败 | 开 `FLASH_ALLOW_WRITE` 对比（EXP-06） | §6.5 |
| QEMU SDHCI/media 真实时序 | 无模型；假错误已知 | 最小 SDHCI 状态模型（EXP-04） | §6.3 |

---

## 6. 子系统地图

> 每个子系统按统一模板：**定位 → 关键地址/ABI → 可 hook 站点 → 所有权/生命周期 → 价值（mod 或通用 RE）→ 风险 → 证据/验证**。  
> “通用 RE/背景知识”表示当前没有直接、安全的 mod 接口；理解它仍然有效，但不要为了“能 patch”而硬造入口。

### 6.1 UI / DMP / OpenVG / framebuffer

**定位**：官方 UI 由 CPU 画矩形/背景 + DMP SMAPH-H 执行 OpenVG 路径/文字/合成，输出到双 framebuffer；菜单/取景/回放共用一条 present 链。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| DMP GPU | `0x7C168000`，0x3000 | GIC INTID 256/257/258 | 【已实测】QEMU+真机 |
| DMP cmd1/cmd2 | `0x10D4/0x10DC`、`0x10E4/0x10EC`；kick `0x10D0/0x10E0/0x20F0/0x0C18/0x001C` | cmd1 几何、cmd2 着色/合成；双缓冲锁步 | 【代码推导】QEMU.md §3.1 |
| DMP 提交函数 | `0x064E5C0A`；调用者 `0x064E06CC` | 参数：`+0` l1 地址、`+4` l1 长度、`+8` l2 地址、`+12` l2 长度 | 【代码推导】LUMINOL_UI_FONT §3.2 |
| OpenVG 驱动 | `0x064FD35A`、`0x064F39EE`、`0x0660BCB0` | 裁剪/混合/填充寄存器写入 | 【代码推导】QEMU.md §3.1 |
| FB A | PA `0x8DA0A800`；VA `0x0DA0A800`；0x300000 | 1024×768 分配，有效视口 960×640 | 【已实测】QEMU/真机 |
| FB B | PA `0x8DD0A800`；VA `0x0DD0A800`；0x300000 | 同上 | 【已实测】 |
| Plane A/B | `0x8DC00000` / `0x8DF00000` | 工厂 OSD 自检平面；与 DMP buffer 有重叠 | 【代码推导】INDEX/QEMU.md |
| 像素格式 | word `0xRRGGBBAA`；小端字节 `[A,B,G,R]`；stride 1024 | 不是 `R,G,B,A` 字节序 | 【已实测】 |
| 扫描方向 | DDR 顶向下 `row 0..639, col 0..959`；OpenVG y=128..767 翻转 | DMP 硬件写时翻转 | 【已实测】 |
| 未初始化行 | `row 640..767` = `0xAAAAAAAA` | 不要当有效画面 | 【已实测】 |
| `surf` 对象 | QEMU 观测 `0x0B352D38` | `+0x04=0x0D758200` 非画面；`+0x08=1024×768`；`+0x10=B`、`+0x14=A` 固定；`+0x0E` u16 轮转索引 | 【已实测】QEMU_PHASE5_READONLY §4.1；playbook §5.2 |
| FDL/EGL 上下文 | `*(void**)0x0B14BF4C` → `0x0AC0ECAC`；EGL `0x065DAAB5`→`0x064C0D32` | 非 TLS 全局结构 | 【已实测】QEMU；UI_FONT §0.1 |
| VG 文本 API | `0x072A09B7`（create path）、`0x072A09F1`/`0x072A09BF`、`vgFinish 0x065D92CB` | 入参 UTF-8 + 12 B desc | 【已实测】QEMU |

**可 hook 站点**

| 站点 | 类型 | 适用 | 风险/注意 |
|---|---|---|---|
| `0x072890D8`（Thumb `0x072890D9`）；调用点 `0x072895F8/0x0728962E` | 官方 page compositor；当前代码在 `orig()` → `vgFinish()` 后 blend | 壁纸/背景合成首选 | **不是 pre-DMP**；pre-composite 分支已显式禁用；eglSwap 三站点是 pass-through；Phase 6 QEMU 已验证，真机壁纸待测 |
| `0x064C3CDB`（eglSwapBuffers）；BL 站点 `0x07290378` | present 包装 | overlay/后处理 | Phase 5 统计只有 `0x07290378` 命中，另两个 `0x07299282/0x072994D4` 未命中；Phase 6 三站点已 pass-through，壁纸改走 page/present hook |
| `0x0729036A` | UI 页面 swap 包装 | 页面级通知 | **不是逐帧**；不要当每帧回调 |
| `0x0728A3AC` / `0x0728A3B8` | page update / present hook | 导航后重绘 | 页面级，适合补最后一帧 |
| `0x068A35A6` | OnlineManual 菜单入口 | 替换菜单项/打开自定义 UI | 8/10 B 覆写，无 restore；会话生命周期待测 |
| `0x0683291D` | FN_UI_REPAINT | 退出后恢复官方菜单 | 仅恢复，不做业务 |
| `0x068243C0` | CDU JPEG 入口（见 §6.7） | 照片后处理 | 不是 UI |

**所有权/生命周期**

- FB A/B 由 DMP/EGL 交换；`surf+0x0E` 只表示轮转，不表示当前扫描源。**不要用字段猜 front/back**；用 screendump 多点比对，或两块都处理。  
- 官方 DMP 的 `irq surf` 硬件清屏会在同一次 swap 内覆盖 CPU blend；因此“写了但黑”通常是覆盖顺序，不是没写进去。当前有效路径是在 page compositor 的 `orig()` + `vgFinish()` 后 blend；不要在 eglSwap 后写 FB。  
- 壁纸 buffer `0x8F400000..0x8F660000` 是 feature 私有；退出/切换必须清理，避免 Live View 污染。退出 Hub 顺序按 page/present hook 架构：`set_suspended(0)` → `ui_wait_release` → `ui_sleep_ticks(30)`，不是 eglSwap 时代的“repaint → 1 帧 → un-suspend”。  
- 4 B hook 建议一次 `patch_u32` 写完整 `B.W`/`BL`；`B.W` T4 第二半字基值 `0x9000`，`BL` T1 基值 `0xD000`，不能混用。`g_swap_hits` 计的是 composite 次数，不是 eglSwap 命中数。

**二次开发价值**

- 自定义控制中心/菜单（已真机）；半透壁纸/背景（QEMU 3/3）；HUD/OSD overlay；截图/录屏辅助；字体本地化。  
- 也可以做“只读 UI 探针”：从 `surf`/FB 读取当前画面，不需要写。

**风险**

- 写错 buffer → 黑屏/闪烁；DMP 重绘 → 写了看不见；cache 未清 → 硬件读到旧帧；UI 任务里大循环 → 音频/看门狗饥饿；Live View 误判 → 取景被污染。  
- `0x0D758200` 不是画面；`0x8DC00000` 与 FB A 重叠，写 Plane A 可能破坏 DMP 帧。

**证据/验证**

- 真机：Phase 4 控制中心（直接画 FB）；Phase 5 壁纸/Phase 6 菜单仅 QEMU。QEMU：`screendump` + FB dump + `surf` 采样。  
- 验证“哪块在扫描”：screendump 与 A/B 多点比对（实测判别力 5/6 vs 1/6）。〔playbook §5.3〕

---

### 6.2 音频 / SFX / scratch 池

**定位**：program 内 28 项音效表 + 播放包装；`music` 分区是另一套 unsigned 8-bit PCM 采样库。Luminol 在 8 MiB 池里分配自定义 SFX。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| 音效表 | VA `0x06E35100`（PA `0x86E35100`），28×32 B | `+0` id；`+4` 采样 VA；`+0x14` PCM 字节数；`+0x18` 配置指针；`+0x1C` 标志=1 | 【已实测】真机+官方 V29 |
| 表读取 | `0x06479E5E` | `DAT_06479EEC + id*0x20`；`id<0x1C` | 【代码推导】RE_PROGRAM §4 |
| 线程核亲和 | `0x06479F66`；下游 `0x065084BA`、`0x0644DCB8` | **【勘误】实为 `s5_thread_core_allow()`（非播放控制）**；错误码 `ffee/ef/d6/d7/e7` | 【代码推导】src/sound |
| 播放包装/hook | `0x0647994C`（Thumb `0x0647994D`） | `r0=音效 ID`、`r1=音量 vol`（`vol=0` 被静音过滤） | 【已实测】真机 hook |
| 采样格式 | **48,000 Hz**（`0x064C034A` SP804 Timer #3 实证，取代旧 44.1 kHz 估算）、单声道、s16le；`+0x14`=点数×2，尾需 `>=2 KiB` 静音垫 | 与 `music` 的 u8 不同；ID 1/2/3 时长由 Timer #3 按 `1×size` 停止 | 【已实测】 |
| `music` 分区 | 3.5 MB，头 0x80 静音中点 | unsigned 8-bit PCM | 【已实测】DECRYPTED_PRODUCTS_ANALYSIS §3.8 |
| SFX 池（历史） | 早期 v1 曾用 `0x8F000000..`；现代请用官方 `0x067E2E80` (`tag=1`) | **注意：`0x0F000000..0x0F9FFFFF` 实为 `20_osdover.bin` 映射，禁写** | 【已实测】Luminol |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| 直接改表项 `0x06E35100 + id*0x20` | 替换采样地址/长度，立即生效 | 播放时实时读表；不要改到表外 |
| `0x0647994C` | 拦截播放/静音/可视化 | 参数 ABI 简单；跨热重启保留、拔电池清除 |
| `0x06479E5E` | 表读取包装 | 影响所有音效，慎用 |
| SFX 分配器（Luminol） | 从池中划 slot | 必须登记，不能碰 live slot |
| `0x0644DCB8` | 下游 mask/通道 | 可能影响系统提示音 |

**所有权/生命周期**

- 池的 `0x8F000000..0x8F0C0000` 是池头/回绕区；`0x8F0C0000..0x8F0E0000` 已登记给 LUT work/snap（仍属官方池）；`0x8F0E0000..0x8F1F0000` 是旧 MemDiag 区，现空闲但未登记；`0x8F200000` 是当前 SFX first-fit 起点。  
- SFX slot 必须 1 KiB 对齐、尾部 2 KiB 零，防 DMA 越界；播放期间不能重用/改写。  
- `music` 与 program 音效表是两套格式，替换时不可混淆。

**价值**

- 自定义对焦/快门/提示音；静音；音频可视化；开机音；游戏/DOOM 音效。  
- 通用 RE：音频路由、DMA、codec 初始化仍未完全逆向。

**风险**

- 覆盖 live 音频 → 爆音/静音/系统错误；slot 未对齐 → DMA 越界；表项长度错 → 读越界；池内放元数据 → 延迟爆炸。  
- `0x8F200000` 写零曾触发系统错误，说明池的“Zero”不等于空闲。

**证据/验证**

- 真机：Focus Beep Mute（Phase 4）；自定义 SFX/池分配为 QEMU 验证。QEMU：`PVC03V_AUDIO_CAPTURE` 可抓 DMA（`0x7C140600`）。  
- 验证分配：MemDiag 只能作参考，不能当空闲证据；以分配器注册表为准。

---

### 6.3 Media / SDHCI / exFAT / VFS

**定位**：SD 卡由 ThreadX 侧 SDHI 驱动独占；program 内原生 FAT32/exFAT；Luminol 通过官方 VFS 读写 `a:\`/`b:\`。QEMU **没有** SDHCI 模型，因此有假 media timeout。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| SDHCI 控制器 | `0x7C300000` / `0x7C302000` / `0x7C304000` | 仅 `0x7C304000` DTB status=okay；49.5 MHz；IRQ 59/60 | 【代码推导】DEV_ASSIST §1 |
| SDD_Read | `0x863C0504`（Thumb `0x863C0505`） | `r0=ctx`；`r1=&{u32 buffer_phys(bit31=0), u8 unit=1}`；`r2=count`；`r3=LBA`；返回 0 成功 | 【已实测】真机 |
| SDD_Ioctl | `0x863BFE16`（Thumb `0x863BFE17`） | `(ctx, cmd, arg1, arg2)`；cmd 8 = GetSectorSize | 【已实测】 |
| 上层包装 | `0x863CA4C0` | 确保 SD 打开再转发 SDD_Read | 【代码推导】VERIFIED_FACTS §10 |
| ctx（服务模式） | `*(u32*)(0x88AB0774+0x30)` = `0x88AB07A4` | `[ctx]=card_info`、`[ctx+4]=unit` | 【已实测】 |
| ctx（正常模式） | 全局 `card_info=0x08AF57C8`；扫 `0x88AB0000..0x88AB1000` 找 `[W]==card_info && [W+4]==1` | 同位置直接存 card_info，不是 ctx | 【已实测】 |
| SDMA 窗表 | `0x06FF11B0`，4×16 B | `[0..0x3FFFFFFF]→+0x80000000`；`[0x40000000..0x7FFFFFFF]→+0xC0000000`；**bit31 必须 0** | 【已实测+代码推导】 |
| VFS open | `0x0685C661` | `open(f, path, share=2, mode=0/1/2)` | 【已实测】真机 |
| VFS close | `0x0685C813` | `close(f)` | 【已实测】 |
| VFS read | `0x0685C821` | `read(f, buf, len)`；返回字节数；`>=0x80000000` 错误 | 【已实测】 |
| VFS write | `0x0685C851` | `write(f, buf, len)` | 【已实测】 |
| VFS seek | `0x0685C881` | `seek(f, off, whence)` int64 | 【已实测】 |
| VFS size | `0x0685C905` | `size(f)` int64 | 【已实测】 |
| vfs_mount | `0x065D3FBA`（Thumb `0x065D3FBB`） | 同步 IPC(0x29) 挂载；返回 0 时驱动器表就绪 | 【代码推导】 |
| 挂载 Hook #1 | `0x0646F8DC`（`bl 0x65d3fba`） | 正常模式存储任务挂载 | 【已实测】真机 |
| 挂载 Hook #2 | `0x0646FE98`（`bl 0x65d3fba`） | 槽 1/2 自动挂载 | 【已实测】真机 |
| exFAT 驱动 | `0x0642xxxx` | VBR 校验 `0x06429DB2`；挂载 `0x06429E1C`；字段解析 `0x0642978A` | 【代码推导】RE_EXFAT |
| MSHUT 机械快门状态机 | `0x067AFE58` 轮询 `0x08AB0EB4+1` | **【勘误】实为机械快门 MSHUT 驱动**（非 SDHCI/media）；QEMU 无物理快门反馈约 100 s 触发错误 | 【已实测】真机+QEMU |
| 错误分发 | `0x067B0064` | UI event 8 / code `0x201`：“请关闭相机，然后重新打开” | 【已实测】QEMU |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x0646F8DC/0x0646FE98` | 开机 SD 模块加载（Luminol） | 挂载返回 0 后、无锁；先调原 `vfs_mount` |
| `0x0685C661..C905` | 文件读写/日志/配置 | 函数级 hook，保持 ABI；注意 share/mode |
| `0x863C0504` | 直接扇区读写（exfat_load） | 低层、危险；ctx/bit31/unit 必须正确 |
| `0x067AFE58` / `0x067B0064` | MSHUT 机械快门超时错误分发 | 只建议 QEMU 门控；真机不要屏蔽（MSHUT 状态机实为 `0x08AB0EB4` + `0x0657A54E`/`0x0657A618`/`0x067B0A18`） |
| `0x065D3FBA` | 挂载原语 | 不要在持锁上下文重入 |

**所有权/生命周期**

- SD 卡由 ThreadX 驱动独占；Linux 侧不自动挂载 SD。  
- ctx 在服务模式与正常模式不同；正常模式必须扫描，不能硬编码 `0x88AB07A4`。  
- VFS 文件对象 28 B（7 words），由调用者分配；close 后失效。  
- `exfat_load.bin` 只依赖 SDD_Read，不挂载 VFS；目标 `0x86382000`，≤184 KiB。

**价值**

- SD 模块加载（Luminol 主线）、日志/配置、照片导入/导出、exFAT 侧载、离线测试卡。  
- 通用 RE：SDHCI 寄存器级初始化、卡检测、DMA 时序仍未完全逆向。

**风险**

- 文件系统写坏/卡状态错乱；DMA 缓冲 bit31/未对齐 → `0xA`；在中断/持锁上下文调用 VFS → 死锁；QEMU 假错误误导。  
- 不要直接写 SDHCI 寄存器；不要让 Linux 侧和 ThreadX 同时挂载。

**证据/验证**

- 真机：`SDD_Read`/`exfat_load`/VFS 挂载；QEMU：无 SDHCI，media timeout 假错误已知。  
- 验证 SD 路径：先用只读 `SDD_Read` 读 LBA0，检查 `55AA`；再跑 exFAT 用例；最后才写。

---

### 6.4 USB / Service / 真机调试

**定位**：服务模式 USB 是 RAM 读写/调试通道，不是刷机通道；可注入易失 payload、读标记、改 RAM。持久化必须走官方更新器。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| USB ID | `04da:2370` | USB2.0 High Speed；SuperSpeed 会复位 | 【已实测】 |
| 读块 | opcode `0x5C` | 1 KiB 对齐，一次 1024 B | 【已实测】 |
| 读半字 | `0x9B` | 2 B | 【已实测】 |
| 写半字 | `0x9C` | 一次 2 B；奇数字节补 0 | 【已实测】 |
| 无执行/无 flash | — | 服务协议没有 execute/flash 命令 | 【已实测】 |
| 服务模式进入 | `PLAY + AF-ON` 开机；驱动拨盘单拍 + AF-ON+PLAY | `0x062B5C26=2` | 【已实测】 |
| 自动关机 | 空闲 4–7 分钟 | push 要贴近用户行动 | 【已实测】 |
| 注入洞 | `0x86370000`（旧称 256 KiB 洞） | **实际 0x06360000..0x063B0000 是官方运行期区**；只可作易失 payload，不是持久家 | 【已实测】PROGRAM_RAM_IMAGE_DELTA |
| focus hook | `0x8647994C` | 原指令 `f0b591b00d460446`；热重启保留、拔电池清除 | 【已实测】 |
| QEMU SVC | `PVC03V_SVC=1` | 读白名单 `{0x35,0x38,0x5C,0x75,0x9B}`；`0x9C` 需 `allow_write` | 【代码推导】DEV_HARNESS |
| QEMU GDB 蹦床 | `0x0F180000` | 调试入口 | 【代码推导】DEV_HARNESS |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x0647994C` | 服务模式 payload 入口（半按快门触发） | 只用于实验；不是持久加载器 |
| 服务 USB 读写 | 读 RAM/标记/诊断 | 一次 1 KiB/2 B，慢；大模块应走 SD |
| QEMU SVC | 自动化测试/断点/dump | 仅 QEMU；真机走 pyusb |
| `0x063C8BE2` / `0x063CA7A6` | 早启动恢复/盲刷门 | **只读理解，不要改** |

**所有权/生命周期**

- 服务模式是易失 RAM 环境；hook 跨热重启保留，拔电池/深复位清除。  
- `0x06370000` 写入的代码在拔电池后可能仍在（历史观察），但**不可依赖**；官方每次冷启会重载 `program` 代码区。  
- 服务模式不要写 flash；没有官方命令。

**价值**

- 快速 RAM patch/实验、读标记、调试、恢复（通道 3）；不是最终用户路径。  
- 通用 RE：USB 协议、端点、DMA 细节。

**风险**

- 服务模式自动关机导致实验中断；大二进制注入慢；写错地址（尤其 `0x06380000`）延迟崩溃；误以为可刷 flash。  
- 不要用服务 USB 写 NAND；不要把 `0x06370000` 当持久加载地址。

**证据/验证**

- 真机：多轮 push/restore、probe、exfat_load；QEMU：SVC 自检、`s5_status.py`。  
- 验证 payload：先读回原字节，再写，再读回；记录恢复路径。

---

### 6.5 eep_ow / 配置持久化 / 哨兵

**定位**：官方 EEPROM 影子分区 + NAND 提交；Luminol 复用 `eep_ow` 未使用扇区保存 64 B LMCF 配置和 LUT 槽位。**这是真机已验证的持久化路径，但边界极窄。**

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| eep_ow_a 影子 | VA `0x062A0000..0x062C0000` | 128 KiB；运行期被官方改写 | 【已实测】 |
| eep_ow_b 影子 | VA `0x062C0000..0x062E0000` | 128 KiB | 【代码推导】literal pool dst |
| eep_adj 影子 | VA `0x062E0000..0x06300000` | 128 KiB | 【代码推导】 |
| eep_fix 影子 | VA `0x06300000..0x06320000` | 128 KiB；与 `eep_fix` 仅差 5 B | 【已实测】 |
| LUT 槽 0 | `0x062B6000..0x062B6C00` | 原厂 `Vlog_709`，头 `0x0001BEEF` | 【已实测】 |
| LUT 槽 1..4 | `0x062B6C00 + n*0xC00` | Set1..Set4；每槽 2,920 B 有效 | 【已实测】 |
| 槽哨兵 | `+0xBFE` 每槽 | `0xDBDB/0x717F/0x76FC/0x484F/0xD184` | 【已实测】 |
| LMCF | `0x062BA000..0x062BA1FD` | 64 B v1；CRC32 | 【已实测】 |
| LMCF 哨兵 | `0x062BA1FE` | `0xDF19`；**绝不能覆盖** | 【已实测】 |
| 提交函数 | `0x068324CB` | `s5_eep_ow_commit_save()`；无参；A/B NAND ping-pong | 【已实测】真机 |
| eep 影子刷新 | `0x068C351C` | 更新器写 flash 前用机身影子覆盖容器镜像 | 【代码推导】RE_PROGRAM §3 |
| eep_act 应用 | `0x068C37CE` | eep_act_a/b | 【代码推导】 |
| eep_fix 修复 | `0x06867E0A` | `+0x1C020/+0x1C040` 参数修复 | 【代码推导】 |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x062BA000` LMCF | 模块配置 | 可用 510 B（0x1FE）；结构 64 B；CRC 覆盖 `+0x10..+0x3F`；先校验哨兵 |
| `0x062B6000+` LUT 槽 | 机内 LUT | 只写 1..4；每槽 ≤2,920 B；保留 `+0xBFE` |
| `0x068324CB` | 提交 NAND | 无参；不要在频繁路径调用；QEMU 需 `FLASH_ALLOW_WRITE` |
| `0x068C351C` | 官方影子刷新 | 只读理解；不要替换 |

**所有权/生命周期**

- 五个 LUT 槽各自有哨兵；槽 0 原厂保护，不要写。  
- LMCF 与 LUT 槽共享 `0x062B6000..0x062BA200` 区域；地址边界必须按 `file_off = VA - 0x062A0000` 计算（不是 `-0x062B0000`）。  
- A/B ping-pong 由官方提交函数管理；不要自己写 NAND。  
- QEMU 默认 `FLASH_ALLOW_WRITE=0`：`commit` 只写 RAM 影子，NAND 不落盘；测试若只看 `0x062BA000` 会假通过。

**价值**

- 控制中心配置、LUT 槽位、静音/主题/功能开关；A/B 持久化；真机已验证。  
- 通用 RE：eep 分区布局、校准参数、A/B 选择算法。

**风险**

- 覆盖哨兵 → 官方拒绝/配置丢失；写错槽 → LUT 损坏；直接写 eep 分区 → 校准/对焦参数损坏；QEMU 假持久化。  
- `eep_ow` 是机身校准数据，**不是普通配置分区**；只使用明确未占用的 `0x1A000` 扇区。

**证据/验证**

- 真机：Phase 4/5/6 配置保存、冷启保留、哨兵 `0xDF19`；QEMU：LMCF CRC、A/B、LUT 槽哨兵——**测试脚本未开 `FLASH_ALLOW_WRITE`，只验证 RAM 影子，不是 NAND 落盘**。  
- 验证持久化：开 `PVC03V_FLASH_ALLOW_WRITE=1` + `PVC03V_FLASH_SAVE`，提交后重启 QEMU，读回 NAND 镜像；不要只看 RAM。建议 commit 前后都复检哨兵（当前代码写后未复检）。

---

### 6.6 更新 / 解密 / 验签

**定位**：官方 UPD 容器 + 5 轮 AES-128-CBC + ECDSA-P256 + SHA-256；更新器只在 program 内。Plan B 是 4 B 补丁，允许无签名容器但保留 CRC32/分区 SHA。**这是最强大的持久化 patch 面，也是最高风险。**

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| 更新器主函数 | `0x0686749E`（PA `0x8686749E`） | 48 表项、五项目集齐门、三步 flash 编程 | 【已实测+代码推导】RE_PROGRAM §3 |
| 验签全链 | `0x068C6DFA` | ECDSA + 分区 SHA + CRC32 | 【已实测】 |
| 签名开关 | `0x0631801A`（u16） | ==1 同时跳 ECDSA 与全部分区 SHA | 【已实测】用户确认 |
| Plan B 补丁 | `0x068C70A4`：`99f86800 → f8e700bf` | `b #0x068c7098; nop`；跳过 ECDSA 但保留 CRC/SHA | 【已实测】真机 |
| ECDSA 公钥 | `0x06F53722`、`0x06F537C0` | 仅存在于 program | 【已实测】48 分区普查 |
| P-256 素数 p | `0x06F0D8D8` | 仅 program | 【已实测】 |
| AES key 槽 | `0x08AB4E88` | 16 B live key；V29 值 `194364775255595d04e48de2b15e5c2c` | 【已实测】 |
| AES 算法 | 5 轮 AES-128-CBC | key=slot88；IV=entry+0x3C；data=0x200+tag32；n=size&~0xF | 【已实测】41/41 |
| S-box / Te0 | `0x06F50454` / `0x06F50654` | 标准 AES S-box/Te0 | 【代码推导】 |
| set IV / set key / decrypt | `0x068550D4` / `0x068550EC` / `0x068551A4` | vtable +0x08/+0x0C/+0x24 | 【代码推导】 |
| key expansion / CBC | `0x068C044A` / `0x068C05B2` | AES 标准实例 | 【代码推导】 |
| ECDSA wrapper | `0x068C08C6` | P-256 verify | 【代码推导】 |
| SHA | `0x068C32FA` | SHA-256 compress | 【代码推导】 |
| 更新控制 | `0x06318000` | BSS 运行时填充；`+0x1A` 签名开关 | 【代码推导】 |
| 全局结构 | `0x0C11DA38` / `0x0C2110A4`（S+0x334=mode） | 更新流程全局 | 【代码推导】 |
| postboot5 worker | `0x87F4D32E` | WACM/upload 状态机，不是验签器 | 【代码推导】 |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x068C70A4` | Plan B 永久补丁 | 只改 program；必须保留 CRC/SHA；先 QEMU 三用例 |
| `0x0631801A` | 临时跳签（服务模式） | 易失；复位归零；不要依赖 |
| `0x0686749E` | 主动调用更新器 | 需要完整栈/回调/缓冲区；风险高 |
| `0x068C6DFA` | 验签入口 | 只读理解；不要绕过 SHA |
| `0x0680972E/0x06809758` | 官方 NAND 写原语 | **只由更新器调用**；不要手写 |

**所有权/生命周期**

- AES key 在 RAM 槽 `0x08AB4E88`，不是容器内；静态镜像全零。  
- 每分区 IV 在表项 `+0x3C`；不是 key。  
- 更新器五项目集齐门：loader1+loader2+loader3+program+storage 全非零才进第二遍；官方 V29 走免门路径（storage 缺省 0x1240000）。  
- 三步写：loader 链第一片、program+storage 第二片、其余表项按 512 B 扇区第三遍。  
- NAND 是稀疏 FTL（`sp0=59 ff <logical_blk>`），**严禁裸写**；必须走官方更新器。

**价值**

- 自定义固件/版本号/菜单文字（Plan B 真机）；官方回滚；容器研究；QEMU 密码学三用例。  
- 通用 RE：更新器状态机、A/B、FTL、ECDSA/AES 实现。

**风险**

- 刷坏 boot 链/EEPROM → 变砖；签名/CRC 错 → 拒绝或写坏；Plan B 只对已刷过该补丁的机器生效；QEMU 与真机 build 差异。  
- 绝不要把 `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge` 放入自定义包。

**证据/验证**

- 真机：V2.7/V2.8/V2.0 刷入与回滚；QEMU：`strict=1, skip_sw=0` 三用例；容器 47/47 SHA。  
- 验证新包：先 `s5_upd_verify_full` 只读预检，再 CRC32 互锁，再写；保留官方 V29 回滚。

---

### 6.7 CDU / JPEG / LUT 图像路径

**定位**：CDU 是硬件 JPEG 编码入口；Luminol 在 `0x068243C0` 挂 4 B Thumb-2 `B.W`，按当前 View Assist LUT 处理 NV16 照片帧。RAW 不受影响。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| CDU 入口 | `0x068243C0` | 原 `2de9 f043`（`stmdb sp!,{r4-r9,lr}`） | 【已实测】字节 |
| 锚点 +4 | `0x068243C4` | `0446 0068`（`mov r4,r0; ldr r0,[r0,#0]`） | 【已实测】 |
| 回跳 | `0x068243C5` | 重放 prologue 后回跳 | 【代码推导】 |
| 回放防二次叠加 | `0x066AE770` | `13d0 → 13e0`（`beq.n`→`b.n`） | 【已实测】字节 |
| View Assist 状态 | `0x08BDC310`（va_mon）、`0x08BDC330`（va_id） | 1=监看开；0..4 槽位 | 【已实测】 |
| LUT 槽指针 | `0x08A9D47C[0..4]` | ROM 初值 `0x070BDE34` → `0x062B6000+i*0xC00` | 【已实测】 |
| LUT 格式 | 2,920 B `0x0001BEEF` | 9³ 八分体打包 | 【已实测】QEMU oracle |
| 八分体映射 | `0x06E39EB4` | 1,458×u16 Panasonic 映射 | 【已实测】 |
| 协作让出 | `0x066C23E9` | `dly_tsk(ticks)` | 【代码推导】 |
| 过滤字段 | `ch==0 && packed==0 && sampling==1 && y/uv>=0x10000000` | NV16 照片帧 | 【代码推导】 |
| 跳过 | `out_jpeg==0x10000000` | 回放/解码路径 | 【代码推导】 |
| 缩略图 | `w<=320 && y_addr==g_last_thumb_y` | 去重 | 【代码推导】 |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x068243C0` | LUT/JPEG 前处理 | 4 B `B.W`；保存 r0-r3/ip/lr；重放原 prologue；回 `0x068243C5` |
| `0x066AE770` | 回放防二次叠加 | 可选；可实时开关并还原 |
| `0x08BDC310/0x08BDC330` | 读当前监看状态 | 只读；不要伪造 |
| `0x08A9D47C` | 槽指针表 | 只读；写槽内容而非指针 |
| `0x06E39EB4` | 复用官方八分体映射 | 只读 |

**所有权/生命周期**

- CDU 描述符 `r0` 指向帧描述；`+0` 字段、宽高、Y/UV 地址、`out_jpeg` 等由官方填充。  
- `0x068243C0` 每次照片/缩略图编码都会进；必须严格过滤，避免处理回放/非照片。  
- 写 LUT 槽必须 ≤2,920 B，保留 `+0xBFE` 哨兵；槽 0 保护。  
- 处理前后要 cache clean/invalidate，硬件 JPEG DMA 才读到新像素。

**价值**

- 机内 LUT 直出（Fast/Lossless/BW）；自定义 JPEG 前后处理；缩略图一致；未来加水印/降噪/色彩。  
- 通用 RE：CDU 描述符、JPEG 引擎、NV16 格式、硬件编码时序。

**风险**

- 24MP 全帧处理可能超时/掉帧/看门狗；cache 操作错误 → 花屏/旧帧；过滤不严 → 回放二次叠加/非照片损坏；描述符字段猜错 → 越界。  
- Phase 6 仅 QEMU 验证；真机首次建议 `RAW+FINE` 单张试拍，确认 JPEG 色彩、回放、`.RW2` 无损。

**证据/验证**

- QEMU：`luminol_phase6_lut_qemu_test.py` 三种引擎像素级 oracle、跳过条件、缩略图去重、回放开关、eep 哨兵。  
- 真机：待测（Phase 6 handoff 明确“真机未实测”）。  
- 验证顺序：只读 `va_mon/va_id` → 小图 → 单张 RAW+JPEG → 连拍/24MP → 回放。

---

### 6.8 字体 / 资源 / OSD

**定位**：`osdover` 是 10 MiB FDL 矢量字库/OSD overlay；`osddata` 是主图形资源；官方 UI 通过 FDL 上下文 + OpenVG 路径渲染文字。

**关键地址与 ABI**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| `osdover` | 10,485,760 B；magic `FDL Font` | 矢量字形 + UTF-16 字符串 | 【已实测】 |
| FDL 检查 | `0x06867C82` 比较 9 B；`0x06867E50` = `"FDL Font"` | 失败串 `0x06867E30` "OSD_DATA data addr mismatch." | 【代码推导】UI_FONT §3.1 |
| storage 资源 | `0x41260000` | FDL 资源装载地址（文档） | 【代码推导】UI_FONT |
| FDL 全局 ctx | `*(void**)0x0B14BF4C` → `0x0AC0ECAC` | postboot1 BSS 静态槽；互斥锁 `0x06F4968C` | 【已实测】QEMU |
| EGL ctx | `0x065DAAB5` → `0x064C0D32` | 单一静态全局，非 TLS | 【代码推导】 |
| 文本 create path | `0x072A09B7` | `VGPath s5_text_create_path(const uint8_t desc[12], const char *utf8)` | 【已实测】QEMU |
| 文本 API | `0x072A09F1` / `0x072A09BF` | 两步 UTF-8 矢量文本 | 【已实测】QEMU |
| vgFinish | `0x065D92CB` | 提交 DMP | 【已实测】 |
| 字形解码 | `0x072A7E6A` | 16 位增量 → MOVE/LINE/CUBIC/CLOSE | 【代码推导】 |
| 单字形绘制 | `0x072A7F8A` / `0x072A810A` | 取字符/度量 → glyph path | 【代码推导】 |
| VG path 包装 | `0x072A3296` / `0x072A336A` / `0x072A33C4` | create/append/draw | 【代码推导】 |
| 菜单字符串 | `osdover @0x880208` | 14 B UTF-16LE “在线使用手册” | 【已实测】 |
| 字形覆盖 | 我/要/玩/原/神/启/动 | 均在 FDL 字库；全角 `！`(U+FF01) 缺字 | 【已实测】 |

**可 hook 站点**

| 站点 | 用途 | 注意 |
|---|---|---|
| `0x072A09B7` | 用官方 FDL 渲染自定义文本 | 需要全局 FDL/EGL ctx；绘制期间关 scissor，完成后恢复 |
| `0x068A35A6` | 替换菜单项/打开自定义页 | 菜单入口不传 ctx；会话生命周期待测 |
| `0x06867C82` | 只读理解 FDL 装载校验 | 不要改校验 |
| `osdover` 资源 | 持久改菜单文字 | 只能通过官方更新器写；QEMU 可改镜像 |

**所有权/生命周期**

- FDL 上下文是全局静态，带互斥锁；不要在多任务并发调用而不加锁。  
- 字体路径是 OpenVG 路径，绘制到 DMP 当前 buffer；受 UI 状态/裁剪/矩阵影响。  
- `osdover` 是资源分区，不是内存堆；运行时修改需重刷资源分区（官方更新器）或 QEMU 镜像。

**价值**

- 自定义菜单文字/本地化/覆盖层；复用原厂矢量字体（无需带字库）；通用 RE：FDL 格式、字形缓存、OSD 资源。

**风险**

- 直接写 `osdover` 资源 → 字库损坏/菜单花屏；FDL ctx 并发 → 崩溃；坐标/矩阵错误 → 文字倒置/越界；全角字符缺字。  
- 不要在 UI 任务里做长文本布局/大循环。

**证据/验证**

- QEMU：Phase 2 控制中心用 FDL 字体渲染中文；真机：菜单项 `我要玩原神` 通过资源补丁显示。  
- 验证文本：先用 `0x072A09B7` 画短 ASCII → 中文 → 多行；每次 `vgFinish` 后截图。

---

### 6.9 电源 / dram_sleep / usbcharge

**定位**：电源管理大部分是通用 RE/背景知识；`dram_sleep` 是深睡 DDR 保持微码，`usbcharge` 是独立充电 MCU 固件。**不要改。**

**关键地址与事实**

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| 电源拨杆 | `0x7F081000` bit4 active-low | 0=ON；QEMU 默认 ON | 【已实测】QEMU+真机 |
| 主电池 ADC | Block 0 ch11 `0x7F030040` | 阈值表 `0x06319100..0x06319140`；满电 `>0x35E`；低于 `0x255` 自动关机 `0x066C1486(4)` | 【已实测】QEMU+真机 |
| 热待机 | 电源 OFF 保留 DRAM | `0x8F300000` 标记区/缓存资源保留；拔电池 ≥3 s 才冷启 | 【已实测】真机 |
| dram_sleep | 6,144 B Thumb；`0xb51f` 起手 | 深睡 DDR 保持微码；与 loader2 本体共享双通道模块驱动 `0x7C3C0000/0x7C3E0000` | 【代码推导】src/boot |
| usbcharge | 131,072 B；magic `USBCHARGE` | 独立充电 MCU 固件（**STM32 Cortex-M0**，非 F1/M3）；与主 SoC 仅共享电源域 | 【已实测】Luminol |
| 电源域/DMP | `0x7C160000..0x7C16013F` | 请求/应答寄存器 | 【代码推导】QEMU.md |

**可 hook 站点**

- 只读：电源 GPIO、ADC、`dram_sleep` 状态；不建议 hook。  
- 若要做低电提示/电池 UI，读 ADC 即可，不要改关机阈值。

**价值**

- 通用 RE/背景知识：电源序列、DDR 保持、充电 MCU、热待机语义。  
- 对 Luminol 的关系：解释为什么 `0x06370000` 跨下电保留、为什么 `once_flag` 必须放 `0x06351FF0`、为什么刷 NAND 后必须拔电池。

**风险**

- 改 `dram_sleep`/`usbcharge` → 睡眠/充电/开机异常，可能无法恢复；改电源阈值 → 误关机/过放。  
- 不要把“电源 OFF”当冷启；NAND 重载只在真正冷启。

**证据/验证**

- 真机：热待机/冷启、低电关机；QEMU：ADC ch11 `0x380`、电源拨杆。  
- 验证新电源逻辑：先 QEMU，再真机只读；不要写 PMIC。

---

### 6.10 启动/加载器/模块窗口（与 Luminol 的关系）

**定位**：boot 链细节见 §3；这里只列与“常驻模块”相关的契约。

| 项 | 地址/值 | 说明 | 证据 |
|---|---|---|---|
| Stub | `0x06351000`，1,382 B | `data=0,bss=0`；两个 `bl` 挂载点 | 【已实测】真机 |
| 启动锁存 | `0x06351FF0` | `once_flag/mount_calls`；随 NAND 重载复位 | 【已实测】真机 |
| ctx 页 | `0x06370000` | `luminol_ctx_t`；跨 dram_sleep 可能保留 | 【已实测】 |
| 模块窗口 | `0x06371000..0x06380000` | 当前 `.text/.data/.bss`；BSS 末 `0x0637E1F3` | 【已实测】 |
| 挂载 Hook | `0x0646F8DC` / `0x0646FE98` | 原 `bl 0x65d3fba`；改 `bl 0x06351000` | 【已实测】 |
| VFS API | `0x0685C661..C905` | open/close/read/write/seek/size | 【已实测】 |
| 安全跳过 | `Q.MENU 0x7F08106C` bit4 low | 按住开机 → 1 秒回纯净 | 【已实测】 |
| 模式守卫 | `0x062B5C26==2` 服务模式；`0x08AA96F4!=0` 镜头救砖 | Stub 直接返回 | 【已实测】 |

**价值**：零 USB、零刷机、开机自动加载 SD 模块；快速迭代（约 5 秒一轮）；可热补丁/恢复。

**风险**：模块 BSS 越过 `0x06380000`；`once_flag` 放错地址导致不重载；Stub 与官方挂载点竞争；模块死循环拖死 UI/看门狗。

**证据/验证**：真机 Phase 3/4/5/6；QEMU Gate A/B/C；`read_diag()` 96 B 结构。

---

### 6.11 平台、Linux、psm、协处理器（通用 RE / 背景知识）

> 这些子系统目前没有“安全、直接、可复用”的 mod 接口；完整理解它们仍是有效成果。标为**通用 RE/背景知识**，不要为了 patch 而硬造入口。

**平台**

- SoC：`panasonic,pvc03v`；4×Cortex-A7 + GIC-400；2 GiB DDR；Linux 3.18.18（gcc 4.8.5，Buildroot 2017.02，构建 2025-06-12）。〔DECRYPTED_PRODUCTS_ANALYSIS §3.1；RE_VMLINUX〕
- DTB：5×PL011 UART（仅 `0x7F050000` okay）、3×SDHCI（仅 `0x7C304000` okay）、USB DWC3、GIC、SP804 27 MHz。UART0 115200 是 Linux console；rootfs 通过 slram 内存盘。  
- Linux 侧：rootfs1（root）+ rootfs2（`/mnt/rfs2`）；psm 是 238 项遥控 API（类型表有 236 项口径，见 `RE_PSM_CGI §3.2`）；cam.fcgi 是薄转发器；串口免密 root（拆机）。〔DEV_ASSIST §3；RE_PSM_CGI〕

**协处理器**

- `ipu/rc/nr/hm/hr` 五族；统一容器头 12 B 零 + `0x92A0C000`@0x0C + `c03c`@0x28 区；`hm_d_nw`/`hm_d_nw_sng` 是 CDNN/PVANET-lite 权重（6 类/3 类）；`hm_d_ddr` 含 `MC891/hudet/detect.c`。  
- `41_hm_c_ddr` 经正式仓库实证为 **CEVA-XM4 DSP 固件（加载至 `0x84268000`）**，解释了为何此前按 ARM Thumb 反汇编 0 命中；`ipu_data` 全 0；`nr/rc` data 有表结构。  
- 装载者/执行环境未完全定位；`0x92A0C000` 等字面量在 program/postboot/boot 静态引用为零 → 运行时指针或 Linux `request_firmware` 链。〔DECRYPTED_PRODUCTS_ANALYSIS §3.5；DEV_ASSIST §2.7〕

**psm / cam.fcgi**

- 链路：手机 → lighttpd → cam.fcgi → `/tmp/unix_sockstream_psm_cgi` → psm；488 B 固定消息；GET/POST；238 类型 API。  
- cam.fcgi 边界审计 PASS；psm 分发链有界；0x4ef50 是内部 XML 生成器，不是远程溢出。  
- 对 Luminol 的价值：网络遥控/状态读取的通用 RE；不是当前主线 patch 面。

**按键/输入表**

- `keyevent_tbl` **实际起始 VA `0x06F1003C`**（**【勘误】** 早期按 `0x06F10040` `{name_ptr, code}` 解析存在 4 字节错位；实证布局为 `0x06F1003C` 起 129 项 ×8 B **`{u32 code, const char* name}`**，与 `KEY_UP=0x4 / KEY_DOWN=0x8 / KEY_SHUTTER_HALF=0x100` 完全一致）；`0x08AA89E4` 是 23 项硬件 raw→cooked 表；轮询器 `0x06544974`；分发器 `0x0663EB5A`。  
- 隐藏功能名：`COLOR_BAR`、`TEST_TONE`、`FORMAT_SD_CARD`、`FACTORY_WIFI_TEST`、`NOTIFY_OVERHEAT`、`SYSTEM_FREQUENCY`。  
- 可作为按键注入/快捷键的通用 RE 资产；当前 Luminol 只用 GPIO 轮询。

---

## 7. 常见误判与反例（每条都能省几小时）

| # | 错误假设 | 正确事实 | 如何快速验证 |
|---:|---|---|---|
| 1 | `0x06380000` 之后是一块独立 overlay，可以随便用 | 它是 `0x06360000..0x063B0000` 官方运行期清零/装入区的一部分；`0x06380000` 只是经验红线，不是架构边界 | 对 `s5_program_ram.bin` 统计：`0x06360000..0x063B0000` 全 0；镜像全 FF；官方 `0x068321FE` 搬运 `0x50000` B 到 `0x06360000` |
| 2 | `0x0F000000..0x0F9FFFFF` 是可用的 Scratch RAM / 音频池 | **【勘误】它是 `20_osdover.bin` 的 10 MiB 实时映射（`0x0F300000` 为英文 OSD 指针表），严禁写入，写入必致 UI 崩溃** | 在真机/QEMU 读 `0x0F300000` 可见英文 OSD 指针表；动态内存统一走 `0x067E2E80` (`tag=1`) |
| 3 | `0x0D758200` 是 framebuffer/画面 | 它是 `surf+0x04` 的稀疏 UI 纹理/命令数据；按 960×640 解码与截图不符 | QEMU dump 该 3 MiB，统计非零块；与 screendump 逐像素比对，不匹配 |
| 4 | `surf+0x0E` 表示当前显示/front/back | 它是 u16 轮转索引（f0/f1=0、f2=1）；`+0x10` 固定 B、`+0x14` 固定 A，不是 front/back 标志 | 三次采样 `surf+0x0E/+0x10/+0x14` + FB A/B 内容 + screendump 多点比对 |
| 5 | 只要进 OnlineManual 就能一直停留/替换菜单不会被打断 | 用户线索/工程经验称约 50 s 会话超时；**当前 notes 无实测常数**，不能依赖长驻 | hook `0x068A35A6` 记录进入/退出时间；空闲 60 s 观察是否自动返回；按任意键看是否续期 |
| 6 | QEMU 里弹出的“请关闭相机，然后重新打开”是固件 bug 或 SDHCI 超时 | **【勘误】`0x08AB0EB4` / `0x067AFE58` 实为机械快门 MSHUT 驱动（非 SDHCI）**；QEMU 无物理机械快门反馈，约 100 s 触发 `0x067B0064`（event 8/code 0x201）；真机不走该门控 | 对比 `Luminol/plugins/shutoff.c` 对 `0x08AB0EB4` + `0x0657A54E`/`0x0657A618` 的实机控制 |
| 7 | `program.bin` 与 `s5_program_ram.bin` 逐字节相同 | 4,071 页中 182 页不同（4.47%）；差异集中在 eep 影子、`0x06320000..0x06350400`、`0x06360000..0x063B0000`、构建戳 | 4 KiB 页比较；看 `PROGRAM_RAM_IMAGE_DELTA` 的 182 页表 |
| 8 | 读出来是 `0x00`/`0xFF` 就是空闲 | `0x06380000` 运行期全 0 但官方复用；镜像 FF 也可能运行期装入 | 写 `0xA5` 哨兵 → 走完整 UI → 读回；或查官方装载器字面量 |
| 9 | `0x06351000` 是空洞的起点 | 实测最后一个非 FF 字节在 `0x063503FF`；真正安全洞是 `0x06350400..0x06360000`（63 KiB），Stub 从 `0x06351000` 起留 3 KiB 安全带 | 全字节扫描 `0x06320000..0x06360000`；看 `set()` 是否为 `{0xFF}` |
| 10 | `0x06360000..0x063B0000` 是 256 KiB 注入洞，可长期放 payload | 它是官方运行期清零/装入区；旧“256 KiB hole”是过时说法 | 看 RAM 全 0 + 官方 `0x068321FE` 字面量；不要把持久代码放这里 |
| 11 | 三个 `eglSwapBuffers` 站点都在生效 | Phase 5 实测只有 `0x07290378` 命中；`0x07299282`/`0x072994D4` 从未命中；Phase 6 三站点已 pass-through，壁纸改走 page/present hook | 在每个 hook 里加 hit 计数，走菜单/取景/回放各一次，读计数 |
| 12 | `0x0729036A` 是逐帧 swap | 它是 UI 页面更新时的 swap 包装，不是每帧 | 加计数；静止画面看是否递增 |
| 13 | `surf+0x10/+0x14` 是 front/back | 固定顺序 B/A；front 由实际扫描决定，不由字段给出 | screendump 与 A/B 多点比对；或两块都处理 |
| 14 | eep commit 在 QEMU 里写了 NAND | 默认 `FLASH_ALLOW_WRITE=0`，只写 RAM 影子；测试可能假通过 | 开 `FLASH_ALLOW_WRITE=1` + `FLASH_SAVE`，重启后读 NAND 镜像 |
| 15 | 服务 USB 可以刷 flash | 协议只有读块/读半字/写半字，无 execute/flash 命令 | 看 `tools/s5_service_usb.py` 命令表；写操作只到 RAM |
| 16 | AES 是标准 10 轮 | 松下用 5 轮 AES-128-CBC；10 轮验证会把真 key 判负 | 用 `rounds∈{5,10}` 双试；41/41 SHA |
| 17 | `s5_flash_loader3_plain.bin` 是 loader3 | 该文件实为 image3 区；与 `dec/loader3` 差 44,184 B | `cmp`/SHA；看 §2.4 |
| 18 | image3 建 MMU 页表 | 字节级修正：loader3 建 `0x86270000`；image3 是装载级 | 在 image3 搜 `0x86270000` 字面量；GDB 断 `0x800004CC` |
| 19 | `0x82300000` 是复位后更新器 | 它是 Linux 守护进程堆（wpa_supplicant/lvdp/psm 片段） | dump strings；更新器只在 program 内 |
| 20 | `0x8F000000..0x8F800000` 是 8 MiB 自由堆 | 官方音频 + Luminol 共用；未登记写入会静默破坏音频 | MemDiag 只能参考；用分配器注册表 + 音频 DMA 写范围 |
| 21 | 壁纸是“DMP 提交前 pre-blend” | Phase 6 最终代码的 pre-composite 分支已禁用；实际是 page compositor `orig()` → `vgFinish()` → blend；eglSwap 三站点 pass-through | 看 `feat_menu_bg.c:1053-1089` 执行分支；看 `g_swap_blend_ok` 计数；不要按旧 handoff 调 eglSwap |
| 22 | SFX first-fit 从池头 `0x8F000000` 开始 | 当前从 `0x8F200000` 起，回绕才回池头并查注册表；池头是回绕区 | 读 `feat_sfx.c:204`；看 Slot #1 PA；用分配器日志 |
| 23 | `g_swap_hits` 是 eglSwap 命中数 | 它实际在 `composite_menu_wallpaper_fb_core()` 里递增，计的是 composite 次数 | 看 `feat_menu_bg.c:909`；另设 eglSwap 专用计数 |
| 24 | `B.W` 与 `BL` 的第二半字 `0x9000`/`0xD000` 可以混用 | `0x9000` 是 `B.W` T4 基值，`0xD000` 是 `BL` T1 基值；不同指令类，混用会写错跳转 | 读站点原指令类型；用一次 `patch_u32` 写完整 4 B；装后读回反汇编 |

---

## 8. 地址/函数索引（按用途分组）

> 换算：program 文件偏移 = VA − `0x06280000`；Bank 0 RAM PA = VA + `0x80000000`；MMIO/高地址不适用。  
> “证据”列只写最强证据；完整上下文见对应章节。

### 8.1 启动/内存/恢复

| VA | PA/文件 | 身份 | 证据 |
|---|---|---|---|
| `0x0000004C` | — | loader1 reset | 【代码推导】RE_BOOTCHAIN §2 |
| `0x0000031A` | — | loader1 NAND 读原语 | 【代码推导】 |
| `0x70029D00` | — | loader1 SRAM trampoline | 【已实测+代码推导】 |
| `0x70029CE4/E8/EC` | — | mailbox 入口槽 | 【代码推导】 |
| `0x70029CF0/CF4` | — | 到位标志/阶段标志 | 【代码推导】 |
| `0x80000050` | — | loader3 reset | 【代码推导】src/boot |
| `0x800004B0` | — | loader3 TTBR0/DACR setup | 【代码推导】 |
| `0x800004CC` | — | loader3 page table build | 【代码推导】 |
| `0x80000330` | — | loader3 dispatch | 【代码推导】 |
| `0x80120000` | — | zboot | 【已实测】 |
| `0x80128000` | — | loader3 core3 入口槽 | 【代码推导】 |
| `0x80200000` | — | Linux memory 基址页/从核释放向量 | 【代码推导】RE_VMLINUX |
| `0x80217168` | — | Linux secondary_startup | 【代码推导】 |
| `0x82300000` | — | Linux 守护进程堆（非更新器） | 【已实测】VERIFIED_FACTS §8 |
| `0x06280000` | `0x86280000` | program VA/PA 基址 | 【已实测】 |
| `0x06280004` | `0x86280004` | program reset 入口 | 【代码推导】 |
| `0x86270000` | — | TTBR0 / L1 页表 | 【已实测】 |
| `0x063C8A58` | `0x863C8A58` | 早启动恢复门入口 | 【已实测】 |
| `0x063C8BE2` | `0x863C8BE2` | 组合键判定 | 【已实测】 |
| `0x063CA7A6` | `0x863CA7A6` | SD 盲刷包装 | 【已实测】 |
| `0x068C5646` | `0x868C5646` | 镜头救砖跳过校验 | 【已实测】 |

### 8.2 更新/解密/版本

| VA | PA/文件 | 身份 | 证据 |
|---|---|---|---|
| `0x06318000` | `0x86318000` | 更新控制块（BSS） | 【代码推导】 |
| `0x0631801A` | `0x8631801A` | 签名开关（u16） | 【已实测】 |
| `0x063181E2` | `0x863181E2` | 版本副本 | 【已实测】 |
| `0x063B0000` | `0x863B0000` | body_ver `0x0290` | 【已实测】 |
| `0x0686749E` | `0x8686749E` | 更新器主函数 | 【已实测+代码推导】 |
| `0x068C6DFA` | `0x868C6DFA` | 验签全链 | 【已实测】 |
| `0x068C70A4` | `0x868C70A4` | Plan B 补丁 | 【已实测】 |
| `0x0680972E` | `0x8680972E` | 官方 program 写 | 【代码推导】 |
| `0x06809758` | `0x86809758` | 官方扇区写 | 【代码推导】 |
| `0x06860A52` | `0x86860A52` | 官方 loader 块写 | 【代码推导】 |
| `0x06809784` | `0x86809784` | 带边界 flash 窗口写（RAM→flash） | 【代码推导】 |
| `0x068321B2` | `0x868321B2` | 8 路装载分发器 | 【代码推导】 |
| `0x06F53722` | `0x86F53722` | ECDSA 公钥 1 | 【已实测】 |
| `0x06F537C0` | `0x86F537C0` | ECDSA 公钥 2 | 【已实测】 |
| `0x06F0D8D8` | `0x86F0D8D8` | P-256 p | 【已实测】 |
| `0x08AB4E88` | — | AES key 槽 | 【已实测】 |
| `0x068550D4` | `0x868550D4` | set IV | 【代码推导】 |
| `0x068550EC` | `0x868550EC` | set key | 【代码推导】 |
| `0x068551A4` | `0x868551A4` | decrypt | 【代码推导】 |
| `0x068C044A` | `0x868C044A` | AES key expansion | 【代码推导】 |
| `0x068C05B2` | `0x868C05B2` | AES CBC init | 【代码推导】 |
| `0x068C08C6` | `0x868C08C6` | ECDSA wrapper | 【代码推导】 |
| `0x068C32FA` | `0x868C32FA` | SHA-256 | 【代码推导】 |
| `0x06F50454` | `0x86F50454` | AES S-box | 【代码推导】 |
| `0x06F50654` | `0x86F50654` | AES Te0 | 【代码推导】 |

### 8.3 UI/DMP/字体

| VA | PA/文件 | 身份 | 证据 |
|---|---|---|---|
| `0x7C168000` | — | DMP SMAPH-H | 【已实测】 |
| `0x064E5C0A` | `0x864E5C0A` | DMP 提交 | 【代码推导】 |
| `0x064FD35A` | `0x864FD35A` | OpenVG 驱动 | 【代码推导】 |
| `0x064F39EE` | `0x864F39EE` | OpenVG 驱动 | 【代码推导】 |
| `0x0660BCB0` | `0x8660BCB0` | OpenVG 驱动 | 【代码推导】 |
| `0x8DA0A800` / `0x0DA0A800` | — | FB A | 【已实测】 |
| `0x8DD0A800` / `0x0DD0A800` | — | FB B | 【已实测】 |
| `0x8DC00000` | — | OSD Plane A | 【代码推导】 |
| `0x8DF00000` | — | OSD Plane B | 【代码推导】 |
| `0x0D758200` | — | 非 framebuffer（surf+4） | 【已实测】 |
| `0x072890D8` | `0x872890D8` | page compositor | 【已实测】Phase 6 |
| `0x072895F8` / `0x0728962E` | — | 合成调用点 | 【已实测】 |
| `0x064C3CDB` | `0x864C3CDB` | eglSwapBuffers | 【代码推导】 |
| `0x07290378` | `0x87290378` | 唯一实测命中的 eglSwap BL | 【已实测】 |
| `0x0729036A` | `0x8729036A` | UI 页面 swap（非逐帧） | 【已实测】 |
| `0x0728A3AC` / `0x0728A3B8` | — | page update / present | 【已实测】 |
| `0x068A35A6` | `0x868A35A6` | OnlineManual_Enter | 【已实测】 |
| `0x0683291D` | `0x8683291D` | FN_UI_REPAINT | 【代码推导】 |
| `0x0B14BF4C` | — | FDL ctx 槽 | 【已实测】 |
| `0x072A09B7` | `0x872A09B7` | FDL text create path | 【已实测】 |
| `0x072A09F1` / `0x072A09BF` | — | FDL text API | 【已实测】 |
| `0x072A7E6A` | `0x872A7E6A` | glyph 解码 | 【代码推导】 |
| `0x065D92CB` | `0x865D92CB` | vgFinish | 【已实测】 |
| `0x065DAAB5` | `0x865DAAB5` | EGL ctx 获取 | 【代码推导】 |

### 8.4 音频/按键/SD/eep

| VA | PA/文件 | 身份 | 证据 |
|---|---|---|---|
| `0x06E35100` | `0x86E35100` | 28 项音效表 | 【已实测】 |
| `0x06479E5E` | `0x86479E5E` | 音效表读取 | 【代码推导】 |
| `0x06479F66` | `0x86479F66` | 线程核亲和 `s5_thread_core_allow`（非播放控制） | 【代码推导】 |
| `0x0647994C` | `0x8647994C` | 播放包装/hook `(id, vol)` | 【已实测】 |
| `0x06F1003C` | `0x86F1003C` | keyevent_tbl（129 项 `{code, name}`，旧 `0x06F10040` 错位 4B） | 【已实测】 |
| `0x08AA89E4` | — | raw→cooked 表 | 【代码推导】 |
| `0x06544974` | `0x86544974` | 按键轮询器 | 【已实测】 |
| `0x0663EB5A` | `0x8663EB5A` | 按键分发器 | 【已实测】 |
| `0x7C304000` | — | SDHCI（唯一 okay） | 【代码推导】 |
| `0x863C0504` | — | SDD_Read | 【已实测】 |
| `0x863BFE16` | — | SDD_Ioctl | 【已实测】 |
| `0x863CA4C0` | — | SD 上层包装 | 【代码推导】 |
| `0x06FF11B0` | — | SDMA 窗口表 | 【已实测+代码推导】 |
| `0x0685C661` | `0x8685C661` | VFS open | 【已实测】 |
| `0x0685C813` | `0x8685C813` | VFS close | 【已实测】 |
| `0x0685C821` | `0x8685C821` | VFS read | 【已实测】 |
| `0x0685C851` | `0x8685C851` | VFS write | 【已实测】 |
| `0x0685C881` | `0x8685C881` | VFS seek | 【已实测】 |
| `0x0685C905` | `0x8685C905` | VFS size | 【已实测】 |
| `0x065D3FBA` | `0x865D3FBA` | vfs_mount | 【代码推导】 |
| `0x0646F8DC` | `0x8646F8DC` | 挂载 Hook #1 | 【已实测】 |
| `0x0646FE98` | `0x8646FE98` | 挂载 Hook #2 | 【已实测】 |
| `0x067AFE58` | `0x867AFE58` | MSHUT 机械快门超时轮询（非 SDHCI） | 【已实测】真机+QEMU |
| `0x067B0064` | `0x867B0064` | MSHUT/系统错误分发 | 【已实测】QEMU |
| `0x062A0000` | `0x862A0000` | eep_ow_a 影子 | 【已实测】 |
| `0x062C0000` | `0x862C0000` | eep_ow_b 影子 | 【代码推导】 |
| `0x062E0000` | `0x862E0000` | eep_adj 影子 | 【代码推导】 |
| `0x06300000` | `0x86300000` | eep_fix 影子 | 【已实测】 |
| `0x062B6000` | `0x862B6000` | LUT 槽 0 | 【已实测】 |
| `0x062BA000` | `0x862BA000` | LMCF | 【已实测】 |
| `0x068324CB` | `0x868324CB` | eep commit | 【已实测】 |

### 8.5 CDU/LUT

| VA | PA/文件 | 身份 | 证据 |
|---|---|---|---|
| `0x068243C0` | `0x868243C0` | CDU JPEG 入口 | 【已实测】字节 |
| `0x068243C4` | `0x868243C4` | 锚点/回跳 | 【已实测】 |
| `0x066AE770` | `0x866AE770` | 回放防二次叠加 | 【已实测】 |
| `0x08BDC310` | — | va_mon | 【已实测】 |
| `0x08BDC330` | — | va_id | 【已实测】 |
| `0x08A9D47C` | — | LUT 槽指针表 | 【已实测】 |
| `0x06E39EB4` | `0x86E39EB4` | 八分体映射 | 【已实测】 |
| `0x066C23E9` | `0x866C23E9` | dly_tsk | 【代码推导】 |

---

## 9. 已知 vs 未知矩阵

### 9.1 已证（可直接依赖）

| # | 结论 | 证据 |
|---:|---|---|
| P1 | 5 轮 AES-128-CBC + key `0x08AB4E88` 解出全部 41 个加密分区，47/47 SHA | 【已实测】DECRYPTION_WORKLOG §5.1 |
| P2 | `program.bin` 与 `s5_program_ram.bin` 代码地址稳定，182/4071 页数据不同 | 【已实测】PROGRAM_RAM_IMAGE_DELTA |
| P3 | TTBR0=`0x86270000`；4 GiB 平铺；XN=0；全 RAM 可执行 | 【已实测】MMU dump |
| P4 | `0x06320000..0x06350400` 官方装入；最后非 FF `0x063503FF` | 【已实测】 |
| P5 | `0x06360000..0x063B0000` 官方清零/装入；`0x06380000` 红线 | 【已实测】 |
| P6 | Luminol Stub 在 `0x06351000` 真机可运行；`once_flag @0x06351FF0` 跨下电重载 | 【已实测】 |
| P7 | 挂载 Hook `0x0646F8DC/0x0646FE98` + VFS API 真机可用 | 【已实测】 |
| P8 | 音效表 `0x06E35100` 28×32；表项实时生效 | 【已实测】 |
| P9 | eep LMCF/LUT 槽 + 哨兵 + `0x068324CB` 真机持久化 | 【已实测】 |
| P10 | 服务 USB `04da:2370`、`0x5C/0x9B/0x9C`、无 flash | 【已实测】 |
| P11 | SDD_Read ABI、bit31=0、ctx 模式差异 | 【已实测】 |
| P12 | 官方更新器 `0x0686749E` + Plan B `0x068C70A4` 真机刷入/回滚 | 【已实测】 |
| P13 | DMP 双 FB、`0xRRGGBBAA`、顶向下、`surf+0x0E` 轮转 | 【已实测】 |
| P14 | `0x0D758200` 非 FB；WIN1=8 MiB 池别名 | 【已实测】 |
| P15 | Phase 5 中 `0x07290378` 是唯一实测命中的 eglSwap 站点；Phase 6 三站点已 pass-through | 【已实测】QEMU + 代码推导 |
| P16 | QEMU 无 SDHCI → media timeout 假错误 | 【已实测】QEMU |
| P17 | 官方 boot 链无 AES/SD/USB 恢复 | 【已实测+代码推导】 |
| P18 | 更新器五项目集齐门 + 三步写 + 稀疏 FTL | 【代码推导+真机】 |

### 9.2 代码推导（可用，但要带验证）

| # | 结论 | 需要什么验证 |
|---:|---|---|
| I1 | loader3 建 `0x86270000` 页表并交棒 `0x06280004` | GDB 断点/字节搜索 |
| I2 | image3 是 loader3 之前的装载级 | 追踪 flash 读/PC |
| I3 | postboot1/3/5 LOAD 头 f3 装载址/入口 | 反汇编 LOAD 装载器 |
| I4 | `0x06320000..0x06350400` 是对象/描述符阵列 | 读观察点/消费者定位 |
| I5 | `0x068321FE` 把 `0x40EA0000` 搬到 `0x06360000` | 真机 NAND 只读 dump |
| I6 | CDU 描述符过滤字段 | 多帧日志 |
| I7 | LUT 2,920 B `0x0001BEEF` 格式 | QEMU oracle 已验；真机待测 |
| I8 | eep commit A/B ping-pong | 开 NAND 写 + 重启 |
| I9 | FDL 文本 API 可复用 | 多语言/多任务测试 |
| I10 | `0x7B100000` 是 loader2 目标 | 真机 dump/断点 |
| I11 | `0x8F0E0000..0x8F1F0000` 旧 MemDiag 区现空闲；`0x8F200000` 是当前 SFX first-fit 起点 | 音频 DMA 跟踪 |
| I12 | OnlineManual 约 50 s 会话 | 计时 hook |

### 9.3 未知/推测（不得当结论）

| # | 问题 | 当前只能说什么 | 实验 |
|---:|---|---|---|
| U1 | `0x06320000..0x06350400` 的具体语义 | 结构化、官方装入、消费者未知 | EXP-01 |
| U2 | `0x06380000..0x063B0000` 谁清零/谁复用 | RAM 全 0、官方搬运；复用者未知 | EXP-08 |
| U3 | `0x8F200000..0x8F300000` 的 live 边界 | 当前是 SFX first-fit 起点；官方音频也可能使用；写零会报错，具体活跃块未完全图 | EXP-03 |
| U4 | `s5_boot23_ram.bin` / `s5_loader_gap_ram.bin` | 高熵、无已知 magic；用途/基址未知 | 需原始采集命令 |
| U5 | `0x7B100000` 的真实映射 | 代码明确；QEMU 建模为 DSP 窗 | 真机 dump |
| U6 | image3 flash 偏移 `0x15800` vs `0xD800` | 两者冲突；`0xD800` 更自洽 | 页号核对 |
| U7 | postboot LOAD f1/f2/f5 | 头字段已读；语义未定 | EXP-10 |
| U8 | OnlineManual 50 s | 用户线索；无 notes 实测 | EXP-07 |
| U9 | CDU 描述符完整布局 | 部分过滤字段已知 | EXP-05 |
| U10 | eep commit 返回值 | 无参调用；QEMU 静默失败 | EXP-06 |
| U11 | QEMU SDHCI 真实时序 | 无模型；假错误已知 | EXP-04 |
| U12 | hm/hr/ipu/rc/nr 的 CPU/装载流程 | 容器头/字符串已知；执行环境未知 | 通用 RE |

---

## 10. 下一批可验证假设（优先级表）

> 原则：**先做只读/可回滚实验，再做写入；先 QEMU，再真机。**  
> 每条都给出“预期结果、步骤、成功/失败判据、耗时、价值、风险”。  
> 编号 `EXP-xx` 可直接作为实验记录文件名/提交信息前缀。

### 10.1 P0（先做，直接降低 20 小时试错）

| ID | 假设 | 预期结果 | 最小实验（步骤） | 成功判据 | 失败判据 | 耗时 | 价值/风险 |
|---|---|---|---|---|---|---|---|
| **EXP-01** | `0x06320000..0x06350400` 有一个稳定的消费者（对象表读取），不是纯 DMA | 能指出 1–3 个读该区的函数及其字段偏移 | QEMU 启动到 UI 后暂停；先静态搜 `0x0632xxxx/0x0634xxxx` 字面量找候选消费者；在候选入口断点；同时用 GDB 写观察 `0x06320400` 捕获写入者；记录 PC/LR；对照 `program` 反汇编 | 命中稳定 PC，能定位到 `0x0683xxxx`/`0x064Axxxx` 的读函数 | 只有 DMA/无命中，或命中随机 | 3–5 h | 高：决定该区能否安全复用；只读 |
| **EXP-02** | 当前 page compositor `0x072895F8/0x0728962E` 的 `orig()`→`vgFinish()`→blend 路径是可靠合成点；`surf+0x0E` 选择“下一次写”的 FB | blend 结果在 DMP 后仍可见；能预测下一次消费的 FB | 在 `0x072890D8` 入口加临时 trace：记录 `surf+0x0E/+0x10/+0x14`、FB A/B 的 CRC/首像素；在 `orig()` 前、`vgFinish()` 后、blend 后各 dump 同一块；screendump 比对 | blend 后 dump 与屏幕一致；字段预测与实际消费一致 | blend 后仍被覆盖，或 `+0x0E` 与消费块无相关性 | 2–4 h | 高：壁纸/overlay/UI；QEMU 可回滚 |
| **EXP-03** | 8 MiB 池的官方音频活跃区可用 DMA 写范围界定；`0x8F0E0000..0x8F1F0000` 旧 MemDiag 区与 `0x8F200000` first-fit 起点可区分 | 得到官方音频活跃区/空闲区图；SFX 分配可避开 live 区 | 开 `PVC03V_AUDIO_CAPTURE`/QEMU 写观察点，boot + 播放提示音 + 录像；记录 `0x8F000000..0x8F800000` 写命中；叠加 SFX 分配器注册表 | 活跃区可重复、边界稳定；SFX 分配不越界 | 全池都有写，无法区分 | 4–6 h | 高：SFX/音频安全；只读 |
| **EXP-04** | ~~QEMU media timeout 根因是 `0x067AFE58` 等 SDHCI~~ **【已证伪关闭】** `0x08AB0EB4` 实为机械快门 MSHUT 对象（非 SDHCI） | 改以真机 MSHUT（`0x0657A54E`/`0x0657A618`/`0x067B0A18`）口径建模 | 已由 `Luminol/plugins/shutoff.c` 实机定性 | 无需再在 `0x08AB0EB4` 上找 SDHCI | — | — | 已关闭 |
| **EXP-05** | CDU 描述符 `r0` 的字段足以区分照片/缩略图/回放，过滤条件可形式化 | 用 3–5 个字段即可 100% 分类 | 在 `0x068243C0` 记录 `r0[0..0x3F]`、宽高、Y/UV、`out_jpeg`，分别拍 RAW/JPEG/缩略图/回放；做字段相关性表 | 合成描述符验证通过；真实样本全分类正确 | 字段随路径变化无规律，需更多状态 | 3–5 h | 高：LUT/JPEG；只读日志 |
| **EXP-06** | `0x068324CB` 在 `FLASH_ALLOW_WRITE=1` 时返回 0 并真正写 NAND；默认只写 RAM 影子 | 开写后重启仍保留 LMCF；默认重启丢失 | QEMU 写 LMCF 哨兵 → commit → 读返回 → 退出保存 NAND → 重启 → 读回；默认/开写各一次 | 开写后重启仍保留；默认不保留 | 开写仍不落盘，或返回非 0 | 1–2 h | 高：eep 持久化；QEMU 可回滚 |
| **EXP-07** | OnlineManual 存在约 50 s 会话上限；进入/退出有可 hook 的生命周期 | 测得稳定上限与续期条件 | hook `0x068A35A6` 记录进入时间/返回；空闲 60 s，按键/不按键各一次；记录退出路径 | 稳定上限（如 45–55 s）且可解释 | 长时间不退出，或上限不固定 | 1–2 h | 中高：菜单替换；只读 |
| **EXP-08** | `0x06380000..0x063B0000` 的清零/复用发生在 boot 的某个 `memset`，之后仍可能被 Save&Exit 复用 | 找到写 PC；哨兵被改写则证明复用 | QEMU boot 早期对 `0x06380000` 设写观察点；Luminol 加载后写 `0xAA` 哨兵，走“官方菜单→设置→保存退出”，读回 | 定位写 PC；哨兵被改写 | 无写命中/哨兵不变 | 2–4 h | 高：红线依据；只读+QEMU |
| **EXP-09** | image3 只负责装载 loader3/zboot，loader3 建表；`0x15800` 是旧偏移错误 | image3 无页表字面量；loader3 断点命中 | 在 image3 中搜 `0x86270000` 字面量；QEMU 断 `0x800004CC`；用 `s5_flash_A` 页号核对 image3 起点 | 结论与 loader3 字节证据一致 | image3 命中页表字面量 | 3–5 h | 中高：boot 理解；只读 |
| **EXP-10** | postboot LOAD 头 f1/f2 是段界、f3 是装载基址、f5 是入口；压缩体可解 | 能解析第一段并跳到 f5 | 反汇编 postboot1 头部装载器；用 f1/f2/f3 解析第一段；QEMU 断在 f5 入口 | 成功解出/跳入；段界自洽 | 字段语义不符/压缩算法未知 | 4–8 h | 中：postboot/更新；只读 |

### 10.2 P1（紧接着做）

| ID | 假设 | 预期结果 | 最小实验（步骤） | 成功判据 | 失败判据 | 耗时 | 价值/风险 |
|---|---|---|---|---|---|---|---|
| **EXP-11** | FDL 文本 API 在控制中心多任务/多语言下稳定 | ASCII/中文/长文本均正确，无崩溃 | 在 `0x072A09B7` 画 ASCII/中文/长文本；并发 UI 任务；检查互斥锁 `0x06F4968C` | 无崩溃/花屏；字形正确 | 互斥/上下文冲突，需串行化 | 2–3 h | 中高：UI/本地化 |
| **EXP-12** | `0x0647994C` 的 r0/r1 ABI 可用于通用音效拦截 | 28 项 id 与参数可对应 | hook 记录 id/参数；对 28 项逐个播放；对照表 | 28/28 对应；可静音/替换 | id/参数映射不稳定 | 2 h | 中：音频 |
| **EXP-13** | `0x8F0E0000..0x8F1F0000`（旧 MemDiag 区）可安全用作 LUT/MemDiag 迁移目标 | 哨兵在 boot/播放/录像/菜单后仍在 | 写 `0xA5` 哨兵 → boot/播放/录像/菜单 → 读回；QEMU+真机只读 | 全程不被改写 | 任一路径被改写 | 3–4 h | 中：减少技术债 |
| **EXP-14** | `0x06370000` 的 ctx 页跨 dram_sleep 保留但不可放锁存 | 热待机保留、冷启清除 | 写哨兵 → 电源 OFF/ON → 读回；再拔电池 → 读回 | 两种复位行为符合预期 | 热待机也清除，或冷启仍保留 | 1–2 h | 中：Luminol 生命周期 |
| **EXP-15** | 真机 CDU/LUT 在 RAW+FINE 单张下不破坏 RAW、不超时 | RAW 哈希不变；JPEG 色彩正确；无看门狗 | 先 QEMU，再真机单张；比对 `.RW2` 哈希/JPEG 色彩/回放 | RAW 不变；JPEG 正确；无看门狗 | RAW 改变/超时/花屏 | 2–4 h | 高：Phase 6 真机闭环 |

### 10.3 建议执行顺序

1. **EXP-06**（eep 持久化真相）——最快排除“假持久化”。
2. **EXP-02**（DMP 合成点）——UI/壁纸的核心。
3. **EXP-01**（`0x06320000` 消费者）——内存安全的核心。
4. **EXP-03**（音频池）——SFX 安全。
5. **EXP-05**（CDU 描述符）——LUT/JPEG 扩展。
6. **EXP-04**（QEMU SDHCI）——媒体测试基础设施。
7. **EXP-07/08/09/10** 按需。
8. **EXP-11..15** 作为功能开发前的前置验证。

---

## 11. 如何更新本图（命名、标签、流程）

### 11.1 命名约定

- 文档：`notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md`（本文件）。
- 实验记录：`notes/experiments/EXP-xx_<slug>.md`（若目录不存在，可建；不要改现有 note）。
- 产物：`output/experiments/EXP-xx/`（只读原始 dump 不放这里；放派生/截图/日志）。
- 章节 ID：`KM-<area>-<nn>`，例如 `KM-MEM-03`、`KM-UI-02`。
- 地址行格式：`VA | PA/文件偏移 | 身份 | 证据 | 来源 | 最后验证`.
- 失败实验保留：`status: negative`，不要删除；在 §9.3 标“已排除”。

### 11.2 证据标签与升级规则

- 新结论必须先有 **【推测】或【待验证】**；至少一次独立复现后才升 **【代码推导】**；真机/QEMU 实测 + 字节级证据才升 **【已实测】**。
- “代码推导”升级“已实测”的条件：有明确 PC/地址/字节、可重复命令、产物 SHA。
- 任何“0 命中/负结果”必须记录扫描范围、算法、轮数（尤其 AES 必须 5/10 双试）。
- 冲突处理：保留双方，标 `CONFLICT`，写“哪一方有字节证据”；不要静默删旧结论。

### 11.3 每次更新检查清单

1. 是否区分了**镜像真相**与**运行期真相**？
2. 是否给出 VA、PA/文件偏移、owner、大小？
3. 是否标注证据等级与验证方法（dump/断点/QEMU/真机）？
4. 是否触及 §5 红线？如果是，是否说明了授权/恢复路径？
5. 是否更新了 §8 索引、§9 矩阵、§10 实验状态？
6. 是否保留了失败/负结果？
7. 是否区分“仓库 HEAD”与“真机安装版”（Phase 4 3,640 B vs Phase 6 34,216 B）？
8. 是否把 QEMU 的 RAM 影子当成 NAND 落盘（eep）？
9. 是否只改本文件（不碰 `official_firmware/`、`output/decrypted/`、其他 note）？
10. 是否在本地 commit（不 push）？

### 11.4 建议的“地图维护者”例行

- 每次大实验后：更新 §9/§10，补一条 §7 反例（如果踩坑）。
- 每轮 Phase 后：更新 §6 对应子系统、§8 地址、§1.4 Top 5。
- 每次发现新 dump：更新 §2.3/2.4，写清基址/采集命令；基址不明就标“未知”，不要猜。
- 每季度：复查 `program.bin` 与 `s5_program_ram.bin` 的 182 页差异是否有新解释。

---

## 12. 附录：最小实验模板与命令

### 12.1 QEMU 只读内存 dump

```sh
# 例：dump 0x06320000 起 0x31000 B
# 在 QEMU monitor/QMP 或测试脚本中：
pmemsave 0x06320000 0x31000 /tmp/km_06320000.bin
```

### 12.2 GDB 观察点模板

```gdb
target remote :1234
# 只读观察（需要 QEMU gdbstub 支持；写观察点更可靠）
watch *(unsigned int*)0x06320400
# 或硬件写观察
watch *(unsigned int*)0x06380000
continue
# 命中后：
info registers pc lr
x/8i $pc-16
```

### 12.3 182 页差异复跑

```python
a = open('output/decrypted/program.bin','rb').read()
b = open('output/s5_program_ram.bin','rb').read()
B, P = 0x06280000, 0x1000
for i in range(len(a)//P):
    if a[i*P:(i+1)*P] != b[i*P:(i+1)*P]:
        print(hex(B + i*P))
```

### 12.4 eep NAND 真持久化测试（QEMU）

```sh
PVC03V_FLASH_ALLOW_WRITE=1 \
PVC03V_FLASH_SAVE=/tmp/km_eep_flash.bin \
./qemu/run_full.sh /tmp/km_eep.uart
# 【历史·已弃用】触发官方"保存退出"后退出；重启同一 FLASH_SAVE 镜像，读 0x062BA000
```

### 12.5 真机只读检查（服务 USB）

```sh
python3 tools/s5_status.py          # 读 body_ver/skip_sw/strict/slot88
python3 tools/s5_read_markers.py    # 读诊断/侧载标记
```

### 12.6 常用产物哈希复核

```sh
sha256sum official_firmware/S5___V29.bin \
          output/decrypted/program.bin \
          output/s5_program_ram.bin \
          output/mmu_l1_table.bin
```

---

## 13. 一句话结论

**S5 的“代码真相”在 `program.bin`，“运行期真相”在 `s5_program_ram.bin`；`0x06320000..0x063B0000` 是官方运行期领土，`0x8F000000..0x8F800000` 是官方音频与 Luminol 共用的 8 MiB 池，`0x06380000` 是经验红线而不是自由空间。**  
把这三句话当真，能省掉大部分 20 小时试错。

---

## 15. EXP-02B / EXP-04B / 静态后续（2026-11-29）

### 15.1 EXP-02B 壁纸判据与 hook 生命周期

- `is_official_main_menu_frame()` 只要求 page marker + 两条 LUMIX 蓝线；深色探针只用于选择 full blend 或 fill-only，不再作为门禁。
- 在 `orig()` 前捕获 `surf+0x0E` 与对应 FB，`orig()` 后 `vgFinish()` 再只 blend 该 FB 一次，避免写未来的 back buffer 或双重 tint。
- `0x0728A3B8` present hook 与三个 eglSwap 站点均为 pass-through；settle/skip 机制移除。
- 实测：wallpaper-focused 5/5 blended、`g_swap_blend_no=0`；canonical Phase 5 2/2 PASS（p5_8d 61.68/64.53，p5_9 可见，Live View clean）；Phase 6 PASS。
- 剩余：真机 D-cache/DMP coherency、`fill_only` 阈值、V2.90 蓝线坐标、`0x0728962E` 未覆盖。

### 15.2 EXP-04B media timeout

- E1：`0x08AB0EB5` 无 CPU 写者；错误路径上 16 B 事件对象全零；正控 `+0x2C` 在 `0x0657A7B0` 命中。
- E2：DTB 三个 `panasonic,sdhci` 节点 `0x7C300000/0x7C302000/0x7C304000`，仅 `0x7C304000` okay；RTOS 表 `0x06A17F14` 用 `{0x7C300000,0x7C302000}`；非标准 SDHCI。
- E3：私有 `/tmp/exp04_qemu` 的 `PVC03V_MEDIA_EVT_STUB=1` 可在 stock program 上消除对话框；`=0` 仍 2:38 报错。纯 SDHI status stub 未证明有效。
- 结论：保留 `0x067B0064` guard 作为 fallback；移除 guard 需建模 media event 生产者。

### 15.3 静态后续

- `eep_act +0x00/+0x02` 是 `u16` 布尔 slot 标志；A/B 选择看 `+0x1FC/+0x1FE` vs `+0x3FC/+0x3FE`。
- `0x068324CB` 是 128 KiB eep_ow shadow 批量 flush（含 198 个 page-tail word 与 `0x06F0D9D8` 表、page 208 哨兵 `0xDF19`），不是 64 B LMCF 写入。
- `0x06809784` = RAM→flash 写；`0x068099B6` = flash→RAM 读。EXP-01 原方向描述已修正。
- postboot LOAD = 28 B 头：`f3` load base、`f1=f4=f3+size`、`f2` BSS end、`f5/f6` 同尺寸源范围、payload `+0x1C` 普通 Thumb。
- 余留：A/B shadow 镜像、`0x06380000` 清零来源、image3↔loader3 交接、`f2/f5/f6`、CDU `+0x44/+0x4C`。

### 15.4 下一轮

wallpaper hook restore → eep_ow 真机 A/B → 块级虚拟 SD → media event producer。


---

## 14. EXP-01..04 实验结果（2026-11-29）

四条 P0 实验的原始日志（`EXP01_06320000_CONSUMERS`、`EXP02_PAGE_COMPOSITOR_FB`、`EXP03_AUDIO_POOL_MAP`、`EXP04_SDHCI_MEDIA_TIMEOUT`）保存在 git 历史中；本节汇总全部对二次开发最直接的结论。

### 14.1 EXP-01：`0x06320000..0x06350400` 不是对象表，也不是空闲区

| 区间 | 实际用途 | 关键证据 | 二次开发含义 |
|---|---|---|---|
| `0x06320000..0x06320400`（1 KiB） | **`eep_act` A/B 运行期影子** | 稳定 CPU readers：`0x066B941E` 读 `+0x02`、`0x066BAF22` 读 `+0x00`、postboot1 `0x0B26229E` 读 `+0x02`；updater `0x06832138` 读 `+0x1FC/+0x1FE/+0x3FC/+0x3FE` | 禁止当 scratch；写入会影响 A/B 选择/更新逻辑 |
| `0x06320400..0x06350400`（192 KiB） | **`history` 分区 DMA staging** | `0x068321F4` 经 `0x06809784` 把 `0x06320400` 的 `0x30000` B 写回 flash；`0x06832340` 经 `0x068099B6` 从 flash 读回 RAM；boot 填充路径待确认 | 只在官方更新流程中安全，平时不能当通用 scratch |

补充：QEMU 在 reset → UI → menu → playback 期间对 `0x06320400/0x06321000/0x06330000/0x06340000/0x0634C000/0x06350000` 的 CPU 读命中为 0；`0x06320400` 的写命中为 0，但数据出现，说明由 DMA 填充。`0x0634C000` 静态引用 0 次。`0x06380000` 红线不变。

**结论**：`0x06320000..0x06350400` 必须继续列入“绝对禁止写”；Luminol 当前加载 `0x06374000`、BSS 止 `0x0637E1F3`，不受影响。

### 14.2 EXP-02：`surf+0x0E` 是 compositor 目标 FB，不是 front-buffer 标志

- 在 page compositor `0x072890D8` 入口读取 `surf+0x0E`：`0 → FB A (0x0DA0A800)`，`1 → FB B (0x0DD0A800)`；3/3 compositor 命中、5/5 marker 循环。它是 **back/target index**，无操作重绘时不变。
- `orig()` + `vgFinish()` 之后写入的 pattern 可见，并保留到 `screendump`；post-`vgFinish` 是比 pre-composite 更可靠的可见合成点。pre-composite 会被 page fill/文字覆盖。
- 产品路径 FB 选择正确，但 telemetry 显示 `g_swap_blend_ok=1`、`g_swap_blend_no=6/7`：显示中的菜单 buffer 仍未被 blend。脆弱点是**严格菜单判据 `is_official_main_menu_frame()` / hook 生命周期**，不是写错 FB。

**结论**：壁纸/overlay 可以继续用 `surf+0x0E` 选目标 FB；下一步应放宽/修正菜单判据，并用 `g_swap_blend_ok/no` 定量评估，而不是继续换 hook 地址。

### 14.3 EXP-03：官方音频 PCM 不在 8 MiB 池

- 官方 28 个 sound-table 表项（`0x06E35100`）全部指向程序镜像 `0x06A82500..0x06BB8500`，**不在** `0x8F000000..0x8F800000` 池。
- 两次真实播放捕获：id1 DMA `src=0x06AA3180, len=0x7100`；id5 `src=0x06B51F00, len=0x17380`。整个池保持全零。
- QEMU boot/UI/media-timeout 不写池：121 次快照（0–24 s）、31 次（150 s，含 media-timeout 对话框）、20 次事件快照全部 `0x00`。
- `0x8F200000` 作为 SFX first-fit 起点有效：4 KiB 440 Hz canary，slot 1，DMA 读取 `src=0x0F200000, len=0x1000`，捕获 WAV 字节一致；官方播放未覆盖。
- `0x8F0E0000..0x8F1F0000` 不是官方音频；真机 `s5_scratch_8m.bin` 的 `0x55` 填充 + bit-flip 更像 DDR 测试/保持残留。
- **未知**：录像/电影音频未测；需要真机 10 秒录像 canary（`0x8F200000`、`0x8F0E0000`、`0x8F700000`）。

**结论**：SFX 从 `0x8F200000` 起在当前 QEMU 下合理；`0x8F0E0000..0x8F1F0000` 仍未登记、未证明录像时安全，不能直接交给分配器。

### 14.4 EXP-04（已证伪关闭）：`0x08AB0EB4` / `0x067AFE58` 实为机械快门 MSHUT 驱动

> **【勘误 2026-12-10】**：下述早期实验将 `0x08AB0EB4` 误认作 SDHCI/media 事件对象。后续正式仓库 `Luminol/plugins/shutoff.c` 真机实证确认 **`0x08AB0EB4` 是机械快门（MSHUT）状态对象**（配套 `0x0657A54E` / `0x0657A618` / `0x067B0A18`）。因此 `EXP-04` 将 `0x067B0064` 归因于 SDHCI 的前提不成立，真实原因是 QEMU 缺少物理机械快门反馈。

- `0x067AFE58` 循环：`r5=0`、`r7=500`、`r8=7000`；500 次延时后调用 `0x657A476` 查询 MSHUT 事件对象 `0x08AB0EB4`。返回非零 → `0x067B0044` 正常路径；返回零 → `r2=0x201` → `0x067B0064` 错误对话框。
- `0x08AB0EB4` 是机械快门（MSHUT）事件对象：`+0x01` pending、`+0x09` done、`+0x05` busy、`+0x28` 时间戳/计数、`+0x2C/+0x30/+0x34/+0x38` 回调指针。
- `0x657A476` consumer：若 `[+1]!=0`，则 `[+9]=1`、`[+1]=0`、返回 1；否则返回 0。

### 14.5 对下一轮二次开发的优先级

1. **EXP-02 后续**：修正 `is_official_main_menu_frame()`/hook 生命周期，提升 `g_swap_blend_ok` 比例，替代继续换 hook 地址。
2. **EXP-01b**：`eep_act +0x00/+0x02` 语义、`history` 是否只在更新流程读取。
3. **EXP-03 真机**：录像/电影音频 canary，确认 `0x8F0E0000..0x8F1F0000` 是否可交给 SFX。
4. **EXP-04 E1–E3**：先定位 SDHCI MMIO，再决定是否补 QEMU 模型。
5. 所有结论继续按本文 §1 的证据等级标注；不要把 QEMU 实测直接当成真机结论。

---

## 16. 正式仓库 `LumiMod/Luminol` 新增已验证子系统地址索引（2026-12-10 同步）

以下关键固件地址已由反汇编与 DC-S5 V2.90 实机双验证（唯一符号真源维护在正式仓库 `playground/Luminol/registry/s5_v29.json`，现含 **97 符号 / 19 变量 / 30 Hook / 49 条红线**，完整实证见 [`VERIFIED_FACTS.md`](VERIFIED_FACTS.md) §13–§14）：

| 子系统 | 虚拟地址 (Thumb-2) | 角色与实证要点 |
| :--- | :--- | :--- |
| **1.75 GiB DRAM 分配器** | `0x067E2E80` / `0x067E2F40` / `0x067E30C8` / `0x067E310C` | `dram_alloc(size, tag, flags)` / `dram_free(h)` / `get_addr(h)` / `get_size(h)`；就绪标志 `0x08AB0F98 == 1`，状态表 `0x08AB103C`，1,000 槽句柄表 `0x090504A8`；`tag=1` 分配 Bank 0 Cached (`0x0FC00000..0x3FFFFFFF`)，实机已验证 `16 MiB` 批发与关机回收 |
| **RTOS 核与同步原语** | `0x0640308A` / `0x0658E419` / `0x066C23AC` / `0x066C2558` | 3 核 RTOS（ThreadX SMP 内核 + μITRON/T-Kernel OSAL）+ Core 3 Linux 3.18.18；`0x0640308A` 自动转 `DORMANT`；`0x0658E419` 为 `ter_tsk`；`0x066C23AC` / `0x066C2558` 为 `wai_sem` / `sig_sem`（另有非阻塞 `twai_sem @ 0x0677BAE2`） |
| **VFPv4/NEON 上下文** | `0x068E4684..0x068F9CFC` | RTOS 完整保存/恢复 `d0..d31` 与 `FPSCR`（需 `-mfloat-abi=softfp`） |
| **CDU JPEG 编码器** | `0x06890D38` (`BL 0x068243C0`) | 静态拍照唯一 100% 命中编码入口（6000×4000 / 1920×1280 / 1620×1080 / 160×120） |
| **USB-C PTP 派发点** | `0x07F6943E` (`BL 0x07F81578`) | `09_postboot5` PTP 命令派发调用点，Luminol DevLink 热加载、实时内存/文件服务与 S5D/LUMIX Lab Route B 入口 |
| **48 kHz 音频定时器** | `0x064C034A` | SP804 Timer #3 常量 `0x44AA2` 实证 28 槽提示音硬件原生采样率为 `48,000 Hz` 16-bit mono |
| **`07_postboot3` 尾洞** | `0x079FC000..0x07EE6FFF`（`4.53 MiB` 可用 + `384 KiB` `s5_net` SHM） | 实机全工况验证未触碰（`0x07707000 == "LOAD"` 守卫），用作 `s5_heap` 兜底池与 Core 0–2 ↔ Core 3 SHM |
| **热待机与关机刷盘** | `0x0644F9BE` (`dram_sleep`) / `0x066C0D9C` / `0x066C113C` / `0x066BFE9A` | `0x066BFE9A` EEPROM 刷盘早于 `dram_sleep`；关机前恢复钩子用 `0x066C0D9C`/`0x066C113C` |
| **机械快门 MSHUT** | `0x08AB0EB4` / `0x0657A54E` / `0x0657A618` / `0x067B0A18` | 机械快门状态与驱动控制（非 SDHCI）；断电保护帘实机验证 |
| **CPU3 无线与 ICC 桥** | `0x068DA728` (`icc_write`) / `0x068DA7B0` (`icc_reg_cb`) / `0x06549C14` (PMIC GPIO) / `0x06745B84` (WLAN 电源轨) | Core 3 `s5_sae.ko`（WPA3-SAE/MFP/5 GHz VHT80 + `/proc/s5_dma`）+ 直驱 `/dev/stpbt` BLE GATT + ICC Ch2 (`0xC002`) 零拷贝桥 |
| **原生 FDL 矢量字库** | `0x072A09B6` / `09BE` / `09F0` (`0x0B14BF4C`) | `05_postboot1` 矢量字库引擎，复用 `20_osdover` 全量 `20,902` 简中汉字 |
| **协处理器 / MCU 实证** | `41_hm_c_ddr @ 0x84268000` / `usbcharge` | `41_hm_c_ddr` 实为 **CEVA-XM4 DSP**；`usbcharge` 实为 **STM32 Cortex-M0**；`0x08AB472C` 为 7 路 **PL022 SPI**，`0x7F058000` 为 5 路 **I²C** |
