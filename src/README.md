# S5 固件逆向重建源码树（src/）

> 本目录 = **由反编译伪代码 + 反汇编重建的"等效源码"**，不是松下原厂源码。
> 函数名/结构体/常量名为逆向命名（`s5_<域>_<动作>`），地址标注保留原 VA；注释为中文；
> 推断性内容一律标 `NOTE(推测)`。真正的证据链与真机实证见 `notes/`（尤其 VERIFIED_FACTS.md，
> 冲突时以 notes 为准）。

---

## 1. 怎么读

1. 先读 `notes/INDEX.md` → `notes/VERIFIED_FACTS.md`（真机铁律）→ 对应模块的 `notes/RE_*.md`。
2. 按依赖顺序读代码：**boot → platform/coproc → system → storage/koutei → input → sound → updater → psm → upnp/transfer/sysutil → map**。
3. 每个模块先看 `README.md`（职责→核心发现→函数清单表→数据结构→【自定义固件开发要点】），再进 `.c`。
4. 大型二进制（psm/upnp）采用"策展"：入口/协议骨架/核心 handler 全文 + 其余函数清点表（inventory_*.md）。

## 2. 模块总表

| 目录 | 源二进制（V29 官方明文） | 规模 | 核心内容 |
|---|---|---|---|
| `boot/` | loader1/2/3、zboot、dram_sleep、usbcharge | 7 文件 | 四级加载器"发布入口→SGI 广播→mailbox 接力→到位屏障"协议、NAND 读原语、MMU 页表 0x86270000、多核交棒（program 入口 0x06280004）、深睡微码、充电 MCU 固件 |
| `platform/` | vmlinux（Linux 3.18.18） | 3 .c + 脚本 | pvc 板级（map_desc 3 项）、SMP 从核 pen 自旋、sys_call_table 388 项、内核关键函数重建 |
| `coproc/` | 协处理器容器 5 个 | 5 seed + 家族文档 | 容器 48B 头 typedef、**【2026-12-10 实证】`ipu/rc/nr/hm_c/hr_c` 全系为 CEVA-XM4 VLIW DSP 指令集**（非 ARM Thumb），`hm_d_nw` 为 6 前景类+背景（含 `bird`）CDNN 权重 |
| `system/` | program（RTOS 侧） | 2 .c + 服务清单 | 串行/SPI/I²C 驱动（**【勘误】`0x08AB472C` 实为 7 路 PL022 SPI、`0x08AB4E00` 实为 5 路轮询 I²C 基址表 `0x7F058000..400`**，非 UART）、EVM 工程菜单（TBB 29 项分发 + 90 参数 BSS 表）、RTOS OSAL 封装簇清点 |
| `updater/` | program | 5 .c + 工具 | `s5_upd_main` 四阶段全解、容器表项原语、ECDSA-P256 + 5 轮 AES-CBC 验签/解密链、三步 flash 编程、更新控制块 0x06318000 全图 |
| `storage/` | program | 1 .c | SDD_Read/SDD_Ioctl 引擎与错误码、ioctl 53 项分发表、SD 更新文件探测链（MC801e.upd→MC801.upd）→拉起更新器 |
| `koutei/` | program | 1 .c | DYC0 → JPEG 解码 → 缩放合成 → 三级质量重试编码 → 512 对齐 → 20 槽位 NAND 整块烧写的照片入库流水线 |
| `input/` | program | 1 .c | keyevent_tbl 129 项（**【勘误】真实表始于 `0x06F1003C` `{u32 code, const char* name}`**，原 `0x06F10040` dump 错位 4B） |
| `sound/` | program + audio 分区 | 2 .c | 28 项音效表（0x06E35100，运行时可热改）、播放全链（请求→队列#17→消费线程→VA→PA→avio DMA）、对焦音 id1/2/3 双段×2 长度真因 |
| `psm/` | psm + cam.fcgi | 3 .c + API 参考 | 488B 消息/应答协议、28 mode + 236 CGI type + 238 NetType 两命名空间、GET 0x6000/POST 0x601E 全分发、内联/shm/X-Sendfile 应答 |
| `upnp/` | dlna + link | 2 .c + 2 清点表 | dlna=松下自研 NCE UPnP SDK 三层栈；link=自研 C++ Wi-Fi 链路管理器（wpa_supplicant/hostapd 驱动）；协议骨架可完整驱动 |
| `transfer/` | ptpip + lvdp | 2 .c | PTP/IP 方言协议（OpReq=6/ProbeReq=13/Event=8/相机主动 InitData）、LiveView UDP 推流（MJPEG 0x30B/AV 0x38B 头、PTS 90kHz） |
| `sysutil/` | net + linuxutil | 2 .c | net=7 守护 fork/execl 启动器（无 watchdog）；linuxutil=/dev/mem 任意物理内存读写"加密"服务（等价明文，可复用为内存原语） |
| `map/` | program 全量 | 6 脚本 + 地图 | 24,160 函数三层结构（RAM 头模板/代码区 file 0x130000..0x680000/数据区）、40 个语义区命名、导航建议、ADR 引用机制实证 |

## 3. 关键常量速查

| 常量 | 值 | 含义 |
|---|---|---|
| program VA 基址 | 0x06280000（RAM 0x86280000） | 主固件装载地址 |
| 侧载 hook 点 | 0x0647994C | 装机 0x8647994C − 0x80000000；字节 `f0b591b00d460446` 两 build 一致 |
| SDD_Read | 0x063C0504（Thumb） | ABI: ctx, &param, count, LBA |
| 更新控制块 | 0x06318000 | +0x1A=验签跳过开关（u16，==1 跳 ECDSA+全分区 SHA）；+0x18 保留掩码；+0x1E 严格/USB 标志泵 |
| 容器 AES key 槽 | 0x08AB4E88（slot88） | 值 `194364775255595d04e48de2b15e5c2c`；解密 5 轮 AES-128-CBC |
| ECDSA 公钥 | 0x06F53764（主）/ 0x06F53800（驱动更新器） | slot88 主路径 / slot98 驱动路径分立 |
| 音效表 | 0x06E35100 | 28 项 × 0x20B，播放瞬间读取（可热改） |
| 按键事件表 | 0x06F1003C | 129 项 `{u32 event_code, const char *name_ptr}`（原 `0x06F10040` 存在 4B 错位） |
| koutei `DYC0` 消费者 | `0x06772BDC` | `DYC0` `+0x0C = 0x00F00140` 实为 `{u16 320, u16 240}` 宽高（非 VA）；`0x06771864` 为活体人脸裁切器 |
| storage 缺省基址 | 0x1240000 | 更新器缺省 flash 基址（0x92<<0x11） |

## 4. 三条全局铁律

1. **跨 build 地址**：装机 build 的 RAM 地址 = V29 官方 VA + 0x80000000（如 hook 0x8647994C ↔ 0x0647994C）；同名地址在另一 build 可能语义不同，不可混用。
2. **字面量引用解析**：Ghidra 的 `DAT_<池VA>` 是 `ldr literal` 的池地址而非值本身；查引用要 Python 扫源二进制 u32/ADR 半字（ADR 才是主体，4071/4203；u32 池仅 1040；MOVW+MOVT 配对实测为 0）。
3. **静态死数据 → RAM 运行时装载**：key 模板、UART 表、EVM 参数表、按键表、平台外设表在静态镜像中不可见，运行时由搬运者写入 RAM。改静态镜像无效——必须运行时写 RAM 或 hook 搬运点（postboot/loader）。

## 5. 按任务导航

- **裸机/侧载接管**：`boot/README.md`（zboot 运行态扩展槽 [0x80200000]/[0x80128000] 是最稳接管点）+ `platform/README.md`（双世界 bring-up 对照）。
- **自定义对焦/快门音**：`sound/README.md`（表热改 + PCM 放 0x8F000000 映射区 + id1/2/3 双段×2 陷阱）。
- **遥控客户端/UI**：`psm/psm_api_reference.md`（mode/type 矩阵 + curl 上手 + 只读探测纪律）。
- **DOOM 等应用移植**：`input/`（按键注入）、`sound/`（音效）、`storage/`（SD 读写）、`platform/`（内存布局）、`boot/`（接管点）。
- **自定义 AI（人体检测）**：`coproc/coproc_family.md`（`hm_d_nw`=CDNN 权重；`41_hm_c_ddr` 已实证为 **CEVA-XM4 DSP @ `0x84268000`**）。
- **伪造更新容器**：`updater/README.md`（最小充分结构 = bit17 清零 + 任意条目子集；storage 必须 size==0；ECDSA 授权墙仍在）。

## 6. 质量与局限

- Ghidra 漏识别的函数已用 capstone 手工反汇编补齐（boot/updater/storage 等均标注）。
- 代码中保留的 `DAT_xxxx` 注释是原 Ghidra 池标签，供回溯核对；正文引用已解析为命名常量/结构体字段。
- 所有 `.c` 均经 `gcc -fsyntax-only`（部分用 ARM GCC）语法核对；逻辑正确性以 notes 证据链与真机实证为准。
- `postboot1/3/5` 并非压缩体，而是零压缩直映 `LOAD` 模块（已全量建图，见 `notes/POSTBOOT_IMAGING_VIDEO_LENS.md`）；`ipu/rc/nr/hm_c/hr_c` 已实证全系为 CEVA-XM4 VLIW DSP（见 `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4）。仅 `0x7B` 伴随协处理器完整 ISA 与 `DYC0` 像素压缩体仍属开放研究边界。
