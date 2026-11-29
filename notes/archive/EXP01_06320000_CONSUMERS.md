# EXP-01：`0x06320000..0x06350400` 消费者定位（S5 V2.90）

> 日期：2026-11-29  
> 性质：**只读 RE 实验**；不改 `official_firmware/`、`output/decrypted/`、`qemu/pvc03v.c`、Phase 5/6 代码；不 commit / 不 push。  
> 基线：`program.bin` SHA-256 `fc496d62a91f6e9b1b84807183bb805bc546c9105d2938546b58a66ad9d132fe`；QEMU 使用 `output/luminol/program_v20_luminol.bin`（相关站点字节与 V2.90 相同，见 §5.2）。  
> 证据标签：**【实测】** QEMU/GDB 或字节级观测；**【代码推导】** 反汇编/字面量池；**【推测】** 有间接证据但未闭环。

---

## 0. 结论（一段话）

**“该区是一张被运行期代码读取的对象表”这个假设被否定；但“该区只有 DMA/搬运、没有任何 CPU 读者”也不成立。** 区间实际分成两段：

1. `0x06320000..0x06320400`（1 KiB）是 **`eep_act` A/B 运行期影子**，存在稳定的 CPU 读者：program 的 `0x066B941E` 读 `u16 @ +0x02`、`0x066BAF22` 读 `u16 @ +0x00`，postboot1 的 `0x0B26229E` 也读 `u16 @ +0x02`；另有 updater 的 A/B 选择器 `0x06832138` 读 `+0x1FC/+0x1FE/+0x3FC/+0x3FE`，以及 `0x068C37CE` 整段复制 `0x200` 字节。QEMU 读观察点直接命中了前两者的精确 PC 与字段值 `0x00010001`。  
2. `0x06320400..0x06350400`（192 KiB）是 **`history` 分区前 `0x30000` 字节的 DMA 暂存**：更新流程由 `0x068321F4`（`r0=0x06320400, r1=0x40E60000, len=0x30000`）经 `0x06809784` 把 history 缓冲**写回 flash**；`0x06832340`（`r0=0x40E60000, r1=0x06320400, len=0x30000`）经 `0x068099B6` 从 flash **读回** history 缓冲。Boot/首次填充路径仍待确认（可能经 `0x06832358` 的 0..7 模式与 `0x068322F6 → 0x068099B6`）。**没有找到任何运行期 CPU 读者**：全镜像静态搜索中 literal 地址落在 payload 的为 0，3 条指针值全部是 updater 的 copy/flash 用途；QEMU 在 6 个采样点、从复位到 UI/菜单/回放的读观察点全部 0 命中；首字写观察点也 0 命中但数据出现，`0x06809784` 是 RAM→flash 写回；填充更可能由 `0x068099B6` 读路径完成，初始填充者待确认。

因此：**该区不能当作通用对象表复用；唯一可被 CPU 读的控制面是前 1 KiB 的 `eep_act` 头（`+0x00/+0x02` 标志与 `+0x1FC..+0x3FE` 序列/标记）。**

---

## 1. 判定表

| 地址 / 函数 | 角色 | 访问指令与字段 | 证据 | 置信度 |
|---|---|---|---|---|
| `0x066B941E`（program） | `eep_act` 标志 2 的谓词；返回 bool | `066B942E: ldr r0,=0x06320000`；`066B9430: ldrh r0,[r0,#2]`；`066B9432: cmp r0,#1` | QEMU 读观察点：`pc=0x066B9432 lr=0x066B9427 val=0x00010001`；18 个静态 BL 调用点 | 【实测】+【代码推导】高 |
| `0x066BAF22`（program） | `eep_act` 标志 0 的谓词；返回 bool | `066BAF32: ldr r0,=0x06320000`；`066BAF34: ldrh r0,[r0,#0]`；`066BAF36: cmp r0,#1` | QEMU：`pc=0x066BAF36 lr=0x066BAF2B val=0x00010001`；7 个静态调用点 | 【实测】+【代码推导】高 |
| `0x0B26229E`（postboot1） | UI/字体侧谓词；检查同一标志 2 | `0B2622A4: ldr r0,=0x06320000`；`0B2622B4: ldrh r0,[r0,#2]`；`0B2622B6: cbz r0,...` | postboot1 明文段 `VA=0x0B147000+(file-0x20)` 的反汇编；真实 Thumb 函数 | 【代码推导】中高（未动态命中） |
| `0x066BAF50` / `0x066BAF64`（program） | 写者：置位 `+0` 或 `+2` / 同时清零 | `066BAF50`: `strh r2,[r1,#0]` 或 `[r1,#2]`；`066BAF64`: `strh r1,[r0,#0]`、`[r0,#2]` | 反汇编；`0x06826A58/0x06826A5E` 在初始化时分别 `set(1)`、`set(2)`；QEMU 中 boot 后确实为 `0x00010001` | 【代码推导】+【实测】中高 |
| `0x06832138`（program updater） | `eep_act` A/B 选择器：比较两个 512 B 扇区 | `0x06832148: ldrh.w r3,[r7,#0x3FE]`；`0x0683214C: ldrh.w r0,[r5,#0x1FE]`；`0x06832172: ldrh.w r0,[r7,#0x1FC]`；`0x06832176: ldrh.w r1,[r7,#0x3FC]`；`movw r1,#0x1234` | 反汇编；字段与 `eep_act_a/b` 模板完全对应 | 【代码推导】中高 |
| `0x068C37CE`（program updater） | `s5_eep_act_apply`：把 1 个 512 B 扇区复制进更新容器 | `068C37D2: lsls r2,r1,#7`；`068C37D4: ldr r1,=0x06320000`；`b.w 0x066C22B0`（memcpy） | 反汇编 + `src/updater/container.c:274` 的独立重建 | 【代码推导】中高 |
| `0x068321F4`（program updater） | `history` 缓存写回 flash（RAM→flash）：`r0=0x06320400, r1=0x40E60000, len=0x30000` | `068321F4: ldr r1,=0x40E60000`；`068321F6: mov.w r2,#0x30000`；`068321FA: ldr r0,=0x06320400`；`b 0x068321CE -> bl 0x06809784` | 反汇编；落点精确等于实测数据末端 `0x06350400`；`src/updater/container.c:24` 把 `0x40E60000` 标为 `history` | 【代码推导】高 |
| `0x06832340`（program updater） | 从 flash 读回 `history` 缓存（flash→RAM，经 `0x068099B6`） | `0x06832340: ldr r1,=0x06320400`；`0x06832342: mov.w r2,#0x30000`；`0x06832346: ldr r0,=0x40E60000`；`0x06832348: b 0x06832318 -> bl 0x068099B6` | 反汇编；只在更新器路径出现，未在 boot/UI 执行 | 【代码推导】高 |
| `0x06320400..0x06350400` 的 CPU 读者 | 未发现 | 无 `ldr` 字面量、无 `movw/movt`、无数据指针；6 个采样点读观察点 0 命中 | 见 §4、§5 | 【实测】+【代码推导】高（负结果） |

> 结论：前 1 KiB 的读者是真实的；payload 没有运行期对象表读者。

---

## 2. 区域拆分：1 KiB 头 + 192 KiB `history` 缓存

### 2.1 `0x06320000..0x06320400`：`eep_act` A/B 影子

- 真机 RAM 首 16 B：`01 00 01 00 00 00 ...`，即 `u16@+0=1`、`u16@+2=1`。  
- `+0x1FC..+0x1FF`：`00 00 34 12`（序列号 + `0x1234` 标记）。  
- `+0x3FC..+0x3FF`：`FF FF 34 12`（另一个 512 B 扇区的序列号 + 标记）。  
- `0x06832138` 正是按 `+0x1FE/+0x3FE == 0x1234` 判定扇区有效，再比较 `+0x1FC/+0x3FC` 选 A/B。  
- `eep_act_a.bin` / `eep_act_b.bin` 的 `+0x1FE` 也是 `34 12`；真机 RAM 的 A 扇区只多出 `+0/+2 = 1` 两处运行期改写，B 扇区还多出 `+0x1FC = 0xFFFF` 的序列号。**【实测】**
- **判定**：`0x06320000..0x06320400` 是 `eep_act` 两扇区的运行期影子，不是 history 的一部分；其 `+0/+2` 是 CPU 维护的标志。**【代码推导】+【实测】**

> 注意：`0x068C37CE` 只从 `0x06320000` 复制 `0x200` 字节，且只在容器 `flags==4` 时执行；它证明该 512 B 扇区会被更新器读取，但不是每帧消费者。**【代码推导】**

### 2.2 `0x06320400..0x06350400`：`history` 分区前 `0x30000` 字节

- 官方容器表把 `history` 的 flash offset 定为 `0x20A0000`；更新器的 aperture 约定 `ap = 0x40000000 + (flash_off - 0x1240000)`，即 `0x40E60000`。  
- 更新写回代码 `0x068321F4` 显式：`r0=0x06320400`（RAM）、`r1=0x40E60000`（flash aperture）、`len=0x30000`，落点 `0x06320400..0x06350400`，与真机 RAM 最后一个非 `0xFF` 字节 `0x063503FF` **字节级吻合**。
- 真机 RAM 的 payload 是结构化数据（`0x42`/`0x2080` 记录、`+0x400` 0x10 B 步长等），而官方 `history` 模板是全 0；这与“相机上的用户历史数据”一致，而非镜像常量。  
- QEMU 中该段在 boot 后被填入数据，但 `0x06320400` 的 **写观察点 0 命中**；同时 `0x06832104..0x0683212E` 把 `0x06320400 / 0x06324400 / 0x0634BC00 / 0x0634FC00 / 0x06350000` 写进 `0x08AA0958/5C/60/64/68` 这组 DMA 基址寄存器。  
- **判定**：该 192 KiB 是 NAND/flash DMA 的 `history` 暂存，不是 CPU 构造/读取的对象表。**【代码推导】+【实测】**（QEMU 写入者非 CPU）

> `0x0634C000` 只是该 `history` 缓存内部的一个 16 B 记录阵列，没有独立字面量；全镜像搜索 `0x0634C000` 为 **0 次**。**【实测】**

---

## 3. 静态搜索方法与结果（`program.bin`，V2.90）

### 3.1 方法

对 `program.bin` 的每一个 2 字节边界检测 Thumb PC-relative `ldr` 字面量：

- 16-bit：`0x4800..0x4FFF`（`ldr rX,[pc,#imm8*4]`）
- 32-bit：`0xF8DF`（正向 imm12）、`0xF85F`（负向 imm12）

对每条指令计算 literal 地址；再分两层检查：

1. literal 地址本身是否落在 `0x06320000..0x06350400`；
2. literal 地址处的 4 B **值**是否落在该范围（即 `ldr rX,=0x0632xxxx`）。

另扫 `movw/movt` 对，确认没有用立即数构造该范围地址。

复跑脚本：`/tmp/exp01/scan_ldr.py`、`/tmp/exp01/scan_ptrword.py`（见 §6）。

### 3.2 结果

| 项目 | 数值 |
|---|---:|
| 全镜像 `ldr` literal 指令 | 133,460 |
| literal **地址**落在目标范围 | **0** |
| literal **值**落在目标范围 | **15** |
| 其中指向 `0x06320000` | 11 |
| 其中指向 `0x06320400` | 3（来自 2 个字面量槽） |
| 其中指向 `0x06320200` | 1 |
| `movw/movt` 构造目标地址 | **0** |

15 条“值命中”的分布：

| 指令地址 | 字面量槽 | 载入值 | 归属 |
|---|---|---|---|
| `0x066B942E` | `0x066B94B0` | `0x06320000` | reader A |
| `0x066BAF32` | `0x066BB16C` | `0x06320000` | reader B |
| `0x066BAF50` | `0x066BB16C` | `0x06320000` | writer set |
| `0x066BAF64` | `0x066BB16C` | `0x06320000` | writer clear |
| `0x0683210C` | `0x06832504` | `0x06320400` | DMA 基址寄存器初始化 |
| `0x0683213C` | `0x06832524` | `0x06320000` | updater A/B |
| `0x0683217E` | `0x06832524` | `0x06320000` | updater A/B |
| `0x068321A0` | `0x06832524` | `0x06320000` | updater A/B |
| `0x068321F0` | `0x06832524` | `0x06320000` | updater 复制 |
| `0x068321FA` | `0x06832558` | `0x06320400` | `history` 填充 dst |
| `0x06832216` | `0x06832524` | `0x06320000` | updater |
| `0x06832334` | `0x06832524` | `0x06320000` | updater eep_act 写 flash |
| `0x0683233C` | `0x06832574` | `0x06320200` | updater eep_act B |
| `0x06832340` | `0x06832558` | `0x06320400` | `history` 读回源（flash→RAM） |
| `0x068C37D4` | `0x068C38CC` | `0x06320000` | eep_act apply |

**关键负结果**：

- 精确值 `0x06320400` 在全镜像只出现 **2 次**（`0x06832504`、`0x06832558`），用途是 updater 的 DMA 基址 / 复制目的 / 写 flash 源，不是“消费者取字段”。
- `0x0634C000`：**0 次**；`0x06350400`：**0 次**。
- `0x06350000`：10 次，但全部位于数据区（`0x06F54C7E` 等），没有一条被 `ldr` 作为指针加载；是数据常量巧合。
- 4 字节对齐、值落在该范围的 word 共 109 个；其中只有上表 15 个真正被 `ldr` 加载为指针，其余是 `0x065Axxxx` 等数据表里的 16-bit/32-bit 常量，不构成代码引用。【代码推导】

### 3.3 postboot1 的补充扫描

把 `postboot1.bin` 的明文段按 `VA = 0x0B147000 + (file_offset - 0x20)` 展开后重复同样扫描：

| 项目 | 结果 |
|---|---|
| 直接 literal 地址落在目标范围 | 0 |
| literal 值为 `0x06320000` | 1 条真实：`0x0B2622A4 -> 0x0B2623D8 = 0x06320000` |
| 其他值命中 | 1 条假阳性：`0x0B3F999E -> 0x06329961`，位于数据区，反汇编不是合法代码 |
| 指向 `0x06320400..0x06350400` | **0** |

`0x0B2622A4` 所在函数 `0x0B26229E` 是真实 Thumb 代码，读 `u16 @ +0x02`；这是 postboot1 侧的第三个 reader。**【代码推导】**  
`postboot3/5`、`osddata` 没有 `0x06320000/0x06320400/0x0634C000` 的精确值；`osdover` 的命中样本上下文为字形数据，不作为代码引用。**【实测】**

---

## 4. QEMU / GDB 实测

### 4.1 私有 flash 与环境

```sh
cp /work/output/qemu/flash_full.bin /tmp/exp01/flash_full.bin
sha256sum /tmp/exp01/flash_full.bin
# 64a4b904bfe5fc4996d5d9e8b17c085e3f83d15d1d88fd360ea3cf8932892b0b
# 与 output/qemu/flash_full.bin 相同；路径不是 output/qemu/flash_full.bin
```

QEMU 端点（均唯一）：

- QMP：`/tmp/exp01.qmp`
- GDB：`127.0.0.1:12401`
- SVC：本次未使用（只读 QMP+GDB 已足够）

启动命令（boot-to-UI 用正常运行；boot 全程观察用 `-S`）：

```sh
cd /work
env PVC03V_BOOT=loader1 \
    PVC03V_FLASH=/tmp/exp01/flash_full.bin \
    PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 \
    PVC03V_SKIP_RES_SVC=1 PVC03V_SKIP_PARK=1 \
    PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
  tools_re/qemu-build/qemu-system-arm -M pvc03v -smp 4 \
    -kernel output/decrypted/loader1.bin \
    -device loader,file=output/luminol/program_v20_luminol.bin,addr=0x86280000 \
    -display none -serial file:/tmp/exp01/uart.log -monitor none \
    -qmp unix:/tmp/exp01.qmp,server,nowait \
    -gdb tcp:127.0.0.1:12401
```

UI 到达判据：`screendump` 后 mean `27.31`、`(480,300)=(220,220,220)`、24 色；约 boot 后 43 s。**【实测】**

### 4.2 软件断点的坑

对 program 代码页使用 GDB `break` 会失败：

```
Cannot remove breakpoints because program is no longer writable.
```

之后断点指令留在 guest，反复命中同一 PC。**本次全部改用 `hbreak`（硬件断点）和 `rwatch/watch`（硬件观察点）**；这也是负结果可信的前提。**【实测】**

### 4.3 读观察点：header 命中，payload 0 命中

从复位（`-S`）开始设置：

```
rwatch *(unsigned int*)0x06320400
rwatch *(unsigned int*)0x0634C000
rwatch *(unsigned int*)0x06350000
rwatch *(unsigned int*)0x06320000
continue
```

boot 到 UI 并发送菜单/回放按键后的关键日志（完整片段，非全部）：

```
RD_HDR pc=0x66b9432 lr=0x66b9427 thr=3 val=0x10001
RD_HDR pc=0x66baf36 lr=0x66baf2b thr=3 val=0x10001
...
```

- 读发生在 reader A 的 `0x066B9430: ldrh r0,[r0,#2]`；QEMU 硬件观察点在下一条 `0x066B9432: cmp r0,#1` 停住，`lr=0x066B9427` 是它对 `0x066C1C46` 的返回地址。  
- 读发生在 reader B 的 `0x066BAF34: ldrh r0,[r0,#0]`；观察点在下一条 `0x066BAF36: cmp r0,#1` 停住，`lr=0x066BAF2B` 同理。  
- 共记录 10 次 header 读，全部在 CPU3；`0x06320400/0x0634C000/0x06350000` **0 次**。**【实测】**

第二次从复位开始，采样更多 payload 偏移，并加写观察点：

```
watch *(unsigned int*)0x06320400          # 写
rwatch *(unsigned int*)0x06321000
rwatch *(unsigned int*)0x06330000
rwatch *(unsigned int*)0x06340000
```

结果：

```
WR_20400  : 0 hits
RD_21000  : 0 hits
RD_30000  : 0 hits
RD_40000  : 0 hits
```

同时 boot 后 `pmemsave 0x06320400 0x30000` 得到的 payload 首记录为 `42 00 00 00 0b f1 11 00 ...`，**首字 `0x06320400` 未被 CPU 写，数据却确实出现**。`0x06809784` 是 RAM→flash 写回；boot 填充更可能由 `0x068099B6` 读路径完成，初始填充者待确认，而不是 CPU store。**【实测】**

### 4.4 阳性对照（证明观察点有效）

1. **读观察点**：`rwatch *(unsigned short*)0x063B0000`（`body_ver`，boot 版本字）。boot 中命中 4 个不同 PC，值均为 `0x0200`：
   - `0x068859C4`（boot 版本检查路径）
   - `0x066B4846`
   - `0x073635CA`
   - `0x06661EAE`
2. **写观察点**：`watch *(unsigned short*)0x062B5C26`（服务模式/运行模式全局）。boot 中命中：
   - `WR_MODE pc=0x066C25C4 lr=0 thr=1 val=0x1`

所以“payload 0 命中”不是观察点失效。**【实测】**

### 4.5 读者调用点（boot 期）

`hbreak *0x066B941E` / `hbreak *0x066BAF22`，从复位运行到 UI：

```
CALL_A pc=0x66b941e lr=0x66b9451 thr=3 mode=0x1 h0=0x1 h2=0x1
CALL_A pc=0x66b941e lr=0x669130d thr=3 ...
CALL_A pc=0x66b941e lr=0x6689b2d thr=3 ...
CALL_B pc=0x66baf22 lr=0x66baf49 thr=3 ...
CALL_B pc=0x66baf22 lr=0x6691287 thr=3 ...
CALL_B pc=0x66baf22 lr=0x6689b13 thr=3 ...
```

- 这些调用点属于静态 BL 扫描的 18（A）/7（B）个调用点中的子集；boot 期至少命中 3 个 A 调用点、3 个 B 调用点。  
- 运行模式 `*(u16*)0x062B5C26 == 1`；`h0/h2 == 1`。  
- 从 boot 完成后单独 `rwatch` header 并做 55 s 菜单/回放导航，**0 次** header 读；说明它们不是每帧调用。是否由特定 UI 事件触发尚未证明（【推测】为 boot/事件驱动）。**【实测】+【推测】**

---

## 5. 交叉核对

### 5.1 QEMU 镜像 vs V2.90 代码

QEMU 加载 `program_v20_luminol.bin`（V2.0 + Luminol 补丁）。以下站点的 16 B 序列与 V2.90 `program.bin` **逐字节相同**：

| VA | 16 B（两文件相同） |
|---|---|
| `0x066B941E` | `10b5002408f010fc012801d00120f6e5` |
| `0x066BAF22` | `10b5002406f08efe012801d001201fe4` |
| `0x066BAF50` | `86490122012803d0022800d14a807047` |
| `0x066BAF64` | `814800210180418070477d49c8717047` |
| `0x066C1C46` | `744800887047b0f59a7f04d87149891c` |
| `0x0683291D` | `2010b57ff65dffa0b100248ff619f800` |

因此 QEMU 的 PC/字段命中可直接对应 V2.90 的 reader 代码。**【实测】**

### 5.2 `history` 映射的旁证

- `src/updater/container.c:24` 独立重建：`history 0x40E60000 | lens_hist 0x40EA0000 | ...`。  
- `0x068321F4` 的 `r0/r1/len` 与 `history` 前 `0x30000` 字节写回范围完全一致。
- 真机 RAM payload 非零、结构化；官方 `history` 模板全 0。  
- QEMU 的 host flash 在 `0x20A0000` 是 0，但 guest 的 `0x06320400` 仍有数据 → 说明 QEMU 的 NAND 模型并非把 host 文件线性映射到该 aperture（或数据由模型合成）；这不影响“消费者”结论，但说明“src 到 dst 的字节级比对”在 QEMU 里不可用。**【实测】+【推测】**

---

## 6. 复跑命令 / 脚本

### 6.1 静态扫描

```sh
cd /work
python3 /tmp/exp01/scan_ldr.py output/decrypted/program.bin > /tmp/exp01/ldr_scan.txt
python3 /tmp/exp01/scan_ptrword.py       > /tmp/exp01/ptrword_scan.txt
```

`scan_ldr.py`：逐 2 B 检测 `0x48xx-0x4Fxx` / `0xF8DF` / `0xF85F`，计算 literal 目标；  
`scan_ptrword.py`：对每个 literal 目标读 4 B 值，筛出目标范围；并扫 `movw/movt` 对。

### 6.2 QEMU + GDB

```sh
# 1) 私有 flash
cp /work/output/qemu/flash_full.bin /tmp/exp01/flash_full.bin
sha256sum /tmp/exp01/flash_full.bin

# 2) 启动（-S 用于从复位观察；正常运行去掉 -S）
cd /work
env PVC03V_BOOT=loader1 PVC03V_FLASH=/tmp/exp01/flash_full.bin \
    PVC03V_TICKLE_11C=1 PVC03V_SKIP_MEDIA_INIT=1 \
    PVC03V_SKIP_RES_SVC=1 PVC03V_SKIP_PARK=1 \
    PVC03V_SKIP_CONSOLE=1 PVC03V_SKIP_SVC_WAIT=1 \
  tools_re/qemu-build/qemu-system-arm -M pvc03v -smp 4 \
    -kernel output/decrypted/loader1.bin \
    -device loader,file=output/luminol/program_v20_luminol.bin,addr=0x86280000 \
    -display none -serial file:/tmp/exp01/uart.log -monitor none \
    -qmp unix:/tmp/exp01.qmp,server,nowait -S \
    -gdb tcp:127.0.0.1:12401

# 3) 观察点（另开终端）
gdb-multiarch -batch \
  -ex 'set pagination off' -ex 'set confirm off' \
  -ex 'target remote 127.0.0.1:12401' \
  -ex 'rwatch *(unsigned int*)0x06320400' \
  -ex 'rwatch *(unsigned int*)0x0634C000' \
  -ex 'rwatch *(unsigned int*)0x06350000' \
  -ex 'rwatch *(unsigned int*)0x06320000' \
  -ex 'continue'
```

### 6.3 QMP 截图 / dump

```python
import sys; sys.path.insert(0, '/tmp/exp01')
from qmp import QMP
q = QMP('/tmp/exp01.qmp')
q.screendump('/tmp/exp01/boot.ppm')
q.pmemsave(0x06320000, 0x31000, '/tmp/exp01/boot_region.bin')
q.pmemsave(0x40E60000, 0x30000, '/tmp/exp01/src.bin')
q.quit()
```

### 6.4 证据文件（/tmp，易失）

| 路径 | 内容 |
|---|---|
| `/tmp/exp01/ldr_scan.txt` | 全部 literal 扫描与 109 个值命中 |
| `/tmp/exp01/ptrword_scan.txt` | 15 条二级指针命中 |
| `/tmp/exp01/gdb_wp_payload.log` | header 命中、payload 0 命中 |
| `/tmp/exp01/gdb_wp_prod.log` | 写观察点 0 命中、更多 payload 读 0 命中 |
| `/tmp/exp01/gdb_callers.log` | reader A/B 的 boot 调用点 |
| `/tmp/exp01/boot_region.bin` | QEMU `0x06320000..0x06351000` |
| `/tmp/exp01/boot.png` | UI 截图（mean 27.31） |

---

## 7. 假设卡与时间盒记录

| 假设 | 只改的变量 | 控制组 | 预期 | 接受判据 | 结果 | 用时 |
|---|---|---|---|---|---|---|
| H1：存在直接 `ldr rX,=0x06320400` 的运行期读者 | 扫描算法/范围 | 已知 `0x06832504/58` 两个 updater 字面量 | 找到 ≥1 条非 updater 直接引用 | 命中稳定 PC 且能追到字段 | **拒绝**：0 条非 updater；payload 只有 copy dst/flash src | 25 min |
| H2：payload 是运行期对象表，UI 会周期性读 | 观察点地址 | header 读观察点（已知会命中） | 菜单/回放时 payload 读命中 | ≥1 个稳定 PC | **拒绝**：6 个偏移 0 命中 | 40 min |
| H3：payload 由 CPU 构造 | 读/写观察点 | `body_ver` 读对照、`0x062B5C26` 写对照 | 写观察点命中 CPU store | 命中 PC | **拒绝**：`0x06320400` 写 0 命中，但数据出现 → DMA | 30 min |
| H4：header 是 payload 的一部分/对象表 | 反汇编 + 模板比对 | `eep_act_a/b.bin` | header 字段与 eep_act 模板一致 | 字节级对应 | **接受（反向）**：header 是 `eep_act` A/B 影子；payload 才是 history | 20 min |

总用时约 2 h，未触发“两次失败即停”的硬停止；两个负假设（H1/H2）后转为 DMA/模板证据，属于协议允许的“转 telemetry/控制实验”。

---

## 8. 未解问题与下一步

| 编号 | 未知 | 当前只能说什么 | 下一步实验（带判据/时间盒） |
|---|---|---|---|
| U1 | `eep_act` `+0x00/+0x02` 的语义 | 是 CPU 维护的模式/功能标志；正常模式为 1；A/B 两扇区都有 | 在服务模式/USB/菜单事件中 `hbreak` `0x066BAF50/64`，记录 `r0` 与调用者；2 h |
| U2 | postboot1 `0x0B2622A4` 是否在 QEMU 执行 | 静态是真实读者；post-boot 55 s 导航未命中 | postboot1 加载后 `hbreak *0x0B2622A4`，打开文字密集菜单；1–2 h |
| U3 | `history` 缓存是否只在更新流程被读 | `0x06832340 -> 0x068099B6` 是唯一从 flash 读回 RAM 的路径；写 flash 是 `0x068321F4 -> 0x06809784`；boot/UI 未执行 | QEMU 跑官方更新流程（`FLASH_ALLOW_WRITE=1` + 私有 flash），在 `0x06832340`/`0x068099B6` 断点；2 h |
| U4 | QEMU host flash `0x20A0000` 为 0 而 guest payload 非 0 | 可能是 NAND 模型合成或 host 镜像布局不同；不影响消费者结论 | 读 `qemu/mk_flash_full.py` 的 `L=...` 映射，或 dump NAND 页；1 h |
| U5 | 真机上 `0x40E60000` 是否等于 `0x06320400` | 代码推导 + 容器表自洽；未做真机只读比对 | 服务 USB 只读 `0x40E60000` 前 0x100 B 与 RAM `0x06320400` 比对；30 min（只读） |

### 下一步最多两个实验（按价值排序）

1. **EXP-01b（更新流程只读追踪）**：QEMU 私有 flash + `FLASH_ALLOW_WRITE=1`，跑官方更新器，断 `0x06832340`/`0x068099B6`（读回）与 `0x068321F4`/`0x06809784`（写回）；判据：命中且 `r1==0x06320400`、`r2==0x30000`，并能看到 DMA 读；时间盒 2 h。
2. **EXP-01c（postboot1 读者）**：在 postboot1 加载后断 `0x0B2622A4`/`0x0B2622B4`，打开主菜单文字页；判据：命中且 `r0==0x06320000`；时间盒 2 h。

---

## 9. 一句话交接

> `0x06320000..0x06320400` 是 `eep_act` 影子，确有稳定 CPU 读者（`0x066B941E` `+0x02`、`0x066BAF22` `+0x00`、postboot1 `0x0B26229E` `+0x02`）；`0x06320400..0x06350400` 是 `history` 的 NAND DMA 暂存，只有 updater 在写 flash 时把它当源缓冲区，**没有运行期对象表读者**。该区仍不可作为通用对象表复用；若要利用，只能把前 1 KiB 的 `+0x00/+0x02` 标志与 A/B 序列/标记字段当只读状态。
