# Luminol 菜单 UI 优化与固件字体调研（2026-11-27）

> 状态：**Phase 1（移除自定义颜色）与 Phase 2（方案 A：运行时调用原厂 FDL 矢量字体）均已完成并在 QEMU 全量回归通过**。  
> 相关代码：`luminol/mod/mod_luminol_menu.c`、`luminol/include/luminol_cfg.h`、`tools/luminol_menu_qemu_test.py`。  
> 视觉证据：`output/qemu/luminol_fdl_menu.png`、`output/qemu/luminol_fdl_menu_toggled.png`。

---

## 0. 结论摘要

| 需求 | 可行性 | 实际结果 | 状态 |
|---|---|---|---|
| 移除自定义颜色/主题选项 | 高 | 固定 Luminol Cyan，`MENU_ITEM_COUNT` 7→6，保存行索引 5，保留 `menu_theme` v1 兼容占位 | **已完成并回归通过** |
| 改用固件字体（方案 A） | 高（已打通高层 UTF-8 矢量文本接口） | 直接复用原厂全局 FDL context `*(void **)0x0B14BF4C`、非 TLS 全局 EGL context `0x065DAAB5` 与 `postboot1` 两步 UTF-8 矢量文本接口 `0x072A09B7` / `0x072A09F1` / `0x072A09BF` + `vgFinish()` `0x065D92CB`，去除 `luminol_font8x8.h` 依赖，`LUMINOL.BIN` 由 3,640 B 缩减至 **3,072 B** | **已完成并回归通过** |

### 0.1 Phase 2（方案 A）关键突破与实证地址（V2.90）

继续向上回溯 `0x072A81B4` → `0x072A83D6` → `0x072A889A` → `0x072A8F24` → `0x072A061C`，完整打通了原厂文本渲染的三个阻塞点：

1. **稳定获取全局 FDL & EGL Context（非 TLS）**：
   - 全局 FDL 字体引擎上下文指针位于 `postboot1` BSS 静态槽 **`*(void **)0x0B14BF4C`**（运行期稳定等于 `0x0AC0ECAC`，内部自带互斥锁 `*0x06F4968C`）。
   - OpenVG 入口统一经 `0x065DAAB5` → `0x064C0D32` 获取当前 EGL 上下文，反汇编证实其为**单一静态全局结构**（非线程局部 TLS），在 `OnlineManual_Enter`（`0x068A35A6`）中直接返回有效上下文（如 `0x08AB5068`）。
2. **高层 UTF-8 矢量文本接口（无需手工构造 56 B metrics）**：
   - `0x072A09B7`（Thumb，`VGPath s5_text_create_path(const uint8_t desc[12], const char *utf8)`）：接收标准 **UTF-8** 字符串（支持 ASCII 与中文，内部经 `0x06750E40` `strlen` 解码并走缓存表 `0x0B343CB0`），`desc = { size_px, size_px, 0,0,0,0,0,0, outline, 0,0,0 }`。
   - `0x072A09F1`（Thumb，`int s5_text_draw_path(const uint8_t desc[12], VGPath path, uint32_t rgba)`）：在当前 `VG_MATRIX_PATH_USER_TO_SURFACE` 变换下用 `0xRRGGBBAA` 颜色创建 paint、调用 `vgDrawPath` 并自动销毁 paint。
   - `0x072A09BF`（Thumb，`void s5_text_release_path(VGPath path)`）：递减路径缓存引用计数，避免泄漏。
   - 坐标变换：`vgLoadIdentity()`（`0x065D92F3`）→ `vgTranslate(x, 768 - screen_y)`（`0x065D934F`）→ `vgScale(1.0f, -1.0f)`（`0x065D936B`，匹配原厂顶向下屏幕字形方向），绘制期间临时关闭 `VG_SCISSORING`（`0x1131`）并在 `vgFinish()`（`0x065D92CB`）后完整恢复全部 OpenVG 寄存器与矩阵。
3. **双缓冲安全同步**：
   - CPU 先向 `FB0`（`0x8DA0A800`）与 `FB1`（`0x8DD0A800`）绘制背景/控件矩形并 `dsb sy`，再调用 DMP OpenVG 渲染所有 FDL 文本并 `vgFinish()`；
   - 随后比对标题栏像素检测 DMP 实际写入的活跃缓冲，将其镜像复制到另一缓冲，保证无论硬件扫描哪一帧缓冲都零闪烁、零擦除；退出后 `FN_UI_REPAINT`（`0x0683291D`）无损恢复原厂菜单。

---

## 1. 需求与背景

用户目标：

1. 优化 Luminol Control Center 菜单 UI；
2. 移除自定义颜色选项；
3. 让菜单使用固件字体，而不是当前编译进模块的 `luminol_font8x8.h`。

当前实现：

- `mod_luminol_menu.c` 直接向 DMP 双缓冲 `0x8DA0A800` / `0x8DD0A800` 写 `0xRRGGBBAA`，完全绕过 DMP 命令流。
- 文本使用 95 个 8×8 ASCII 字形（760 B），等宽、无抗锯齿。
- 第 1 行是 `Menu Accent Theme`，`menu_theme` 为 0=Cyan、1=Amber、2=Emerald。
- `LUMINOL.BIN` 当前 3,640 B（payload 3,576 B + BSS 88 B），加载窗 `0x06371000 + 0x3F000`（约 252 KiB）。

---

## 2. 需求 1：移除自定义颜色（可行且优雅）

### 2.1 改动点

| 文件 | 改动 |
|---|---|
| `luminol/mod/mod_luminol_menu.c` | 删除 `Menu Accent Theme` 行和 `themes[]`；`accent` 固定 `S5_RGB(0x38,0xBD,0xF8)`；`MENU_ITEM_COUNT` 7→6；保存行索引 6→5；删除 `menu_theme` 切换分支 |
| `luminol/include/luminol_cfg.h` | **保留** `menu_theme` 字段，注释改为 `deprecated / ignored`；不改结构体大小、偏移和 `LUMINOL_CFG_VER` |
| `tools/luminol_menu_qemu_test.py` | 删除 `DOWN + RIGHT` 主题切换；保存行导航次数调整；断言由 `theme == 1` 改为 `theme == 0` |
| 文档 | 更新 `luminol/README.md`、`HANDOFF.md`、`notes/INDEX.md` |

### 2.2 兼容性

`0x062BA000` 中已有真机验收过的 v1 `LMCF` 配置。**不要删除或移动 `menu_theme` 字段**：结构体 `size`、CRC 覆盖范围和旧配置解析都依赖当前布局。保留字段并忽略其值，可以让旧配置继续有效，不需要迁移，也不会触碰 `0x062BA1FE == 0xDF19` 哨兵。

### 2.3 评价

- 减少一个配置状态、一个 UI 分支和一组测试分支；
- 固定 Luminol Cyan 识别色，视觉更统一；
- 风险低，工作量约半天以内。

---

## 3. 需求 2：固件字体（A 方案定位结果）

### 3.1 字体资源事实

- `output/decrypted/osdover.bin` 大小 10 MiB，magic `FDL Font`。
- 它通过存储逻辑地址 **`0x41260000`** 按需读取，**没有固定 RAM 基址**；不是常驻内存的位图字体。
- `program.bin` 中：
  - `0x06867C82` 会读取 9 字节并与 `0x06867E50` 的 `"FDL Font"` 比较；
  - `0x06867E5C` 处是字面量 `0x41260000`；
  - 失败路径使用 `0x06867E30` 的 `"OSD_DATA data addr mismatch."`。
- FDL 字形是**矢量轮廓**；原厂 UI 把它转换成 OpenVG/DMP 的 `MOVE/LINE/CUBIC/CLOSE` 路径。`notes/QEMU.md` 的 DMP `0x31` 三次贝塞尔说明和 `notes/CUSTOM_FW_AND_SD_EXPLORATION.md` 的“FDL 矢量字形”都支持这一点。

### 3.2 已定位的原厂文字渲染链

postboot1 运行时加载基址为 `0x07267000`（`program` 的 postboot 表：`0x07267000..0x076E7000`）。以下地址均为 V2.90 运行地址：

| 层 | 地址 | 说明 |
|---|---|---|
| DMP 提交 | `0x064E5C0A` | 接收命令队列结构：`+0` l1 地址、`+4` l1 长度、`+8` l2 地址、`+12` l2 长度；写 `0x10D4/0x10DC/0x10D0` 与 `0x10E4/0x10EC/0x10E0` 并 kick |
| DMP 提交调用者 | `0x064E06CC` | 图形命令状态机 `0x064E066C` 的一个分支 |
| `vgCreatePath` 包装 | `0x072A3296` → `0x065D9B48` | 分配/创建 VGPath |
| `vgAppendPathData` 包装 | `0x072A336A` → `0x065D9C1C` | 追加路径段 |
| `vgDrawPath` 包装 | `0x072A33C4` → `0x065D9D4E` | 绘制路径 |
| FDL 字形轮廓解码 | `0x072A7E6A` | 读取 16 位增量，opcode 1/2/3/4 → VG `MOVE/LINE/CUBIC/CLOSE`（2/4/10/0），写入段数组和 float 坐标数组 |
| 单字形绘制 | `0x072A7F8A` / `0x072A810A` | 从文本对象取字符/度量，生成 glyph path 并调用 VG |
| 文本对象渲染 | `0x072A81B4` | 遍历文本对象所有字符，调用 `vgCreatePath`/`vgAppendPathData`/`vgDrawPath` |
| 文本布局复制 | `0x072A4002` | 从 UI layout 结构复制到文本对象：长度、UTF-16 指针、字体/颜色/位置、度量记录 |
| 布局复制调用者 | `0x072A4B32` | UI 标签更新路径（`0x072A4A8E` 附近） |
| 字体布局调用 | `0x072B1696` | 由 `0x072A4B16` 调用，负责字号/字距/度量 |

### 3.3 文本对象结构（实测）

通过 GDB 在 `0x072A81B4` 断点捕获到真实对象：

```text
ctx  = 0x0AC0ECAC
obj  = 0x0AC125BC
+0x00 len    = 5
+0x04 str    = 0x0AC10BC0  -> UTF-16LE "请设置时区"
+0x08 metrics= 0x0AC0F214
+0x0C        = 0x0000200E
+0x10        = 0x000007D0
+0x14        = 0x000003E8
```

同一对象在稍后变为 `len=2`，说明它会被 UI 复用于不同状态文本。渲染器按 56 字节步长从 metrics 指针反向读取记录（`m8 + 8 - 56*i`），布局源使用 60 字节记录；这两个布局没有公开文档。

### 3.4 为什么 A 不是“直接替换字体数组”

1. **需要 UI context**：`0x072A81B4` 的第一个参数是 UI context（`0x0AC0ECAC`），内部还要访问 `context+0x1D64` 等字体/表面状态。该地址是堆指针；在已扫描的静态区中没有找到稳定全局指针（只在 `0x0AC126C0` 找到唯一一处指针）。
2. **需要已排版的文本对象**：对象包含 UTF-16 字符串、度量数组、字体/颜色/位置字段。自己构造对象需要理解 56 字节度量记录和字距规则；调用原厂布局函数 `0x072A4002`/`0x072B1696` 又需要完整的 UI layout 结构。
3. **需要当前 OpenVG/DMP surface**：原厂文本通过 `vgDrawPath` 走 DMP 命令流；Luminol 菜单直接写 DMP 双缓冲。混用两者需要处理 DMP 队列、flush/IRQ、双缓冲和扫描out 时序。
4. **版本/启动状态耦合**：所有地址属于 postboot1 V2.90；模块虽然已有 0x0200..0x0290 版本门，但字体链没有符号/ABI 保证。
5. **菜单入口不传 context**：`0x06859420` 只设置 `r0=0, r1=1` 后调用 `0x068A35A6`；Luminol 当前 hook 拿不到 UI context。

### 3.5 快速替换实验记录

- 在早期 `0x072A81B4` 命中 `len=5` 的文本对象时，将 `+4` 字符串指针替换为 scratch RAM 中的 UTF-16 `"LUMIN"`，`detach` 后 0.8 s 截屏。
- 结果：得到 1024×720 的空白 DMP 棋盘缓冲，没有可见文字；此时 UI 尚未完成首帧绘制，不能证明替换失败，也不能证明成功。
- 30 s 后再次 attach，25 s 内没有再命中该对象（时区对话框文本已静态绘制），无法在可见帧上重复替换。
- 结论：**直接改对象字符串不足以稳定验证 A；必须解决 context 获取、文本对象构造/复用和可见帧时序。**

---

## 4. 方案对比

| 路径 | 做法 | 真实性 | 优雅度 | 风险/工作量 |
|---|---|---|---|---|
| **A. 调用原厂文字渲染链** | 获取 UI context，构造/复用文本对象，调用 `0x072A81B4`，由原厂字体引擎生成 DMP 路径 | 最高，运行时固件字体，支持中文 | 中低：概念优雅，工程上耦合内部 UI | 中高：context、layout、DMP surface、时序、版本耦合 |
| **B. 模块内解析 FDL + 光栅化** | 读 10 MiB FDL，解析矢量轮廓，自己做扫描线/抗锯齿 | 高 | 低：重写专有字体引擎 | 高：格式未文档化、代码量大、真机时序风险 |
| **C. 构建期生成固件字形图集** | 离线从固件字体提取菜单所需字形，生成 1-bit/8-bit alpha 图集，模块只做 blit | 中：字形来自固件，但仍是编译期数据 | 中：简单、确定、易回归 | 低到中：固定字符集、版权/再分发考虑 |
| **D. 保留 8×8** | 不改 | 低 | 低 | 最低 |

**不建议 B。** 它不是“使用固件字体”，而是在模块里复刻松下的字体引擎。

---

## 5. 评估结论

- **A 在引擎层可行**：已找到从 FDL 到 OpenVG/DMP 的完整链路，并捕获了真实文本对象。
- **A 在产品层尚未证明可行**：context 获取、文本对象/度量构造、DMP surface 集成三个问题都未解决；直接替换字符串的快速实验没有产生可见结果。
- **优雅度**：A 的概念很优雅（一份字体、原厂排版、天然支持中文），但实现会深度耦合 postboot1 内部地址和 UI 状态，属于“研究上漂亮、维护上脆弱”。
- **工作量粗估**：颜色移除 <1 天；A 方案 3–5 个专注工作日 + 真机验证；C 方案 1–2 天 + 回归。
- **推荐**：
  1. 先做颜色移除；
  2. 若必须运行时固件字体，做限时 A spike，成功标准是“在可见帧上画出任意 5 字符 UTF-16 文本，且退出后原厂菜单 repaint 正常”；
  3. 若 spike 失败或只需要固定英文标签，转 C；
  4. 不启动 B。

---

## 6. 建议的 A 方案 spike（若继续）

### 6.1 目标

在 QEMU 中，从 Luminol 菜单 hook 或临时调试 stub 调用原厂文本渲染链，在 Control Center 可见帧上画出 `LUMINOL`（或 `请设置时区`）并正常返回。

### 6.2 三个里程碑

1. **Context 获取**
   - 在 `0x072A81B4` 命中时记录 `r0` 与调用栈；
   - 尝试从 UI 事件对象、线程栈或全局区找到稳定指针；
   - 若找不到，hook `0x06859420`（菜单事件调用者）或更上层 UI 绘制函数，在调用原厂菜单入口前保存 context。
2. **文本对象/度量**
   - 复用官方对象，先只替换 `+4` 字符串指针且保持原长度；
   - 用相同长度的 UTF-16 文本验证 glyph 查找和绘制；
   - 再研究 `0x072A4002`/`0x072B1696`，为任意长度文本生成度量。
3. **Surface/时序**
   - 确认 `0x072A81B4` 绘制到哪个 surface；
   - 在可见帧绘制后等待 DMP 完成，再截屏；
   - 验证双缓冲和退出 repaint。

### 6.3 成功/中止标准

- 成功：QEMU 可见帧出现目标文本，字形来自 FDL 字体，无 UDEF/abort，退出后官方菜单正常。
- 中止：context 无法稳定获取，或文本对象度量无法在合理时间内构造，或 DMP surface 与直接 FB 写入无法安全共存。

---

## 7. 交接提示词（可直接复制）

```text
继续 Luminol 菜单 UI 工作。先阅读：
- notes/LUMINOL_UI_FONT.md
- HANDOFF.md
- luminol/mod/mod_luminol_menu.c
- luminol/include/luminol_cfg.h
- tools/luminol_menu_qemu_test.py

当前结论：
1) 移除 Menu Accent Theme 行是已评估的低风险改动：固定 Luminol Cyan，MENU_ITEM_COUNT 7→6，
   保存行索引改为 5，保留 menu_theme 字段作为 deprecated 兼容占位，避免旧 LMCF 配置失效。
2) 固件字体 A 方案已定位到原厂 FDL 矢量渲染链，但不是公开 API：
   - FDL 资源：storage 0x41260000，10 MiB，magic "FDL Font"
   - 文本对象渲染：0x072A81B4（postboot1，加载基址 0x07267000）
   - 字形解码：0x072A7E6A；VG 包装：0x072A3296/0x072A336A/0x072A33C4
   - 文本布局复制：0x072A4002，调用者 0x072A4B32
   - 实测 context=0x0AC0ECAC，文本对象=0x0AC125BC（+0 len，+4 UTF-16，+8 metrics）
   A 方案还缺：稳定获取 UI context、构造/复用文本对象度量、当前 DMP/OpenVG surface 集成。
   直接替换字符串的快速实验未得到可见结果，不能视为已打通。

请按以下顺序推进：
- Phase 1：实现颜色移除与测试更新（不改配置布局、不碰哨兵 0x062BA1FE）。
- Phase 2：若用户确认继续 A，做限时 spike，先解决 context 获取，再验证可见帧文本；
  成功标准：QEMU 可见帧画出任意 5 字符 UTF-16 文本，退出后官方菜单 repaint 正常。
  若失败，转 C（构建期固件字形图集），不要做 B（模块内重写 FDL 光栅器）。
- 回归：tools/s5_qemu_run.py 45s、PVC03V_OSD_SELFTEST=1 Plane A 对比、
  tools/luminol_menu_qemu_test.py（对菜单时序敏感，可重试）。
- 约束：不修改 official_firmware/ 或 output/decrypted/；不刷 NAND；
  保持 qemu/pvc03v.c 与 tools_re/qemu-8.2.2/hw/arm/pvc03v.c 逐字节一致；
  只做本地 commit，不要 git push。
```

---

## 8. 复现命令与调试入口

```bash
# 正常 UI 回归（45 s）
python3 tools/s5_qemu_run.py --tag ui --seconds 45

# 工厂 OSD 自检
python3 tools/s5_qemu_run.py --tag osd --seconds 45 \
  --env PVC03V_OSD_SELFTEST=1 \
  --pmem 0x8DC00000:0x2D0000:planeA.bin

# Luminol Control Center + eep_ow
python3 tools/luminol_menu_qemu_test.py

# DMP 提交 PC/LR 跟踪（本轮新增）
python3 tools/s5_qemu_run.py --tag dmp_pc --seconds 45 \
  --env PVC03V_DMP_PC_TRACE=1
```

GDB 断点（postboot1 运行时地址）：

```text
0x072A81B4  文本对象渲染
0x072A7E6A  FDL 字形轮廓解码
0x072A336A  vgAppendPathData 包装
0x072A33C4  vgDrawPath 包装
0x072A4002  文本布局复制
0x072A4B32  布局复制调用者
```

调试注意：QEMU 8.2.2 gdbstub 在多核 + `-s` 下偶发 “Cannot execute this command while the target is running”；可改用 `-S -s`、先 `interrupt`，或只设一个断点/使用 SVC 读内存。

---

## 9. 参考

- [`notes/QEMU.md`](QEMU.md) — DMP/OSD/定时器与外设模型
- [`notes/QEMU_COMPARISON.md`](QEMU_COMPARISON.md) — 与 `playground/s5-emulator` 的对比
- [`luminol/README.md`](../luminol/README.md) — Luminol 模块与 Control Center
- [`HANDOFF.md`](../HANDOFF.md) — 当前交接状态
- `output/decrypted/osdover.bin`、`output/decrypted/program.bin`、`output/decrypted/postboot1.bin`（只读）
