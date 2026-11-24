# S5 固件解密研究工作记录

> 本文是**子文档**：记录固件解密/更新器/AES/ECDSA 的技术细节与实验。
>
> 项目总目标与 SD 侧载路线见 **`notes/PROJECT_GOAL_AND_PLAN.md`**；文档索引见 **`notes/INDEX.md`**。
>
> 目的：把当前进展、地址、代码路径、实验结论和待验证假设写入文档，避免上下文压缩导致细节丢失。
>
> 当前优先级（用户 2026-11-24）：**以最小固件改动实现 SD 卡侧载用户二进制；固件解密是支撑手段，不是最终目的。**
>
> 约束：只有一台 S5 主力机；不刷机、不拉电池（除非明确要清 RAM 补丁）；所有 Python 用容器内 `/opt/venv/bin/python`。相机当前在服务模式，健康。

---

## 1. 当前相机状态

- USB：`04da:2370`，High Speed（USB 2.0 端口/线；SuperSpeed 会导致服务端点复位）。
- 机身版本：`0x0290`（v2.90）。
- 签名开关：`0x8631801A = 0x0000`（开启验签）。
- focus hook：`0x8647994C = f0b591b00d460446`（原始，未挂钩）。
- SHA hook：`0x868C32FA = 2de9f04700f12009`（原始，未挂钩）。
- 可执行零洞中的旧 payload 仍在：
  - `0x86370000`：SHA trace payload（未挂钩）
  - `0x86372000`：focus setflag / OSD 测试 payload（未挂钩）
- 未发生 flash 写入；`output/S5___V299_badsha.bin` 仍是安全网（loader1 SHA 被故意改坏，验签必失败）。

---

## 2. 固件容器与已知哈希

官方 V29：

- `official_firmware/S5___V29.bin`
- 90,238,464 bytes
- SHA-256 `b2ec4aeec209693b874df8dfdf11fc85b38fa4675b44ec554b7a167f430827e1`
- UPD 头：`UPD\0` @0x000；512 字节块；model `MC801`；CRC32 @0x40（覆盖 `d[0x200:]`）。
- 48 个分区表项，stride 92；表基址 0x2DC；名字从 0x2EC 开始；表尾 0x142C；0x142C–0x1600 为 0 填充。
- 实际数据文件偏移 = `0x200 + tag32`，其中 `tag32` 是表项 `+0x1C`（相对表项基址）或 `entry+0x0C`（相对名字起点）。
- payload 基址 **0x1600**；文件大小 = 0x1600 + 所有分区大小之和。

关键分区（plaintext SHA 是容器表里记录的明文哈希）：

| 分区 | size | 文件偏移 | 明文 SHA-256 |
|---|---:|---:|---|
| loader1 | 0x1000 | 0x1600 | e009d688fb152a70d90fb4df88705b29f441e3dc50c57e4ea1fddf1a49c19d32 |
| loader2 | 0x9800 | 0x2600 | 4a925f2e019310a9a8f2029df652cc7a5e93be5fb8ee4b6b29c6c6d3805cea85 |
| loader3 | 0xC000 | 0xBE00 | 67d44d7c2bb2091b7a56ca5118345e0ee604e6b2c6c31769cd6de06ae752d838 |
| program | 0xFE7000 | 0x17E00 | fc496d62a91f6e9b1b84807183bb805bc546c9105d2938546b58a66ad9d132fe |
| music | 0x360000 | 0x1EA1600 | 5dcc34ae10f9d7be2150752d7fbf4e7bae58d585ea3b3eeff93e985cf557c723 |
| osdover | 0xA00000 | 0x2201600 | f0305598ea9cac9ba916e5a8a6d0c4f62aad590f181b1908937676743ac15ab8 |
| osddata | 0xA80000 | 0x2C01600 | 9581b1d535c8f3eb20f5f51d7d33c4c5e4106a3024c0ba7bf2b231a480e29f5b |
| zboot | 0x800 | 0x385D600 | 014dad699b15c269e9905ccfbffe1f73963bbef1301298ba230bb9cf8b34fd9f |
| dtb | 0x1000 | 0x385DE00 | f1a4d16edaadbda1940fa95994acd5d69a3e90f5c25daaa68c7151535df8e188 |
| zimage | 0x280000 | 0x385EE00 | 72b6633d7f20009c5067af6faa5549d52a581c4a55915695e616d666220f7ef0 |
| rootfs1 | 0x300000 | 0x3ADEE00 | 4a41552e007d5048e32c542899324935c762ae8583b818712cb78b028ba49bf0 |
| rootfs2 | 0xA00000 | 0x3DDEE00 | 4121e7d7503c68d108453ece3016553f5d1ec90cf7bcc79aaf5e3b4234147215 |

表项字段（相对名字起点 `entry`）：

```
+0x00 name[12]
+0x0C tag32 = 文件偏移 - 0x200
+0x10 size
+0x14 flash offset
+0x18 flags (bit0 = encrypted)
+0x1C SHA-256(plaintext)
+0x3C 16-byte field (public docs call it nonce/IV; see §5 for key/IV ambiguity)
```

---

## 3. 已经拿到的明文 / dump

### 3.1 官方 V29 全容器明文（2026-11-24 已全部恢复）

- **`output/decrypted/`：48 个表项全落地（41 加密 + 6 明文 + 1 空 storage），SHA-256 与官方签名表 47/47 全 PASS**（第三次独立全量验证）；`manifest.json` 记录每项 size/IV/SHA/加密标志。
- 解密配方：AES-128-CBC **5 轮**、key=`194364775255595d04e48de2b15e5c2c`（服务模式槽 0x88AB4E88 live 值）、IV=条目+0x3C、数据 off=0x200+tag32、n=size&~0xF；工具 `notes/repos/lumix-firmware-research/tools/panasonic_aes5.c`（HostCodec 用法见 tools/s5_5round_scan.py）。
- 首次可见区：官方 loader1/loader2 明文、官方 V29 program/rootfs1/2/zimage/dtb、全部协处理器固件（ipu/rc/nr/hm/hr 系列）、osddata/osdover。
- 历史保留明文（同物）：`music`=analysis/k32/music_v29_plain.bin（SHA 5dcc34ae…）、`loader3`=output/s5_loader3_ram.bin、zboot 装机明文=output/s5_boot_region_ram.bin[0x20000:0x20800]。

### 3.2 运行时 RAM dump（安装版本，不一定等于官方 V29）

- `output/s5_program_ram.bin`：物理 `0x86280000` 起 16 MiB。
  - SHA `1bcf6929d8f7008d45c2538d88e877bd327143f1a6460cd124128337ed95a1da`。
  - 前 0xFE7000 是 program 明文；SHA `4ac3d703...`，**不等于**官方表 `fc496d62...`，说明安装 build 与官方 V29 容器不是同一份。
- `output/s5_program_ram_after.bin`：一次更新尝试后的 dump；仅 ~4,954 字节运行时数据差异，代码区一致。
- `output/s5_postboot_ram.bin`：物理 `0x87267000` 起 0xD00000，覆盖 postboot1–5。
- `output/s5_rootfs1_ram.bin` / `output/s5_rootfs2_ram.bin`：squashfs 4.0 lzo，`hsqs`，但 SHA 与官方表不同（安装 build 较旧）。
- `output/s5_loader_region_ram.bin`：`0x80000000` 起 1 MiB，含 loader3、zboot、dtb 等。
- `output/s5_low_ram.bin`：`0x0C000000..0x0C300000`；无 AES key schedule。
- `output/s5_scratch_8m.bin`：`0x8F000000..0x8F800000`；无 AES key schedule/明文。

### 3.3 关键负结果

- `tools/aes_sched_scan.py` 在 program/postboot/loader3/low RAM/scratch 上扫描标准 AES-128/256 key schedule：**0 命中**。
- Lumix_Tool 的 `schedscan.py`（5 轮）也 **0 命中**。
- 官方 program 密文 XOR RAM program 明文 = 高熵 keystream；music/loader3/program 的 keystream 互不相同，无 nonce/key 复用。
- 直接读 flash `0x40000000` 等地址在服务模式下全 0；flash 不直接 CPU-mapped。

---

## 4. 更新/解密代码路径（program，虚拟地址）

> program 运行时基址：虚拟 `0x06280000`，物理 `0x86280000`。
> 文件偏移 = 虚拟地址 - `0x06280000`。
> 物理地址 = 虚拟地址 + `0x80000000`。

### 4.1 更新 worker 入口

- 虚拟 `0x068C6DFA`（物理 `0x868C6DFA`，文件 `0x646DFA`）。
- 第一条实际指令在 `0x646DFA`：`push.w {r0,r1,r4,r5,r6,r7,r8,sb,sl,fp,lr}`；`sub sp,#0x114`；`mov sb,r0`。
- `sb` = 更新上下文指针。
- `[sb+0x2C]` = `ctx`，整个固件在 RAM 中的缓冲区/上下文。
- `[sb+0x58]` = 文件对象；`[sb+0x34]` = 16 字节 IV 缓冲区；`[sb+0x64]` = 签名对象；`[sb+0x64]+0x58` = 64 字节签名。
- `[sb+0x69]`、`[sb+0x6A]`、`[sb+0xC]`、`[sb+0xD]` 是标志位（跳过初始化/反转字/等）。

### 4.2 文件对象字段

`r0 = [sb+0x58]`：

- `[r0+0x2C]` = hash 类型（2 或 3）
- `[r0+0x34]` = AES 类型（2 或 3）
- `[r0+0x3C]` = 文件大小（用于读入）
- 其他字段用于读文件、关闭等。

### 4.3 对象构造

在 `0x646E40` 附近：

- hash 类型 2 → `0x5D4F96`；类型 3 → `0x5D501E`。
  - 这两个构造的是 **SHA-256/MD5 类哈希对象**（0x5D4F7C 初始化 SHA 常量；0x5D5000 是另一种小对象）。
- AES 类型 2 → `0x5D509C`；类型 3 → `0x5D51DA`。
  - 这两个构造的是 **AES-CBC 对象**，分配 0x1A0 字节。

### 4.4 AES 对象布局

对象指针 `obj`（构造函数返回 allocation+8）：

```
+0x00  vtable 指针
+0x04  block size (0x10)
+0x08  block size (0x10)
+0x0C  0
+0x10  key bits (默认 0x10 = 128)
+0x14  CBC/AES 上下文
+0x12C AES round-key 上下文
+0x160 16 字节 IV 缓冲区
+0x170 16 字节 AES key 缓冲区
+0x190 mode
+0x194 IV-set flag
+0x195 key-set flag
```

vtable：

- 类型 2：`0x06F50404`
- 类型 3：`0x06F5042C`

vtable 方法（类型 2）：

```
+0x00 0x06855099  no-op/dtor
+0x04 0x068550CD  set mode (str r1,[obj+0x190])
+0x08 0x068550D5  set IV: copy 16 bytes to obj+0x160
+0x0C 0x068550ED  set key: copy keybits/8 bytes to obj+0x170
+0x10 0x06855107  set key bits
+0x14 0x06855113  get key bits
+0x18 0x06855117  encrypt (CBC)
+0x1C 0x06855153  reset/rekey (uses stored key/IV)
+0x20 0x0685518F  encrypt-with-output
+0x24 0x068551A5  decrypt-with-output / decrypt in place
+0x28 0x068551D7  no-op
+0x2C 0x0685520B  set mode
```

> **已确认（2026-11-24 反汇编）**：
> - `obj+0x160` = IV；vtable `+0x08`（`0x068550D4`）= **set IV**。
> - `obj+0x170` = AES key；vtable `+0x0C`（`0x068550EC`）= **set key**。
> - 解密方法 `0x06855152` 用 `obj+0x170` 做 AES key schedule（`0x068C05B2`），用 `obj+0x160` 做 CBC IV（`0x068C0762`）。
> - 更新初始化 `0x646E9C` / `0x646ED2` 用 `sb+0x34` 调 `+0x0C`，所以 **全局 AES key = `sb+0x34` 的 16 字节**。
> - `0x64710C` 用 `entry+0x3C` 调 `+0x08`，所以 **每分区 `entry+0x3C` 是 16 字节 IV**，不是 key。
> - 之前“`entry+0x3C` 是 key”的解密尝试全部失败，正是因为 key/IV 解释反了。

### 4.5 更新循环

关键代码：

- `0x646E9C` / `0x646ED2`：初始化 AES 对象时，用 `sb+0x34` 调 `+0x0C`（set key）——所以 **全局 AES key 来自 `sb+0x34`**。
- `0x64710C`：
  ```
  r0 = [fp]              ; AES vtable
  r1 = entry + 0x3C      ; 16-byte IV
  r2 = [r0 + 8]          ; method +8 = set IV
  r0 = fp
  blx r2
  ```
- `0x64711A`：调用 `+0x1C`（reset/rekey）。
- `0x64713C`：调用 `+0x24`（decrypt in place），参数 `r1 = ctx + entry.image_offset`，`r2 = min(0x40000, remaining)`。
- 循环按 0x40000 分块解密，然后对整个分区做 SHA-256，和 `entry+0x1C` 比较。
- `0x6470F4` 检查 `fp != 0`；`0x647100` 检查 `entry+0x18` 的 bit0（flags & 1 = encrypted）。

### 4.6 验签

- `0x647044`：`[sp+0xF8] = 1`。
- `0x647048`：读 `0x0631801A`（物理 `0x8631801A`）半字；等于 1 则跳过 ECDSA。
- 否则：
  - `0x64705A`：`N = [ctx+0xE8]`（分区数），长度 `0x4C + 92*N`，哈希缓冲区 `ctx+0xA0`。
  - `0x647070`：`bl 0x643384`（SHA-256 final/update）。
  - `0x647074`：`r0=[sb+0x64]`，`r1=[r0+0x58]`，复制 0x40 字节签名到 `sp+0xA8`。
  - `0x647082`：`r2=ctx+0x20`（公钥指针），`r1=sp+0x88`（hash），`r0=sp+0xA8`（signature），`bl 0x6408C6`（ECDSA verify wrapper）。
  - `0x6408C6` 调 `0x64A60E` 做 P-256 验签；返回 0 成功、1 失败。

### 4.7 AES 轮数勘误：容器解密实为 5 轮（2026-11-24 终判）

- **旧结论“标准 10/12/14 轮、不是 5 轮”已作废**：slot88 key + **5 轮** AES-CBC 解开全部 41 个加密条目（41/41 SHA 全 PASS，另全容器解密 47/47 复验）；标准 10 轮对同一 key/IV/密文零命中。STATUS.md 早期“5 轮”猜测反而正确。
- `0x640586`（keybits→10/12/14 轮选择器）属于 program 内的**标准 AES 实例**；容器更新器的 5 轮实现/轮数装配点尚未在静态反汇编中定位（开放问题——更新器 AES 对象构造 0x8685509C/0x868551DA 待细看）。
- **方法论铁律：AES key 验证必须 rounds∈{5,10} 双试**（GM1/GX9 同款 5 轮；见 notes/repos/lumix-firmware-research/docs/gx9-firmware-decryption.md 与 tools/panasonic_aes5.c）。
- S-box：虚拟 `0x06F50454`（文件 `0xCD0454`），与标准 AES S-box 完全一致。
- T-table 起点：虚拟 `0x06F50654`（文件 `0xCD0654`），`c66363a5...` 是 Te0。
- 另有 S-box 在文件 `0xCCF8C4`（虚拟 `0x06F4F8C4`），可能是 Wi-Fi/WPA 或其他模块的 AES，不是更新路径。
- 关键函数：
  - `0x64044A`：key expansion / 加密轮函数（使用 S-box + Rcon）
  - `0x6404D4`：CBC decrypt 主体
  - `0x6405B2`：CBC decrypt init（key + IV）
  - `0x640612`：CBC encrypt init
  - `0x640734` / `0x640762`：AES 分发表（encrypt/decrypt）
  - `0x6406FE`：单字节 S-box 替换
- （已作废）`0x640586` 的轮数选择曾被用来断言“不是 5 轮”——实测推翻，见本节开头勘误。

---

## 5. 已确认：全局 key + 每分区 IV

反汇编 `0x6855152`（AES 解密方法）和 `0x68C05B2`/`0x68C0612` 后，key/IV 语义已经确定：

- `0x68550D4`（vtable `+0x08`）把 16 字节复制到 `obj+0x160`。
- `0x68550EC`（vtable `+0x0C`）把 `keybits/8`（默认 16）字节复制到 `obj+0x170`。
- 解密方法 `0x6855152`：
  - 先拿 `obj+0x170` 作为 **AES key** 调用 `0x68C05B2`（decrypt key schedule）。
  - 再拿 `obj+0x160` 作为 **IV**，调用 `0x68C0762`（AES decrypt dispatch）。
- 因此：
  - `obj+0x160` = **IV**
  - `obj+0x170` = **key**
  - vtable `+0x08` = **set IV**
  - vtable `+0x0C` = **set key**
- 更新器初始化：
  - `0x68C6E9C`（类型 2）/ `0x68C6ED2`（类型 3）：`r1 = sb + 0x34`，调用 `+0x0C` = **set key**。
  - 所以 **AES key 是全局的，位于 `sb+0x34` 的 16 字节**，不在固件文件里。
  - `0x68C710C`：`r1 = entry + 0x3C`，调用 `+0x08` = **set IV**。
  - 所以 **每分区 `entry+0x3C` 是 16 字节 IV**，公开文档的“nonce/IV”说法正确。
- **🔑 终判（2026-11-24）：全局 key 已恢复** —— 运行时全局 key = 服务模式槽 `0x88AB4E88` live 值 `194364775255595d04e48de2b15e5c2c`（更新器经 `sb+0x34` memcpy 同源消费）；配 **5 轮 AES-CBC** 解开全部 41 个加密条目（41/41 SHA 全 PASS + 全容器 47/47 复验）。每分区 IV=`entry+0x3C` 确认无误。旧负结果双因：把 `entry+0x3C` 当 key（实为 IV）+ 用标准 10 轮验证（真 key 也判负，教训见 §4.7）。

### 5.1 🔑 5 轮 AES 破案配方（可重跑）

- **key**：`194364775255595d04e48de2b15e5c2c`（= 服务模式槽 0x88AB4E88 常驻 live 值；槽 98=32AC1ADB… 与槽 A8 对 V29 零覆盖，另有用途）。
- **算法**：AES-128-CBC **rounds=5**（松下缩轮实现，GM1/GX9 同款；前人工具 `notes/repos/lumix-firmware-research/tools/panasonic_aes5.c`，HostCodec 封装 `panasonic_buffer_key_check.py`）；IV=条目+0x3C；密文 file off=0x200+tag32；n=size&~0xF；终验 `SHA256(pt[:size])` 对照表内 SHA。
- **破案路径**：gx9-firmware-decryption.md 披露 5 轮语义 → `tools/s5_5round_scan.py`（HostCodec 库缓存 output/_s5codec）293 候选 × rounds{5,10} × {music,zboot} 双已知明文探针 → slot88 首块命中 → 全量 41/41 终验（两次独立）。
- **产出**：`output/decrypted/`（全 48 项明文 + manifest.json，47/47 SHA 复验）；`output/s5_5round_scan_result.json`（扫描记录）。
- **教训固化**：AES 验证必须 rounds∈{5,10} 双试——§3.3/§6.6 的旧“0 命中”负结果全部系 10 轮误验。

---

## 6. 已做实验与结果

### 6.1 更新尝试（安全网 badsha）

- 安装：
  - SHA trace hook `0x868C32FA` → `0x86370001`；payload 在 `0x86370000`。
  - focus setflag hook `0x8647994C` → `0x86372001`；payload 在 `0x86372000`。
- SD 放 `S5___V299_badsha.bin`（版本 2.99，loader1 SHA 首字节 e0→e1，CRC 重算；验签必失败）。
- 用户操作：热重启（不拉电池）→ 半按快门设置 flag → 菜单更新。
- 结果：进度条几乎走完 → 黑屏复位，无错误文字；普通关机 + PLAY+AF-ON 回到服务模式。
- 复位后：
  - focus hook 恢复原始
  - SHA hook 恢复原始
  - sig flag 回到 0
  - SHA meta count 0，没有 loader1 捕获
  - marker `0xCCCCCCCC`，readback `0x8F7F1004 = 1`（说明 setflag payload 确实执行过）
  - 机身版本仍 0x0290，未写 flash
- 结论：更新流程在真正 SHA 调用前发生了更深的重启/重载；program 里的软件 SHA hook 没有被调用。实际验签可能发生在重启后的新上下文，或由另一条路径/硬件完成。

### 6.2 低 RAM / scratch 取证

- `output/s5_low_ram.bin`：无 AES schedule、无 loader3/music/UPD/hsqs/d00dfeed 明文。
- `output/s5_scratch_8m.bin`：无 AES schedule、无明文、无高熵块（>7.0）。
- 更新全局 `0x0C11DA38` / `0x0C2110A4` 复位后基本为 0；旧指针 `0x0C16E99E` 等指向 0 区域，已失效。

### 6.3 Postboot5 调查（负结果）

- `0x87F4D32E` 是 WACM/upload 状态机，不是固件验签器。
- `FW_UPDATE_MODE` 字符串 `0x87F2D030` 属于 Netmw Wi-Fi 相机控制字符串表，不是 SD 更新路径。
- `StcWrapperFlashFace::read/write` 等只是 RTTI/debug 字符串；没有直接 vtable 指针，无法离线定位 `read`。
- 程序里 `0x06318000` 的 7 个字面量中，只有 `0x868C7048` 是签名开关读取；没有找到写 `+0x1A` 的代码。

---

## 6.4 key trace 实测：未捕获（2026-11-24）

- 安装 `0x868550EC`（AES set-key）hook，payload 在 `0x86370000`，日志 `0x8F7E0000`。
- 相机执行一次菜单更新（`S5___V299_badsha.bin`），进度条接近完成 → 黑屏复位 → 回到服务模式。
- 读回：`count: 0`，`no key capture`。hook 仍在，payload 仍在。
- 服务模式下读 `0x86318000..0x863180FF`：
  - `+0x1A` 签名开关 = 0
  - `+0x34` 起 16 字节 = 全 0
  - 结构里只有 `+0x00=1`、`+0x0A=4`、`+0x20=2` 等小值
- 结论：**SD 菜单更新在复位前没有调用 program 的 AES set-key 路径**；要么更新在复位后的新 program 实例中执行，要么使用 bootloader/硬件 AES。
- 因此当前 hook 方式无法拿到 `sb+0x34` 的 16 字节全局 key。

## 6.5 loader3 与 postboot 的新线索

- loader3（`output/s5_loader3_ram.bin`，0xC000）：
  - 0x0000–0xA000 是 boot/MMU/cache/多核启动代码，0xA000 后全 0。
  - 没有 AES S-box、Te0、SHA-256 K 常量、P-256 常量或 32 字节高熵常量。
  - 说明它不包含软件 AES 实现，可能调用硬件 crypto 引擎或只负责加载。
- postboot（`output/s5_postboot_ram.bin`）：
  - 在 postboot offset `0x62E5D4`（虚拟 `0x078955D4`）发现指针表，第一项 `0x0631C040` 指向 program 里的 `S5___` 字符串；后面跟着 `A:\EPROM00.txt`、`A:\EPROM10.txt`、`A:\EPROM20.txt`、`A:\FACT_UP.TXT`、`A:\FACT_UP.TXT` 等文件名。
  - 在 postboot offset `0x6B06D4`（虚拟 `0x079176D4`）也有 `0x0631C040`、`0x06300000`、`0x0001C080` 等字段，像是更新文件/缓冲区描述结构。
  - 这强烈说明 **SD 更新文件处理在 postboot 侧**，program 的 `0x68C6DFA` 可能只是另一条更新路径（例如 lens/网络更新），或者在复位后由 postboot 调用。
- program 的 `0x68C6DFA` 没有任何静态 32-bit 指针/直接 BL 调用；它可能通过消息分发表/函数指针表调用，静态搜索找不到。

## 6.6 只读 82 MiB AES key 扫描：0 命中（2026-11-24）【结论已勘误：10 轮误验】

- 新工具 `tools/s5_key_sweep.py`：用已知 `music` 明文/密文和 IV，测试每个 16 字节窗口作为 AES-128 key；只读，不写相机。
- 扫描范围：
  - `0x0C000000..0x0D000000`（低 RAM / 更新上下文）
  - `0x8E000000..0x8F000000`
  - `0x90000000..0x91000000`
  - `0x86000000..0x88000000`（program/postboot 及周边）
  - `0x80000000..0x80200000`（loader3/zboot/dtb）
- 共 82 MiB，约 254 KiB/s，331 秒；**0 个 AES-128 key 候选**。
- 另外离线测试了 UPD 前 0x10000 字节的所有 16/32 字节窗口、model/`panasonic`/`UPD\0`/分区名/表项的 SHA-256/MD5/SHA-1 派生 key：**0 命中**。
- **结论勘误（2026-11-24 终判）**：本扫描用**标准 10 轮** AES 验证 → “0 命中”与“key 不在这些区域”**均无效**（真 key=0x88AB4E88 槽值常驻可读 RAM，10 轮验证下必判负）。key 已由 5 轮重扫恢复（§5.1）。方法论：AES 负结果在未做 rounds∈{5,10} 双试前不得固化。

## 7. 下一步（2026-11-24 key 破案后更新）

key/解密线已收官（§5.1）；按优先级：

1. **SD 侧载闭环轮**（主线，等用户 FAT32 卡）：fat_load v6 + LUMIX.BIN，仪式与判定见 `repos/Lumix_Tool/docs/SD_TEST_RUNBOOK.md` v2.1；E002 已证机内卡为 exFAT。
2. **psm 联网轮**（P1，需用户）：正常模式 + Wi-Fi/LAN IP，先只读 getinfo/getstate；离线资料已备（`analysis/psm_type_table.json` 238 项 + getinfo 子类型字符串簇 VA 0x6ea40..0x6ebb0 引用机制未解）；解密后的 rootfs1/2/zimage（output/decrypted/）可交叉验证 psm/cam.fcgi。
3. （可选）解密产物深挖：官方 V29 vs 装机版 diff（program/rootfs/loader2）；B@0x3B0000 与 flash 0x200000..0x620000 补 dump（低优先）。

### 7.1 已结束的支线（保留结论，防重做）

- **program 侧 set-key/SHA hook 在 SD 菜单更新中不触发**（§6.4 实测）→ 菜单更新不走 program 更新器家族（0x868C6DFA/0x868C73D0/0x8686749E 全排除）；与“key 常驻槽、更新器直读”自洽。key_trace 工具（tools/s5_key_trace.py，hook 0x868550EC）保留备查。
- **vtable 语义已确认**（§5）：`+0x08`=set IV（obj+0x160）、`+0x0C`=set key（obj+0x170）。
- **离线已知明文验证已命中**（§5.1：slot88 + 5 轮；旧 7.3 用 10 轮标准 AES 扫导致漏判）。
- 复位后更新器阶段的静态假设已随装机 boot 链闭环退役（image3@0x15800 建 MMU+装 program；0x82300000=Linux 守护进程堆）。

---

## 8. 文件与工具清单

### 固件 / dump

- `official_firmware/S5___V29.bin`
- `output/s5_program_ram.bin`
- `output/s5_program_ram_after.bin`
- `output/s5_postboot_ram.bin`
- `output/s5_loader3_ram.bin`
- `output/s5_loader_region_ram.bin`
- `output/s5_rootfs1_ram.bin`
- `output/s5_rootfs2_ram.bin`
- `output/s5_low_ram.bin`
- `output/s5_scratch_8m.bin`
- `output/S5___V299_badsha.bin`（安全网，不可刷）
- `analysis/k32/music_v29_plain.bin`（官方 music 精确明文，SHA `5dcc34ae...`）
- `analysis/k32/music_v29_keystream.bin`（官方 music keystream，SHA `4e85fa62...`）
- **`output/decrypted/`（2026-11-24 新增：全 48 项官方 V29 分区明文 + manifest.json，47/47 SHA 复验；配方 §5.1）**

### 工具

- `tools/s5_service_usb.py`：服务 USB 客户端（read/write/dump/flag）。
- `tools/s5svc_linux.py`：Lumix_Tool 的 Linux 适配层。
- `tools/s5_status.py`：只读状态。
- `tools/s5_sha_trace.py`：SHA hook 安装/读日志。
- `tools/s5_focus_setflag.py`：focus hook 设置签名 flag。
- `tools/s5_focus_marker.py`：focus marker 测试。
- `tools/s5_focus_osd.py`：OSD 测试（已恢复）。
- `tools/aes_sched_scan.py`：AES key schedule 扫描。
- `tools/s5_5round_scan.py`：**5/10 轮 AES key 扫描（key 破案工具，slot88 命中）**。
- `tools/s5_read_markers.py`：fat_load 标记读取（侧载轮判定）。

### 关键地址速查

> 注意：本文中 `0x64xxxx`、`0x5Dxxxx` 等短地址多为**文件偏移**或函数内偏移；虚拟地址 = 文件偏移 + `0x06280000`，物理 = 虚拟 + `0x80000000`。更新器虚拟入口 `0x068C6DFA`，文件偏移 `0x646DFA`。

```
program 虚拟基址        0x06280000
program 物理基址        0x86280000
文件偏移 = 虚拟 - 0x06280000
物理 = 虚拟 + 0x80000000

更新 worker             0x068C6DFA / 0x868C6DFA / file 0x646DFA
签名开关                0x8631801A (halfword)
机身版本                0x863B0000, 0x863181E2
全局 AES key 源         sb + 0x34（运行时；更新时抓取）
每分区 IV               entry + 0x3C（官方 music IV = 32cf8c97d1b5cf482a10bce227f8ef70）
AES set-IV 方法         0x868550D4 / 虚拟 0x068550D4（写 obj+0x160）
AES set-key 方法        0x868550EC / 虚拟 0x068550EC（写 obj+0x170）
AES decrypt 方法        0x868551A4 / 虚拟 0x068551A4
AES S-box               0x06F50454 / file 0xCD0454
AES Te0                 0x06F50654 / file 0xCD0654
AES key expansion       0x068C044A / file 0x64044A
AES CBC key schedule    0x068C05B2 / file 0x6405B2
AES CBC encrypt sched   0x068C0612 / file 0x640612
ECDSA verify wrapper    0x068C08C6 / file 0x6408C6
SHA compress            0x068C32FA / file 0x6432FA
```

---

## 9. 重要结论 / 风险（2026-11-24 终判版）

1. **V29 全容器明文已恢复**：`output/decrypted/` 48 项全落地（41 加密+6 明文+1 空），SHA 47/47 全 PASS；key/配方见 §5.1。
2. **容器 AES = 5 轮 AES-128-CBC**（非标准 10 轮；§4.7 勘误）；key=服务模式槽 0x88AB4E88 常驻值 `194364775255595d04e48de2b15e5c2c`。
3. **每分区 16 字节字段已确认是 IV**（entry+0x3C）；全局 key 更新器侧经 `sb+0x34`（memcpy 自 0x88AB4E88）。
4. SD 菜单更新不走 program 侧更新器家族（set-key/SHA hook 均未触发，§6.4）；program 侧完整更新器 0x8686749E 尊重 0x8631801A（跳签+同时跳全部分区 SHA）——O3 主动调用路线依据。
5. **更新流程会在 SHA hook 之前复位/重载**；刷写类实验保持“实验内容=官方字节”安全网原则（badsha 包不可刷）。
6. 相机只有一台；所有写操作必须可恢复。当前未刷机，签名开关为 0，hook 均已恢复原始。

---

## 10. “000” 澄清（2026-11-24）

- 用户确认：`third_part_information` 里的 “000” **只是微信图片的缩略图**，不是工程模式代码、密码或入口。
- 那张缩略图对应的正文就是已知的一行：`S5 机身更新验签的开关，有且只有一个：[0x86318000 + 0x1a] 这个 halfword，从 0 改成 1 即可跳过验签。`
- 因此工程模式线索不能从 “000” 推出；`A:\koutei.dyc` / `koutei_kao.bin` 仍是独立线索，但需要实际的工程模式入口步骤或菜单信息才能继续。
- 用户进一步确认（2026-11-24）：**工程模式应该只是服务模式的另一种叫法**。因此没有独立的“工程模式入口”；我们已经在服务模式中，当前能力就是服务 USB + RAM 读写 + focus hook 代码执行。
- `A:\koutei.dyc` 仍可能是服务模式下的 face/OSD 覆盖文件，但不构成新的解密入口。
