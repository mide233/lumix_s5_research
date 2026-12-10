# coproc — 协处理器固件家族档案（rc/nr/ipu/hm/hr）

**一句话职责**：S5 的 10+2 件协处理器容器（固件更新包里独立加密分区的
解密产物）的家族判定、48B 容器头结构、装载模型，以及对自定义固件
"哪些能改、怎么改"的结论。

## 家族判定表（判定采信 notes/DECRYPTED_PRODUCTS_ANALYSIS.md §3.5
+ 任务已实证结论；★=本组字节级复核补充）

| 容器 | 大小 | 判定 | 依据 |
|---|---|---|---|
| hm_c_ddr | 3MB | **hudet 人体检测 AI 主固件** | 任务已实证采信；hm_d_ddr 中 `MC891_100/trunk/hudet/src/detect.c`（工程代号+human detect）+ `CDNNManager/CDNNBuffer/UserInputBuffer/EXTERNAL_USER_MEM` 断言串（本组复核：串在 hm_d_ddr 0x25..0x42a，不在 hm_c_ddr） |
| hm_d_ddr | 1MB | **数据面**：断言串/调试路径 + 参数 | 同上；c=code / d=data 分工 |
| hm_d_nw | 4MB | **CDNN 网络权重**（PVANET-lite，**6 前景类 + 背景 = 7 项**） | 头 magic "CDNN"；类别串 `__background__ person person_face animal animal_face bird bird_face`（早先漏记 `+0xC0` 的 `bird`）；层名 inc3a/pool1… |
| hm_d_nw_sng | 4MB | CDNN 精简版权重（person/face 3 类） | 头 CDNN，尺寸字段不同（notes §3.5） |
| hr_c_ddr | 512KB | **CEVA-XM4 VLIW DSP 代码**（旧“Thumb 代码”已推翻） | 共享 CEVA-XM4 VLIW 指令模式（`0x3CC0`/`0xE8352914`/`0xBC07FCC0`） |
| rc_code | 64KB | **CEVA-XM4 VLIW DSP 代码 + 描述符头**（旧“弱 Thumb”已推翻） | 头部 64B 步进描述符表，指针 0x95780080/0x95480080；指令同属 CEVA-XM4 |
| rc_data | 256KB | 表（头 `01000000..f8ffffff`） | notes §3.5 |
| nr_code | 64KB | **CEVA-XM4 VLIW DSP 代码**（旧“弱 Thumb”已推翻） | 内容到 0x7000；同属 CEVA-XM4 VLIW 指令集 |
| nr_data | 256KB | 递增模式表（`0101..0202..0303`） | notes §3.5 |
| ipu_code | 64KB | **CEVA-XM4 VLIW DSP 代码**（96MP 高像素合成微码） | @0x2c=0x30000000，同属 CEVA-XM4 VLIW 指令集 |
| hm_c_prog | 64KB | 参数表固件非程序（熵 0.35） | 头同构、内容 0xa60 后全零 |
| hm_d_prog | 256KB | 参数表固件非程序 | 头全零 |
| hr_c_prog | 64KB | 参数表固件非程序（熵 3.10）★seed 复核：带自指 VA 0x92a0d1c0 的记录结构 | 内容到 0x5e20 |
| hr_d_prog | 256KB | 参数表固件非程序 | 头全零 |
| hm_d_ddr 判负说明 | 1MB | 权重数据流（非代码） | 任务已实证：0xcf0 处 "push" 为重复模式数据流 |

★ **编码问题（规则 4 冲突声明）**：任务/笔记对 hm_c_ddr、hr_c_ddr 的
"真 Thumb 代码（313 push/283 pop）"判定，本组字节级复核**不能复现**：
- 同方法对照已实证 Thumb 的 dram_sleep（boot 链）得 31 个完整
  push{..,lr}..pop{..,pc} 函数体；hm_c_ddr/hr_c_ddr 上同判据为 0。
- hm_c_ddr 全容器 50,988 处 BL 形匹配，目标无一聚集（真代码应聚集于
  函数入口）；半字对齐 push/pop 计 2764/5183（hm）与 724/518（hr），
  出入严重失衡，非"313/283"均衡比。
- 结论：**【2026-12-10 实证破案】** 不仅 `41_hm_c_ddr`（加载至 `0x84268000`），而且 **`ipu_code`、`rc_code`、`nr_code`、`hm_c_prog`、`hr_c_prog`、`hr_c_ddr` 全系均使用 CEVA-XM4 VLIW DSP 指令集**（详见 `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.2–4.3）！这彻底解释了为何按 ARM Thumb 判据全部为 0 函数且 `seed_*.c` 反汇编为乱码。

## 48B 容器头（typedef，字段按 11 件实读归纳）

```c
/* 64KB code 容器统一头（rc/nr/ipu/hm_c_prog/hr_c_prog 实读一致）。
 * hm_c_ddr/hr_c_ddr 无此头（首字节即流）；*_data/hm_d_prog/hr_d_prog
 * 头全零（表容器）。VA 模型：整容器含头映到 0x92a0c000。 */
typedef struct coproc_container_header {
    uint8_t  pad00[0x0c];       /* +0x00 全零（12B）                      */
    uint32_t load_base;         /* +0x0c LE = 0x92A0C000 装载基址       */
    uint8_t  pad10[0x1c];       /* +0x10..0x27 全零                      */
    uint32_t f28;               /* +0x28 = 0x3CC00000（字节 c0 3c 00 00；
                                  常见半字母题 0x3cc0 的高位对——
                                  NOTE(推测)：段/长度或格式标记）        */
    uint32_t buf_window;        /* +0x2c = 0x92A00000 缓冲窗
                                  （ipu_code 为 0x30000000）            */
} coproc_container_header_t;    /* sizeof = 0x30 (48B)                  */
```

## 装载模型（NOTE(推测)——运行时证据未直采，地址常量已实证）

1. 更新器把 10 件容器各自解密（AES 5 轮，见 notes/DECRYPTION_WORKLOG）
   成 raw blob（本组工作对象 = `output/decrypted_extracted/raw/coproc_*`）。
2. Linux 侧 `request_firmware_direct(0xc01af5f0)` /
   `request_firmware_work_func(0xc01af630)`（见 src/platform/syscall_hooks.c）
   是装载入口族（notes RE_VMLINUX §4 待办 #6：调用者清单待列）。
3. 整容器按 `load_base`（0x92A0C000）DMA 到协处理器代码窗——
   farm 日志以同基址加载并建 seed，容器内 VA=0x92a0c000+偏移成立。
4. 表/缓冲按 `buf_window`（0x92A00000）与头表区指针（0x95780080/
   0x95480080，rc_code 头 64B 步进描述符）分布到协处理 DDR 各窗。
5. hm/hr 的 _ddr 大容器与 _prog 小容器是"程序流+参数记录"两件套；
   hm_d_nw/hm_d_nw_sng 为网络权重（CDNN magic），不占代码窗。

## 对自定义固件的含义

1. **不可改（改了即砖/丢功能）**：
   - `hm_c_prog/hm_d_prog/hr_d_prog/ipu_code`——参数表固件。若想改
     协处理行为，改它们=改调参，不是改程序；乱改会直接破坏对应
     协处理功能（IPU 参数、hm/hr 配置）。
   - `hm_d_nw`——AI 检测网络本体。可替换但必须 CDNN 格式自洽
     （头 magic+层名+尺寸字段），重训 PVANET-lite 才有意义。
2. **理论可替换**：
   - **hm_d_nw / hm_d_nw_sng**：权重容器是 S5"被写体识别 AI"的功能
     本体（6 类/3 类两版）。替换为自训 CDNN 网络即自定义 AI 检测
     ——全链最现实的"AI 功能自定义"入口（notes DEV_ASSIST 顶档
     结论第 7 条同向）。
   - **rc_code/nr_code**：弱代码+大表。可按"头表+记录流"同构重排
     （保 48B 头），但要先逆向其记录格式（本组已给出记录母题与
     缓冲窗指针锚点）。
3. **不建议碰**：`hm_c_ddr/hr_c_ddr`——按判定是 hudet/hr 主固件，
   但字节级是私有编码流（见★编码问题）。**在解出其编码前**，任何
   "替换程序"的尝试都会直接杀死人体检测；它同时是最值得后续攻的
   目标（hudet 源码路径串已到手：MC891_100/trunk/hudet/src/detect.c，
   内部工程代号可循）。
4. **方法学警戒**：对这些容器做线性反汇编得到的 push/pop 计数
   不可作为"真代码"判据（本组 dram_sleep 对照实验已证）；后续
   逆向应先做母题/结构分析，再谈指令流。
