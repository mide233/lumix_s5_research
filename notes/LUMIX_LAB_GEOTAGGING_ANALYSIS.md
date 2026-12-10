# LUMIX Lab Android App (v3.1.0) 分析环境与「地理标记 (Geotagging)」全栈逆向手册

> **研究目标**：在 `/work` 研究仓库建立可复现、零污染的 LUMIX Lab Android APK 逆向环境，并完整逆向 **LUMIX Lab v3.1.0「地理标记 (Geotagging)」**（手机端 BLE + USB-C PTP 双通道）与 **Panasonic LUMIX DC-S5 V2.90 官方固件原生 RTOS GPS / EXIF 管线**，为正式仓库 `playground/Luminol` (`lumixlab.s5p`) 实现原生 JPEG/RW2/视频地理标记提供字节级规格。
> **分析对象（本地只读归档，已 `.gitignore`）**：
> - Android APK：`output/lumix_lab/Panasonic_LUMIX_Lab_3.1.0.apk`（`377 MiB`，SHA-256 `262335c3032c82fc...`，JADX `1.5.7` 导出 `13,496` `.java` + `10,311` 资源）
> - 相机固件：`output/decrypted/{program,postboot1,postboot3,postboot5}.bin`（DC-S5 `MC801` V2.90）
> **证据标注**：`[APK反编译]`（JADX 源码实证）、`[固件反汇编]`（ARMv7 Thumb-2 反汇编实证）、`[待真机验证]`（需上真机实测确认的边界）。

---

## 1. 可复现 Android 逆向分析环境

### 1.1 一键搭建命令

```sh
# 默认自动导入 /tmp/Panasonic_LUMIX_Lab_3.1.0.apk（或复用 output/lumix_lab/ 已有 APK）
make lab-setup

# 或手动指定 APK / 强制重建
bash tools_re/setup_lumix_lab_env.sh --apk /path/to/Panasonic_LUMIX_Lab_3.1.0.apk --force
```

### 1.2 目录布局与仓库卫生约定

| 路径 | 入库状态 | 说明 |
|---|---|---|
| `tools_re/setup_lumix_lab_env.sh` | **入库** | 一键下载/校验最新 JADX、归档 APK、解包 DEX/JNI、导出 `libllc.so` 符号与反汇编、执行全量 JADX 反编译 |
| `tools_re/jadx/` & `tools_re/jadx.zip` | `.gitignore` | JADX `1.5.7` 工具链（基于容器自带 OpenJDK 25） |
| `output/lumix_lab/Panasonic_LUMIX_Lab_3.1.0.apk` | `.gitignore` | APK 归档原件（从 `/tmp` 持久化保存，含 `apk.sha256`） |
| `output/lumix_lab/jadx_src/{sources,resources}/` | `.gitignore` | **不启用 `--deobf`**，严格保留原始 R8/ProGuard 类名（`H5/j.java`、`H5/d.java`、`p281z5/C2538k2.java`、`A6/r.java` 等），与 `playground/Luminol/plugins/lumixlab*` 既有代码注释 1:1 对齐 |
| `output/lumix_lab/unpacked/` & `native/` | `.gitignore` | 原始 `classes*.dex`、`libllc.so` (`armeabi-v7a` / `arm64-v8a`) 的 `readelf -Ws` 符号表、`strings` 与 ARMv7 反汇编 |

> **搜索提示**：因 `output/` 在 `.gitignore` 中，使用 `rg` 检索反编译源码时务必加 `--no-ignore`：
> `rg --no-ignore -n "GPS_INFORMATION|565b4253" output/lumix_lab/jadx_src/sources/`

---

## 2. LUMIX Lab v3.1.0「地理标记」总体架构 `[APK反编译]`

### 2.1 双通道传输矩阵（零 HTTPS 接口）

实证检查 `p084h6/`（Retrofit HTTPS 接口定义）与 `libllc.so`（仅用于 HEIF/相框 EXIF 渲染）：**LUMIX Lab 的地理标记完全不走 Wi-Fi HTTPS，也不走原生 `.so`**，100% 由 Java/Kotlin 通过以下双通道承载：

| 传输通道 | 触发条件 (`C0643o.f8338s`) | 开关控制 | 坐标上报 | 相机主动拉取/通知 |
|---|---|---|---|---|
| **BLE GATT (Route C)** | `f8338s == false` 且 `f8328i == BLE_STATE_CONNECTED` | 手机写 `GPS_ACTION_START_CMD` (`c289b6a4-...`)：`{0x01}` 开 / `{0x02}` 关 | 手机写 `GPS_INFORMATION` (`565b4253-...`)：**16 B LE**（Write No Response） | 相机发 `GPS_ACTION_NOTIFICATION` (`437e6512-...`)：`{0x01}` 开 / `{0x02}` 关 / `{0x03}` 请求立即刷新 |
| **USB-C PTP (Route B)** | `f8338s == true`（PTP 已连接） | 手机发 `LumixSetSetupInfo (0x940B)` / `LumixGetSetupInfo (0x940A)`，属性 `LocationInformationSetting (0x0800001C)` | 手机发 `LumixSendGPSData (0x9411)`，数据为 **30 B LE** (`GpsChangeNotification 0x01000021`) | 相机发 `SetupInfoChanged` 事件（`w.All`），手机回查 `0x0800001C` |

### 2.2 UI 入口与机型可见性门控

- **UI 控件**：`CameraFragment` 底部相机设置弹窗（`com/panasonic/jp/lumixlab/widget/A.java:174-215`）：
  - `R.id.btn_auto_time_sync_on_off`（自动时钟同步）与 `R.id.btn_gps_sync_on_off`（地理标记，中文串 `cam_lbl_location_title`）。
  - 仅在 `C0643o.f8338s == true`（USB-C PTP）或 `f8328i == BLE_STATE_CONNECTED`（BLE 已连）时 `setEnabled(true)`。
  - **机型过滤**（`widget/A.java:198`）：仅当 `J0.a((byte) 11)` 匹配机型名时才隐藏 `R.id.rl_gps`。`J0.java` 机型表仅有 `1..10`（`1="DC-S9"`、`2="DC-GH7"`、`3="DC-S5M2"` 等），故 **Luminol 伪装的 `"DC-S9"` 始终显示「地理标记」开关**。
- **开关事件分发**（`p281z5/C2536k0.java:95-114`）：
  - BLE 模式：仅向 `GPS_ACTION_START_CMD` (`H5/j.f7003l`) 写入 `{0x01}` 或 `{0x02}`；**UI 开关状态与定位采集的真正切换由相机回推的 `GPS_ACTION_NOTIFICATION` 驱动**！
  - USB-C 模式：异步发 `A6/r.C(true, checked)`（`LumixSetSetupInfo 0x940B`），收到 `C.OK` 后由 `RunnableC2556m0` → `T0` 喂入与 BLE 相同的 `C2538k2.m(byte[]{1|2})` 状态机。
- **后台保活**（`LlcApplication.java:655-680` + `service/LocationForegroundService.java`）：
  - App 切入后台且满足 `GPS_ON && BLE_STATE_CONNECTED && C1410v.d1()`（系统定位开 + 前台定位权限 + `ACCESS_BACKGROUND_LOCATION`）时，启动前台通知服务 `LocationForegroundService`（channel `"llc_channel_location"`，notification ID `201`），保证锁屏/后台持续向相机发送 BLE 坐标；回到前台或断连时停止服务。

---

## 3. BLE GATT 地理标记协议详解 `[APK反编译]`

主服务 UUID：`1fe71b85-8344-4e6a-bf1a-ac7acdb3f8af`（`H5/a.java`、`H5/d.java`、`H5/j.java`）。

### 3.1 相关 GATT 特征表

| 特征名称 (`H5/a.java`) | UUID | 属性 / Android WriteType | `H5/j` 字段 | 方向与语义 |
|---|---|---|---|---|
| `GPS_ACTION_START_CMD` | `c289b6a4-b9ee-49ab-ab06-7099bb5edaa8` | Write No Resp (`type=1`) | `f7003l` | Phone → Camera：`{0x01}` 请求开启地理标记；`{0x02}` 请求关闭 |
| `GPS_ACTION_NOTIFICATION` | `437e6512-321a-4a94-9281-fab1bff49a91` | Notify (CCCD) | — | Camera → Phone：`{0x01}` 已开启（开始推送）；`{0x02}` 已关闭（停止定位）；`{0x03}` 请求立即刷新一次坐标 |
| `GPS_INFORMATION` | `565b4253-8bac-46ae-8c5d-ec6f94fc8714` | Write No Resp (`type=1`) | `f7001k` | Phone → Camera：**16 字节小端定位载荷**（见 §3.2） |
| *(伴随)* `TIME_INFORMATION` | `39a02c41-c6e3-4b73-a3ea-537f23f0085a` | Write No Resp (`type=1`) | `f7005m` | Phone → Camera：10 字节 UTC BCD 时间 + 时区偏移 + 夏令时（见 §3.5） |
| *(伴随)* `TIME_ACTION_NOTIFICATION` | `289270d6-c07d-46de-bf70-70f5120234d1` | Notify (CCCD) | — | Camera → Phone：时钟同步完成回执（仅打埋点 `SettingClockSyncComplete`） |

### 3.2 `GPS_INFORMATION` 16 字节二进制格式 (`p281z5/C2538k2.java:461-503`)

**严格 16 字节 Little-Endian，未做 `INITIAL_INFORM` 异或加扰（明文传输）**：

| 偏移 | 长度 | C 类型 | 字段 | 精确编码规则 (`C2538k2.s(Location)`) |
|---:|---:|---|---|---|
| `+0x00` | 4 | `uint32_t` (LE) | `gps_epoch_sec` | `(uint32_t)((location.getTime() / 1000) - 315964800)` — **GPS 纪元秒**（自 `1980-01-06 00:00:00 UTC` 起算；`315964800` 为 `1980-01-06` 相对 Unix `1970-01-01` 的秒差） |
| `+0x04` | 4 | `int32_t` (LE) | `lat_1e7` | `(int32_t)(location.getLatitude() * 1e7)` — 有符号纬度，正为北纬 `'N'`、负为南纬 `'S'`（例：`35.6812362°N` → `356812362`） |
| `+0x08` | 4 | `int32_t` (LE) | `lon_1e7` | `(int32_t)(location.getLongitude() * 1e7)` — 有符号经度，正为东经 `'E'`、负为西经 `'W'` |
| `+0x0C` | 2 | `int16_t` (LE) | `altitude_m` | `(int16_t)location.getAltitude()` — 有符号海拔（单位：米） |
| `+0x0E` | 1 | `uint8_t` | `status` | 固定写入 `0x41`（ASCII `'A'` = NMEA Active/Valid） |
| `+0x0F` | 1 | `uint8_t` | `pad` | 固定写入 `0x00`（同时充当 C 字符串终止符） |

> **关键陷阱 — `(0.0, 0.0)` 兜底包**：当手机关闭定位服务、缺失定位权限或 `LocationManager.getLastKnownLocation()` 为空时，`C2538k2.s(null)`（行 463-471）会构造一个 **`lat=0, lon=0, alt=0, status='A'`** 的全零坐标包发给相机（同时在 BLE 权限缺失分支 `C2538k2.K()`/`I()` 会向相机发 `GPS_ACTION_START_CMD = {0x02}` 主动关停）。相机端实现时**建议过滤 `lat == 0 && lon == 0`**（除非明确允许大西洋零点），避免把无效 `(0°, 0°)` 写入真实照片 EXIF！

### 3.3 通知状态机与连接期 5 秒延迟 (`A1.java` / `C1.java` / `D1.java`)

1. **连接初始化期间的延迟执行**：
   - BLE 刚连上、正在顺序读取相机信息期间，`C2538k2.f31584d == false`。此时若相机提前发来 `GPS_ACTION_NOTIFICATION`，`C2538k2.m(byte[])` 仅将其缓存在 `this.f31583c = new A1(this, bArr)`，并不立即执行。
   - 待基础特征全部读完进入 `D1.run()` 后，启动 `C1`：若 `f31583c != null`，先 `Thread.sleep(5000L)` 再置 `f31584d = true` 并执行 `f31583c.run()`；若为 `null`，立即置 `f31584d = true`。
   - **工程意义**：相机若已开启地理标记，可在手机完成 CCCD 订阅（或重连）后主动推送 `GPS_ACTION_NOTIFICATION = {0x01}`，App 会自动同步 UI 开关为 ON 并在握手完 +5 s 后恢复推送坐标。
2. **三条通知字节语义 (`A1.java:42-84`)**：
   - `0x01` (**ON**)：清空 `c0643o.f8317F`，置 `c0643o.f8318G = GPS_ON`，刷新 UI 开关，调用 `E(1, isUsb)` 启动定位采集与定时调度器。
   - `0x02` (**OFF**)：调用 `G()` 停止定位监听与定时器，清空 `f8317F`，置 `c0643o.f8318G = GPS_OFF`，刷新 UI 开关。
   - `0x03` (**UPDATE / REFRESH**)：仅在当前已是 `GPS_ON` 时调用 `E(3, isUsb)` 重新拉取；若在无新 fix 时触发回退，`L(3, null, ...)` 会优先重发上次缓存的 `c0643o.f8317F`。

### 3.4 手机端定位采集、提供者切换与 120 秒心跳 (`RunnableC2557m1` / `C2547l1` / `RunnableC2457c1`)

- **实时监听** (`RunnableC2557m1.java:37`)：调用 `LocationManager.requestLocationUpdates(provider, 0L, 10.0f, C2547l1)`（优先 `"gps"`，不可用退回 `"network"`；位移 `>= 10 m` 即回调 `onLocationChanged`，立即调用 `C2538k2.L()` 写 `GPS_INFORMATION` 并刷新最后发送时间戳 `f31578N`）。
- **周期调度器** (`C2538k2.java:686, 808, 839`)：`scheduleAtFixedRate(RunnableC2457c1, initialDelay=5000ms, period=25000ms)`：
  - 若首包 5 秒内尚未拿到 `onLocationChanged` (`f31580P == true`)：立即用 `getLastKnownLocation()` 兜底发送首包并置 `f31580P = false`。
  - 若已拿到 `"network"` 定位：下一周期尝试切回 `"gps"` 获取更高精度。
  - 若持续 25 秒无定位且未超 120 秒：在 `"gps"` 与 `"network"` 间交替重试。
  - **120 秒保活心跳 (`RunnableC2457c1.java:45, 67`)**：只要距离上次发送 `epochMilli - f31578N >= 120000` (2 分钟)，即使相机静止未移动 10 m，也会强制重发一次当前/最后已知坐标 — **严格对齐 DC-S5 固件内部 120,000 ms GPS 过期定时器（见 §5.2）**！
- **断连清理** (`C2626t1.java:42`)：BLE 断开时调用 `G()` 立即注销 `LocationListener` 与 `ScheduledExecutorService`（但保留 `f8318G` 状态供界面/重连使用）。

### 3.5 伴随特征：`TIME_INFORMATION` 10 字节格式 (`C2538k2.java:421-459`)

当用户在同弹窗打开「自动时钟同步」时，手机向 `TIME_INFORMATION` (`39a02c41-...`) 写入 **10 字节**：
- `[0..1]`：UTC 4 位十进制年份按 2 字节 BCD 小端交换（`C1410v.b("2026") → "2620"` → `{0x26, 0x20}`）
- `[2..6]`：UTC `month(1..12)`, `day`, `hour(0..23)`, `minute`, `second` 各 1 字节 BCD（如 `18` → `0x18`）
- `[7..8]`：本地时区 `rawOffset / 60000`（分钟）4 位十进制 BCD 字节交换（如东八区 `+480` → `"0480"` → `{0x80, 0x04}`）
- `[9]`：夏令时标志（`0x00` 或 `0x01`）

---

## 4. USB-C PTP 地理标记协议详解 `[APK反编译]`

除 BLE 外，LUMIX Lab 在 USB-C PTP 模式下也完整支持地理标记（`p183q6/A.java`, `p183q6/w.java`, `p183q6/i.java`, `A6/r.java`, `p205s6/{I,u0}.java`）：

### 4.1 开关读写 (`0x940A` / `0x940B` + `0x0800001C`)

1. **查询开关 (`LumixGetSetupInfo`, Opcode `0x940A`, `A6/r.C(false, false)`)**：
   - Command Param1 = `0x0800001C` (`LocationInformationSetting`, `134217756`)。
   - Data-IN（10 字节 LE，见 `p205s6/I.java`）：`u32 propId (0x0800001C)` + `u32 len (2)` + `u16 value`（`0=OFF`, `1=ON`）。
   - App 在 USB-C 建链完成（`C2538k2.v()` → `p095i6/b.java`）以及收到相机 `SetupInfoChanged` 事件（`MainActivity.E()` → `p062f5/P0.java:193`）时自动查询。
2. **设置开关 (`LumixSetSetupInfo`, Opcode `0x940B`, `A6/r.C(true, enabled)`)**：
   - Command Param1 = `0x0800001C`。
   - Data-OUT（10 字节 LE）：`u32 0x0800001C` + `u32 2` + `u16 (enabled ? 1 : 0)`。
   - 返回 `PTP_OK (0x2001)` 后，App 立即经 `T0` 调用 `C2538k2.m({1})` 或 `C2538k2.m({2})` 启停坐标推送。

### 4.2 坐标上传 (`LumixSendGPSData`, Opcode `0x9411`, `A6/r.g0` + `p205s6/u0.java`)

- Command Opcode = **`0x9411`** (`-27631`)，Param1 = **`0x01000021`** (`GpsChangeNotification`, `16777249`)。
- Data-OUT = **30 字节 Little-Endian**（`u0.java:46-61`）：

| 偏移 | 长度 | 类型 | 字段 / 固定值 |
|---:|---:|---|---|
| `+0x00` | 4 | `uint32_t` | `0x01000021` (`GpsChangeNotification`) |
| `+0x04` | 4 | `uint32_t` | `22`（后续有效载荷字节数） |
| `+0x08` | 2 | `uint16_t` | `0x0100`（协议版本 `256`） |
| `+0x0A` | 2 | `uint16_t` | `0x0000` |
| `+0x0C` | 4 | `uint32_t` | `gps_epoch_sec`（自 `1980-01-06 00:00:00 UTC` 起算） |
| `+0x10` | 4 | `int32_t` | `lat_1e7`（`lat_deg * 1e7`） |
| `+0x14` | 4 | `int32_t` | `lon_1e7`（`lon_deg * 1e7`） |
| `+0x18` | 2 | `int16_t` | `altitude_m`（米） |
| `+0x1A` | 2 | `uint16_t` | `status`：`0x0041` (`'A'`) = `"gps"`；`0x0034` (`'4'`) = `"network"`；`0x0056` (`'V'`) = 其他/无效 |
| `+0x1C` | 2 | `uint16_t` | `0x0000` |

> **注意**：`u0` 的 `+0x0C..+0x1A` 字节布局与 BLE 16 字节包完全一致，仅 `status` 在 `"network"` 定位时为 `'4'` (`0x34`)！若将 PTP `0x9411` 包喂给 DC-S5 原生 `0x066F0D72`（该函数仅认 `status == 'A'`，见 §5.1），需将 `'4'` 归一化为 `'A'`！

---

## 5. DC-S5 V2.90 原生固件 RTOS GPS / EXIF 管线实证 `[固件反汇编]`

DC-S5 (`MC801`, V2.90) 原厂固件（`program.bin`）**完整内置了 BLE 位置记录（Location Logging）与原生 EXIF GPS IFD 写入管线**，且其底层 16 字节二进制格式与 LUMIX Lab v3.1.0 的 `GPS_INFORMATION` **100% 逐字节同源**！

### 5.1 关键函数与数据结构总表 (`program.bin`)

| 地址 (VA) | 符号 / 职责 | 签名 / 布局 | 证据与行为摘要 `[固件反汇编]` |
|---|---|---|---|
| **`0x066F0D72`** | `s5_gps_apply_16b_packet` | `int fn(const uint8_t pkt[16])`（Thumb 调用地址 `0x066F0D73`） | **一站式原生入口**：① 调用 `0x066F0C58(gps432, pkt)` 转换 16 B 包（传 `NULL` 则清零失效）；② 写 `*(u8*)0x08CC1E7E = valid`；③ 调 `0x0683291C()` 刷新 OSD 图标；④ 调 `0x066F0F6C → 0x0679740E` 原子发布到 EXIF 双缓冲。返回 `1=成功, 0=失败`。 |
| **`0x066F0C58`** | `s5_gps_decode_16b_to_432b` | `void fn(uint8_t out[0x1B0], const uint8_t in[16])` | 清零 432 B；若 `in == NULL` 直接返回 `out->valid = 0`；否则将 `in[4..7]`/`in[8..11]`（`×1e7`）拆分为 `'N'/'S'`/`'E'/'W'` + `(deg, min, sec, centisec)`；将 `in[0..3]` 加 `0x00069780`（`432,000 s = 5 天`，把 `1980-01-06` GPS 纪元对齐到 `1980-01-01`）交 `0x06795D3A` 转年月日时分秒存入 `out[+0x24..+0x2A]`；**仅当 `in[14] == 0x41 ('A')` 时置 `out->valid = 1`**；将 `int16 in[12..13]` 转为 `double` 存 `out[+0x48]`。 |
| **`0x067973EC`** | `s5_gps_exif_buf_init` | `void fn(void)` | 首次调用时清零 `0x08D0B800`（`0xB20` B）并初始化控制块 `0x08AA78B0`。 |
| **`0x0679740E`** | `s5_gps_exif_publish` | `int fn(const void *gps432)`（跳板 `0x066F0F6C`） | 无锁双缓冲写入：选择空闲槽 `slot ∈ {0, 1}`，调 `0x067ADFF0(1, gps432, &buf[slot])`，再原子更新 `*(u32*)(0x08AA78B0 + 8) = slot`。 |
| **`0x06797446`** | `s5_gps_exif_snapshot` | `int fn(int enable, void *out1424)`（跳板 `0x066F0F70` ← `0x0653BFEE`） | 拍摄落盘时读取：标记 `reader_idx = active_idx`，拷贝 1,424 B (`0x590`) 到 `out1424`；若 `enable == 0` 则把 `out1424[+0]` 与 `out1424[+0x358]` 清零。 |
| **`0x067ADFF0`** | `s5_gps_build_exif_1424b` | `int fn(int en, const void *gps432, void *out1424)` | 生成 1,424 B 原生 EXIF GPS 数据块（详细字段见 §5.3）。 |
| **`0x0683291C`** | `s5_osd_notify_gps_redraw` | `void fn(void)` | 检查 Live View 与屏态标志后触发 OSD 状态图标重绘。 |
| **`0x06706E6C`** | `Netmw_bt_write_gps_info` | 原厂 BT GATT 写回调 | 打印 `"Gps Information: Time:%d, Latitude:%d, Longitude:%d, Altitude:%d, Status:%s"`，将 `r4+0x20..0x2F` 的 16 B 打包为消息 `#94 (0x5E)` 经 `0x07311CC4 → postboot5:0x07F1D704` 投递至上层。 |
| **`0x06778F26`** | 原厂 BLE GPS 接收处理 | 回调体 | 校验 `(*(u32*)0x08CC5F00 & 0x22) == 0x22`（BT ON + Location Logging ON），读 16 B 包调 `0x066F0D72(&pkt)`，并启动 **Timer `#39 (0x27)` = `120,000 ms`**（超时回调 `0x06778F21` 调 `0x066F0D72(NULL)` 清除过期坐标）。 |

### 5.2 关键 RAM 地址与标志位

| RAM 地址 | 类型 | 含义 `[固件反汇编]` |
|---|---|---|
| **`0x08CC1E7E`** (`0x08CC1DA0 + 0xDE`) | `uint8_t` | 实时 GPS 有效标志（`0x066F0D72` 自动写入：`1=有效, 0=无效`） |
| **`0x08AA78B0`** | `struct { u8 init; u32 reader; u32 active; }` | EXIF GPS 双缓冲控制块（`0x067973EC/40E/446` 管理） |
| **`0x08D0B800`** | `uint8_t[2][0x590]` (2,848 B) | EXIF GPS 双缓冲本体（每槽 1,424 B `ExifGpsOut`） |
| **`0x08CC5F00`** (`0x08CC5DA0 + 0x160`) | `uint32_t` | 原厂蓝牙菜单开关位图：bit 1 (`0x02`) = Bluetooth ON、**bit 5 (`0x20`) = Location Logging ON**、bit 6 (`0x40`) = Auto Clock Set ON |
| **`0x08AA6CC5`** (`0x08AA6CB4 + 17`) | `uint8_t` | 原厂 BT 链路激活标志（`0x06685E1E` 读取，`0x06685E24` 与 `0x08CC5DA0+0x1AC` 联合用于 OSD 图标状态） |
| **`0x090C95B5`** (`0x090C9408 + 0x1AD`) | `uint8_t` | 主拍摄元数据镜像 `+0x1AD`；被 5 处 `0x0653BFEE` 调用点中的 4 处（`0x065B7C08`、`0x0674156A`、`0x067526B6`、`0x06759AC6`）用作 `enable` 门控（另 1 处 `0x066D06DA` 硬编码 `enable=1`）`[待真机验证]` |

### 5.3 原生 EXIF GPS IFD 产出字段与重要发现 (`0x067ADFF0`)

`0x067ADFF0` 严格生成以下标准 EXIF GPS 字段（存入 1,424 B 块的对应偏移）：

- `+0x000` / `+0x358`：`valid` (`u32`, `1` 或 `0`)
- `+0x35C..+0x373`：`GPSLatitude`（3 × Rational：`deg/1`, `min/1`, `(sec*100 + cs)/100`，见 `0x067AE0FE`）
- `+0x374`：`GPSLatitudeRef` (`'N'` / `'S'`, NUL 结尾)
- `+0x378..+0x38F`：`GPSLongitude`（3 × Rational）
- `+0x390`：`GPSLongitudeRef` (`'E'` / `'W'`, NUL 结尾)
- `+0x49E`：`GPSDateStamp` (`"%04d:%02d:%02d"`, UTC)
- `+0x4AC..+0x4C3`：`GPSTimeStamp`（3 × Rational：`H/1`, `M/1`, `S/1`, UTC）
- `+0x4C4..+0x4CB`：`GPSDOP`（`(u32)(gps432->f56 * 10.0) / 10`；BLE 路径为 `0/10`）
- `+0x4CC..+0x4DA`：`GPSProcessingMethod`（len=`14`, `"ASCII\0\0\0GPS\0"`）
- `+0x4DB`：`GPSSatellites` (`"%d"`)
- `+0x4DE`：`GPSStatus` (`'A'` 若有效，否则 `'V'`)
- `+0x4E0`：`GPSMeasureMode` (`'2'`/`'3'`/`'0'`)
- `+0x4E2`：`GPSMapDatum` (`"WGS-84   "`)

> **重要发现 `[固件反汇编]`**：尽管 `0x066F0C58` 确实把 16 字节包里的 `int16_t altitude_m` (`in[12..13]`) 转成 `double` 写入了 `gps432[+0x48]`，`0x067ADFF0` **并未读取 `gps432[+0x48]`**，而是只读取 `gps432[+0x38]`（写往 `out+0x4C4`）。这意味着 DC-S5 原厂蓝牙地理标记在 EXIF 中**原生不包含 `GPSAltitude` / `GPSAltitudeRef`**（与松下 LUMIX Sync 官方行为一致）。

---

## 6. Luminol `lumixlab.s5p` 落地蓝图（下一对话直接实施）

### 6.1 涉及文件（均位于 `/work/playground/Luminol`）

1. **`registry/s5_v29.json` → `python3 tools/sdkgen.py`**（或 `lumixlab.c` 内部地址常量 + 同步 `s5_v29.json`）：
   - 注册 `s5_gps_apply_16b_packet` (`0x066F0D72`, Thumb `0x066F0D73`) 及 `S5_RAM_GPS_VALID` (`0x08CC1E7E`)。
   - **重要**：`0x066F0D72` 内部栈帧 `sub sp, #432`（`+8` push = `440 B`），调用时确保调用线程剩余栈空间充足（`lumixlab` 工作/回调线程栈需检查，单函数栈合规）。
2. **`plugins/lumixlab_inc/s5_lab_ble.h`**：
   - 在 `LabBleState` 新增字段：`uint8_t gps_enabled`、`uint8_t gps_has_fix`、`uint32_t gps_last_rx_ms`、`int32_t gps_lat_1e7`、`int32_t gps_lon_1e7`、`int16_t gps_alt_m`、`uint32_t gps_epoch_sec`（供 Luminol UI 状态行展示经纬度/过期倒计时）。
   - **`LAB_CH_GPS_START_CMD` 写处理**（当前行 407 硬编码回 `0x02`）：
     - `data[0] == 0x01`：置 `b->gps_enabled = 1`，回复 `s5_gatt_notify(&b->gatt, LAB_CH_GPS_NOTIFY, &on(0x01), 1)`。
     - `data[0] == 0x02`：置 `b->gps_enabled = 0`，调用 `s5_gps_apply_16b_packet(NULL)` 清除原生 GPS 状态，回复 `LAB_CH_GPS_NOTIFY = {0x02}`。
   - **`LAB_CH_GPS_INFO` 写处理**（当前忽略）：
     - 校验 `len >= 16u` 且 `b->gps_enabled != 0`。
     - 过滤无效兜底包：若 `data[14] != 'A'` 或 `(lat_1e7 == 0 && lon_1e7 == 0)`，不写入有效坐标（避免污染真实 EXIF）。
     - 否则更新缓存字段与 `gps_last_rx_ms = api->get_time_ms()`，并调用 `s5_gps_apply_16b_packet(data)`。
   - **重连同步与 120 s / 150 s 看门狗**：
     - BLE 建链且 CCCD 开启后，若 `gps_enabled == 1`（可持久化至 KV，默认关闭），回推 `LAB_CH_GPS_NOTIFY = {0x01}` 让手机自动恢复推送。
     - 在 `lumixlab` 周期 tick 中：若 `gps_has_fix && (now - gps_last_rx_ms) > 150000u`（略宽于手机 120 s 心跳防抖），先尝试推 `LAB_CH_GPS_NOTIFY = {0x03}` 请求刷新；若超过 `180000u` 仍无新包则调用 `s5_gps_apply_16b_packet(NULL)` 清除过期坐标。
   - **安全清理**：BLE 断开、`POWER_OFF` / `dram_sleep`、`plugin_deinit()` 时调用 `s5_gps_apply_16b_packet(NULL)`（或保留待重连时按 `dram_sleep` 原则确保纯 RAM 清理、零 NAND/I/O）。
3. **`plugins/lumixlab.c`（USB-C PTP Route B 同步支持）**：
   - `0x940A` (`LumixGetSetupInfo`, `0x0800001C`)：返回实际 `s_gps_enabled`（不再硬编码 `0`）。
   - `0x940B` (`LumixSetSetupInfo`, `0x0800001C`)：解析 10 B Data-OUT 的 `u16 val`，切换 `s_gps_enabled`（关停时调 `s5_gps_apply_16b_packet(NULL)`）。
   - `0x9411` (`LumixSendGPSData`, `Param1 == 0x01000021`)：解析 30 B Data-OUT，提取 `+0x0C..+0x1A`，将 `status == '4'` (`network`) 归一为 `'A'`（`'V'` 视为无效），校验非 `(0,0)` 后喂给 `s5_gps_apply_16b_packet(pkt16)`。

### 6.2 真机验证首测清单 `[待真机验证]`

1. 实机连接 USB-C DevLink，先读 `s5_dev.py mem 0x090C95B0 16`、`0x08CC1E7E 2`、`0x08AA78B0 16`，确认未开原厂蓝牙时 `0x090C95B5` (`0x090C9408 + 0x1AD`) 的默认值是否为 `1`（若为 `0`，需进一步确认实拍 JPEG/RW2 是否走 `0x066D06DA` 还是需要同步 `0x090C95B5` / `0x08CC5F00` bit 5）。
2. 在 Android LUMIX Lab 3.1.0 打开「地理标记」，验证：
   - App 弹窗开关切 ON、收到 `GPS_ACTION_NOTIFICATION = 0x01` 后 `GPS_INFORMATION` 16 B 坐标到达 `lumixlab.s5p` 日志；
   - 切后台后 `LocationForegroundService` 正常拉起并按 120 s 心跳持续送包；
   - 拍摄 JPEG + RW2 + MP4，拉回文件用 `exiftool` 验证 `GPSLatitude`、`GPSLongitude`、`GPSDateStamp`、`GPSTimeStamp`、`GPSMapDatum`；
   - 关闭开关或断开 BLE 后坐标及时清除，后续新拍照片不残留旧位置。
