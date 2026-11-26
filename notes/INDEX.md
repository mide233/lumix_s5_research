# S5 项目文档索引

> 最后更新：2026-11-24  
> 顶层目标与计划：`notes/PROJECT_GOAL_AND_PLAN.md`  
> 固件解密技术记录：`notes/DECRYPTION_WORKLOG.md`

---

## 1. 先看什么

1. **`PROJECT_GOAL_AND_PLAN.md`**  
   核心目标、成功标准、侧载机制候选、Track A/B/C、分阶段计划、需要用户确认的问题。

2. **`DECRYPTION_WORKLOG.md`**  
   UPD 容器、48 分区、AES-CBC、ECDSA、更新器地址、已做的实验、负结果、dump 清单。

3. **`CANDIDATE_PATHS_CHECKLIST.md`**  
   SD 侧载候选路线、psm 漏洞取证、其他备选路径、用户协助验证顺序。

4. **`repos/Lumix_Tool/`**  
   服务模式 USB、RAM 读写、payload、OSD、声音表的参考实现（Windows 工具 + 文档）。

---

## 2. 当前状态（一句话）

相机健康、2.90、签名开关 0、未刷 flash；服务 USB + RAM 代码执行实证；**V29 容器 AES key 已恢复（槽 0x88AB4E88 + 5 轮 AES），全 48 分区明文落地 output/decrypted/（47/47 SHA 复验）**；SD 侧载改为 **exFAT-only**（RE_EXFAT.md，固件原生 exFAT 驱动已实证，等用户 exFAT 卡实测轮）；**QEMU `pvc03v` 已跑通官方全链与真实资源分区，DMP SMAPH-H GPU 执行器让正常官方 UI 与参考截图逐像素一致（`output/qemu/ui_normal_boot.png`），26 路 SP804/VD 中断与硬件 ADC/GPIO 按键矩阵已建模；当前卡在“请设置时区”弹窗的 ENTER 前进（按键已被轮询器读到）**；psm 线等联网轮。

---

## 3. 文档

| 文件 | 内容 |
|---|---|
| `notes/PROJECT_GOAL_AND_PLAN.md` | 顶层目标、侧载路线、阶段计划 |
| `notes/DECRYPTION_WORKLOG.md` | 固件解密/更新器/AES/ECDSA 技术记录 |
| `notes/CANDIDATE_PATHS_CHECKLIST.md` | SD 侧载候选路线、证据、缺口、用户协助验证顺序 |
| `notes/VERIFIED_FACTS.md` | **真机已验证事实总账**（MMU/镜像/ABI/构建坑/作废声明），冲突时以此为准 |
| `notes/KEY_AND_UPDATE_ASSESSMENT.md` | 固件容器/key/更新器离线评估（subagent 交付） |
| `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` | **47 项解密产物逐项分析 + 展开层**（四验+交叉对拍/类型判定/program diff/CDNN AI 网络/rootfs 文件树/vmlinux/28 音效 PCM） |
| `notes/DEV_ASSIST_FINDINGS.md` | **开发辅助信息挖掘汇总**（dtb 硬件地图/RTOS 按键·音效·路径清单/Linux psm 生态/vmlinux kallsyms/工具链/最短路径排序） |
| `notes/RE_BOOTCHAIN.md` | boot 链逆向（loader1/2/3 多核 bring-up、NAND 读原语 0x31a/0x762 破案、zboot、Ghidra 运行环境） |
| `notes/RE_PSM_CGI.md` | **psm CGI 协议全链**（cam.fcgi→psm 488B 消息协议/访问控制/mode·type·value 三级解析器边界审计/类型处理器抽查/0x4ef50 判负翻案/238 类型遥控 API 重定性） |
| `notes/RE_PROGRAM.md` | **主固件 program 逆向**（字面量池消费链方法论/更新器主函数 0686749e 四阶段全解：验签开关真身 0x06318000+0x1A+五项集齐门+三步 flash 编程/音效链 FUN_06479E5E/koutei 解析器 FUN_06771864/按键事件表 129 项/key 模板搬运者负结果） |
| `notes/RE_VMLINUX.md` | **Linux 内核逆向**（kallsyms 关键符号/pvc 板级三破案：map_desc 3 项静态映射+从核释放向量页 fe000000/smp 与 RTOS bring-up 对照） |
| `notes/RE_EXFAT.md` | **SD 侧载 exFAT 方案**（固件 0x0642xxxx 原生 exFAT 驱动：VBR 校验/主备引导挂载/字段解析；exfat_load.c 1.5 KiB：MBR+superfloppy/128 KiB 簇/无簇缓冲目录扫描/FAT 链+NoFatChain；Unicorn 7 用例全 PASS；runbook v3.0） |
| `HANDOFF.md` | **当前交接总览**（目标/已完成/仍开放/关键地址/运行与构建/约束/下一步/可复用经验），新会话先读此文件 |
| `notes/QEMU.md` | **QEMU `pvc03v` 机器模型**（4×Cortex-A7/GIC-400/SP804/PL011/私有 UART/NAND；官方 loader1→loader2→image3→program 全链与 567 个资源块；UI 初始化；VD 事件 shim；§7.1 官方 OSD 自检画面点亮；§7.2 DMP GPU 执行器、正常 UI 渲染与硬件按键链路；调试方法与剩余缺口） |
| `src/README.md` | **重建源码树导航（14 模块）**：等效源码+中文注释+地址保真（boot/updater/sound/storage/koutei/input/psm/upnp/transfer/sysutil/platform/coproc/system/map） |
| `notes/INDEX.md` | 本索引 |

### 外部参考仓库

| 目录 | 用途 |
|---|---|
| `notes/repos/Lumix_Tool/` | 服务 USB、payload、OSD、声音表、工具 |
| `notes/repos/doomgeneric/` | DOOM 移植参考 |
| `notes/repos/lumix-firmware-research/` | GM1/GM5/GX9 服务协议与更新策略参考 |

> 旧的 `S5-reverse-engineering` 仓库已按用户要求删除；只保留了已验证的 music 明文。

---

## 4. 关键 dump

| 文件 | 地址/大小 | 说明 |
|---|---|---|
| `output/s5_program_ram.bin` | 0x86280000 / 16 MiB | program RAM 明文（安装 build） |
| `output/s5_postboot_ram.bin` | 0x87267000 / 0xD00000 | postboot1–5 |
| `output/s5_loader3_ram.bin` | 0x80000000 / 0xC000 | loader3 精确明文 |
| `output/s5_loader_region_ram.bin` | 0x80000000 / 1 MiB | loader3/zboot/dtb/字体 |
| `output/s5_boot_region_ram.bin` | 0x80100000 / 0x30000 | zboot/DTB |
| `output/s5_loader_gap_ram.bin` | 0x8000C000 / 0x40000 | boot gap，字体数据 |
| `output/s5_rootfs1_ram.bin` | 0x83100000 / 3 MiB | Linux rootfs1 |
| `output/s5_rootfs2_ram.bin` | 0x83400000 / 10 MiB | Linux rootfs2 |
| `output/s5_low_ram.bin` | 0x0C000000 / 3 MiB | 低 RAM/更新上下文 |
| `output/s5_scratch_8m.bin` | 0x8F000000 / 8 MiB | scratch |
| `analysis/k32/music_v29_plain.bin` | 0x360000 | 官方 music 明文（5 轮破案探针） |
| **`output/decrypted/`（48 项全分区明文+manifest.json）** | 全容器 | **2026-11-24 key 破案产出，47/47 SHA 复验**（配方 DECRYPTION_WORKLOG §5.1；逐项分析见 DECRYPTED_PRODUCTS_ANALYSIS.md） |
| **`output/decrypted_extracted/`（104MB，未入库）** | 展开层 | rootfs1=171/rootfs2=384 文件（**官方 psm 475844B/rootfs2、cam.fcgi/rootfs1**）、kernel/vmlinux（Linux 3.18.18）、audio/sfx 28 项 PCM（含对焦音）；目录指路见树内 README |

---

## 5. 官方固件

| 文件 | SHA-256 |
|---|---|
| `official_firmware/S5___V29.bin` | `b2ec4aeec209693b874df8dfdf11fc85b38fa4675b44ec554b7a167f430827e1` |
| `official_firmware/G100_V13.bin` | `6c726fe0278a2a4a31a5c4f21f7f05915dfbb435579f5241259f85e3dc91492c` |
| `official_firmware/S5___V29.zip` | `bfba5856b8c8997e671d3a8ccdaeb443cabccc3057fc2baddcad63d18684a471` |

安全网（不可刷）：

| 文件 | 说明 |
|---|---|

---

## 6. 工具

### 服务 USB / 相机读写

| 工具 | 用途 | 风险 |
|---|---|---|
| `tools/s5_service_usb.py` | 服务 USB 客户端：read/write/dump/flag | 写操作需 `--yes` |
| `tools/s5svc_linux.py` | Lumix_Tool 的 Linux 适配层 | 同上 |
| `tools/s5_status.py` | 只读状态：版本/签名开关/hook/marker/声音表 | 只读 |
| `tools/s5_usb_diag.py` | USB 逐步诊断 | 只读 |

### 代码执行 / hook

| 工具 | 用途 |
|---|---|
| `tools/s5_load_program.py` | 写任意 Thumb 程序到 0x86370000 |

### 分析

| 工具 | 用途 |
|---|---|
| `tools/s5_5round_scan.py` | **5/10 轮 AES key 扫描（key 破案工具，slot88 命中）** |
| `tools/s5_read_markers.py` | 侧载标记读取（fat_load / exfat_load 通用） |
| `tools/find_aes_callers.py` | AES 函数调用图 |
| `tools/disasm_318000.py` | 0x06318000 结构相关反汇编 |
| `tools/inspect_update_tables.py` | postboot 更新/EEPROM 表检查 |

---

## 7. 关键地址

```
program 虚拟基址        0x06280000
program 物理基址        0x86280000
文件偏移 = 虚拟 - 0x06280000
物理 = 虚拟 + 0x80000000

签名开关                0x8631801A (halfword)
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

## 8. 当前未决问题

1. `0x8631801A` 如何持久化/在更新时保持为 1？
2. 更新器是否接受 `program` 分区 `flags=2`（明文）？
3. `A:\koutei.dyc` 是纯 OSD 数据，还是可以携带代码/脚本？
4. LUT parser 是否有可利用的边界问题？
5. psm HTTP 参数→溢出可达性（联网轮）；getinfo 子类型表引用机制（离线可继续）。

（原“全局 AES key 在哪”**已解决**：槽 0x88AB4E88 常驻值 + 5 轮 AES，见 DECRYPTION_WORKLOG §5.1。）

---

## 9. 下一步

1. **QEMU 全链**（无人值守主线）：官方 `loader1→loader2→image3→program`、真实资源分区 567 块与 UI 初始化均已完成；官方 OSD 自检画面已点亮（`notes/QEMU.md` §7.1）；**2026-11-26 正常官方 UI 已渲染**（DMP SMAPH-H GPU 命令列表执行器 + 2 GiB DDR + 26 路 SP804 + VD 中断 + 硬件 ADC/GPIO 按键矩阵，`notes/QEMU.md` §7.2，截图 `output/qemu/ui_normal_boot.png`）。下一步：跟踪按 MENU/SET 后的界面转换（时区→拍摄主界面→菜单/回放）、`0x001c`/`0x0c18` 路径；再补 CPU3 邮箱、SDHCI/SD 卡、传感器/PMIC/USB。构建/运行见 `qemu/README.md`，细节见 `notes/QEMU.md`，交接见 `HANDOFF.md`。
   - 历史里程碑：2026-11-25 RTOS 侧 NAND 探针**全通过**（ID/几何/备区链/全盘扫描，GDB 逐字节验证）；资源装载门由真机只读 dump 解决（`L=0..566` 全量写入 132 MiB flash 镜像），不再使用合成 overlay。
2. **SD 侧载闭环轮**（等用户任意 exFAT 卡，无需 FAT32）：exfat_load.bin + LUMIX.BIN（RUNBOOK v3.0 仪式）；成功后再换 exfat_load_sfx.bin + LUMIX_SFX.BIN 做自定义对焦音。
3. **psm 遥控 API 实测**（需用户 NORMAL+网络）：0x4ef50 已判负（RE_PSM_CGI.md），psm 重定性为 238 类型遥控 API——先只读 getstate 探测，验证协议模型。
4. 解密产物深挖：RE 主干已全部收官——更新器主函数四阶段全解（RE_PROGRAM.md §3）、按键事件表 129 项（§5）、key 模板搬运者静态负结果（§7）、vmlinux pvc 板级破案（RE_VMLINUX.md）、协处理器容器家族判定（结构化私有流、非裸 Thumb、编码未解；5 seed 已导出；hm_d_nw=CDNN 权重最现实自定义入口）。重建源码树 /work/src 已 10/10 模块全部完成（见 src/README.md）。剩余 RE 待办 = psm 类型处理器全量 grep/POST multipart/装机对拍、postboot 压缩算法、协处理器编码破解。
5. `koutei.dyc`/LUT 攻击面按需推进（零 flash 备选）。
6. 把 `tools/` 按风险分级并补 README。
