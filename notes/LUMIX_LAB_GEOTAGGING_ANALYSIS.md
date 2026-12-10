# LUMIX Lab Android App (v3.1.0) 分析环境与「地理标记 / 自动时钟同步」全栈逆向手册

> **研究目标**：在 `/work` 研究仓库建立可复现、零污染的 LUMIX Lab Android APK 逆向环境，并完整逆向 **LUMIX Lab v3.1.0「地理标记 (Geotagging)」与「自动时钟同步 (Auto Clock Sync)」**（手机端 BLE + USB-C PTP 双通道）以及 **Panasonic LUMIX DC-S5 V2.90 官方固件原生 RTOS GPS / RTC / EXIF 管线**，在正式仓库 `playground/Luminol` (`lumixlab.s5p`) 落地并通过真机实测。
> **分析对象（本地只读归档，已 `.gitignore`）**：
> - Android APK：`output/lumix_lab/Panasonic_LUMIX_Lab_3.1.0.apk`（`377 MiB`，SHA-256 `262335c3032c82fc...`，JADX `1.5.7` 导出 `13,496` `.java` + `10,311` 资源）
> - 相机固件：`output/decrypted/{program,postboot1,postboot3,postboot5}.bin`（DC-S5 `MC801` V2.90）
> **证据标注**：`[APK反编译]`（JADX 源码实证）、`[固件反汇编]`（ARMv7 Thumb-2 反汇编实证）、`[真机实证]`（Panasonic DC-S5 V2.90 实机实测确认）。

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
| *(伴随)* `TIME_INFORMATION` | `39a02c41-c6e3-4b73-a3ea-537f23f0085a` | Write No Resp (`type=1`) | `f7005m` | Phone → Camera：**10 字节纯二进制小端 (LE)** UTC 时间 + 有符号时区偏移 + 夏令时（非 BCD！见 §3.5） |
| *(伴随)* `TIME_ACTION_NOTIFICATION` | `289270d6-c07d-46de-bf70-70f5120234d1` | Notify (CCCD) | — | Camera → Phone：`{0x01}` 时钟同步完成回执（触发 `SettingClockSyncComplete`） |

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

### 3.5 自动时钟同步：BLE `TIME_INFORMATION` 10 字节格式与 USB-C PTP 协议 `[APK反编译]` `[真机实证]`

> **关键纠偏**：`C1410v.J0()` 内部调用 `Integer.toHexString()` 后再由 `C1410v.b()` 交换字节序，因此 BLE `TIME_INFORMATION`（`39a02c41-...`）是 **100% 纯二进制 Little-Endian（非 BCD！）**。

1. **BLE GATT (`C2538k2.l` / `C1410v.J0` / `H5/d.java:715-726`)**：
   - `TIME_INFORMATION`（10 B LE，明文）：
     - `[0..1]` `uint16_t` LE：UTC 年份（`2000..2099`，例：`2026 = 0x07EA` → `{0xEA, 0x07}`）
     - `[2..6]` `uint8_t × 5`：UTC `month(1..12)`, `day(1..31)`, `hour(0..23)`, `minute(0..59)`, `second(0..59)`
     - `[7..8]` `int16_t` LE：有符号时区偏移分钟数（二进制补码，例：东八区 `+480 = 0x01E0` → `{0xE0, 0x01}`；西五区 `-300 = 0xFED4` → `{0xD4, 0xFE}`）
     - `[9]` `uint8_t`：夏令时标志（`0` 或 `1`）
   - `TIME_ACTION_NOTIFICATION`（`289270d6-...`）：相机同步完成后回发 `{0x01}`（App 记录 `SettingClockSyncComplete`）。
   - 开启「自动时钟同步」（`c0643o.f8329j == true`）后，BLE 每次重连由 `M1.java:306` 自动下发。
2. **USB-C PTP (`A6/r.java:1817, 2576` / `C2536k0.java:53-66` / `C2636u1.java:25`)**：
   - `0x940B` `TimeSetting (0x08000011)`：20 B LE = `u32 0x08000011`, `u32 12`, `6 × u16` **本地** `Y/M/D/H/M/S`；
   - `0x9107` / `0x9108`（`group = 0x08000010` `w.All`）：返回 `HomeSetting (0x08000014)` `UINT16 ENUM [0..38]`（与 DC-S5 40 项时区表 `0x06EE5CF0` 前 39 项 1:1 对齐）；
   - `0x940B` `HomeSetting (0x08000014)`：12 B LE = `u32 0x08000014`, `u32 4`, `u16 area_idx (0..38)`, `u16 dst (0..1)`。
3. **DC-S5 V2.90 原生固件时钟调用链（对照原厂 BLE 同步入口 `0x06778E92`）`[固件反汇编]`**：
   - `0x06795AD8(int16_t tz_min)`：查 40 项表 `0x06EE5CF0` 返回时区索引 `0..38`（未命中返回合法兜底项 `39` = `UTC+0`）；
   - `0x08CC637E` / `0x062B08FE`：Home 时区索引（RAM + `eep_ow_a` RAM 镜像）；`0x064642EA(uint8_t dst)` 写 `0x08CC637F`/`0x062B08FF` 并更新世界时间上下文 `0x06860040`；
   - `0x06860286(&utc_dt12, area)`（UTC 同步）或 `0x0685FF0E(&local_dt12)`（本地时间同步）：换算并经 `0x067955A0 → 0x06795482 → 0x064D08A2`（核间硬件自旋锁 #17）写入 PMIC RTC 并通过 `0x064D0848/0x064D0764` 回读校验；
   - `0x0686003C()` 刷新本地显示时间 `0x08CC0DA0`，`0x06795E7C()` 刷新 EXIF 时区偏移 `0x08AA96F6`（`int16_t tz_min, uint8_t dst`）。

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
| **`0x090C95B5`** (`0x090C9408 + 0x1AD`) | `uint8_t` | 主拍摄元数据镜像 `+0x1AD`；被 5 处 `0x0653BFEE` 调用点中的 4 处用作 `enable` 门控（另 1 处 `0x066D06DA` 硬编码 `enable=1`）。**`[真机实证]`**：即便原厂蓝牙完全关闭（`0x08CC5F00 = 0x0BF00081`），实机 `0x090C95B5` 默认值恒为 **`0x01`**，无需改动任何原厂蓝牙开关位图即可直接触发 EXIF GPS 写入。 |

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

## 6. Luminol `lumixlab.s5p` 落地与真机实证 `[真机实证]`

两项功能已于正式仓库 `/work/playground/Luminol` 分支 `feat/lumixlab-geotagging`（`89a5cf4`）完整落地，并通过 5-Gate + Host ASan/UBSan + Cortex-A7 QEMU（`lumixlab` Test `6e`/`6f` + `allplg` 18/18 共载）+ 独立 AI Code Review（两轮均 `APPROVE`，0 P0/P1/P2）及 **DC-S5 真机实测**：

### 6.1 落地文件（`/work/playground/Luminol`）

1. **`registry/s5_v29.json`**：登记 `s5_fw_gps_apply_16b` (`0x066F0D72`)、`s5_var_gps_valid` (`0x08CC1E7E`) 及 10 个原生时钟/时区符号（`0x064642EA`、`0x06795AD8`、`0x06795E7C`、`0x0685FF0E`、`0x0686003C`、`0x06860286`、`0x08CC637E..7F`、`0x062B08FE..FF`）。
2. **`plugins/lumixlab_inc/s5_lab_gps.h`**：BLE 16B & USB-C PTP 30B（`'4' → 'A'` 归一化、4B 对齐拷贝、Null Island `(0,0)` 与范围/纪元溢出过滤）解析、`< 2 us` 关中断自旋锁、单写者 `uiTSK` 消费、`150 s` BLE `0x03` 刷新提醒与 `180 s` 过期清理、`S5_DEINIT_POWER_OFF` 纯 RAM 双槽无锁清理。
3. **`plugins/lumixlab_inc/s5_lab_clk.h`**：BLE 10B LE & USB-C PTP `TimeSetting (0x08000011)` / `HomeSetting (0x08000014)` 解析与日历/闰年校验、独立挂起标志（防止连续 `TimeSetting` + `HomeSetting` 互相覆盖并在 5 s 内按新时区重算本地时间）、在 `s_lab_state_lock` 之外由 `uiTSK` 单写者同步原生 RTC/时区/DST/EXIF 偏移、BLE `TIME_ACTION_NOTIFICATION` (`0x0066`) 回执与断连/关机清理。
4. **`plugins/lumixlab_inc/s5_lab_ble.h` / `s5_lab_style.h` / `plugins/lumixlab.c`**：打通 BLE GATT 与 USB-C PTP 回调（含 `0x9107/0x9108` `0x08000010 → HomeSetting 0..38` 能力集）、KV 持久化（`"en_gps"` 默认关、`"en_clk"` 默认开）及插件菜单项（`地理标记(GPS)`、`GPS坐标`、`自动时钟同步`）。

### 6.2 真机实测实证记录 `[真机实证]`

1. **地理标记（BLE → DC-S5 原生 EXIF GPS）**：
   - 实机环日志完整观测到 `[lab] BLE GPS:ON → [lab] BLE GPS:drop (Null Island 实机拦截!) → [lab] BLE GPS:rx → [lab] BLE GPS:OFF`。
   - 实拍对比 `B:\DCIM\100_PANA\P1000608..P1000611`（JPEG + `.RW2` 内嵌 `JpgFromRaw`）：
     - 开启时（`P1000608`/`P1000609`）：JPEG 与 `.RW2` 均精准写入原生 EXIF GPS（`37°59'57.74"N, 114°30'45.53"E`、UTC `2026:12:10 11:28:48`、`Status='A'`、`WGS-84`、`ASCII GPS`）；
     - 关闭后（`P1000610`/`P1000611`）：`0x08CC1E7E = 0x00`，JPEG 与 `.RW2` 均零 GPS 残留（`CLEAN`）。
2. **自动时钟同步（BLE → DC-S5 原生 RTC / 时区 / EXIF OffsetTime）**：
   - 实机环日志完整观测到 `[lab] BLE GPS:rx` 与 `[lab] BLE CLK:rx → [lab] CLK sync OK` 并发正常。
   - 实机读回 `0x08CC0DA0 = 2026-12-10 20:09:37`（与实时时间误差 `<= 1 s`）、`0x08CC637E / 0x062B08FE = 0x0D 0x00`（`area=13 UTC+8, dst=0`）、`0x08AA96F6 = +480 min, dst=0`。
