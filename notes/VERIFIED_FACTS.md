# S5 真机已验证事实（VERIFIED FACTS）

> 创建：2026-11-24（probe 轮1 实测后）；**最近更新：2026-12-10（同步正式仓库 `LumiMod/Luminol` `main @ cfb5296` 阶段性验收实证与 6 处历史误判勘误）**  
> 原则：**本文档只收录真机或固件反汇编/仿真交叉实证过的结论**，每条附证据。与旧文档冲突时以本文档为准。  
> 旧约定作废声明见 §6。相关：[`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md)（防砖与四通道恢复）、[`../qemu/README.md`](../qemu/README.md)（QEMU `pvc03v` 硬件模型、DMP GPU 寄存器与外设实证）、正式固件仓库 [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol)（本地 `playground/Luminol/`）。

---

## 0. NAND flash 读原语 + 装机 boot 链全图（flash 取证轮，2026-11-24）

**flash 读原语（真机三轮共 1152 页零错误）：**
- 原语：`ll 0x86407618`（Thumb 调 **0x86407619**）：`(r0=起始页, r1=页数, r2=缓冲)` → 自初始化（init 标志 @virt 0x08aaa7c0，无需预置状态）；每页 DMA 2176B（2048 数据+128 OOB），**ll 缓冲步进 2112** → 页 i 数据 = `buffer[i*2112 .. +2048)` 干净无污染。
- 门（服务模式 live 全开）：state @virt 0x08aa6e28（phys 0x88AA6E28）：state[3] bit2=就绪、state[0xe]=使能字节、state[0x60]=0x10000（65536 页=128MB 数据区）、state[0x16]=0x10 地址 shift、state[0x28]=0x880。
- 缓冲必须 **bit31=0 形式**（SDMA 窗口表 @0x86FF11B0：[0x0..0x3FFFFFFF]+[0x40000000..0x7FFFFFFF] 合法，驱动内部 +0x80000000 转物理；CPU 用 0x8F 镜像读回）。

**装机 boot 链（明文全图，A 区 dump 实证）：**

| 阶段 | flash 偏移 | 内容 | 证据 |
|---|---|---|---|
| loader1 | 0x0（页0） | ARM 代码（首字 ea000011）；**页 0/2/4/6 四冗余拷贝**+页 3/5/7 Thumb stub（外设表 0x70029ce0..ec）+页 8 向量表变体+页 9 Thumb 页+页 10 记录页 | `output/s5_flash_loader1_plain.bin` 4KB sha 0293b5e4… |
| loader2（真） | **0x5800..0xA800（页 11..20，20480B）** | ARM 入口 `mrs r0,cpsr`…；内含**转移描述符表**（源/尺寸对，值域 0x0A0000..0x5F0000） | `output/s5_flash_loader2_real.bin` sha 3ce5d06b…（≠容器 loader2 SHA 4a925f2e；容器 loader2@0x1000 布局与装机不同） |
| image3 | 0x15800..0x17800（页 27..46，40KB，孪生 @0x2E800） | **ARM 向量表独立 boot 程序**：pinmux 表（0x1a0 项→0x70029cf0）/PLIC 初始化（0x7f080000）/IRQ 注册 + **建 MMU 平铺页表 @0x86270000**（字面量=在线实测 TTBR0！）+ **装 program → 0x86280000**（字面量 0x06280004） | `output/s5_flash_image3.bin` 40KB sha 17b4cc52… |
| program | 0x80000（页 256 起） | **明文**，首 u32 0xe59ff070 == RAM dump 首字（**双重实证**：flash 存明文 + 装机版==RAM dump） | `output/s5_flash_A_0_2MB.bin` 页 256 |

- **轮1 误拼教训**：曾错拼出 38912B 的 Frankenstein"loader2"（loader1 拷贝+stub+真码混合，**作废**，文件已删）；真 loader2 = `s5_flash_loader2_real.bin`。
- 容器表 loader3@0xA800 区（页 21..23）**装机版大部分擦除**（2003/2048 FF）→ 装机布局 ≠ V29 容器假设；zboot@0x3B00000 装机区内容 ≠ V29 zboot。旧“zboot→0x82300000 更新器阶段”假设作废（那是容器链路）。
- **整条 boot 链无 AES、无 key 痕迹**（S-box/Te0/key 槽字面量全扫零）→ 解密只发生在 program 内更新器。

## 0.1 AES key 消费链（静态反汇编闭环，写入者未定位）

- **full updater 0x8686749E**：本地 ctx=sp；`0x86867578 ldr r1,[pc,#0x1d4]`→**0x08AB4E88**（池@0x86867750）；`movs r2,#0x10; mov r0,sp; bl 0x868c69ec` → **memcpy(ctx+0x34, 0x88AB4E88, 16)** + `ctx+0x54`=len、`ctx+0x69`=1（加密开关）；随后 set_key(0x868550EC)：`memcpy(obj+0x170←ctx+0x34)`。**AES key = 0x88AB4E88 处常驻 16 字节（下条实证：该值就是 V29 容器 key）**。
- 三槽各有唯一消费者、**零字面量写入者**（修正版全空间回扫，program ~140 处池引用仅覆盖 0x08AB4E00 大结构基址的 +0x14..+0xFC 字段）：
  - 0x88AB4E88 ← full updater（0x86867578）
  - 0x88AB4E98 ← 驱动更新器（0x868c7480）
  - 0x88AB4EA8 ← postboot staging（0x87f54150 构造 0x9c 消息结构、槽 16B 落 sp+0x2c、**消息 0xC005** 发给 program；姊妹函数 0x87f541c2 发 0xC000）
- **🔑 KEY 已恢复（终判，2026-11-24，两次独立全量验证）**：**V29 容器 AES key = 服务模式槽 88 live 值 `194364775255595d04e48de2b15e5c2c`；松下用 5 轮 AES（非标准 10 轮）**。slot88 + rounds=5 对**全部 41 个加密条目** CBC 解密（IV=条目+0x3C、数据 off=0x200+tag32、size 截 16 对齐），SHA-256 与签名表 **41/41 全 PASS**（可重跑：HostCodec+output/_s5codec，tools/s5_5round_scan.py）。**此前"269 候选×41 零命中→槽理论终结"的负结果全部系 10 轮 AES 误验，作废**。该区虽与 ThreadX 版本串共存（0x88AB4E00 区双 magic/版本串/指针表），但 **0x88AB4E88 槽在服务模式常驻真 key**——更新器字面量读的就是它，无需真实更新流程；路线 12（控制性更新抓 key）不再需要。槽 98（32AC1ADB…）与槽 A8 对 V29 零覆盖（另有用途）。
- **key 判非阻塞（且已恢复）**：flash 全明文（上表实证）→ flags=2 明文+签名跳过路线无需 key；如今 key 在手，**伪造加密容器路线也打开**（5 轮 AES + slot88 key 加密自制分区）。

### 0.1.x 方法论教训（回扫脚本 bug 史，避免重蹈）

1. **AES 验证必须 rounds∈{5,10} 双试**——松下 GM1/GX9/S5 全用**缩轮 AES（5 轮）**；用标准 10 轮验证会把真 key 判负（本轮 41/41 全靠 5 轮假设翻案，工具 notes/repos/lumix-firmware-research/tools/panasonic_aes5.c）。

1. 字节扫地址常量 → 必须回扫 pc 相对 ldr 验证池归属，且**对池条目反汇编会产生貌似合理的指令对**（0x86867750 的 `88 4E AB 08` 曾被误判为 ldr+lsrs 假阳性，实为真字面量池）。
2. 16 位 `ldr rX,[pc,#imm8*4]`：判据 `(hw&0xF800)==0x4800`、**imm8=hw&0xff**（不是 (hw>>8)&0xff——那是寄存器字段）；rt=(hw>>8)&7。例：0x4975=ldr r1,[pc,#0x1d4]。
3. 32 位 LDR.W 字面量：`(hw&0xFF7F)==0xF85F`（U 位=hw bit7，0xF8DF=加法形）+ tgt=pc+(hw2&0xFFF)；U=0 减法形注意。
4. IEEE-754 双精度常量表高半字会伪装成消息 ID（0xC005 命中实为浮点常量）。
5. WORKLOG 7 位地址简写丢前导 0（“0x68C6E9C”=0x868C6E9C）——拼地址前先对齐位宽。

---

## 1. 内存与 MMU（轮1 实测，2026-11-24）

| 项 | 值 | 证据 |
|---|---|---|
| TTBR0（L1 页表物理基址） | **0x86270000** | probe v2 MRC p15 直读（MK8），16KB 对齐 |
| TTBCR | 0（N=0，TTBR1 未用，单地址空间） | MRC 直读（MK9） |
| DACR | 0xFFFFFFFF（全域 **Manager**，跳过 AP 权限检查） | MRC 直读（MK10） |
| L1 页表形态 | **4096 项全 section，XN=0 处处** | `output/mmu_l1_table.bin`（16KB dump）全解码：`0x00..3F` Cached WBWA Shareable (`TEX=5 C=0 B=1 S=1 AP=3`)；`0x40..7F` Non-shareable Device MMIO (`TEX=2 C=0 B=0 S=0 AP=0`，由 DACR Manager 放行)；`0x80..FF` Normal Non-Cacheable Shareable (`TEX=1 C=0 B=0 S=1 AP=3`) |
| 页表位置 | 0x86270000（program RAM dump 起点 0x86280000 **之前** 16KB） | 解释此前 215MB 在线扫描零命中（扫描范围不含该地址） |

**推论与 2026-12-10 重大安全勘误（覆盖早期 §1/§2/§6）：**
1. **全 RAM 可执行（XN=0），但 `0x0F000000..0x0F9FFFFF`（`0x8F000000+`）严禁当作 Scratch RAM 写入！** 早期推论误将该区当作 8 MiB 空闲 scratch；实机已证该 10 MiB 区间为 **`20_osdover.bin` 实时映射**（7 套 FDL 字库 + 29 语种表 @ `0x0F300000`），写入即毁原厂 OSD。安全可用空间为 `03_program` 尾洞 `0x070DD000..0x07266FFF`（`1,576 KiB`）、`07_postboot3` 尾洞 `0x079F7900..0x07EE6FFF`（`4.93 MiB`）与官方 1.75 GiB 动态 DRAM 分配器 `0x067E2E80`（`tag=1`, Bank 0 `0x0FC00000..0x3FFFFFFF`）。
2. **`virtual == physical` 与 bit31 硬件镜像仅对 Bank 0 DDR 成立**：`0x00000000..0x3FFFFFFF`（Cached WBWA）↔ `0x80000000..0xBFFFFFFF`（Normal Non-Cacheable）共享物理 Bank 0（存在缓存一致性约束）；**`0x40000000..0x7FFFFFFF` 为 Device MMIO / 片上 SRAM**，Bank 1 DDR 仅在 `0xC0000000..0xFFFFFFFF` 可访（无低 VA 别名，`0x06FF11B0` 标 `0x0000DEAD`）。详见 [`SOC_HARDWARE_AND_MMIO_MANUAL.md`](SOC_HARDWARE_AND_MMIO_MANUAL.md) §1 与 [`ERRATA_AND_CROSS_AUDIT.md`](ERRATA_AND_CROSS_AUDIT.md)。

## 2. 硬件地址镜像（服务 USB 双向写读实证）

- 写 **0x0F3000B0** → 在 **0x8F3000B0** 读回一致（0xBEEF/0x1234）；反向写 0x8F3000B4 → 0x0F3000B4 读回一致（0x5A5A）。
- 0x0C000000 == 0x8C000000（内容 0xBAAB 相同）。
- **结论（已限缩至 Bank 0 DDR）**：仅对 **Bank 0 DDR**（`0x00000000..0x3FFFFFFF` Cached ↔ `0x80000000..0xBFFFFFFF` Non-Cacheable）物理地址 bit31 被忽略形成硬件镜像；`0x40000000..0x7FFFFFFF` 为 Device MMIO / SRAM，Bank 1 DDR 仅存在于 `0xC0000000..0xFFFFFFFF`（无低 VA 映射）。且写 `0x8F3000B0` 实为踩入 `20_osdover.bin` 英文 OSD 指针表，**现已列为绝对禁区**。
- 意义：驱动里的"虚拟"指针（card_info 0x08AF57C8、缓冲 0x06/0x07 段等）**直接当物理地址用**，无需换算。

## 3. 代码执行链（多轮真机实证）

| 项 | 值/结论 | 证据 |
|---|---|---|
| 注入点 | payload → 物理基址 **0x86370000**（256KB hole 0x86360000..0x863B0000 内） | `tools/s5_load_program.py push` |
| Hook | **0x8647994C**，原指令 `f0b591b00d460446`（push {r4-r7,lr}; sub sp,#0x44; mov r5,r1; mov r4,r0）→ detour `dff800f0`+target\|1 | 多轮 push/restore |
| Hook 身份 | **音效播放包装函数**（r0=音效 ID，r1=参数）→ 钩住后对焦音不响是**预期现象** | SOUND_TABLE.md + 轮1 观察 |
| 触发 | 正常模式**半按快门** | 轮1：MK0=0xCAFEBABE（payload 在正常模式完整执行） |
| 返回契约 | detour=尾跳 `ldr.w pc,[pc,#0]; .word target\|1`，lr 不变 → payload 完全替换被钩函数，`bx lr` 直回其调用者 | 反汇编 + 实测 |
| hook 持久性 | 跨**热重启**保留；**拔电池/深复位清除** | WAKEUP_TEST.md + 各轮实测 |
| 服务模式自动关机 | 空闲 4-7 分钟 → **push 必须紧贴用户行动** | 各轮实测 |
| 仪式（回服务模式） | 按住 **PLAY + AF-ON** 开机 | 各轮实测 |
| Service USB | 04da:2370；USB2.0 High Speed（SuperSpeed 会复位）；协议 0x5c 块读（1KB 对齐）/0x9b 半字读/0x9c 半字写；**无执行/无 flash 命令** | `tools/s5_service_usb.py`、`s5svc_linux.py` |

## 4. SD 驱动 ABI（静态交叉验证 + 轮1/轮2 实测行为）

**SDD_Read @0x863C0504（Thumb，调 phys|1=0x863C0505）**：
```
r0 = ctx           （SD 驱动上下文）
r1 = param 指针    { u32 buffer_phys @+0（!=0、%4==0）; u8 unit @+4（=1） }
r2 = count         （扇区数）
r3 = start_lba     （SDHC 卡地址=扇区单位）
→ 返回 0 = 成功；DMA 直写 buffer（全链路无缓冲校验）
```
**SDD_Ioctl @0x863BFE17（=0x863BFE16|1）**：`(ctx, cmd, arg1, arg2)` → handler(ctx, arg1)；cmd 8 = GetSectorSize（`*arg1 = card_info[+0xC]`，实测应写 0x200）。

**ctx 的模式差异（轮1 实测发现，v3 修复）：**
- 服务模式：`*(u32*)(0x88AB0774+0x30)` = ctx 指针（0x88AB07A4；[ctx]=card_info、[ctx+4]=unit）。
- **正常模式：同位置直接存 card_info 本体**（0x08AF57C8）→ v2 用它当 ctx 被驱动**安全拒绝**（ioctl/SDD_Read 双双返回错误 9，无死机——证明错误处理健全）。
- v3 修复：取 card_info=全局值，扫 **0x88AB0000..0x88AB1000** 找 W 使 `[W]==card_info && [W+4]==1` → ctx=W；找不到 → E103 安全返回。
- 卡信息实测（服务模式）：card_info@0x88AF57C8：+0xC=0x200（扇区）、+0x8=0x076F5000（容量界）、[0xF8]半字=0x0202（SDHC pathA）、+0xD4=LBA 26.5M、+0xAC=phys 缓冲。

**SDMA 缓冲窗口校验（轮2 根因 0xA，反汇编实锤）：**
- 引擎 0x863c259e 序言：unit!=0 时调 `0x866c1bf4(param[0])`；失败→重试一次→仍失败→`0x863c261c: movs r0,#0xA` 直接返回不碰卡。轮2 实测 MK2/MK4=0xA 根因=缓冲 0x86371000 带 bit31。
- 0x866c1bf4 → f1=0x866808c6(r1=1,r3=3)/f2=0x866808b6(r1=1,r3=2) → 共同查找 0x86680838(r0=buf,r1,r2=out,r3)；窗口表字面量 @0x866808D8 → **0x06FF11B0**（==物理 0x86FF11B0，4×16B）：
  - entry0: size=0x40000000 low=0x0 f12=**0x80000000** → [0x0..0x3FFFFFFF]
  - entry1: size=0x40000000 low=0x40000000 f12=**0xC0000000** → [0x40000000..0x7FFFFFFF]
  - entry2/3 未启用；**合法 SDMA 缓冲 = bit31 必须为 0**；驱动内部 f12 转换到物理再 DMA。
- 相机自身驱动缓冲即位清除形式（card_info[+4]=0x07735000、[+8]=0x076f5000 → 物理 0x87735000/0x876F5000 postboot RAM）。
- v4 修复：所有 sd_read 的 buf 传位清除形式（SEC/CLU/OUT=0x06371000/0x06372000/0x06382000）；CPU 读写沿用物理（镜像双向已证）；**最终跳转保持物理 0x86382001**。
- ioctl cmd8 正常模式也 0xA（MK2=0x600D000A）：疑为分发器 state 门（m==2 仅放行 {0,2,4,5,0xf,0x12,0x13,0x1f,0x20,0x21}）；**不挡主线**，轮3 判据看 MK4/MK5/MK6。

## 5. Payload 工程链（已验证的构建方法与坑）

- 工具链：`/usr/bin/arm-none-eabi-gcc`，flags：`-mcpu=cortex-a7 -mthumb -O2 -nostdlib -ffreestanding -fno-builtin -fno-stack-protector -T <script>.ld -Wl,-e,_start` + `objcopy -O binary`。
- **坑1（两次踩中）：GCC -O2 会重排函数**——`_start` 必须钉死在入口：`__attribute__((naked, section(".text.entry")))` + 链接脚本把 `.text.entry` 放首位（自定义 payload 链接脚本见 `payloads/payload_86370000.ld`）。
- 坑2：naked 入口 asm 里 `bl body` 不可见 → **body 必须全局符号**（static 会被当死代码删除/内联失败）。
- 入口桩（保 caller-saved 寄存器 + 8 字节栈对齐）：`push {r0,r1,r2,r3,ip,lr}; bl body; pop {r0,r1,r2,r3,ip,pc}`（24B）。
- 固件函数直调：phys|1（Thumb bit），恒等映射已证。
- 产物平铺 binary 须核对 `.rodata` 紧跟 `.text`（objdump -h）。

### 已构建产物（全部反汇编逐条核对）

| 文件 | 大小 | 说明 |
|---|---|---|
| `output/probe_combo.bin` | **300B**（v3，sha 1d3d69bc…） | MK0-11：存活/ctx(扫描)/ioctl ret/扇区大小/SDD_Read ret/LBA0 首 u32/55AA 标志/u32@0x1FC/**TTBR0/TTBCR/DACR/全局原始值**；错误 E101/E103 |
| `output/fat_load.bin` | 987B | **旧 FAT32-only 加载器**（历史存档，已被 exfat_load 取代）；MBR/VBR→根目录找 `LUMIX.BIN`→载入 0x86382000→跳转；state B1B1/B2B2/B0B0，错误 E001-E008 |
| **`output/exfat_load.bin`** | **1518B** | **exFAT-only 加载器（当前主线）**：MBR/superfloppy→VBR→根目录找 `LUMIX.BIN`→载入 0x86382000→跳转；128 KiB 簇/跨扇区目录项/FAT 链+NoFatChain；E001-E009 |
| **`output/exfat_load_sfx.bin`** | **1522B** | 同上，目标名 `LUMIX_SFX.BIN`（配合 sfx_patch 音效替换） |
| `output/LUMIX.BIN` | 28B | demo 用户二进制（写 0x5A5A5A5A@0x8F3000A0、0x1234ABCD@0x8F3000A4） |
| `output/LUMIX_SFX.BIN` | 46148B | 音效替换用户二进制（合成 0.5s 铃声→对焦音）；exFAT 轮直接用 `exfat_load_sfx.bin` 载入，**不再改名** |
| 测试卡镜像 | 12 份边界镜像（按需离线生成） | golden=可直接 dd 的已知好卡；含 frag/exact_fit/badbpb 等边界变体 |

**用户二进制契约**：链接 0x86382000、≤184KiB、普通 C 函数 `bx lr` 返回、可破坏 r0-r3（入口桩恢复）；可用整个 256KB 洞做缓冲；大二进制改用 scratch 0x8F000000（8MB，XN=0）。

## 6. 作废/修正声明（以本文档为准）

1. ~~"virtual = phys − 0x80000000"~~ —— **局部勘误**：仅 Bank 0 DDR（`0x00..3F` ↔ `0x80..BF`）存在 bit31 镜像（Cached vs Non-Cacheable 不可混用）；`0x40..7F` 为 Device MMIO，Bank 1 DDR 仅在 `0xC0..FF`（无低 VA 别名）。
2. ~~"scratch 可能 XN 不可执行"~~ —— L1 页表虽 XN=0 处处，但 **`0x0F000000..0x0F9FFFFF`（`0x8F000000+`）实为 `20_osdover.bin`，严禁写入或放代码**（详见 §14 与 `ERRATA_AND_CROSS_AUDIT.md` R-01）。
3. ~~SD_EXECUTION.md 旧 ABI "(ctx, offset_ptr, buffer, count)"~~ —— **全错**，正确 ABI 见 §4（引擎 0x863c259e + 前端 0x863c2ce6 + 轮1 行为三重验证）。
4. ~~"双映射 = MMU 别名"~~ —— 实为硬件镜像（§2）。
5. ~~ctx 固定 = 0x88AB07A4~~ —— 仅服务模式成立；正常模式需扫描获取（§4）。

## 7. 音效表（已实证）

- 表物理地址 **0x86E35100**，28 项 × 32B：`+0`=id、`+4`=采样地址、`+0x14`=PCM 字节数、`+0x18`=配置指针。
- **播放时实时读表 → 改 RAM 表项立即生效**（不改固件的声音自定义已实证）。
- ID1=半按对焦音（实测）；ID20≠快门；快门在表内（28 项全改同 PCM 则全变）。
- 采样格式：~~44100Hz~~ **已于 2026-11-30 反汇编+真机修正为原生 48,000 Hz 单声道 s16le**（`0x064C034A` SP804 Timer #3 常量 `0x44AA2 = 281,250 ticks/page @ 27 MHz`，详见 §13）；+0x14 写字节数（=点数×2，128 B 对齐，尾须补 `>= 2,048 B` 全零静音防环形 DMA 爆音）。

## 8. 固件/key 相关实证（2026-11-24）

- **🔑 V29 容器 AES key 已恢复（终判，2026-11-24，三次独立全量验证）**：key = 服务模式槽 0x88AB4E88 live 值 `194364775255595d04e48de2b15e5c2c`，配 **5 轮 AES**；41 个加密条目 CBC 解密 SHA **41/41 全 PASS** + 全容器解密 47/47 复验，明文全部落地 `output/decrypted/`（含首次可见的官方 loader1/2、V29 program/rootfs/zimage）。槽 98/A8 对 V29 零覆盖（另有用途）。0x88AB4E00 区为 ThreadX 全局信息区（双 magic C48BC30A/版本串/指针表/base64 token，与 key 槽共存不冲突）。教训：旧"269 候选×41 零命中→槽理论终结"系 10 轮 AES 误验——**AES 验证必须 rounds∈{5,10} 双试**（§0.1.x）。路线 12（控制性更新抓 key）已取消。
- **0x82300000 dump（1MiB）= Linux 守护进程堆**（wpa_supplicant/WPASL、lvdp、psm 片段、cifs），**不是**复位后更新器——该阶段仅存在于更新重启窗口。
- flash 存明文（**NAND 直读实证**，见 §0）：解密只发生在更新器 RAM。
- 相机健康基线：body 0x0290、签名开关 0x8631801A=0、hook 可 restore、**全程零 flash 写入**。

## 9. 下一步（按优先级）

1. **exFAT 侧载闭环轮**（等用户任意 exFAT 卡，无需 FAT32）：push `output/exfat_load.bin` → 仪式 → `tools/s5_read_markers.py`；**判定 state=B0B0、result=0、size=28、+0xA0=0x5A5A5A5A、+0xA4=0x1234ABCD → 侧载闭环**。
2. 若 E002：09 版 exfat_load 会尝试 superfloppy + 4 个 MBR 分区（按 `"EXFAT   "` FSName 判别，不依赖 0x07 类型）；mark[2]/mark[3] 仍保留 MBR 诊断（类型打包/entry0 LBA）。
3. 用户卡本来就是 exFAT（64GB+ 默认；旧 FAT32 时代轮3 已证 0x07/LBA 32768）——现在**直接可用**，照片卡无需格式化；用备用卡更稳。
4. 文档例行更新：每轮实测后回写本文件；新验证事实优先入本文件。

### 附：fat_load 实测存档（轮1/轮2/轮3，2026-11-24）

> 历史存档：以下为 FAT32-only 时代记录。2026-11-24 起侧载改 exFAT-only（见 `RE_EXFAT.md`），轮3 的“卡是 exFAT”结论正是改造依据。

- 轮1（v4 1007B）：**E001**=fat_load 未移植 ctx 扫描（正常模式全局槽存 card_info 而非 ctx）→ SDD_Read 拒绝。低级失误：probe 修了 fat_load 忘了。
- 轮2（v5 1043B）：ctx 扫描实证生效（G_CTX=0x88AB07A4，与 probe 同逻辑）→ **E002=卡上无 FAT32 分区**（MBR 无 0x0B/0x0C）。sector0 读取本身成功（E001 消失）。
- v6：E002 路径加自诊断（分区类型包+entry0 LBA 入标记区）；`s5_read_markers.py` 中 size/first 槽在 E002 语境下即诊断值。
- 轮3（v6 1087B）：**E002 + 自诊断命中：mark[2]=0x00000007 → 单分区类型 0x07 = exFAT；mark[3]=0x8000 → entry0 LBA 32768（16MiB 偏移，典型 SD 布局）**。卡身份一击判明=exFAT（64GB+ 默认格式）。v6 诊断字段真机验证有效；ctx 扫描两轮连续正常（G_CTX=0x88AB07A4）。
- **结论：卡内是 exFAT**——旧 FAT32-only 加载器因此 E002；2026-11-24 已改为 exFAT-only（`RE_EXFAT.md`，固件原生 exFAT 驱动实证 + `exfat_load.c` Unicorn 6 用例 PASS）→ 等用户把该卡放回相机重走 v3.0 仪式即可闭环。

---

## 10. 历史快照吸收（2026-11-24 清理：Lumix_Tool 旧交接/状态快照已删除）

> 来源：`repos/Lumix_Tool/{HANDOFF.md, HANDOFF_LATEST.md, docs/NIGHT_HANDOFF.md, notes/STATUS.md}`（2026-11-19..23 时期快照，正文已被根 `notes/` 主文档体系取代；以下仅保留独有已验证事实）。

- **菜单更新行为（2026-11-19 实测）**：① 目录字段可改（storage 目标 0x01240000→0x016C0000+重算 CRC）→ 更新流程照常跑完，预检不校验目录内容；② 版本门=头 0x1C：0x0291→「开始更新？」、0x0290→「已安装」；刷完机身版本不变且「固件更新」菜单仍可用（可反复刷，每次抬一格）；③ 「固件更新」菜单项仅开机约 10 秒内可点，之后变灰（对照组 P0 官方内容+CRC 正确同样变灰 → 非 CRC 原因）。
- **loader3 静态排除**：无 SD/MMC/FAT/UART 引用 → SD 启动不在 loader3；flash 不 CPU 映射（多窗口试探=擦除态/非 loader3）。
- **降级/恢复程序**：服务模式把版本字段写 0x0200（0x863B0000/0x863B0002/0x863181E2/0x863181E4）+ 0x8631801A=1 → 热重启 → 刷官方包（`tools/recover.py --apply` 一键）。
- **更新流程全局结构**：G=0x0C11DA38 / S=0x0C2110A4（S+0x334=模式）；postboot5 内更新 worker 0x87F4D32E。
- **SD 驱动补充**：上层包装 0x863CA4C0（先确保 SD 打开再转发 SDD_Read）；SD 打开状态 @0x88AB0774+0x28=1、+0x30=0x08AF57C8（card_info：CID/CSD，+0x0C=扇区大小）；SDD_Ioctl cmd=0x08 只读查扇区大小。
- **OSD**：静态覆盖会被 UI 重绘冲掉 → 持久覆盖需挂钩重绘/vblank 回调。
- **待复验观察**：0x86370000 写入代码拔电池后仍在（0x8F 区被重置 0x55）——若可复现说明该区可能持久。
- （历史注）2026-11-20 社区情报即提示「AES-128-CBC 5 轮」，曾被 DECRYPTION_WORKLOG §4.7 错判为「标准 10/12/14 轮」，2026-11-24 终判翻回（§0.1）。

---

## 11. QEMU 端到端仿真交叉实证的硬件事实（2026-11-25..27）

以下硬件寄存器与外设事实已由官方 V29 固件二进制反汇编 + `qemu/pvc03v.c` 端到端全 UI 交互验收双向验证（完整内存图、DMP 寄存器与调试说明见 [`../qemu/README.md`](../qemu/README.md)）：

- **2 GiB DDR 内存布局**（表 `0x06FF11B0`）：Bank 0 `0x80000000..0xBFFFFFFF`（低别名 `0x00000000..0x3FFFFFFF`），Bank 1 `0xC0000000..0xFFFFFFFF`（别名 `0x40000000..0x6FFFFFFF`）。
- **26 路 SP804 定时器**（表 `0x06EE6734` / `0x06FF2A50`；注：`0x06FF1240` 实为 SGI `0..15` + GPIO EXTI `400..423`，非 SP804 IRQ 表，SP804 经 `def_inh @ 0x063B4812` 与 `0x06FF2B20` 绑定）：`0x7F020000 + (ch/2)*0x1000 + (ch%2)*0x20` → GIC INTID `36..61`；AVIO VD INTID `196/230/231/232/233`、Sensor SOF/EOF VD INTID `192/193`。
- **电源与主电池 ADC**：电源拨杆 `0x7F081000` bit 4 active-low；主电池电压为 ADC Block 0 ch 11 (`0x7F030040`)，阈值表 `0x06319100..0x06319140`（满电 `> 0x35E`，低于 `0x255` 触发自动关机 `0x066c1486(4)`）。
- **23 项硬件按键矩阵**（表 `0x08AA89E4`，轮询器 `0x06544974` 输出 `raw0 @ 0x08E20F74`、`AF 摇杆 raw2 @ 0x08E20F7C`，分发器 `0x0663eb5a`）：`0x7F082814`=`MENU/SET`、`0x7F080050`=`PLAY`、`0x7F08106C`=`Q_MENU`、`0x7F08103C` (active-high)=`SHUTTER_HALF`（`raw0 0x1` → `cooked 0x100`）、`0x7F081038`=`SHUTTER_FULL`、`Block 2 ch 0` 后方向键阶梯 (`0`=LEFT, `184`=UP, `387`=RIGHT, `602`=DOWN)、`Block 1 ch 6`（RAM `0x08E21154`：`≤341`=`DISP` `raw0 0x20000`，`≥682`=**实机 `DELETE/BACK` `raw0 0x10000`**）。
- **DMP SMAPH-H OpenVG/2D GPU**（`0x7C168000`, GIC INTID `256/257/258`）：`cmd1` 几何 + `cmd2` 着色/多矩形裁剪 (`0x0115 bit 0`, `0x0100`, `0x00c0..0x00ff`) + `SRC_OVER` (`0x01a5 bit 0`) + `irq surf` 硬件清屏；活跃双缓冲 `0x8DA0A800` / `0x8DD0A800`（实机直读验证：**顶向下 `row 0..639, col 0..959`**，stride 1024，像素格式 **`0xRRGGBBAA` / 小端 `[A,B,G,R]`**，如实机蓝扳手 `0x006effff`、黄选中条 `0xffb316ff`；`row 640..767` 为未初始化 `0xAAAAAAAA`）。

---

## 12. 真机定制固件、方案 B 官方菜单自刷与恢复边界实证（2026-11-27）

以下事实均由真机实测与全 48 分区静态逆向交叉验证（完整操作与防砖规范见 `notes/CUSTOM_FW_AND_SD_EXPLORATION.md` 与 `notes/RECOVERY_AND_SAFETY.md`）：

- **零 USB / 零改机原厂 SD 二进制加载器终判**：全 48 个解密分区逐项审计确认，原厂 V2.90 固件**不存在**可直接从 SD 卡无条件加载执行未签名代码的原生入口（`A:\koutei.dyc` 等仅解析数据）。
- **官方菜单更新器真身实证（推翻旧悬案）**：全 48 分区与启动链（`loader1/2/3`、`image3`、`zboot`、`postboot1..5`、`rootfs1/2`、`zimage`）检索确认，两把 ECDSA-P256 公钥（`0x06F53722`/`0x06F537C0`）与素数 `p`（`0x06F0D8D8`）**仅存在于 `program.bin`**。真机仅向 `program.bin` 打入 4 字节方案 B 补丁（文件偏移 `0x6470A4` / `VA 0x068C70A4`：`99f86800 -> f8e700bf`，即 `b #0x068c7098; nop`）后，官方菜单 **`版本显示 → 固件更新`** 即在零 USB 下原生刷入自打包 `S5___V28.bin`（`Ver.2.8` + `原神启动`），同时强制保留整包 CRC32 + 逐分区 SHA-256，且官方原版签名 `S5___V29.bin` 真 ECDSA-P256 回滚通道 100% 完好（QEMU `strict=1, skip_sw=0` 三用例 + 真机实测闭环）。
- **高段 DDR 安全暂存窗 & NAND 实证**：
  - 正常模式下 `0x0FC00000`（`PA 0x8FC00000`）与实时取景 / CDNN DMA 重叠（曾触发 CRC32 `0x80000064`）；高段 DDR **`0x28000000`（`PA 0xA8000000`，64 MiB，空闲态填 `0x55`）** 在正常模式下完全干净，作为自定义 payload 暂存大 UPD 的安全窗已多次真机实测通过。
  - `program` 在 NAND 上使用**稀疏 FTL**（spare `sp0 = 59 ff <logical_blk>`，跳过全 0 的 128 KiB 块）；**严禁绕过官方 `s5_upd_main` / `s5_flash_write_program` 直接按裸块写 NAND**。
  - `osdover.bin @ 0x880208`（`L=215`，14 B UTF-16LE + NUL）存放未压缩简体中文菜单项 `"在线使用手册"`；`我/要/玩/原/神/启/动` 均在原厂 FDL Font 字库内，全角 `！`（U+FF01）缺字。
- **热待机 vs 冷重启实证**：S5 机身电源开关 OFF 实为**保留 DRAM 的热待机**（缓存的 `osdover` 资源与 `0x8F300000` 标记区均保留）；刷写 NAND 后必须**拔电池 ≥3 秒**才触发真正冷启动重载 NAND 分区。
- **恢复边界与早启动紧急 SD 恢复门**：
  - `loader1` / `loader2` / `image3` / `loader3` 均**不含**任何 SDHCI（`0x7C30xxxx`）或 USB（`0x7C10`/`0x7C20`）寄存器引用；因此所有软件恢复通道均位于 **`program.bin`**，**绝对禁止**刷写 `loader1/2/3`、`eep_*`、`dram_sleep`、`usbcharge`。
  - 在 `program.bin` 中定位并经 **QEMU + 真机实测双闭环**验证了独立于 `postboot`/`osdover`/UI 的**早启动紧急 SD 盲刷通道**（`0x063C8A58 → 0x063C8BE2 → 0x063CA7A6`）：
    - 真机实测按键 GPIO：`0x7F080420` (`raw 0x2000`) = **`AF-ON`**，`0x7F080050` (`raw 0x0400`) = **`PLAY`（回放键）**；左肩驱动模式拨盘 5 档实测：`单拍=670→2`（`AF-ON + PLAY` 进通道 3 服务模式 `0x062B5C26=2`）、`连拍I=490→0`、`连拍II=319→7`（`AF-ON + PLAY + SD` 置 `0x08AA96F4=1`，实证为 **L 卡口镜头强制刷机/镜头救砖模式**：`0x068C5646` 跳过 `.lin` 镜头型号/版本校验返回 `0x33` 强制放行，并屏蔽坏镜头 AF/OIS 报错）、`定格动画=160→4`、**`自拍计时=0→3`**（`AF-ON + PLAY` + SD 插卡进**通道 4 机身盲刷**）。
    - 通道 4 在加载 `osdover`/`postboot` 前自动依次挂载槽 1 (`a:\`) / 槽 2 (`b:\`) 并盲刷 `MC801e.upd` 或 `MC801.upd`（`req->min_ver=0` **完全绕过版本门**；真机实测 `S5___V28.bin` 改名 `MC801.upd` 成功盲刷：黑屏约 30 秒 + 蓝灯慢闪 → 自动重启正常开机，FTL `L=215` 更新至 `P=353`；QEMU 实测 `osdover` 448 页清零变砖仍零崩溃进入）。原厂零补丁永久可用。
- **历史原型注（Luminol v1 常驻加载器，2026-11-27，现已归档）**（历史计划归档至 `notes/archive/SD_MODLOADER_PLAN.md`）：
  - **不可变 ROM 洞 & `dram_sleep` 启动锁存实证**：`0x06351000..0x0635F000`（56 KiB 全 `0xFF`，`program.bin == s5_program_ram.bin`，全镜像 0 引用，MMU `XN=0, AP=3`）曾用于早期 1,382 B 单片原型；**实机完全下电实证发现 `0x06370000..0x063AFFFF` 会跨下电保留，而 `program.bin` 代码区（`0x06351000`、`0x068A35A6`）每次冷启均从 NAND 全新重载**。
  - **绿区挂载 Hook & 官方 VFS API**：正常模式存储任务两处 `bl 0x065d3fba`（`vfs_mount`）调用点为 `0x0646F8DC`（`64f16dfb`）与 `0x0646FE98`（`64f18ff8`）；官方 VFS 文件包装位于 `0x0685C661`（`open`）/ `0x0685C813`（`close`）/ `0x0685C821`（`read`）/ `0x0685C851`（`write`）/ `0x0685C881`（`seek`）/ `0x0685C905`（`size`）。
  - **架构演进**：旧单片 `0x06351000` / `LUMINOL.BIN` 原型已于 2026-11-30 由正式仓库 [`LumiMod/Luminol`](https://github.com/LumiMod/Luminol) 的模块化三层 DevKit 架构（Safe-Updater v2.1 + `S5_DK.BIN` + `.s5p` 插件 + `16 MiB` 官方动态 DRAM 堆 + USB-C PTP DevLink）完全取代，详见下方 §13。

---

## 13. 正式仓库 `LumiMod/Luminol` 实机与反汇编核心实证同步（2026-11-30，`main @ 34dd9f2`）

以下结论均已在正式仓库 `LumiMod/Luminol`（本地 `playground/Luminol/`）经反汇编、QEMU 7 套件与 **DC-S5 V2.90 实机** 交叉验证：

### 13.1 官方 1.75 GiB 统一动态 DRAM 分配器（`0x0646ADF0` / `0x067E2E80` 族）【已实测】【反汇编】
- **全系统共享池**：开机早期由 `uiTSK001`（`0x063C8982 → 0x067E2E5C → 0x0646ADF0`）**一次性**初始化（模式切换不会清空），覆盖物理地址 `0x0FC00000..0x7FFE0000`（`0x703E0000 B = 1,795.875 MiB ≈ 1.75 GiB`，39 个超级块，开机仅静态占 8 槽约 `17.26 MiB`）。
- **状态与句柄表**：初始化就绪标志位于 **`0x08AB0F98`**（实机直读 `== 1`）；分配器状态头位于 `0x08AB103C`（实机直读 7 个 tag 类、`0x27` = 39 超级块）；全局句柄表位于 `0x090504A8..0x090B9A78`（上限 **1,000 槽**，`stride = 0x1B0`）。外层 API 自动加解 RTOS 互斥锁 `0x0668076C(0x14)` / `0x066807E4(0x14, ...)`，且全部在 49 保护区外。
- **4 个已核验 Thumb-2 API**：
  - `0x067E2E80`: `uint32_t dram_alloc(uint32_t size, uint32_t tag, uint32_t flags)` — 失败返 `0` 或 `>= 0xFFFF0000`（如未初始化返 `0xFFFF00FE`）。
  - `0x067E2F40`: `uint32_t dram_free(uint32_t handle)`
  - `0x067E30C8`: `uint32_t dram_get_addr(uint32_t handle)`
  - `0x067E310C`: `uint32_t dram_get_size(uint32_t handle)`
- **Bank 0 vs Bank 1 铁律**：`tag = 1`（Class 0）从 Superblock 0 向上分配 **Bank 0 Cached RWX**（`0x0FC00000..0x3FFFFFFF`），CPU 可直接按低 VA 访问；`tag = 0x11 / 0x31` 从 Bank 1 向下分配（`>= 0x40000000` 无低 VA 映射，必须拒绝或经 `+0x80000000` 访问）。
- **实机验证**：Luminol Core (`s5_heap`) 采用「单句柄批发 `16 MiB`（`tag=1, flags=0`）+ 内部 64B 对齐 Best-Fit 零售 + `0x07200000` (`"S5HP"`+CRC32) 热重启防泄漏守卫」，实机成功获配 **`handle=0x19059AD8, base=0x10E00180, size=16,777,216 B`**，热卸载后 100% 合并归零，关机 `dram_sleep` 自动 `0x067E2F40` 归还。

### 13.2 `07_postboot3` 尾洞、文件系统与 Cache 硬件约束【已实测】【反汇编】
- **`07_postboot3` 尾洞**：`0x079FC000..0x07EE6FFF`（`5,156,864 B = 4.92 MiB`，`0x07707000 == "LOAD"` 守卫）实机验证在 24MP 拍照 / 录像 / 回放 / 休眠全程 100% `0xFF`，现作为 `s5_heap` 在 QEMU `-M none` 或早启动时的自动兜底池；`0x879F7900`（16 KiB）作 High-VA 跳板池。
- **FAT32 8.3 硬约束 & `FS_OPEN` 标志**：`0x067DBF38 → 0x06678908` 仅支持严格 ASCII 8.3 文件名（`<= 32 GB` FAT32 SDHC 遇 LFN 必返 `0xA402`）；只读 `FS_OPEN (0x067DC0D4)` 必须传 **`0x0001`**（`0x0401` 返 `0xA403`）；写前必调 `FS_SEEK(fd, 0, 1)`。
- **Cortex-A7 L1 D-Cache 线宽 = 64 B**：所有 SDMMC / 音频 / 显示 DMA 缓冲必须 **`aligned(64)`**（仅 32B 对齐会导致 `dcache_clean_inv` 污染同缓存行相邻全局状态）；DMP OpenVG 纹理与音频 DMA 需 **`128 B`** 对齐。

### 13.3 RTOS 任务、SMP NEON、CDU JPEG、USB-C PTP 与视频解锁实证【已实测】【反汇编】
- **μITRON 任务退出**：固件未链接 `del_tsk`；任务函数 `return` 后由原厂封装 **`0x0640308A`** 将 TCB 置回 `DORMANT`；**`0x0658E418`**（Thumb `0x0658E419`）为 `ter_tsk(tid)`。
- **ARMv7-A VFPv4-D32 + NEONv2 & 3 核 SMP**：RTOS 上下文切换（`0x068E4684..0x068F9CFC`）在 **IRQ 抢占**时完整保存/恢复 `d0..d31 + FPSCR`，在**主动切换**时按 AAPCS 保存/恢复 callee-saved `d8..d31 + FPSCR`（详见 [`RTOS_KERNEL_TASKS_AND_IPC.md`](RTOS_KERNEL_TASKS_AND_IPC.md) §1.2）。真机 15/15 NEON 自检 + 3 核 SMP 并发 `17³/33³` Direct-YCbCr 3D LUT 验收通过；**Luminol `main @ 745de37` (PR #112) 已废弃旧 Zero-FPU 默认约束，Core 与全部 `.s5p` 插件默认启用 `-mfpu=neon-vfpv4 -mfloat-abi=softfp`**（严禁 `hard`；仅 Stage-1 Loader 与 CPU3 Linux 内核模块保持 Zero-FPU）。
- **CDU 硬件 JPEG 编码入口**：静态拍照（6000×4000 / 1920×1280 / 1620×1080 / 160×120）唯一 100% 命中入口为 **`03_program @ 0x06890D38 (BL 0x068243C0)`**（旧 `07_postboot3 @ 0x877537A2` 静态拍照 0 次触发）。
- **原生 FDL 矢量字库**：`05_postboot1` (`0x072A09B6/09BE/09F0`，守卫 `*(void**)0x0B14BF4C != NULL`) + `20_osdover` 内置 `2,411` 基础字形 + **`20,902/20,902` 全量基本汉字**，可零 TTF 依赖直接渲染任意中英文。
- **USB-C PTP DevLink**：`09_postboot5 @ 0x07F6943E (BL 0x07F81578)` 自愈挂接，支持 0.2 ms 延迟热加载/卸载 `.s5p`、实时内存/日志读取、OSD 抓屏与不限大小流式 SD 读写（`0x9D01..0x9D0B`）。
- **音频 28 槽原生采样率**：反汇编 `0x064C034A` SP804 Timer #3 常量 `0x44AA2` 确认原生硬件采样率为 **48,000 Hz 16-bit mono**（取代早期 44.1 kHz 估算）。
- **视频规格原地解锁**：校验 13 处固件锚点后原地写入 79 处（0 视频函数 Hook，含 `0x068261B6` 不限时 + 4 份等长联动表 + 6 处 `0x067E6DD8` MOV 跳转表），NTSC MOV 下实机解锁 **6K Open Gate (`5952×3968 23.98p`) / 5.9K (`5888×3312 23.98p`) 200M HEVC** 与 **6 组 4K/C4K/4K-A 400M 4:2:2 10-bit ALL-I**。
- **Safe-Updater v2.1 与现行三层架构**：`0x070F8000` 机内硬门禁（`5,224 B`，锁死 48 处核心保护区 `1,965,678 B` + 23 硬锁分区，ECDSA 入口升级至 `0x068C704E` 并锁死历史 `0x068C70A4`）+ `0x070FA000` Stage-1 + SD 卡 `A:\S5_DK.BIN`（`0x07100000`, `256 KiB` 槽位）+ `A:\MODS\*.s5p`（`1,012 KiB` 3 段可合并竞技场 + `16 MiB` 官方动态 DRAM 堆 + `07_postboot3` `4.53 MiB` 兜底池 + `384 KiB` `s5_net` 共享内存）。

---

## 14. 正式仓库阶段性验收同步与历史误判总勘误（2026-12-10，`LumiMod/Luminol main @ cfb5296`）

正式仓库 `LumiMod/Luminol` 已完成 ABI v3 阶段性实机验收（`97 符号 / 19 变量 / 30 Hook / 49 条运行时红线`、16 个 `.s5p` 插件套件、16 套 L2 + 2 套 L3 QEMU 自动化测试、106 ms 快启、CPU3 无线栈 `s5_sae.ko` + 直驱 `/dev/stpbt` BLE GATT + ICC Ch2 `0xC002` + LUMIX Lab v3.1.0、Live View 9³ + 17³/33³ 抖动防断层 LUT、OpenVG 控制面板与插件 HUD）。同步以下 6 处经真机与反汇编终判的**研究仓库历史误判勘误**（全库冲突以此表为准）：

| # | 研究仓库早期误判 | 真机 / 字节级实证真值 |
|---:|---|---|
| **1** | 将 `0x0F000000..0x0F9FFFFF` 当作 Scratch RAM / 音频池 | **严禁写入！** 该 10 MiB 区间实为 `20_osdover.bin` 实时映射（`0x0F300000` 为英文 OSD 指针表），写入必致 UI 崩溃；动态内存统一走官方 `0x067E2E80` (`tag=1`, Bank 0)。 |
| **2** | 将 `0x08AB0EB4` / `0x067AFE58` 误认作 SDHCI / media 驱动 | 实为**机械快门（MSHUT）驱动**（配套 `0x0657A54E` / `0x0657A618` / `0x067B0A18`，已由 `Luminol/plugins/shutoff.c` 实机验证）；早期 `EXP-04` 推论关闭。 |
| **3** | `keyevent_tbl @ 0x06F10040` `{name_ptr, code}` | **存在 4 字节结构体错位！** 直接核验 `program.bin` 确认真实表始于 **`0x06F1003C` `{u32 code, const char* name}`**（129 项至 `0x06F10444`，`KEY_UP=0x4 / KEY_DOWN=0x8 / KEY_SHUTTER_HALF=0x100`）。 |
| **4** | 外设、协处理器与内核归属误判 | ① `0x08AB472C` 实为 7 路 **PL022 SPI**（非 UART），`0x08AB4E00` 实为 5 路 **轮询 I²C 基址表**（`0x7F058000..400`，非 UART/非 `0x7B193400` 串口）；② `usbcharge` 实为 **STM32L0xx (Cortex-M0+)** @ Flash `0x08000C00`（非 F1/M3/F0）；③ `ipu/rc/nr/hm_c/hr_c` 全系共用 **CEVA-XM4 VLIW DSP** 指令集（`41_hm_c_ddr @ 0x84268000`）；④ 主系统为 **3 核 RTOS（ThreadX SMP G5.6.1.5.1 + μITRON 4.0 OSAL，287 任务）+ Core 3 Linux 3.18.18**（运行时 ICC 走 **SGI 14**，非 SGI 2）；⑤ `0x06549C14` 实为 PMIC GPIO，`0x066C23AC` 实为 `wai_sem`，`0x06479F66` 实为 `set_tsk_aff`，`twai_sem` 超时返 **`-50`**（非 `-31`）。完整 49 项双仓勘误见 [`ERRATA_AND_CROSS_AUDIT.md`](ERRATA_AND_CROSS_AUDIT.md)。 |
| **5** | 救砖与更新器细节遗漏 | ① 通道 4 **严禁使用 `MC801e.upd`**（会跳过 Phase C 永久擦除 `eep_adj` 校准），且须待 `TID 254` 校验完全部 5 个 `postboot1..5` 后解阻塞、Slot 1 有卡绝不回退 Slot 2；② `hdr+0x40` 为 IEEE CRC32（非 SHA-256）；③ `0x0631801C=1` 为放行；④ Safe-Updater v2.1 将 ECDSA 绕过点升级至 `0x068C704E` 并锁死 `0x068C70A4`。 |
| **6** | 音频 ID 1/2/3 与缓存别名 | ID 1/2/3 由 SP804 Timer #3 按 `1×size` 停止（原生 **48,000 Hz**，无需减半 `+0x14`，尾补 `>= 2 KiB` 静音垫即可）；`0x0xxx`（Cached WBWA）与 `0x8xxx`（Uncached）不可混用，Bank 1 无 `0x40000000` 低地址别名。 |

### 14.1 并入保留的独立底层地址档案（自退役知识地图汇总）

原 `notes/DC_S5_FIRMWARE_KNOWLEDGE_MAP.md` 中大量属于 Luminol v1 历史过程，已归档于 git 历史；以下经实证且未被其他文档覆盖的底层地址保留于此：

- **`program` 内运行期 DMA/影子红区（严禁当作空闲 RAM 写入）**：
  - `0x0628015C..0x06280383`（552 B）：启动期填充的 24 B 记录链表（镜像全 `0xFF`，RAM 非零）。
  - `0x06320000..0x06320400`（1 KiB）：`eep_act` A/B 运行期影子（稳定 CPU 读点 `0x066B941E` @ `+0x02`、`0x066BAF22` @ `+0x00`）。
  - `0x06320400..0x06350400`（192 KiB）：`[17] history` 运行期 DMA 镜像（`0x068321B2` 8 路分发器经 `0x068321F4` / `0x06832340` 搬运 `0x30000` B，含快门数/开机数/历史故障记录）。
  - `0x06360000..0x063B0000`（320 KiB）：`lens_hist` 运行期 DMA 镜像（`0x068321FE` 搬运 `0x50000` B，静态全 `0xFF`、运行期清零，**严禁复用**）。
- **原厂内建加密原语（`03_program` 只读调用可用）**：AES 密钥扩展 `0x068C044A`、AES-CBC 初始化 `0x068C05B2`、AES 虚表 `0x068550D4`（set IV）/ `0x068550EC` / `0x068551A4`（decrypt）、S-box `0x06F50454` / Te0 `0x06F50654`、ECDSA-P256 验签 `0x068C08C6`、SHA-256 `0x068C32FA`。
- **原厂 LUT 槽位与 FDL 字形低层入口**：
  - 原厂 V-Log_709 监看 LUT 槽 0 位于 `0x062B6000..0x062B6C00`（头魔数 `0x0001BEEF`，每槽 `0xC00` B，指针表 `0x08A9D47C[0..4]` ROM 初值 `0x070BDE34`，View Assist 状态 `0x08BDC310` / 槽号 `0x08BDC330`）。
  - FDL 底层字形解码 `0x072A7E6A`、单字形绘制 `0x072A7F8A` / `0x072A810A`、VG Path 封装 `0x072A3296` / `0x072A336A` / `0x072A33C4`、OSD FDL 头校验 `0x06867C82`（比较 `"FDL Font"` @ `0x06867E50`）。
- **exFAT 驱动核心入口**：VBR 校验 `0x06429DB2`、挂载 `0x06429E1C`、字段解析 `0x0642978A`。
