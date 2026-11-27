# S5 项目总目标与侧载路线计划

> 最后更新：2026-11-27（同步真机方案 B 突破与零改机 SD 审计终判）  
> **2026-11-27 路线里程碑**：全 48 分区审计证实原厂 V2.90 无原生零改机 SD 二进制加载器；已改为通过 **Track A（最小单分区 `program` 4 字节方案 B 补丁）** 在真机实测打通**官方菜单零 USB 直刷自打包固件包**（`S5___V28.bin`，CRC32+SHA-256 强制校验，原厂 `S5___V29.bin` 一键无损回滚）。详情见 [`notes/CUSTOM_FW_AND_SD_EXPLORATION.md`](CUSTOM_FW_AND_SD_EXPLORATION.md) 与防砖恢复手册 [`notes/RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md)；全局交接见 [`HANDOFF.md`](../HANDOFF.md)。

---

## 0. 核心目标（用户原话）

> “我的核心目标是在不修改/最小修改原厂固件的情况下实现 sd 卡侧载用户二进制，从而通过用户二进制为官方固件实现功能修改与增强，甚至增加新功能。”

更具体地说：

1. 相机从 SD 卡读取用户提供的二进制/代码；
2. 官方固件把控制权交给这段用户代码；
3. 用户代码可以在运行时 hook/替换官方函数，修改菜单、快门音、录像限制、LUT、OSD 等；
4. 最终形成可重复的“SD 卡侧载”链路，而不是每次都用服务 USB 手工注入。

“不修改/最小修改”是分层目标：

- **理想**：完全不改 flash，只靠 SD 文件触发官方已有加载器/解析器；
- **可接受**：只改一个分区（例如 `program`）一次，刷入一个常驻 SD loader；之后所有用户二进制都从 SD 加载，不再改固件；
- **不可接受**：改 boot chain（zboot/loader1/2/3）、改安全区、导致不可恢复的砖机。

---

## 1. 成功标准

一个方案算成功，需要同时满足：

1. **可重复**：换一张 SD 卡/换一个用户二进制，不需要重新拆机或每次接 USB；
2. **可恢复**：移除 SD 文件或刷回官方固件即可恢复；
3. **可调试**：至少能通过 OSD/文件/串口之一看到用户代码的输出；
4. **足够权限**：用户代码能读写官方数据结构、hook 函数、访问 OSD/按键/音频/SD；
5. **风险可控**：失败时相机仍能进服务模式或恢复模式。

---

## 2. 当前能力与资产

### 2.1 已证明的能力

- 服务模式 USB：`04da:2370`，High Speed；支持 1 KiB 块读、半字读写、RAM dump。
- RAM 代码执行：focus hook `0x8647994C`，payload 放 `0x86370000`，半按快门触发；可安全返回。
- 可执行零洞：`0x86370000..0x863B0000` 约 256 KiB。
- OSD 直接写：`0x8DC00000` / `0x8DF00000`，32-bit `[A,B,G,R]`，stride 4096。
- 声音表：`0x86E35100`，28 项，PCM 44100 Hz mono s16le；可替换 RAM 中的采样。
- 按键表：`0x86F10040`，`KEY_Q_MENU=0x4000`。
- 签名开关：`0x8631801A`，halfword，1 = 跳过 ECDSA。
- 更新器：容器解密为 **5 轮 AES-128-CBC**（非标准 10 轮）；key=服务模式槽 0x88AB4E88 常驻值 `194364775255595d04e48de2b15e5c2c`（更新器经 `sb+0x34` 消费）；每分区 `entry+0x3C` 是 IV。
- 官方 V29 全 48 分区明文已恢复（`output/decrypted/`，47/47 SHA 复验；key 破案见 DECRYPTION_WORKLOG §5.1）。

### 2.2 关键 dump

| 文件 | 内容 |
|---|---|
| `output/s5_program_ram.bin` | program 16 MiB RAM 明文（安装 build） |
| `output/s5_postboot_ram.bin` | postboot1–5 + padding |
| `output/s5_loader3_ram.bin` | loader3 精确明文（官方 SHA 匹配） |
| `output/s5_loader_region_ram.bin` | 0x80000000 起 1 MiB |
| `output/s5_boot_region_ram.bin` | 0x80100000..0x80130000（zboot/DTB） |
| `output/s5_rootfs1_ram.bin` / `rootfs2` | Linux squashfs |
| `output/decrypted/music.bin` | 官方 music 精确明文（48 分区已全解密至 `output/decrypted/`） |

### 2.3 关键地址

```
program 虚拟基址        0x06280000
program 物理基址        0x86280000
文件偏移 = 虚拟 - 0x06280000
物理 = 虚拟 + 0x80000000

签名开关                0x8631801A
机身版本                0x863B0000, 0x863181E2
focus hook              0x8647994C
payload 区              0x86370000..0x863B0000
OSD A/B                 0x8DC00000 / 0x8DF00000
声音表                  0x86E35100
按键表                  0x86F10040
更新 worker             0x068C6DFA
AES set-IV              0x068550D4
AES set-key             0x068550EC
AES decrypt             0x068551A4
ECDSA wrapper           0x068C08C6
SHA compress            0x068C32FA
```

---

## 3. 当前最大的未知

1. **签名开关如何持久化/在更新时生效**：`0x8631801A` 是 RAM 值，更新复位后会归零；需要可重复机制（或走 O3 主动调用 program 侧更新器——它尊重该开关）。
2. **菜单更新的验签/刷写代码位置**：program 侧 hook 全未触发 → 刷写在复位后阶段；装机 boot 链已闭环但更新器调用入口未定位（key 已恢复，此问题降级为非阻塞）。
3. ~~全局 AES key~~ **已解决**：服务模式槽 0x88AB4E88 常驻值 + 5 轮 AES；全 41 分区官方明文已解（output/decrypted/）。
4. **官方是否有现成的 SD 代码加载器**：`A:\koutei.dyc` 是候选，还没确认是数据还是代码。
5. **LUT/图片/视频解析器是否有可利用的内存破坏**：零 flash 侧载的另一条路。

---

## 4. 侧载机制候选（按可行性 × 改动量排序）

| # | 机制 | 改动量 | 触发方式 | 优点 | 主要障碍 |
|---|---|---|---|---|---|
| 1 | 官方更新包：`program` 改为 `flags=2` 明文 + 自签名/跳过验签 | 一次改 `program` 分区 | SD 固件更新 | 用官方加载器；持久；可做常驻 SD loader | 签名开关持久化；更新是否接受 `flags=2`；砖机风险 |
| 2 | `A:\koutei.dyc` 服务模式 face 加载器 | 零 flash | 服务模式/SD | 官方已有读取逻辑；可能零改动 | 需确认格式/是否能执行代码；可能只是 OSD 数据 |
| 3 | LUT（`.vlt`/`.cube`）解析器漏洞 | 零 flash | 正常模式，SD 根目录 | 用户可见入口；parser 简单 | 需要找到并利用内存破坏；盲利用难度 |
| 4 | JPEG/RAW/MP4 元数据解析器漏洞 | 零 flash | 正常模式，浏览 SD | 攻击面大 | 复杂、易崩溃、可靠性低 |
| 5 | 服务模式 SD 更新/工程菜单 | 零或一次 | 服务模式 | 可能绕过正常更新策略 | 需要菜单信息；可能没有该选项 |
| 6 | GM5 式 unsigned branch | 一次 flash 策略位 | SD 更新 | 简单 | S5 是否有该分支未知；public 结论偏否定 |
| 7 | Linux 侧 root + SD 二进制 | 零 RTOS flash | Linux 启动 | 可跑 Linux 程序 | 不能直接改官方 RTOS 功能；需漏洞 |
| 8 | UART/JTAG/OTP | 硬件 | 拆机 | 确定性最高 | 只有一台机；不可逆风险 |

---

## 5. 推荐路线

### Track A（首选，最小 flash）：官方更新包 + 常驻 SD loader

目标：把一个小型“SD loader”放进 `program` 分区，刷一次；之后相机启动时由 loader 从 SD 读取用户二进制并执行。

> **2026-11-27 进展**：Track A 的前置条件（方案 B 官方菜单直刷 + 通道 4 真机应急救砖）已全部完成；完整的常驻 SD 自定义二进制加载器（`LMX1` 容器、绿区 Hook 点、VFS 读取、4 核清缓存与 Phase 0–4 实施路线）详见专项设计文档 **[`notes/SD_MODLOADER_PLAN.md`](SD_MODLOADER_PLAN.md)**。

关键技术点：

1. `program` 分区改为 `flags=2`（plaintext），payload 用我们自己的代码，更新表里的 SHA-256 改成新明文哈希；
2. 版本号提升（例如 2.99），CRC32 重算；
3. 签名开关 `0x8631801A=1` 必须在验签时仍然为 1；
4. 先用“无害 patch”验证更新器接受 `flags=2`（例如只改一个字符串），再上 loader；
5. loader 第一版只做：读 SD 文件 → 拷贝到 RAM → 跳转；先不碰 flash。

需要先解决的子问题：

- 更新器是否在 **复位前** 还是 **复位后** 验签；`0x8631801A` 在哪个阶段被读；
- 有没有办法在更新过程中持续把开关写 1（定时 hook、postboot hook、或更新上下文里的副本）；
- 更新器对 `flags=2` 的 `program` 是否接受（它应该跳过解密，只做 SHA 比较）。

### Track B（零 flash）：`koutei.dyc` / LUT 解析器

目标：不刷机，靠官方已有的 SD 文件解析器执行用户代码。

1. **`koutei.dyc`**：
   - 反汇编 `0x4f2d54` 的读取/解析函数；
   - 确认文件格式、是否有函数指针/脚本/长度字段；
   - 在服务模式放一个最小文件，观察 OSD/行为；
   - 如果格式允许覆盖返回地址/函数指针，构造 PoC。
2. **LUT parser**：
   - 在 program 中定位 `.vlt`/`.cube` 字符串和解析函数；
   - 检查长度/行数/缓冲区边界；
   - 离线 fuzz（Python 生成畸形 LUT），先在 QEMU/静态分析里筛，再上机。
3. 优先 `koutei.dyc`，因为它是“官方加载 64 KiB 到固定 RAM”的现成路径，比 LUT 更接近代码加载。

### Track C（使能研究）：更新/验签/密钥

1. 找 `0x86318000` 结构的初始化来源（EEPROM/`menu_save`/flash 配置）；
2. 找更新流程中真正读 `0x8631801A` 的上下文（program？postboot？bootloader？）；
3. 用服务模式只读浏览菜单，确认是否有 SD 更新/工程选项；
4. 如果 Track A 的签名问题无法解决，再考虑硬件。

---

## 6. 分阶段计划与进展

### Phase 0：文档、解密与仿真基线（已完成）

- [x] 建立 `README.md`、`HANDOFF.md`、`notes/INDEX.md`、`tools/README.md`；
- [x] 恢复 V2.90 5 轮 AES 密钥并解密全 48 分区至 `output/decrypted/`（47/47 SHA 复验）；
- [x] 完成 14 模块固件重建源码树（`src/`）；
- [x] 打通 QEMU `pvc03v` 官方全链、DMP GPU 渲染与完整硬件按键交互（`notes/QEMU.md`）。

### Phase 1：官方 SD 加载面静态评估（已完成）

- [x] 反汇编并重建 `koutei.dyc` 解析路径（`notes/RE_PROGRAM.md`、`src/koutei/` — 确认为照片入库流水线，无代码执行）；
- [x] 定位 LUT 解析器与 `psm` CGI 全链边界审计（`notes/RE_PSM_CGI.md` — `0x4ef50` 不可远程达，重定性为 238 类型遥控 API）；
- [x] 逆向固件原生 exFAT 驱动并完成 `exfat_load` 加载器（`notes/RE_EXFAT.md`，Unicorn 7 用例 PASS）。

### Phase 2–4：真机闭环与功能增强（按需上机推进）

- [ ] 真机 exFAT 卡侧载闭环（`output/exfat_load.bin` + `output/LUMIX.BIN` / `LUMIX_SFX.BIN`）；
- [ ] 在 QEMU 中接入虚拟 SDHCI 以支持离线侧载与回放仿真；
- [ ] 按需推进自定义音效、OSD/功能增强或受控更新包验证（当前零 flash 写入策略不变）。

---

## 8. 风险与恢复

- **不刷 boot chain**：zboot/loader1/2/3 不动；只考虑 `program` 分区。
- **安全网**：更新实验测试容器（S5___V299_badsha/dummy，180MB）已随密钥破案收官删除——当前无任何刷机计划，零风险暴露；配方已记录（loader1 SHA 改坏+CRC 重算），需要时秒级重建。
- **恢复**：服务模式可写 RAM；如果还能进服务模式，可恢复签名开关/版本号；最坏情况需要官方固件恢复。
- **单机**：不做不可逆的 OTP/efuse 操作；不拉电池 during write。
- **记录**：每次上机实验前写“目的/步骤/预期/失败恢复”，实验后写结果。

---

## 9. 需要用户确认

1. “最小修改”是否接受 **只改 `program` 分区一次**（刷入常驻 SD loader），之后不再改固件？
2. 是否接受为验证 `flags=2` 更新包做一次有安全网的更新尝试（失败应只重启，不写 flash）？
3. 服务模式菜单里有没有 “SD 更新 / firmware update / 工程测试” 选项？能否拍照？
4. 优先零 flash 的 `koutei.dyc`/LUT 路线，还是优先一次刷机的常驻 loader 路线？

---

## 10. 相关文档

- `HANDOFF.md`：当前状态与交接总览。
- `notes/QEMU.md`：QEMU `pvc03v` 全链仿真技术参考。
- `notes/DECRYPTION_WORKLOG.md`：固件容器、AES/ECDSA、更新器、dump、实验记录。
- `notes/INDEX.md`：文档/工具/dump 总索引。
- `tools/README.md`：工具目录与风险分级。
