# S5 SD 侧载 / 最小改机 候选取证清单

> 目的：把“可能通向 SD 卡侧载用户二进制”的路线集中管理，记录已有证据、缺口、需要的用户协助、风险和验证顺序。  
> 原则：先做只读/可恢复验证；不刷 flash；不拆机；每次只验证一条路线。  
> 当前相机：服务模式、2.90、签名开关 0、未写 flash、健康。  
> 相关文档：`notes/PROJECT_GOAL_AND_PLAN.md`、`notes/DECRYPTION_WORKLOG.md`、`notes/INDEX.md`。

---

## 0. 2026-11-24 轮1 后状态更新（先读这节）

- **MMU/DOOM 空间问题已终结**：L1 页表实测=全 4GB 平铺恒等、XN=0 处处 → scratch 0x8F000000..0x8F800000（8MB）可写可执行=大二进制空间。详见 `VERIFIED_FACTS.md` §1。
- **硬件镜像实证**：PA bit31 被忽略，0x0/0x8 段同一 RAM；virtual==physical 处处成立（§2）。
- **路线 7（服务 USB + focus hook）升级为侧载主平台**：probe v3 已构建（300B，含 ctx 扫描修复 + TTBR0 直读），只差用户实测轮2；PASS 后 exfat_load 即侧载闭环（exFAT-only，见 `RE_EXFAT.md`）。
- **🔑 AES key 已恢复（终判翻案）**：槽 88 服务模式 live 值 `194364775255595d04e48de2b15e5c2c` + **5 轮 AES** → V29 全 41 加密条目解密全 PASS（旧“槽值非 key”系 10 轮 AES 误验）；全容器明文已落地 `output/decrypted/`。
- **0x82300000 dump = Linux 守护进程堆**（wpa_supplicant/lvdp/psm 片段），非更新器阶段。
- **新增路线 11（flash dump via payload）**：flash 存明文（subagent 静态结论）→ 逆向 program 内 flash 读驱动 ABI、写只读 dump payload → 一锤定音拿复位后更新器镜像与 key 来源。离线任务。
- 相机健康基线不变：零 flash 写入、hook 可 restore。

### 0.1 2026-11-24 flash 取证轮收官更新（key/解密线）

- **路线 11 已完成（P0）**：NAND 读原语 `ll 0x86407618` 三轮实测 1152+ 页零错误；装机 boot 链全图重建且全明文（loader1@0x0 → 真loader2@0x5800 → image3@0x15800 → program@0x80000；image3=建 MMU 页表 0x86270000+装 program 0x86280000 的 boot 程序；program 首字==RAM dump 双验）。
- **key 静态猎取终判（翻案）**：三槽消费链钉死（0x88AB4E88←full updater 0x86867578→ctx+0x34→set_key；98←驱动更新器 0x868c7480；A8←postboot 0x87f54150→消息 0xC005）；全空间回扫零写入者的正确解读=**key 常驻槽、无需运行时写入**。
- **槽区身份终判（翻案）**：0x88AB4E00..0xF00 完整 256B = ThreadX 内核全局信息区（双 magic C48BC30A、版本串、0x7F058x00 指针表、base64 token），**槽 88 与其共存且常驻 V29 容器真 key** `194364775255595d04e48de2b15e5c2c`（5 轮 AES，41/41 全 PASS）。旧“269 候选×41 全扫零匹配→路线终结”系 10 轮 AES 误验。详见 VERIFIED_FACTS §0.1。
- **key 已恢复（非阻塞且在手）**：flash 全明文实证 + slot88 key + 5 轮 AES → flags=2 明文+签名跳过（O3）与伪造加密容器两条路线均打开；**路线 12 已取消**。
- **旧假设作废**：zboot→0x82300000 更新器阶段退役；容器 loader3@0xA800 区装机版擦除；"轮 1 错拼 loader2"分析作废（见 KEY_AND_UPDATE_ASSESSMENT §9）。
- 详见 `VERIFIED_FACTS.md` §0/§0.1 与 `KEY_AND_UPDATE_ASSESSMENT.md` §9。

---

## 1. psm 这条路是怎么探索出来的

### 1.1 起点：旧仓库里的 Linux 攻击面

旧 `S5-reverse-engineering` 仓库（已按用户要求删除）里有一份 Linux 攻击面分析，提到：

- S5 内核是 Linux 3.18.18，几乎没有 hardening；
- root 进程可以通过 `/dev/mem` 读物理内存；
- G100 的 `psm` 有一个 `PsmXml_getMenulistBody` 菜单溢出候选。

这条线索本身是 **G100 代理**，不是 S5 实证。

### 1.2 从 G100 到 S5：拿到真实 rootfs

1. 下载并解包 G100 V1.3，提取 rootfs2，找到 G100 `psm`，确认 `sprintf`/`strcat` 溢出形态。
2. 通过服务 USB dump S5 的 rootfs2：
   - RAM 物理地址 `0x83400000`，大小 `0xA00000`；
   - 保存为 `output/s5_rootfs2_ram.bin`（官方 V29 明文见 `output/decrypted/rootfs2.bin`）；
   - squashfs 4.0 lzo，`hsqs`，可按需用 `unsquashfs` 解包提取 `/usr/pvc/bin/psm`。
3. 在 S5 rootfs2 里找到真实 `psm`（`/usr/pvc/bin/psm`）：
   - 475,844 字节，ELF32 ARM EABI5，stripped，解释器 `/lib/ld-linux.so.3`。
4. 在 S5 psm 里搜索 `menu_item_id_` / `PsmXml_getMenulistBody` 字符串，确认它也有同一组格式串。

### 1.3 定位到具体漏洞代码

S5 psm 的 ELF 布局：

- 第一个 LOAD：vaddr `0x10000`，file offset `0`，所以 **vaddr = file offset + 0x10000**。
- `.text`：vaddr `0x12b68`，file `0x2b68`，size `0x49958`。
- `.rodata`：vaddr `0x5c4c8`，file `0x4c4c8`。
- `.bss`：vaddr `0x92dc8`，file `0x72dc8`，size `0xaf50`。

漏洞函数：**`0x4ef50`**

```
4efbc: fmt = 0x772bc
4efd8: sprintf(0x09d024, fmt, ...)
...
4eff0: fmt = 0x77330
4f000: sprintf(0x09d824, fmt, ...)
4f00c: r1 = 0x09d824
4f010: strcat(0x09d024, 0x09d824)   ; 无长度限制
...
4f038: vsnprintf(dst, size, 0x09d024, ...)
```

- 固定 BSS 缓冲区：`0x09d024`，第二个缓冲区 `0x09d824`（相隔 `0x800`，所以第一个很可能是 2048 字节）。
- 循环按 value 数组逐项 `sprintf` 到 `0x09d824`，再 `strcat` 到 `0x09d024`；条目多或单条超长都会溢出。
- 相关格式串：
  - `0x772bc`：`<item id="menu_item_id_%s_%s" enable="%s" value="%s" />\r\n`
  - `0x77330`：`<item id="menu_item_id_%s_%s" enable="%%s" />\r\n`
- 辅助函数：
  - `0x4f0b8`：`snprintf` + `0x772f8`
  - `0x4f15c`：`snprintf` + `0x77360`

### 1.4 为什么它能碰 root

- `/etc/init.d/netstart` 以 root 执行 `/usr/pvc/bin/net`。
- `net` 内部 `execl` 程序表（vaddr `0x208a8`）：`picm`、`link`、`psm`、`lvdp`、`nws`、`bt`、`linuxutil`。
- 因此 **psm 是 root 进程**。
- HTTP 链：
  - lighttpd 把 `/cam.cgi` 转到 `/etc/www/cam.fcgi`；
  - `cam.fcgi` 把请求转发到 Unix socket `/tmp/unix_sockstream_psm_cgi`；
  - psm 处理 `getinfo` / `getsetting` / `setsetting` 等命令。

### 1.5 路线判定（2026-11-24 官方 V29 反编译终判：0x4ef50 不可远程达，路线 1 重定性）

- **官方 V29 psm 全反编译（Ghidra，1059 函数）后判定闭环**：`0x4ef50` = 菜单 XML item **内部生成器**（`<item id="menu_item_id_%s" enable="%s" value="%s"/>`），第一层确有无界 sprintf/strcat 到 .bss 静态缓冲（`0x09d024`/`0x09d824`），**但输入三重受控**：id=硬编码菜单字符串常量、选项表=.data 常量、value=FUN_00030348 有界查表（越界返回空串）→ **HTTP 参数不可达**。
- **真实 HTTP 攻击面已全链审计**（cam.fcgi→PsmEvt_Request→GetMode/GetType/GetValue 全解析器+类型处理器抽查，详见 `notes/RE_PSM_CGI.md`）：QUERY≤192B、mode 表 28 项 24B 有界、类型表 236 项 31B 有界、值读取器 128B 先写后查有界、处理器模式统一为数值转换（时钟类还带 `buf[0x7f]=0` 强制终止）→ **官方 V29 psm CGI 可见路径边界良好，无可用溢出**。
- **路线 1 重定性**：psm 不再是"溢出提权入口"，而是 **238 类型全量遥控 API（功能增强调用面）**——自定义 HTTP 客户端可 getstate/setstate 全谱控制相机；侧载二进制可复用同款 socket 协议接入 lighttpd 暴露面。剩余溢出候选（风险低）：未抽查的 ~200 类型处理器、POST multipart 解析器、装机 psm 对拍（output/s5_rootfs2_ram.bin）。

---

## 2. 候选路线总表

状态说明：

- **P0 已验证可用**：已有真机证据。
- **P1 强候选，关键验证需用户协助**：证据充分，但缺最后一步实测。
- **P2 中等候选**：有代码/文档线索，缺可达性/利用链。
- **P3 弱候选**：可能只造成 crash/DoS，或需要复杂利用。
- **P4 高风险/最后手段**：拆机、刷机、硬件调试。

| ID | 路线 | 状态 | 已有证据 | 主要缺口 | 用户协助 | 风险 | 预期产出 |
|---|---|---|---|---|---|---|---|
| 1 | ~~psm 菜单溢出 → root~~ **重定性：psm 遥控 API（无溢出）** | **已判负（官方 V29 反编译）** | 0x4ef50=内部 XML 生成器输入三重受控不可远程达；CGI 全链边界审计 PASS（RE_PSM_CGI.md） | — | 无需（可见链无溢出） | — | 238 类型全量遥控 API：getstate/setstate 全谱控制+POST 上传；侧载二进制复用 socket 协议的接入面 |
| 2 | 官方更新包 + `program` flags=2 + 签名开关 | P2 | UPD 格式、flags 语义、签名开关、program RAM 明文 | 官方 program 精确明文/可重建 program、更新路径、版本门、其他分区加密 | SD 更新尝试 | 高：可能刷坏，单机 | 一次写入常驻 SD loader；最小 flash 修改 |
| 3 | CVE-2016-10229（dhcpcd MSG_PEEK） | P2 | 内核 3.18.18 未修补、dhcpcd MSG_PEEK 预条件 | 可靠触发、UAF 利用、提权链 | 正常模式 station Wi-Fi，发坏校验 UDP | 内核 crash/重启 | root；Linux 侧 SD 执行 |
| 4 | SD 长文件名溢出 | P3 | 旧仓库记录 360×240 字符 → boot loop | 可控覆盖、代码执行链 | 插卡重启 | 可能 boot loop，拔卡恢复 | 可能 RTOS 内存破坏；目前只是 DoS |
| 5 | LUT `.vlt`/`.cube` 解析器 | P3 | `AVIO_ReadLUTFile` @ `0x53e1be`、维度 clamp `0xfc0` | OOB 可控性、利用链 | 放恶意 LUT 到 SD 根目录 | 崩溃/拒绝 | 可能 crash；代码执行未证实 |
| 6 | `A:\koutei.dyc` face 解析 | P3 | loader @ `0x4f2b8c`/`0x4f2d54`，parser `0x540cf8` | 无函数指针/跳转，最多 OOB read | 放文件到 SD 根目录 | 低 | 可能信息泄露/崩溃；不是代码执行 |
| 7 | 服务 USB + focus hook RAM 执行 | P0 | 真机验证：`0x86370000` payload、`0x8647994C` hook | 不持久；不能直接 SD 侧载 | 服务模式 + 半按快门 | 低，RAM 可清 | 实验平台/注入器；可辅助其他路线 |
| 8 | postboot 更新 staging / USB 枚举 | P3 | `S5___`/`A:\EPROM` 表、更新字符串 | 更新时 USB 枚举、staging 地址 | 更新时保持 USB | 中 | 抓解密后数据/密钥 |
| 9 | Wi-Fi/PTP/BLE/HTTP 其他解析器 | P3 | 旧仓库攻击面、lighttpd 1.4.45、cam.fcgi | 具体漏洞/可达性 | 正常模式 Wi-Fi | 中 | 可能 root 或 crash |
| 10 | 硬件 UART/JTAG/OTP | P4 | DTB UART 地址、CoreSight 可行性 | 拆机、焊接、工具 | 拆机 | 最高 | 直接读 key/安全 RAM；确定性最高 |
| 11 | flash dump via RTOS payload（key 终局） | **P0 已完成** | NAND 读原语 `ll 0x86407618` 三轮实测 1152+ 页零错误；boot 链全图重建（loader1@0x0→真loader2@0x5800→image3@0x15800→program@0x80000，全明文、program 首字==RAM dump）；image3=建 MMU 表+装 program 的 boot 程序 | B@0x3B0000=分层记录区身份未定；0x200000..0x620000 描述符 src 区未 dump | 已完成主要取证；剩余区按需补 dump | 低（只读） | flash 明文实证+boot 链闭环；（后续 5 轮重扫已在槽 88 命中真 key，见路线 12 取消注） |
| 12 | ~~控制性触发真实更新流程抓 key 槽~~ | **已取消（2026-11-24：key 已恢复）** | slot88 服务模式 live 值 + 5 轮 AES → 41/41 全 PASS（VERIFIED_FACTS §0.1）；离线解密/伪造容器能力已到手，无需真机更新轮 | — | — | — | 已达成（离线取证即完成，无需更新轮） |


---

## 3. 每条路线的取证细节

### 3.1 路线 1（已判负并重定性）：psm CGI 全链审计结论

**终判依据（官方 V29 psm/cam_fcgi Ghidra 反编译，2026-11-24，全链文档 `notes/RE_PSM_CGI.md`）**

- 0x4ef50 系菜单 XML 内部生成器：id/选项表/value 三重受控（硬编码字符串+.data 常量+有界查表空串回退），HTTP 不可达；无界 sprintf/strcat 仅对内部状态工作。
- cam_fcgi 转发层边界 PASS：QUERY≤192B 源限、boundary≤71B、POST chunk 大小由 psm 控制。
- psm 解析器链边界 PASS：mode 24B / type 31B / value 128B 先写后查（唯一边角=值恰好 128B 时不补 NUL，但时钟类处理器有 `buf[0x7f]=0` 强制终止设计）。
- 类型处理器抽查 3/236 全安全：值→数值转换（0x7fffffff 失败哨兵）→定长 488B 消息→FUN_00044808 提交；无 sprintf/strcat 二次拼接。

**重定性后的价值**

1. psm=238 类型遥控 API（`analysis/psm_type_table.json` 全集），自定义客户端全谱 getstate/setstate。
2. 侧载用户二进制可复用 `/tmp/unix_sockstream_psm_cgi` 同款协议接入 lighttpd。
3. 剩余待查项（低优先）：未抽查类型处理器、POST multipart 解析器、装机 psm（`output/s5_rootfs2_ram.bin`）字节对拍。

**只读联调参考**

- 正常模式连 Wi-Fi/LAN 后，可先用只读接口验证协议：
  - `GET /cam.cgi?mode=getinfo&type=capability`
  - `GET /cam.cgi?mode=getinfo&type=allmenu`
  - `GET /cam.cgi?mode=getsetting&type=...`
- 仅在拍照/写卡空闲时测试，避免影响 SD 卡。

### 3.2 P2：官方更新包 + program flags=2

**已取证**

- UPD 48 分区、表项 flags、SHA-256、IV。
- `program` 安装版 RAM 明文（与官方 V29 表 SHA 不一致）。
- 签名开关 `0x8631801A`，但更新复位后会归零。
- `flags=2` 表示 plaintext；理论上可把 program 以明文放入包。

**待取证**

1. 官方 V29 的 program 精确明文（当前只有安装版，SHA 不同）。
2. 更新器是否接受 `program flags=2` + 明文，且只跳过该分区解密。
3. 版本门：包版本必须 > 机身 2.90；可改 2.99。
4. 其他分区仍需原密文；表 SHA/CRC/签名如何处理。
5. 最小修改：只改 program 一次，装入常驻 SD loader；boot 链不动。

**用户协助**

- 需要 SD 更新实测；风险高，必须最后做。

### 3.3 P2：CVE-2016-10229

**已取证**

- 内核 3.18.18，`udp.c` 未修补。
- `dhcpcd` 使用 `MSG_PEEK`，station 模式监听 68 端口。
- 无 KASLR/stack protector/SMEP/SMAP；root 后 `/dev/mem` 可读全部 RAM。

**待取证**

1. 相机正常模式连家用路由（station 模式）。
2. 发送坏校验和、超大 UDP 到 68 端口，确认 crash/no-crash。
3. 构造 UAF 利用；需要内核符号/对象布局。

**用户协助**

- 正常模式 Wi-Fi，提供相机 IP。
- 允许发测试 UDP；可能重启。

### 3.4 P3：SD 长文件名 / LUT / koutei.dyc

- 这三条都更像 crash/DoS，代码执行未证实。
- SD 长文件名可能导致 boot loop；测试时用单独 SD 卡，拔卡可恢复。
- LUT 放 SD 根目录，解析在 RTOS；需要 malformed `.vlt` 触发。
- `koutei.dyc` 只被当作 face 描述符解析，没有函数指针；优先级最低。

### 3.5 P0：服务 USB + focus hook

- 已验证 RAM payload 执行。
- 可作为“实验注入器”：写 payload、读内存、改声音表、画 OSD。
- 不持久；不能直接实现 SD 侧载，但可以辅助验证 psm/LUT/更新路径。

### 3.6 P4：硬件

- DTB 里有 UART：`0x7f050000`、`0x7f051000`、`0x7f052000`、`0x7f053000`、`0x7f054000`（PL011）。
- JTAG/CoreSight 可 dump 安全 RAM/OTP；需要拆机。
- 只有一台机，最后手段。

---

## 4. 建议的验证顺序（2026-11-27 更新）

> 历史注：路线 1（psm `0x4ef50`）已于 2026-11-24 经官方 V29 反编译判负并重定性为遥控 API（见 §1.5、`notes/RE_PSM_CGI.md`），旧版“psm 定向溢出/利用”顺序已作废。

### 第 1 优先：exFAT SD 侧载闭环（路线 7，P0 平台）

1. 复用已构建的 `output/exfat_load.bin`（1518 B）+ `output/LUMIX.BIN`（28 B），无需格式化已有 exFAT 卡。
2. 服务模式 push 后切正常模式半按快门触发，再用 `tools/s5_read_markers.py` 核对 `state=B0B0`、`result=0`、`size=28`、`+0xA0=0x5A5A5A5A`。
3. 闭环后可用 `output/exfat_load_sfx.bin` + `output/LUMIX_SFX.BIN` 验证音效表运行时替换。

### 第 2 优先：psm 遥控 API 只读探测（路线 1 重定性，低风险）

1. 相机正常模式连 Wi-Fi/LAN，确认相机 IP（如 `192.168.54.1` 或路由器分配地址）。
2. 发送只读请求验证 `cam.cgi` → `psm` 协议与 `analysis/psm_type_table.json` 中的 `type` 语义：
   - `GET /cam.cgi?mode=getinfo&type=capability`
   - `GET /cam.cgi?mode=getinfo&type=allmenu`
   - `GET /cam.cgi?mode=getsetting&type=...`
3. 作为功能增强/远程控制调用面记录响应。

### 备选路线（暂缓）

- 官方更新包 + `program flags=2`（路线 2，高风险）：仅在完全验证且有明确需求后评估，绝不盲刷单机。
- Linux / 文件解析器等其他候选（路线 3–6、9）：保留记录，低优先。
- 硬件 UART/JTAG（路线 10）：最后手段，暂不考虑拆机。

---

## 5. 离线可继续推进的工作

1. **QEMU `pvc03v` 仿真验证**（已完成首轮验收，见 `notes/QEMU.md`）：本地免碰真机即可迭代 RTOS/UI/硬件外设与 payload 行为。
2. **psm 遥控客户端**：基于 `analysis/psm_type_table.json`（238 项）与 `notes/RE_PSM_CGI.md` 编写只读/遥控脚本。
3. **exFAT 加载器与大二进制（scratch `0x8F000000`）**：离线迭代用户二进制工具链与音效/OSD demo。
4. **固件 V29 vs 装机版差异分析**：基于 `output/decrypted/` 与 `output/s5_*_ram.bin` 离线对比，不接触真机 flash。

---

## 6. 安全与回滚

- 不刷 flash；不拆机；不拉电池（除非明确要清 RAM 补丁）。
- 服务模式空闲 4–7 分钟会断电，触摸屏幕保持唤醒。
- RAM 实验异常后断电/拔电池重启即恢复干净状态。
- 测试 SD 文件时优先用备用卡，避免影响主照片卡。
- 每次只验证一条改动并记录结果。

---

## 7. 当前结论（2026-11-27）

- **主线 1（QEMU 端到端仿真）已验收**：官方 S5 固件已在本地 `pvc03v` 跑通完整 UI、菜单、回放与按键输入（`HANDOFF.md`、`notes/QEMU.md`）。
- **主线 2（零 flash SD 侧载）以路线 7 + exFAT 加载器为当前主路线**：MMU 平铺可执行、8 MiB scratch、AES 5 轮 key 与全套官方 V29 明文均已落地；仅待真机一轮 exFAT 卡实测闭环（`VERIFIED_FACTS.md` §9）。
- **路线 1（psm）已由“溢出候选”重定性为“238 项遥控 API 调用面”**；路线 11（NAND 只读 dump）已完成；路线 12（更新抓 key）因 key 已离线恢复而取消。
