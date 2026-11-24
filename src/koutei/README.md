# koutei/ —— koutei 校正图解析/入库链（DYC0 + scratch 0xF00140）

**一句话职责**：重建 FUN_06771864（koutei 解析器，scratch 缓冲 VA 0x00F00140 消费者）及其邻域——DYC 源图 JPEG 解码→适配缩放→合成→重编码→按槽位擦写 NAND 校正分区。

## 核心发现

1. **0xF00140 双实证闭环**：DYC0 文件头 `+0x0C = 0x00F00140`（`koutei_kao.bin` 实测）↔ 解析器在合成请求结构第二字段写 `0xF00140`（反编译 `.c:192`，movw/movt 立即数——池零命中反例规律吻合 RE_PROGRAM §1）。该值是 DYC 解析缓冲/合成目标 scratch VA，非偶然常量。
2. **koutei 链 = JPEG 重打包流水线**：源描述符（0x08CE8560-0x24，含 JPEG 数据 4×u32）经 `FUN_067c0f7a→067c0f1c→067b5c70`（与编码器 `067b5c9c` 同族的 JPEG 解码任务）落到表面①→ 320×240（或竖屏 240×320，`format∈{1,3}`）合成 → `FUN_0654eb86` 编码，**质量参数 0x17E→0x15E→0x13E 三级重试、输出必须 < 0x5001** → 512 对齐。
3. **入库 = NAND 128KB 块级烧写**：`FUN_067c06ae(id, buf, size)` → 槽位表（0x06F167C0，20 项）查 id → 擦除 `slot->dst&0xFFFE0000` 的整块 0x20000 → 块内偏移 memcpy → 整块编程（`FUN_068325c8/068325dc`）。koutei 项入库槽位 = **item_id+3**；槽容量 0x5400 与编码上限 0x5000+512 对齐自洽。校正区范围 0x0..0xA0000（640KB）。
4. **样例文件与路径**：官方容器 `koutei_kao.bin`（114688B，`output/decrypted_extracted/raw/av_osd/koutei_kao.bin`）头字段 `{DYC0, 0x100, 3, 0xF00140, 0x200, 0x12C00(=320×240), 0x200, 0x140}`；机上路径 `A:\koutei.dyc`（0x06772d0c，movw/movt 引用）与 `A:\TV_PIC2\%08d.DYC`、`%c:\LCD_PIC2/1`、`%c:\TV_PIC1` 目录族（0x067a04e8..0x067a052c，TV_PIC/LCD_PIC 即 RE_PROGRAM §6 预言的 DYC 格式目录）。
5. **命名冲突声明（权威修正）**：RE_PROGRAM §3 曾把 `FUN_066c1ae8` 标为"开容器"。反汇编实证其为**地址窗口解析**（内部调 0x866808b6/0x866808c6 窗口表查找族，VERIFIED_FACTS §4 已证语义；失败打日志 `'Radr0x%p,Src0x%lx'`）。更新器与 koutei 链都只是在做地址映射，并非"打开容器"——以代码为准，笔记该标签作废。

## 文件/函数清单

| 文件 | 函数 | VA (Thumb) | 身份 |
|---|---|---|---|
| koutei_parser.c | `s5_koutei_parse_store` | 0x06771864 | ★解析器主体：解码→缩放→合成(0xF00140)→编码→入库 |
| | `s5_koutei_dispatch` | 0x06771bf4 | 命令调度（格式映射 3/6/8→2/3/1；调用点 0x06771cdc） |
| | `s5_koutei_save_default` | 0x06772dde | 默认图 0x08CE9F40(0x10000B) 直接入库 |
| | `s5_koutei_flash_store` | 0x067c06ae | 槽位查找→整块擦除→偏移 memcpy→整块编程 |
| | `s5_koutei_slot_lookup` | 0x067c075a | 20 项槽位表线性查找 |
| | `s5_koutei_blit` | 0x067c08a0 | 合成分发（mode 0..3 → 067c0784/0c00/0b6a/0a62 逐行转换） |
| | `s5_koutei_surface_init` | 0x067c0d7a | 表面描述符（先 memset0 0x18B 实证布局） |
| | `s5_koutei_surface_size` | 0x067c0e24 | 字节数计算（512 阶梯 stride；fmt 0/2/3） |
| | `s5_koutei_jpeg_decode` | 0x067c0f7a→067c0f1c | JPEG 解码到表面（067c0ec2 适配 + 067b5c70 提交） |
| | `s5_jpeg_encode` | 0x0654eb86 | JPEG 编码请求（0x830/0x831 标签，quality 重试） |
| | `s5_koutei_get_display_mgr` | 0x06788df6 | 显示/帧管理器（vtable +0x04 release / +0x0C alloc） |
| | `s5_body_id_build` | 0x067ff130 | "DC-S5"+"S5___"+"MC801"+版本字段（跨模块：SD 更新探测 %s 源） |

## 数据结构

- `dyc0_header_t`：`"DYC0" | 0x100 | 3 | 0x00F00140★ | 0x200 | 0x12C00 | 0x200 | 0x140`（+0x20 起全零；字段语义除 scratch_va/pixels/width 外标 NOTE(推测)）
- `koutei_surface_t { u32 format; u16 w; u16 h; u32 buffer; u32 stride; u32 buffer2; u32 stride2 }`（0x18B；布局由 067c0d7a 写入顺序实锤）
- `koutei_nand_slot_t { u32 id; u32 dst=base|offset; u32 max }` ×20 @0x06F167C0（id0/1 大槽 0x10000，其余 0x5400）
- RAM 全局：上下文 0x08AA6F54（DAT_06771fe4/71964/72e38 同值）、参数区 0x08CE8560（-0x24 源描述符、-0x04 尺寸、+0x890 格式）、默认图 0x08CE9F40
- 编码请求 0x3CB（字段消费见 0654eb86：`param_2[2]/[4]/[5]/[6]/[8]/0x22/0xc/0xd/[10]/[0xe]`，quality 于 +0x38）

## 【自定义固件开发要点】

1. **改机不需要伪造 DYC0 就能替换校正图**：入库函数接受任意 ≤0x5400 的 512 对齐缓冲——自写 payload 可直接调 `s5_koutei_flash_store(0x067c06ae|1, id, phys_buf, size)`（恒等映射，物理直调）把自制 ≤21KB 图烧进任一槽位（先 `s5_buf_alloc(1,0x20000)` 拿 128KB DMA 缓冲，或用 0x8F scratch）。**这是校准图/开机画面类资产的自定义通道**。
2. **读取校正区**：槽表 dst 即 NAND 偏移（0x0..0xA0000）；用已实证的 flash 读原语（`ll 0x86407618`，页 2112B 步进）可直接把官方 koutei_kao 或自烧图读回比对。
3. **scratch 0xF00140 是共享资源**：它同时出现在 DYC0 头与合成请求里——侧载大二进制若用 0x8F 区需避开 koutei 运行期；反向地，要伪造 DYC 文件让相机自己入库时，头 +0x0C 必须保持 0x00F00140。
4. **JPEG 编码器可直接复用**：`s5_jpeg_get_codec()+s5_jpeg_encode`（0x0654a3d0/0x0654eb86）是通用编码入口，quality 参数 0x17E 级——payload 想产出相机可入库的 JPEG 无需自带编码库。
5. **A:\koutei.dyc 的 movw/movt 引用说明**：该文件名在代码里是运行时构造（池零命中）——离线改字符串不会改路径，需改 movw/movt 立即数对。
