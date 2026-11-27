# LUMIX DC-S5 常驻 SD 自定义二进制加载器（Modloader）目标与实施计划

> 创建时间：2026-11-27  
> 前置里程碑：方案 B 官方菜单直刷（`Ver.2.8`）与四通道救砖（含通道 4 自拍计时 SD 盲刷）均已在真实 S5 上实测闭环（详见 [`RECOVERY_AND_SAFETY.md`](RECOVERY_AND_SAFETY.md) 与 [`CUSTOM_FW_AND_SD_EXPLORATION.md`](CUSTOM_FW_AND_SD_EXPLORATION.md)）。  
> 核心定位：**一次性在 `program.bin` 绿区装入极简常驻 SD 加载器；此后所有原厂固件热补丁与功能拓展均通过 SD 卡上的 `LUMIX.BIN` 迅速迭代，彻底告别反复刷写 NAND。**

---

## 1. 终极目标与验收标准

### 1.1 我们要达到的体验
1. **优雅无感**：
   - 未插卡或 SD 卡根目录无 `LUMIX.BIN` 时，开机路径几乎零开销（< 10 ms），100% 表现如原厂相机；
   - 插卡且存在合法 `LUMIX.BIN` 时，相机在开机完成前自动完成校验、加载、清缓存并执行用户入口，随后进入**已经被热修改/功能拓展过的原厂固件**。
2. **迅速迭代**：
   - 后续修改原厂函数、挂接 Hook、替换 UI/OSD/音效、扩展按键或拍摄功能，只需在 PC 上重新编译 `LUMIX.BIN` 拷到 SD 卡根目录并重开相机（~5 秒完成一次“编译 → 上机验证”循环），**零 USB、零刷机**。
3. **绝对安全（零变砖）**：
   - 任何时候**拔掉 SD 卡 + 重启**或**开机按住安全跳过键**，1 秒恢复纯净状态；
   - 加载器严格驻留在 `program.bin` 绿区，**永不触碰 Tier 3 红区（`0x06280004..0x063C8C50`）与 Tier 4 引导/校准分区**，确保通道 1（官方菜单回滚 `S5___V29.bin`）、通道 3（`单拍 + AF-ON + PLAY` 服务 USB）与通道 4（`自拍计时 + AF-ON + PLAY` 早启动 SD 盲刷）100% 永久可用。
4. **可诊断、可组合**：
   - 提供固定的内存诊断区（`0x8F300000`）与可选 SD 日志，失败时记录精确错误码（魔数错/CRC 错/版本不匹配/读取失败/用户返回码）；
   - 向 `LUMIX.BIN` 传入标准化的上下文 ABI（固件版本、4 核 Cache 刷新、运行时 Hook 辅助、常用原厂函数指针），为后续插件化/多模块拓展打好底座。

### 1.2 硬性成功标准（Definition of Done）
- [ ] 无卡 / 无 `LUMIX.BIN` / 按住安全跳过键：正常开机、拍照、录像、回放、菜单、服务模式、通道 4 全部与原厂无异。
- [ ] 损坏文件 / 错魔数 / 错 CRC32 / 错机身版本掩码：加载器安全拒绝并继续正常开机，不死机、不卡顿。
- [ ] 合法 `LUMIX.BIN`：开机自动执行并对原厂固件完成至少一项肉眼可验证的运行时修改（例如：动态修改版本页文本/自定义对焦提示音/运行时 Hook 触发 OSD 指示），随后正常拍照录像无异常。
- [ ] QEMU `pvc03v` 全链回归（正常 UI + 工厂 OSD 自检 + 通道 4）100% PASS。

---

## 2. 总体架构与五大核心工程决策

```text
开机 -> loader1 -> loader2 -> image3 -> program.bin (正常启动)
  ├── 0x063C8BE2 早启动组合键判定（红区，100% 原厂不改动！）
  │     ├── 单拍 + AF-ON + PLAY     -> 通道 3：USB 服务模式 (04da:2370)
  │     ├── 自拍计时 + AF-ON + PLAY -> 通道 4：早启动 SD 盲刷 (MC801.upd)
  │     └── 连拍 II + AF-ON + PLAY  -> L 卡口镜头强制救砖
  └── 正常模式初始化 -> SD/VFS 就绪后的【绿区 Hook 点】
        └── Resident SD Modloader Stub (~1.5 KiB @ 0x06370000)
              ├── 1. 模式守卫：仅正常模式执行（非服务/非更新/非镜头救砖）
              ├── 2. 安全跳过键检测（如按住 DELETE/BACK 键则立即跳过）
              ├── 3. 单次执行锁 + 切换独立安全栈
              ├── 4. 探测并读取 a:\LUMIX.BIN（失败回退 b:\LUMIX.BIN）
              ├── 5. 校验 LMX1 文件头（魔数/版本掩码/长度边界/全量 CRC32）
              ├── 6. 拷贝至常驻可执行区 + 清零 BSS
              ├── 7. 4 核 ARMv7 D-Cache Clean + I-Cache Invalidate + DSB/ISB
              └── 8. 调用 lumix_main(&ctx) -> 执行运行时 Patch/Hook -> 优雅返回原厂流程
```

### 决策 1：绿区 Hook 点选型（Phase 0 首位逆向任务）
- **铁律**：严禁把加载器挂在 `0x06280004..0x063C8C50`（服务模式和通道 4 尚未分流，一旦出错将失去纯软件救砖能力）。
- **理想挂接窗口**：**处于“SD 卡槽 1/2 文件系统挂载完成”之后、“主拍摄/菜单业务逻辑充分运行”之前**（或挂载完成事件首次回调中，带一次执行锁 `once_flag`）。
- **优势**：
  - 既足够早——可以在用户进入拍摄/菜单前就完成对原厂函数表的 Hook、声音表替换、菜单/功能开关打补丁；
  - 又足够晚——此时 ThreadX、中断、VFS、服务模式分流均已完备，即便失败也能随时进通道 3 / 通道 4。
- **备选对照**：若某类修改需要更早于 UI 初始化生效（例如开机 Logo / 早期资源表），可将加载器分成 `early`（仅改数据结构，需要显式挂载）与 `post-mount`（默认主路径），**V1 版本优先实现 `post-mount` 绿区路径**，确保最稳、最简、与相机文件系统锁零冲突。

### 决策 2：SD 文件读取机制
- **首选方案 — 复用原厂已验证的 VFS / 文件源 API**：
  - 我们在真机 Stage 1/Stage 2 已 100% 实测通过 `s5_upd_src_open_file`（`0x0685C661`）及其底层 RTOS VFS，能够直接打开 `a:\...` / `b:\...`，**原生同时支持 FAT32 与 exFAT**，且遵守 RTOS 文件系统锁与缓存一致性；
  - 代码体积极小（Stub < 1.5 KiB），无需在 `program.bin` 内重复实现文件系统解析器。
- **备选方案 — 最小只读 exFAT 读取器（`exfat_load` 路线）**：
  - 仅在需要比 VFS 挂载更早执行时启用；V1 不采用，以减少代码复杂度和与原厂 SD 驱动状态机冲突的风险。

### 决策 3：标准化容器格式（`LMX1` Header，64 字节）
避免把裸 `.bin` 直接盲跳执行，统一采用带强校验的 64 字节头，由 `tools/mk_lumix_bin.py` 自动封装：

| 偏移 | 大小 | 字段 | 说明 |
|---|---:|---|---|
| `+0x00` | 4 | `magic` | 固定 `"LMX1"` (`0x31584D4C`) |
| `+0x04` | 2 | `hdr_ver` | 容器格式版本（当前 `1`） |
| `+0x06` | 2 | `flags` | 保留位（如 bit0 = 允许热补丁、bit1 = 写 SD 诊断日志） |
| `+0x08` | 2 | `min_body_ver` | 兼容的最小机身版本（如 `0x0280`，0 表示不限） |
| `+0x0A` | 2 | `max_body_ver` | 兼容的最大机身版本（如 `0x0290`，0 表示不限） |
| `+0x0C` | 4 | `load_addr` | 目标加载虚拟地址（必须在白名单可执行窗口内） |
| `+0x10` | 4 | `entry_offset` | 相对 `load_addr` 的入口偏移（Thumb 需含 bit0=1） |
| `+0x14` | 4 | `payload_size` | 有效载荷字节数（须 `> 0` 且不超出窗口上限） |
| `+0x18` | 4 | `bss_size` | 加载后自动清零的 BSS 字节数 |
| `+0x1C` | 4 | `crc32` | 覆盖 `payload[0..payload_size)` 的标准 IEEE CRC32 |
| `+0x20` | 32 | `name` | 可读模块名（NUL 结尾 ASCII，如 `"s5_hello_mod"`，写入诊断区便于排错） |

### 决策 4：常驻内存布局与 Cache 一致性
- **Stub 自身驻留区**：`program.bin` 内部已实测验证的可执行零洞 **`0x06370000..0x06370FFF`**（4 KiB 足够，远小于整个 256 KiB 零洞 `0x06370000..0x063B0000`）。
- **`LUMIX.BIN` 常驻运行区（Phase 0 实测确认最终选址）**：
  - **候选 A（首选，最省心）**：`0x06372000..0x063AFFFF`（约 **248 KiB**，位于 `program.bin` 自身已映射且真机已验证可执行的零洞内，拍照/录像/休眠全程不被媒体池回收）；
  - **候选 B（大载荷扩展区）**：`0x8F000000` 暂存区或高段 DDR 保留区（Phase 0 需实测拍照/4K 录像/回放一轮后内存不被踩踏，作为未来 >256 KiB 大模块或 LUT/资源缓存区）。
- **4 核 ARMv7 Cache 一致性（关键细节！）**：
  - 在拷贝 `LUMIX.BIN` 完毕后、以及 `LUMIX.BIN` 动态修改原厂代码（打补丁/装 trampoline Hook）后，**必须**按缓存行（32 B / 64 B）执行 `DCCMVAC`（Clean D-Cache to PoU）+ `DSB` + `ICIALLUIS`（Invalidate All I-Cache Inner Shareable，广播至全部 4 核 Cortex-A7）+ `DSB` + `ISB`；
  - 将 `cache_flush_range(void *addr, uint32_t len)` 直接封装进 `s5_mod_ctx_t` 提供给所有用户模块调用，杜绝多核取指脏缓存导致的偶发崩溃。

### 决策 5：传递给 `LUMIX.BIN` 的标准运行时上下文（`s5_mod_ctx_t`）
```c
typedef struct {
    uint32_t api_ver;                             /* 当前 = 1 */
    uint16_t body_ver;                            /* *(u16*)0x063B0000 */
    uint16_t slot_loaded;                         /* 0 = a:\ (槽1), 1 = b:\ (槽2) */
    uint32_t *diag_base;                          /* 0x8F300000 诊断槽 */
    void (*cache_flush)(void *addr, uint32_t len);/* 4核 D-clean + I-inval */
    int  (*patch_u32)(uint32_t va, uint32_t val); /* 原子写指令 + 自动清缓存 */
    int  (*hook_thumb)(uint32_t va, void *dst);   /* 安装 8B ldr pc trampoline */
    /* 常用已验证原厂能力指针（随 Phase 0/1 逐步补齐） */
    void *fn_vfs_open;
    void *fn_vfs_read;
    void *fn_vfs_close;
    void *sound_table;                            /* 0x06E35100 */
    void *key_event_table;                        /* 0x06F10040 */
} s5_mod_ctx_t;
```

---

## 3. 分阶段实施路线图

| 阶段 | 核心目标 | 关键交付物 | 门禁 / 验收标准 |
|---|---|---|---|
| **Phase 0：定址与契约冻结** | 1. 逆向锁定正常开机 SD 挂载完成后的最优绿区 Hook 点；<br>2. 确认原厂 VFS `open/read/stat/close` 的精确 Thumb 签名与参数；<br>3. 核验 `0x06372000..0x063AFFFF` 与 `0x8F000000` 在正常开机/拍照下的洁净度。 | 在本文档补充“已实证地址表”章节 | 全部地址在 `output/decrypted/program.bin` 反汇编中逐指令确认，且与真机 RAM 字节一致。 |
| **Phase 1：工具链与加载器实现** | 1. 实现 `tools/mk_lumix_bin.py`（封装 `LMX1` 头 + CRC32）；<br>2. 实现 `payloads/s5_sd_loader.c`（< 1.5 KiB，含安全键跳过、模式守卫、槽 1/2 回退、CRC32、4 核清缓存）；<br>3. 实现首个验证模块 `payloads/mod_hello.c`（安全演示：写入诊断标记 + 运行时热修改一个可见状态/提示音）。 | `tools/mk_lumix_bin.py`<br>`payloads/s5_sd_loader.c`<br>`payloads/mod_hello.c`<br>`payloads/s5_mod_api.h` | ARM Thumb 编译零 warning；Stub 体积 `< 2 KiB`；离线单元测试覆盖全部头校验分支。 |
| **Phase 2：QEMU `pvc03v` 全链门禁** | 1. 将 Stub 打入私有测试 `program.bin` 并生成测试镜像；<br>2. 跑通 QEMU 正常 UI 回归（无卡 0 差异）、工厂 OSD 回归、通道 4 回归；<br>3. 通过 `PVC03V_SVC` 注入内存/按键状态验证安全跳过键与异常容错路径。 | QEMU 回归日志与截图 | UI 电池外 0 像素差异；OSD 字节一致；通道 4 正常命中；`rc=0`。 |
| **Phase 3：真机零刷机预演 → 一次性装机** | 1. **先不刷机**：通过服务模式 USB 把 Stub 易失注入 RAM，实测从真机 SD 卡读取并执行 `a:\LUMIX.BIN`；<br>2. **预演 100% PASS 后**：用 `tools/mk_custom_upd.py` 打单分区包 `S5___V281.bin`（`body_ver=0x0281`，保留 Plan B，仅改 `program`），经官方菜单一次性刷入真机；<br>3. 真机验收：有卡自动生效、拔卡恢复纯净、按跳过键跳过、坏包安全忽略。 | `output/custom_v28/S5___V281.bin`（仅单分区 `program`） | 真机完整通过 4 项验收（有卡/无卡/跳过键/坏 CRC），通道 1/3/4 全部复核可用。 |
| **Phase 4：实用 Mod 与功能生态** | 脱离刷机，纯靠更换 SD 卡 `LUMIX.BIN` 迭代实用功能：<br>- 运行时热补丁框架（按配置文件动态改参/去限制）；<br>- 自定义 OSD 叠层 / 工具菜单；<br>- 自定义快门/对焦音、自定义按键映射、录像/拍摄辅助。 | `mods/` 示例模块集 | 每次功能迭代仅需拷贝 `LUMIX.BIN` 到 SD 卡，0 次 NAND 写入。 |

---

## 4. 风险清单与对策

| 风险 | 影响 | 预防与兜底措施 |
|---|---|---|
| Hook 点选得太早（VFS 未就绪或落入红区） | 无法读卡，或最坏情况下破坏服务模式 | **严格遵守红区禁令（`0x06280004..0x063C8C50` 不改一字节）**；Phase 0 确认 Hook 点位于通道 3/4 分流之后；Phase 3 先用易失 RAM 预演。 |
| 原厂任务栈过小导致加载器栈溢出 | 读取文件或算 CRC 时死机 | Stub 入口立即保存原 `SP` 并切换至独立 32–64 KiB 安全栈（与已验证的 `s5_upd_dryrun.c` 同款设计），返回前恢复原 `SP`。 |
| 4 核 I-Cache 未刷新导致热补丁偶发未生效或指令错乱 | 间歇性 `UDEF` 崩溃 | Stub 与 `s5_mod_ctx_t` 统一内置 `DCCMVAC + DSB + ICIALLUIS + DSB + ISB`，禁止模块直接改指令不清缓存。 |
| 用户编写的新 `LUMIX.BIN` 有 Bug 导致开机死机 | 相机卡在启动阶段 | **拔掉 SD 卡 + 重插电池**，或开机按住**安全跳过键**即可 1 秒恢复正常开机。 |
| 未来升级/切换机身固件版本导致地址偏移 | `LUMIX.BIN` 改错地址 | `LMX1` 头强制校验 `min_body_ver <= *(u16*)0x063B0000 <= max_body_ver`，不匹配即拒绝执行。 |

---

## 5. Phase 0 待查实证清单（下一步立即执行）

1. 反汇编 `s5_upd_src_open_file`（`0x0685C660`）及周边文件读写函数，提取纯 VFS `open / read / size / close` 的最小调用序列（确认是否需要额外上下文对象，以及读取速度）。
2. 在 `program.bin` 中定位**正常开机 SD 卡挂载完成后的绿区回调/主循环入口**（避开 `0x063C8BE2` 之前全部路径），并确认该点在 QEMU 无卡启动时也能安全经过。
3. 确定**安全跳过键**的精确硬件 GPIO 寄存器读取地址（例如 `DELETE/BACK` `0x7F08103C` 或 `Q.MENU` `0x7F08106C`，均为 1 条 `LDR` 即可判定、完全不依赖按键轮询线程是否已启动）。
4. 确认 `0x06370000..0x063B0000` 在真机正常模式下是否完全空闲（结合既有 `output/s5_program_ram.bin` 验证全零区间长度）。
