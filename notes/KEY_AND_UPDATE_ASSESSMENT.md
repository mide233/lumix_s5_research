# S5 固件密钥与更新包离线评估（KEY_AND_UPDATE_ASSESSMENT）

> 生成：2026-11-24（离线子任务，只读分析，未接触相机/USB/flash）。
> 上游文档：`notes/DECRYPTION_WORKLOG.md`（容器/AES/ECDSA 细节）、`notes/CANDIDATE_PATHS_CHECKLIST.md`（路线 2）、`notes/PROJECT_GOAL_AND_PLAN.md`。
> 本文回答四个问题：**(a) key 怎么拿 (b) key 怎么换 (c) 没有 key 能不能做出最小改刷机包**。
> ⚠️ 本文多处**修正**了 DECRYPTION_WORKLOG.md 的旧结论（见 §7 勘误表）。

---

## 0. 一句话结论（Bottom line）

> ⚠️ **2026-11-27 真机终判补充**：历史中关于“菜单更新在复位后由未定位的外部更新器执行”的推断已被真机实测终结——全 48 分区审计与方案 B 真机验证证实，**官方菜单更新复位后执行的验签/写盘逻辑就是 NAND 中 `program.bin` 的 `s5_upd_main` / `s5_upd_verify_full`（`0x068C70A4`）**，两把 ECDSA 公钥仅存在于 `program.bin`。通过 4 字节方案 B 补丁后，真机已零 USB 经官方菜单直刷自打包 `S5___V28.bin`（`Ver.2.8` + `原神启动`），同时保留整包 CRC32 + 逐分区 SHA-256 及原厂 `S5___V29.bin` ECDSA 回滚（详见 `notes/CUSTOM_FW_AND_SD_EXPLORATION.md` §5 与 `notes/RECOVERY_AND_SAFETY.md`）。

> ⚠️ **2026-11-24 真机实测终判**：第 3 条（服务模式直读槽拿 key）**已实测成功**——槽 88 live 值 `194364775255595d04e48de2b15e5c2c` 配 **5 轮 AES** 解开全部 41 个加密条目（SHA 41/41 全 PASS，明文已落地 output/decrypted/，47/47 复验）；第 5 条（zboot→0x82300000 链）已被装机 boot 链实测推翻（0x82300000=Linux 守护进程堆）；第 6 条（flash 存明文）已由 NAND 直读实证。正文旧推断以文末 **## 9** 为准。

1. **无 key 的"混合重打包"（hybrid repack）走官方更新流程不可行**：三堵独立的墙 ——
   ① 改分区表 → ECDSA 签名失效（私钥不可得，本次已把签名链完全复现并离线验证）；
   ② 只改 payload 不改表 → per-partition SHA（写在签名表里）必失败；
   ③ `0x8631801A=1` 跳签开关**只对 program 内更新器有效，且它同时跳过 SHA 校验**，但 SD 菜单更新真正刷写发生在复位后的未恢复阶段，开关到不了那里。
2. **但版本门不是墙**：版本门读的是**未签名的首部副本**（file+0x1C），可任意改（只补 CRC32）；`+0x20` 低 nibble=0 甚至直接跳过版本门。
3. **AES key 已恢复（终判）**：槽 88 服务模式 live 值 `194364775255595d04e48de2b15e5c2c` 配 **5 轮 AES** 解开全部 41 个加密条目（41/41 SHA 全 PASS；key 常驻 RAM 槽 0x08AB4E88；槽 98/A8 对 V29 零覆盖、另有用途）。配方见 `DECRYPTION_WORKLOG.md` §5.1，明文在 `output/decrypted/`。
4. **ECDSA 公钥已恢复并离线验证通过**（program .data `0x06F53722`，P-256，字节序为全 little-endian）。官方 V29 的签名我们已能完整校验；badsha/dummy 两个测试包签名确实无效——这解释了上次更新干净中止的原因。
5. **zboot 明文已恢复**（RAM 0x80120000，SHA 与官方表一致）。装机 boot 链已闭环（§9.2）：image3@flash 0x15800 建 MMU 表并装 program@0x86280000；旧“主核跳 0x82300000=装载阶段”假设已退役（该地址实测=Linux 守护进程堆）。
6. **flash 里存的是明文**：全系统（loader3/zboot/所有已恢复阶段）无任何 boot 时 AES；解密只发生在更新流程中（更新器在 RAM 里解完再写 flash）。因此"把 flags=2 明文 program 写进 flash"与官方更新产生的 flash 状态**同构**，boot 链不会把它当密文解成垃圾——砖机风险只来自内容错误，不来自格式。

---

## 1. 容器普查（official_firmware/S5___V29.bin，90,238,464 B）

### 1.1 文件头布局（本次逐字节确认）

```
0x0000  "UPD\0" + u32 0x200 + u32 0x200 + "MC801\0..."
0x001C  u16 版本 (0x0290)      ← 未签名区！版本门读这里
0x001E  u16 版本2 (0x0290)     ← badsha 未改它
0x0020  u32 0x00010004        ← 低 nibble=4：类型；==0 时版本门被跳过；==4 时更新器
                                尾部跳过 0x8642C112 调用（见 §2.4）
0x0024  u32 0x07101450        （疑似日期/构建号）
0x0028  u32 0
0x002C  u32 3                 ← hash 类型（2/3 → 构造 SHA-256 对象 0x86854F96/0x8685501E）
0x0030  u32 0
0x0034  u32 3                 ← AES 类型（2/3 → 构造 AES 对象 0x8685509C/0x868551DA）
0x0038  u32 0x200
0x003C  u32 0x0560EC00        （数据末尾 tag = last_tag32 + last_size）
0x0040  u32 CRC32             ← 覆盖 d[0x200:]（含签名和分区表！）；改任何字节都要重算
0x0044..0x200  0 填充
0x0200  "panasonic\0" + 0
0x0220  64 字节 ECDSA 签名 (r‖s，各 32B，字节序全 LE)
0x0260..0x2A0  0 填充
0x02A0  ★签名区开始★ 第二份头副本（0x4C 字节）+ 48×92 字节分区表 → 止于 0x142C
        签名 = ECDSA-P256(SHA256(0x2A0..0x142C)，摘要按 little-endian 解释)
        头副本中的 0x2BC = 版本（签名区内）；0x2E8 = N(48)
0x02EC  entry0 名字（"loader1"），步长 0x5C=92
0x142C..0x1600  0 填充
0x1600  payload 数据起点（entry 数据偏移 = 0x200 + tag32，连续无缝，总长=文件-0x1600）
```

分区表项字段（相对名字起点，即 file 0x2EC+92*i）：

```
+0x00 name[12]        +0x0C tag32(=数据文件偏移-0x200)   +0x10 size
+0x14 flash 偏移       +0x18 flags(按字节读)              +0x1C SHA-256(明文)
+0x3C IV(16 字节)      +0x4C..0x5C 填充
```

### 1.2 全部 48 项普查表

判定方法：存储字节 SHA-256 == 表内 SHA → **PLAINTEXT**；与已知明文（loader3 RAM、music 明文、rootfs RAM、d00dfeed/hsqs/zImage magic）比对；熵。

| # | name | 文件偏移 | size | flash偏移 | flags | IV | 判定 | 表内SHA(明文) |
|---|---|---|---|---|---|---|---|---|
| 0 | loader1 | 0x00001600 | 0x00001000 | 0x00000000 | 3 | yes | **ENCRYPTED** | `e009d688fb152a70d90fb4df88705b29f441e3dc50c57e4ea1fddf1a49c19d32` |
| 1 | loader2 | 0x00002600 | 0x00009800 | 0x00001000 | 3 | yes | **ENCRYPTED** | `4a925f2e019310a9a8f2029df652cc7a5e93be5fb8ee4b6b29c6c6d3805cea85` |
| 2 | loader3 | 0x0000BE00 | 0x0000C000 | 0x0000A800 | 3 | yes | **ENCRYPTED**(密文≠RAM明文✓) | `67d44d7c2bb2091b7a56ca5118345e0ee604e6b2c6c31769cd6de06ae752d838` |
| 3 | program | 0x00017E00 | 0x00FE7000 | 0x00080000 | 3 | yes | **ENCRYPTED**(装机版≠V29版) | `fc496d62a91f6e9b1b84807183bb805bc546c9105d2938546b58a66ad9d132fe` |
| 4 | storage | 0x00FFEE00 | 0x00000000 | 0x01240000 | 2 | – | **EMPTY(size=0)** | `e3b0c442…`(空串SHA) |
| 5 | postboot1 | 0x00FFEE00 | 0x00480000 | 0x01240000 | 3 | yes | **ENCRYPTED** | `e14b32e80c50d52e39edd6f7b725aba34b9f0a4ee12ad38987593f5cc8a8ec5f` |
| 6 | postboot2 | 0x0147EE00 | 0x00020000 | 0x016C0000 | 3 | yes | **ENCRYPTED** | `76a627dc813626668f242f3da0001e9c7df6cb6983a68093951b42d4b8a81284` |
| 7 | postboot3 | 0x0149EE00 | 0x007E0000 | 0x016E0000 | 3 | yes | **ENCRYPTED** | `435f3b6a4f2f3368107885025dc698acc333f6f048875727bed25b93d49b4dbc` |
| 8 | postboot4 | 0x01C7EE00 | 0x00020000 | 0x01EC0000 | 3 | yes | **ENCRYPTED** | `a328d5508102bdb141469c4b6a6dc84b584f14dfbc34cfde54d5837a4f42f444` |
| 9 | postboot5 | 0x01C9EE00 | 0x000E0000 | 0x01EE0000 | 3 | yes | **ENCRYPTED** | `8912a67ac38cba6edd4f15810322dd0142f3497c20cb077dbfaa203001896286` |
| 10 | dram_sleep | 0x01D7EE00 | 0x00001800 | 0x01FC0000 | 3 | yes | **ENCRYPTED** | `d2bc9022b49fd9bfd908e5e95039604ab925d143b568ffc2964ed0355681bbee` |
| 11 | eep_ow_a | 0x01D80600 | 0x00020000 | 0x01FE0000 | 3 | yes | **ENCRYPTED** | `6c4be51bd4c8fb00919ba3460313f31ea2f69bbc107ec4ce5f26ec1ab44ed013` |
| 12 | eep_ow_b | 0x01DA0600 | 0x00020000 | 0x02000000 | 3 | yes | **ENCRYPTED**(SHA同#11) | `6c4be51b…d013` |
| 13 | eep_adj | 0x01DC0600 | 0x00020000 | 0x02020000 | 3 | yes | **ENCRYPTED** | `3a611abac2442339574ace1c359b801de15ba2c0c5cde42ed4471597505d204b` |
| 14 | eep_fix | 0x01DE0600 | 0x00020000 | 0x02040000 | 3 | yes | **ENCRYPTED** | `725b5876e98704a75d0395cb97bf7e68d4e1a2ef5014b30ea5990792074e5d04` |
| 15 | eep_act_a | 0x01E00600 | 0x00000800 | 0x02060000 | 3 | yes | **ENCRYPTED** | `59aa79d1fdaa9ed58e3eb53b3bad24ca7301ad21fd2f967af4ec8a7c518ecf4a` |
| 16 | eep_act_b | 0x01E00E00 | 0x00000800 | 0x02080000 | 3 | yes | **ENCRYPTED**(SHA同#15) | `59aa79d1…cf4a` |
| 17 | history | 0x01E01600 | 0x00040000 | 0x020A0000 | 2 | zero | **PLAIN-零图** | `8a39d2abd3999ab73c34db2476849cddf303ce389b35826850f9a700589b4a90` |
| 18 | lens_hist | 0x01E41600 | 0x00060000 | 0x020E0000 | 2 | zero | **PLAIN-零图** | `a6619f482fee91a315f76cdcd8705d39b6ce11077c435ccc696142e130c27762` |
| 19 | music | 0x01EA1600 | 0x00360000 | 0x02140000 | 3 | yes | **ENCRYPTED**(密文≠明文✓) | `5dcc34ae10f9d7be2150752d7fbf4e7bae58d585ea3b3eeff93e985cf557c723` |
| 20 | osdover | 0x02201600 | 0x00A00000 | 0x024A0000 | 3 | yes | **ENCRYPTED** | `f0305598ea9cac9ba916e5a8a6d0c4f62aad590f181b1908937676743ac15ab8` |
| 21 | osddata | 0x02C01600 | 0x00A80000 | 0x02EA0000 | 3 | yes | **ENCRYPTED** | `9581b1d535c8f3eb20f5f51d7d33c4c5e4106a3024c0ba7bf2b231a480e29f5b` |
| 22 | fileinfo | 0x03681600 | 0x000E0000 | 0x03920000 | 2 | zero | **★PLAINTEXT(FF图)** | `03cdeacb6a286652f8b3a2e4a6d6a3f81d4952762eb12b1659338722c7ab4a5b` |
| 23 | ninsho_db | 0x03761600 | 0x000A0000 | 0x03A00000 | 2 | zero | **PLAIN-零图** | `ff6335069b6e140eb47149d847aea80bf7e2b06bd80ae9708aa382efb3ae21ee` |
| 24 | koutei_kao | 0x03801600 | 0x0001C000 | 0x03AA0000 | 3 | yes | **ENCRYPTED** | `0fb19aef2e26fbb568abce93c300cb41b2754c6e309726c880fd11c2a1f7776d` |
| 25 | wifi_info | 0x0381D600 | 0x00020000 | 0x03AC0000 | 2 | zero | **PLAIN-零图** | `fa43239bcee7b97ca62f007cc68487560a39e19f74f3dde7486db3f98df8e471` |
| 26 | menu_save | 0x0383D600 | 0x00020000 | 0x03AE0000 | 2 | zero | **★PLAINTEXT(FF图)** | `b5a41c3758763bbec72769fab4a2533bf2db0b6312d93d25a695f9e4b9e02260` |
| 27 | zboot | 0x0385D600 | 0x00000800 | 0x03B00000 | 3 | yes | **ENCRYPTED**(运行时明文已恢复§3) | `014dad699b15c269e9905ccfbffe1f73963bbef1301298ba230bb9cf8b34fd9f` |
| 28 | dtb | 0x0385DE00 | 0x00001000 | 0x03B00800 | 3 | yes | **ENCRYPTED**(装机版dtb明文@0x80120800) | `f1a4d16edaadbda1940fa95994acd5d69a3e90f5c25daaa68c7151535df8e188` |
| 29 | zimage | 0x0385EE00 | 0x00280000 | 0x03B20000 | 3 | yes | **ENCRYPTED** | `72b6633d7f20009c5067af6faa5549d52a581c4a55915695e616d666220f7ef0` |
| 30 | rootfs1 | 0x03ADEE00 | 0x00300000 | 0x03DA0000 | 3 | yes | **ENCRYPTED**(无 hsqs 头) | `4a41552e007d5048e32c542899324935c762ae8583b818712cb78b028ba49bf0` |
| 31 | rootfs2 | 0x03DDEE00 | 0x00A00000 | 0x040A0000 | 3 | yes | **ENCRYPTED**(无 hsqs 头) | `4121e7d7503c68d108453ece3016553f5d1ec90cf7bcc79aaf5e3b4234147215` |
| 32 | usbcharge | 0x047DEE00 | 0x00020000 | 0x04AA0000 | 3 | yes | **ENCRYPTED** | `fc6d177cdc31bd35c45e964617eda6c630423657c89794bccaaff2cbd31a89a7` |
| 33 | ipu_data | 0x047FEE00 | 0x00040000 | 0x04AC0000 | 3 | yes | **ENCRYPTED**(明文=0x40000零,SHA同#17) | `8a39d2ab…b4a90` |
| 34 | ipu_code | 0x0483EE00 | 0x00010000 | 0x04B00000 | 3 | yes | **ENCRYPTED** | `c8958782feff19752e0b81122b79f742d06d102343f08a2101fa4e8b1e2f572c` |
| 35 | rc_data | 0x0484EE00 | 0x00040000 | 0x04B20000 | 3 | yes | **ENCRYPTED** | `736424438c98bbe9fde213cc237c09aff94003fa1b62bf39d80bf7a854eda718` |
| 36 | rc_code | 0x0488EE00 | 0x00010000 | 0x04B60000 | 3 | yes | **ENCRYPTED** | `fc306a4463c9784a2f8f7f16f473bacc6f75ae0f49a69357c8d6c2cd805918c2` |
| 37 | nr_data | 0x0489EE00 | 0x00040000 | 0x04B80000 | 3 | yes | **ENCRYPTED** | `e235e38856489970ba0cff0a6128391b7e56aa0f13f65ca06d2f2ce9b96ac76a` |
| 38 | nr_code | 0x048DEE00 | 0x00010000 | 0x04BC0000 | 3 | yes | **ENCRYPTED** | `2553aa1d7cc21e0750d81b0c671abbf361acd35d69d96b9d2f6ba47c52c434cf` |
| 39 | hm_c_prog | 0x048EEE00 | 0x00010000 | 0x04BE0000 | 3 | yes | **ENCRYPTED** | `06e44fbb2c38f7b389ff71a85dd66ebf06ad1138e2fd8f4aebf3bfc6a97a0d47` |
| 40 | hm_d_prog | 0x048FEE00 | 0x00040000 | 0x04C00000 | 3 | yes | **ENCRYPTED** | `dc4064303a8eab1bd7f374aa8a8df52834ace9873dce1f1087458ff2ff75beaf` |
| 41 | hm_c_ddr | 0x0493EE00 | 0x00300000 | 0x04C40000 | 3 | yes | **ENCRYPTED** | `b26f3b3d07c411f1b7e641b03aec415f8ae2068edd8746b8ac71d50db143415f` |
| 42 | hm_d_ddr | 0x04C3EE00 | 0x00100000 | 0x04F40000 | 3 | yes | **ENCRYPTED** | `e9688a52f4371814874321f244516d809d36d8fa16f1895b26a6e0224de734e2` |
| 43 | hm_d_nw | 0x04D3EE00 | 0x00400000 | 0x05040000 | 3 | yes | **ENCRYPTED** | `d74e1f38fa7ce7a40ed49e6ffc3fd65bae70ae77eb9d37add2f896abc52897d6` |
| 44 | hm_d_nw_sng | 0x0513EE00 | 0x00400000 | 0x05440000 | 3 | yes | **ENCRYPTED** | `b510989f1e12fd1e6a2efbc5306b125289cb796c48e5ffefe7e4d4ce26390a50` |
| 45 | hr_c_prog | 0x0553EE00 | 0x00010000 | 0x05840000 | 3 | yes | **ENCRYPTED** | `79ea2664e742c6a0bc7005052473c7c4f04292eaafab625b2774ffad0e8db9aa` |
| 46 | hr_d_prog | 0x0554EE00 | 0x00040000 | 0x05860000 | 3 | yes | **ENCRYPTED** | `805be6894a099e740c4aac0931db28f2fcfa6f105b0bc3fe448c0354174cc586` |
| 47 | hr_c_ddr | 0x0558EE00 | 0x00080000 | 0x058A0000 | 3 | yes | **ENCRYPTED** | `d4478e26b8b7b385f5f1483bba7d4a89a51005be45c07d280ba270b9996963c6` |

要点：
- **flags 分布：41×3（全加密），7×2（无加密）**。没有其他 flags 值。
- flags=2 的 7 项里，`fileinfo`、`menu_save` 是**真正的明文数据**（0xFF 打头，存储字节 SHA==表内 SHA）→ **官方容器自己证明了更新器接受 flags=2 非加密分区**；`storage/history/lens_hist/ninsho_db/wifi_info` 是零图/空项（表内 SHA == 零数据的 SHA，同样过校验）。
- 数据连续无缝：`sum(sizes) = 文件大小 - 0x1600`；数据末尾 tag = 0x0560EC00 = filesize-0x200。
- flash 布局：loader1@0、loader2@0x1000、loader3@0xA800、**program@0x80000**、zboot@0x3B00000、dtb@0x3B00800（与 RAM 中 zboot@0x80120000、dtb@0x80120800 相邻关系一致），flash 总图到 0x5920000。
- **zboot 容器项是密文**（判定：存储 SHA≠表 SHA、熵 7.90；但运行时明文见 §3）。

---

## 2. flags 语义与更新器校验链（反汇编实证）

> 核心代码：program 更新 worker `0x868C6DFA`（file 0x646DFA）+ 驱动 `0x868C73D0` + 菜单侧完整更新器 `0x8686749E`（新定位）+ 校验器 `0x86867CC4`（新定位）。物理地址 = 虚拟 + 0x80000000。

### 2.1 flags：按字节读，只测 bit0

```
0x868C70F4  cmp.w fp, #0            ; fp = AES 对象；无 AES 对象 → 完全跳过解密
0x868C7100  ldrb r0, [r4, #0x18]    ; flags 按 BYTE 读
0x868C7102  lsls r0, r0, #0x1f      ; 只测 bit0
0x868C7104  beq  → 跳过解密
   bit0=1 → set IV(entry+0x3C) → rekey → 0x40000 分块就地解密(ctx+tag32)
   然后无论 bit0 与否：SHA-256(解密后的缓冲) ≶ memcmp(entry+0x1C)   ← 校验的是明文
```

- **bit0 = 加密标志**。flags=2（bit0=0）= **存储明文，跳过 AES，直接按明文做 SHA 校验** —— 由官方 `fileinfo`/`menu_save` 两项实证（它们的表内 SHA 就是存储明文的 SHA）。
- **bit1（值 2）：48 项全部置位，更新循环中从不测试** → 语义是"entry 有效/存在于 flash 布局"，不是可利用的开关。
- flags=2 的零图项 = "把这段 flash 写成 0"（menu_save/fileinfo 写成 0xFF 默认图）→ **官方更新本来就会清设置区**，相机应是更新前有备份恢复机制。

### 2.2 ECDSA（本次完全复现，离线验证通过）

```
0x868C7044  verify_enabled = 1
0x868C7048  ldrh [0x8631801A] == 1 → 跳过 ECDSA，且 verify_enabled = 0   ★
0x868C705A  N = [ctx+0xE8]；len = 0x4C + 92*N
0x868C7070  SHA-256(ctx+0xA0 = file 0x2A0..0x142C) → sp+0x88
0x868C7074  memcpy(sp+0xA8, [ctx+0x64]+0x58, 0x40)      ← 公钥！64B @0x06F53722
0x868C708A  bl 0x868C08C6(sig=r0, hash=r1, pub=r2=ctx+0x20)  ← ctx+0x20..0x60=签名槽
```

★ **关键新发现：`0x8631801A=1` 不只跳 ECDSA，它把 `verify_enabled` 清零，而 per-entry SHA 校验也用它门控（0x868C71B4 `ldr r0,[sp,#0xf8]; cbz → 跳过 SHA memcmp`）——即跳签开关 = 同时跳过所有分区 SHA 校验**。这对"program 侧调用更新器"路线（§5 O3）意义重大。

签名链（已用官方 V29 离线验证 = True；badsha/dummy = False）：

- 曲线：**NIST P-256**，曲线常量在 program .data `0x06F0D8D8`(p)/`0x06F0D998`(n)/`0x06F0D938`(Gx) 等，**全部按字节全 little-endian 存储**（bignum 库的内部格式）。
- **公钥：program .data `0x06F53722..0x06F53762`（64B，x‖y，字节全 LE）**：
  x=`341950e7c3c68b94a0d4dea3e208a6d0918930eec77326e6ec9a5ab4d973b8db`
  y=`d3ab2419ac1d96a3f0e87da3599d2cb2142d9fb1f2acb5006431738aaaf64e67`
  佐证：更新器把 `[ctx+0x64]` 设为 key 对象 `0x06F53764`（菜单路径）/`0x06F53800`（驱动路径），其 `+0x58` 槽正好指向 0x06F53722 —— **旧 worklog 把这个槽叫"64 字节签名"，实为公钥指针（勘误）**。
- 签名：file 0x220..0x260，r=LE-int(前32B)，s=LE-int(后32B)。
- 消息：`SHA-256(file 0x2A0..0x142C)`，摘要按 **little-endian** 解释成 e。
- 另有一个第二公钥 @`0x06F537C0`（同为合法 P-256 点，被 "DYC0" 对象引用 → 镜头/DYC 数据更新的验签 key）。

### 2.3 版本门与容器适配检查（0x86867CC4，新定位）

```
r4 = 原始头缓冲(file 前 0x200 字节)  ← 注意：全部读"未签名"首部！
0x868C6CFC  模型检查：memcmp(hdr+0x0C "MC801", 相机自身模型串)
0x868C6D0A  ldrh r0,[hdr+0x1C]         ; 包版本
            ldr  r1,[caller_ctx+0x10]   ; 装机版本
            cmp r1, r0 ; bge → 拒绝     ; 装机版本 >= 包版本 ⇒ 拒绝 ★严格大于★
0x868C6CD2  (hdr+0x20)&0xF == 0 → r6=1 → 跳过上面的版本比较！  ★类型 nibble 旁路★
0x868C6D1A  hash 类型(hdr+0x2C) ∈ {0?,2,3}；AES 类型(hdr+0x34) ∈ {0?,2,3}
0x868C6D48  hdr+8(块大小?) 与 0x200 关系检查
```

**结论**：program 侧版本门/模型门/类型检查全部读 **file 0x0..0x200 的第一份头**——该区域**不在 ECDSA 签名覆盖内（只被 CRC32 覆盖）**。即：保持 0x2A0..0x142C 逐字节不动（签名依然有效）的同时，可以任意改首部的版本/模型/类型字段。两个旁路：
1. 把首部 +0x1C 改成 >0x0290（如 0x0299）+ 重算 CRC → 版本门过；
2. 或把 +0x20 低 nibble 置 0 → 版本门整个跳过。
（注意 postboot 侧是否读签名区里的 0x2BC 副本仍未证实——见 §5 O2 的判别实验。）

### 2.4 program 侧完整更新器（0x8686749E，新定位）与刷写路径

- 流程：open(file) → 读整个文件入大缓冲 → parse(UPD 魔数、块大小≤0x200) → `0x86867CC4`（模型/版本/类型）→ 建 AES/hash 对象（**key 从 caller+0x34**，而 caller 的 key 又 memcpy 自 `0x08AB4E88`）→ `0x868C72AA` 预检 → entry 循环（flags bit0 → 解密；SHA 校验；verify_enabled 门控）→ **直接调 flash 写**：
  - `loader1/loader2/loader3/program/storage` 命中时置标志，五者作为一个"关键块"一次性写（0x8686794C-0x868679F6，构造 0x28 字节写命令 → `0x86860A52`/`0x86860964`）；
  - 其余 entry 逐项写（0x86867A48 循环 + `0x8680970A`/`0x8680972E`/`0x86809758`，512 字节扇区粒度换算）；
  - 尾部 `(hdr+0x20)&0xF == 4` → **跳过** `0x8642C112`（官方包走此分支；非 4 类型会调用它——疑似复位/收尾动作）。
- 该路径完整尊重 `0x8631801A`（跳签+跳 SHA）→ **如果由我们主动调用它（服务模式代码执行），等于拿到一个"免验签官方刷写器"**（见 §5 O3）。但 SD 菜单更新并没有走它（§3 证据），推测它是镜头/DYC/Wi-Fi 下载更新路径。

### 2.5 关键槽（AES key 来源，本次最重要定位）

```
0x86867578  ldr r1,[pc,#…] = 0x08AB4E88 ; mov r2,#0x10
0x8686757E  bl 0x868C69EC → memcpy(ctx+0x34, 0x08AB4E88, 0x10)   ← 菜单侧更新器 key 源
0x868C7480  ldr r1 = 0x08AB4E98 ; r2=0x10
0x868C7486  bl 0x868C69EC → memcpy(ctx+0x34, 0x08AB4E98, 0x10)   ← 驱动侧更新器 key 源
postboot5 数据区引用 0x08AB4EA8（0x87F54350 字面量池）          ← 第三个槽
```

即 **AES-128 key 不是编译进固件的常量，而是 boot 后放低 RAM `0x08AB4E88/0x08AB4E98/0x08AB4EA8` 三个 16 字节槽的运行时全局**（0x08ABxxxx = program 全局数据段，SD 驱动 ctx 0x08AB07A4 同区）。全 program/postboot/loader3/zboot 里**没有任何代码用字面量写这些槽** → 它们最可能由**boot 链更早阶段（loader2 或 0x82300000 阶段）从 OTP/硬件 crypto 引擎填入**。
**0x08Axxxxx 区域从未被任何 dump 或 82MiB 扫key 覆盖**（旧扫描范围：0x0C000000 / 0x8E000000 / 0x90000000 / 0x86000000-0x88000000 / 0x80000000-0x80200000）。

---

## 3. boot 链与解密位置重建

### 3.1 已实证的启动链

```
ROM → loader1(flash 0x0000, RAM 未知) → loader2(flash 0x1000, RAM 未知)
    → loader3(flash 0xA800 → RAM 0x80000000，明文 SHA==官方表 ✓)
        作用：per-core MMU/页表(0x86270000/0x86274000/0x86278000/0x8627C000)、cache/GIC 初始化
        无 AES/SHA 表、无 0x86280000/0x80120000 字面量 → 它不加载 program/zboot
    → zboot(flash 0x3B00000 → RAM 0x80120000，运行时明文 SHA==官方表 ✓ 本次恢复)
        作用：清 cache/MMU → 按 MPIDR&0xF03 选主核 → 置 0x80200000=3 释放标志
              → 主核 mov pc, 0x82300000；从核 GIC(0x70002000)+WFI 挂起
    → 0x82300000 阶段（★从未 dump 过★）→ program(flash 0x80000 → RAM 0x86280000, 明文运行)
```

zboot 明文恢复方法（可复现）：`output/s5_boot_region_ram.bin[0x20000:0x20800]` 的 SHA-256
= `014dad699b15c269…` 与官方 zboot 表内 SHA 完全一致。DTB 运行时明文在 `0x80120800`（`d00dfeed`、"panasonic,pvc03v"），SHA ≠ V29 容器 dtb（装机版 build 差异）。

### 3.2 解密发生在哪？——只在更新时，不在每次开机

证据：
1. **全系统 AES 实现只有三处**：program 更新器表（0x06F50454 S-box / 0x06F50654 Te0 / 逆 S-box 0x06F50554，本次确认三者相邻）、Wi-Fi 模块表（0x06F4F8C4，旧 worklog 已知）、Linux rootfs2 内两套（0x3CE12E/0x6BC84A，wpa/openssl 类）。**loader3、zboot、以及所有已恢复的 boot 阶段没有任何 AES/SHA 常量**（本次 44/52/60-word key schedule 全量扫描 + S-box 邻域扫描 0 命中）。
2. 更新 worker 的设计是**就地解密**（ctx+tag32，0x40000 分块）→ SHA 校验明文 → 然后把（已是明文的）缓冲交给 flash 写。全程**没有任何再加密步骤**。
3. 装机 program 从 0x86280000 明文运行；分区表的 SHA 定义就是"明文 SHA"。
4. 反证闭合：若 flash 存密文，则每次开机必须由 loader1/2 或 0x82300000 阶段解密 16MiB——这些阶段要么已证明无 AES（loader3/zboot），要么未恢复（loader2/0x82300000）；而"更新器解密后写明文"的代码路径已经实证存在。

**结论（高置信度）：flash 里的 program（以及全部分区）以明文存放；AES 只保护 SD 分发容器。**

### 3.3 对"往 flash 写 flags=2 明文 program"的含义

- boot 路径**本来加载的就是明文 program**。若能通过任何途径把明文 program 写入 flash 0x80000，boot 链照常接受——**不存在"boot 时把明文当密文解出垃圾导致砖机"的格式风险**；砖机风险只在写入内容本身（错误代码/错误偏移/写坏相邻分区）。
- 官方更新写出的 flash 状态 = 解密后的明文。因此"flags=2 明文 program 包"若被更新器接受，其 flash 结果与官方包**同构**。

### 3.4 SD 菜单更新的真实路径（结合旧 hook 证据）

- 旧实验（6.1/6.4）：SHA hook（0x868C32FA）与 AES set-key hook（0x868550EC）在菜单更新中**都不触发** → SD 菜单预复位阶段**不运行 program 侧更新器家族**（0x868C6DFA / 0x868C73D0 / 0x8686749E 全排除）。
- postboot 持有 SD 文件处理表（`S5___`/`A:\EPROM*.txt`，旧 worklog §6.5）→ 预复位阶段由 postboot 读卡+staging+复位；**真正的验签/解密/刷写在复位后的未恢复阶段**（最可能是 loader2 或 0x82300000 阶段，那里有自己的 key 来源与 ECDSA 实现）。
- 本次把 badsha/dummy 两个包离线验签 = **都无效**（表被改动）→ "进度条走完→黑屏复位→无写入"与"复位后阶段验签失败即中止"完全自洽。旧 worklog "验签发生在更深处" 的猜测成立，且现在能精确到：**至少表签名和 loader1 SHA 二者其一（实际上签名先死）拦下了它**。

---

## 4. key 获取：离线扫描结果与新增事实

### 4.1 旧扫描到底扫了什么（复核）

- （已删工具 `s5_key_sweep.py`，82MiB）：**只做“把每个 16 字节窗口当 AES-128 原始 key 试解 music”**，范围 0x0C000000-0x0D000000 / 0x8E000000-0x8F000000 / 0x90000000-0x91000000 / 0x86000000-0x88000000 / 0x80000000-0x802000000。**没有覆盖 0x08Axxxxx（key 真正所在！）**；也没有扫展开 key schedule。
- （已删工具 `aes_sched_scan.py` + 旧仓库 `schedscan.py`）：扫过 program/postboot/loader3/low/scratch 的 **AES-128/256**（44/60 word）schedule（BE/LE），0 命中。**没扫 AES-192**（52 word）、没扫容器本体/zboot/boot 区。

### 4.2 key schedule 扫描负结果的正确解读（2026-11-24 勘误）

AES-128/192/256（44/52/60 连续 u32 满足**标准** key schedule 递推，BE+LE）× 全部 dump/容器 → 0 命中——**该负结果成立但不排除 key**：松下容器用 **5 轮 AES**（其 schedule 仅 24 word，不匹配 44-word 模式），且真 key 本就是 0x88AB4E88 处的**原始 16 字节常量**（非展开 schedule）。S-box/逆S-box/Te0 邻域扫描：仅 3 处已知表位（program 0xCD0454 区、rootfs2 两处 Linux 库），表旁无 key 材料（0x06F503C0-0x06F50458 是 vtable 指针表）。→ **正确的扫描法 = 16 字节窗口 × rounds∈{5,10} 双试 × 已知明文首块**（tools/s5_5round_scan.py，即破案方法）。

### 4.3 正向结论：key 的可获取路径（按成本排序）

| # | 动作 | 类型 | 成本/风险 | 预期 |
|---|---|---|---|---|
| K1 | 服务模式只读 `0x08AB4E80..0x08AB4EC0`（64B，覆盖三个槽） | **[已完成，命中 2026-11-24]** | 一次 USB 读，零风险 | **实测：槽 88 值 + 5 轮 AES → 41/41 全 PASS（§9.1 终判）**；旧“269 候选零匹配”系 10 轮 AES 误验 |
| K2 | 只读 dump `0x82300000..0x82600000`（zboot 主核跳转目标；可能含真正的 boot 装载器+key 填充代码） | [needs-camera] | 只读，低风险（未映射区可能返回 garbage/abort，先小步试探） | boot 链最后缺口；若 zimage 驻留此处还可免费恢复 zimage 明文 |
| K3 | 若 K1=0：找 loader1/loader2 运行时明文（大概率在未 dump 的 SRAM/保留区）→ dump 后反汇编看 key 装载 | [needs-camera] | 只读探测若干候选窗口（0x70000000 等有 abort 风险，小步） | 定位 key 注入点；顺带解开 0x82300000 阶段归属 |
| K4 | 硬件（UART/JTAG/OTP dump） | [P4 最后手段] | 拆机 | 确定性 100% |

---

## 5. key 替换 / 旁路 清单（按优先级排名）

> 标注：**[offline-now]** 现在就能做/已做完；**[needs-camera]** 需要一次真机（多为只读）；**[needs-flash-risk]** 涉及真实刷写风险。

### O1. [已完成，命中 2026-11-24] 抓 0x08AB4E88 三槽 key（= §4.3 K1）

> **实测结论**：槽 88 live 值 `194364775255595d04e48de2b15e5c2c` + **5 轮 AES** → 41/41 加密条目全 PASS（§9.1 终判；旧“269 候选零匹配”系 10 轮 AES 误验，该区 ThreadX 结构描述仍准确）。

key 到手的直接后果（均已落地）：
- **官方 V29 全部 41 个加密分区明文已解出**（output/decrypted/，47/47 SHA 复验）→ 首次拿到官方 loader1/loader2 明文、官方 V29 program/rootfs/zimage、全部协处理器固件（ipu/rc/nr/hm/hr…）。
- 可以把**任意明文重新加密**成合法密文（含我们定制的 program+常驻 SD loader）。
- ⚠️ 但**仍然不能改表**（签名墙还在）——key 解决“内容加密”，不解决“授权”。

### O2. [needs-camera + 轻度 flash 风险] "官方原包 + 未签名头版本改" 判别实验
构造：`S5___V29.bin` **只改 file 0x1C (u16 0x0290→0x0299) + 重算 CRC@0x40**，分区表 0x2A0..0x142C 与签名 0x220 逐字节不动 → **签名依然有效**（已离线验证此构造的签名有效性可保持）。
- 若菜单接受并完成更新：等于**用官方内容自刷**（内容零风险），同时证明 (a) 版本门读未签名头成立；(b) 复位后阶段只验"签名区+分区 SHA"，不管未签名头 → 之后所有未签名头字段（版本/类型 nibble）都成为自由参数。
- 若菜单拒绝/中止：说明 postboot 或复位后阶段交叉检查 0x1C vs 0x2BC（签名区内版本）或读的是 0x2BC —— 同样是关键信息。
- 这是对"更新器接受面"成本最低、信息量最大的一次真机实验（副作用：真的会刷一次官方 2.90；若担心可改回 0x0290 随时官方降级路径——版本门会拦"降级"，但内容与现在装机一致，无实际变化）。

### O3. [needs-camera，中高风险，但**不需要任何 key**] 服务模式代码执行 → 主动调用 program 侧完整更新器 0x8686749E
原理（本次反汇编实证）：该更新器 **尊重 0x8631801A**——置 1 时 **ECDSA 与全部分区 SHA 一律跳过**（§2.2★），flags 语义照常（flags=2 明文直过），并**自带 flash 写路径**（§2.4）。即存在一个"官方写的、免验签的刷写器"，我们只需要以正确参数调用它。
前提与风险：
1. 需要精确复刻它的 caller 上下文（arg+0x1C/+0x20 缓冲、key 槽、进度回调、[0x86318000]u16 模式选择等）——离线可继续反汇编细化；
2. 48-entry 循环会**写所有 entry**：**全部 41 分区官方明文已齐备**（O1 命中后 output/decrypted/ 全解）→ 可构造内容全官方/全明文的包；
3. 最小表（N<48）是否可行未验证；flash 写的擦除粒度/坏块处理要先把 `0x8680964A/0x8680970A/0x86809758/0x86860A52` 家族反汇编透；
4. **任何参数错误 = 直接写坏 flash**，单机不可逆。→ 必须排在 O1/O2 之后。
若 O1+O3 连起来：key 到手 → 全分区明文包（含定制 program+SD loader）→ flags=2 全明文 → 主动调用更新器（跳签+跳SHA）→ 一次刷成。**这是当前可见的、不需要 ECDSA 私钥的完整刷机路径。**

### O4. [needs-flash-risk，目前死锁] ECDSA 公钥替换
把新 program（内含我们自己的公钥@0x06F53722）刷进去之后，所有后续更新都能自签。但刷"新 program"这一步本身就需要过验签 → 鸡生蛋。唯一解法是把 O3 做成"第一次刷写"。刷成后项目永久闭环（以后全部官方流程自签更新）。

### O5. [offline-now，负结果；key 已恢复但不改变本节结论] 无 key 混合重打包（本次任务核心问题）
"原密文原样 + 只把 program 换成 flags=2 明文 + 版本改 2.99" 的可行性判定：

| 变体 | 预复位（program 版本门/模型） | 复位后验签 | 复位后分区 SHA | 结论 |
|---|---|---|---|---|
| A. 表内改 program 项 flags=2 + 新 SHA + 表版本 0x2BC→0x0299 | 过（若首部 0x1C 同步改） | **死**（表变了→签名失效，无法重签） | – | ❌ |
| B. 表不动（签名有效），只换 program 数据为明文 | 过 | 过 | **死**（program 表内 SHA=fc496d62 是官方明文哈希，我们的明文对不上） | ❌ |
| C. B + `0x8631801A=1` | 过 | 该开关在复位后阶段无对应物（旧实验已证 program hook 全程未触发；开关是 program .data） | – | ❌（开关不随行） |
| D. A + 假设拿到 AES key（可造合法密文） | 过 | 过（表不动时） | **死**（SHA 仍绑官方明文哈希；要改 SHA 又回到 A） | ❌ |

**⇒ 只要 (i) 没有私钥 或 (ii) 复位后阶段没有可触发的跳签条件，官方更新流程内"换 program 内容"无解。版本门不是障碍（读未签名头），SHA+签名是双重绑定。**
（注：即使 D 变体中我们用 key 把官方 V29 的 program 密文重新加密一个"我们的 program"，SHA 也对不上；SHA 撞击不可行。）

### O6. [未知，低概率] GM5 式 unsigned branch
必须在**复位后阶段**（loader2 / 0x82300000）里存在"读某持久位跳签"的分支。program 侧的 0x8631801A 与它无关（已证不随行）。在恢复 loader2/0x82300000 之前无法评估；公开情报对 S5 偏否定。→ 排在 O1-O3 之后。

### O7. [P4] 硬件（同 §4.3 K4）。

---

## 6. 下一步建议（2026-11-24 key 破案后更新）

1. ~~K1/O1~~ **已完成（命中）**：全 41 分区官方明文已解出（output/decrypted/）。
2. ~~K2 0x82300000 dump~~ **已退役**：该地址实测=Linux 守护进程堆；装机 boot 链已闭环（§9.2）。
3. 按需选择：O2（官方自刷判别实验，低风险）或 O3 准备工作（0x8686749E caller 契约 + flash 写函数族反汇编，可离线继续）；O5 已证官方流程内换 program 无解 → 改机主平台=服务 USB/SD 侧载线（CANDIDATE_PATHS_CHECKLIST）。
4. 任何 flash 实验（O2/O3/O4）前：确认 `0x86860A52`/`0x868097xx` flash 驱动的擦写单位与坏块策略，并准备“实验内容=官方字节”的安全网。

---

## 7. 对旧文档的勘误与新事实清单

| # | 旧结论（DECRYPTION_WORKLOG.md） | 本次修正/补充 |
|---|---|---|
| 1 | "[sb+0x64]+0x58 = 64 字节签名" | **+0x58 是公钥指针**（指向 0x06F53722 的 64B P-256 公钥）；签名在 ctx+0x20..0x60 槽 / 容器 0x220 |
| 2 | "官方 V29 没有可直接读的明文；flags=2 全是零填充" | flags=2 的 `fileinfo`/`menu_save` 是**真明文数据**（SHA==表内）；零图项的表内 SHA 亦=零数据 SHA |
| 3 | 签名覆盖范围未确认 | **签名 = ECDSA-P256 over file 0x2A0..0x142C，摘要 LE**；公钥/签名/曲线常量全部定位，官方包验证通过、badsha/dummy 验证失败 |
| 4 | 版本门语义"待取证" | `0x86867CC4`：包版本(u16@**未签名头**+0x1C) 必须**严格大于**装机版本；`+0x20&0xF==0` 可跳过版本门 |
| 5 | "跳签开关=1 跳过 ECDSA" | **同时跳过所有 per-partition SHA**（verify_enabled 门控两处） |
| 6 | 全局 key 在 `sb+0x34`，来源不明 | key 运行时从 **`0x08AB4E88`（菜单更新器）/`0x08AB4E98`（驱动）** memcpy 而来；第三槽 `0x08AB4EA8`；该区域从未被 dump |
| 7 | loader3 之后链不明 | **zboot 运行时明文已恢复**（0x80120000，SHA==官方表）；主核跳 `0x82300000`（未 dump 阶段）；loader3 实为 per-core MMU/页表初始化（页表@0x86270000..0x8627FFFF） |
| 8 | 82MiB 扫 key 无命中 | 复核：只扫了 raw key 且**没覆盖 0x08Axxxxx**，且用 10 轮验证（对 5 轮真 key 必漏）——已由 5 轮重扫翻案：key=0x08AB4E88 槽 88 常驻值（§9.1） |
| 9 | program 更新 worker 是否 SD 菜单路径存疑 | program 侧存在**完整**更新器 0x8686749E（含直接 flash 写 + 尊重跳签开关），但 hook 证据表明 SD 菜单不走它；真正刷写在复位后未恢复阶段 |

### 附：本次离线产出物的复现配方（不新增文件，均可从现有 dump 重导）

- zboot 官方明文 = `output/s5_boot_region_ram.bin[0x20000:0x20800]`（SHA `014dad69…`）
- dtb 装机明文 = `output/s5_boot_region_ram.bin[0x20800:0x21800]`（`d00dfeed`+`panasonic,pvc03v`）
- ECDSA 离线验证脚本要素：公钥 `s5_program_ram.bin[0x06F53722-0x06280000 : +64]`（字节全 LE）＋ 曲线常量 `0x06F0D8D8`(p) `0x06F0D938`(Gx) `0x06F0D958`(Gy) `0x06F0D998`(n)；消息 `S5___V29.bin[0x2A0:0x142C]` 的 SHA-256 按 LE 取整；签名 `S5___V29.bin[0x220:0x260]` r/s 各 LE。
- 分区表完整解析：见 §1.1 字段表（与 `analysis/partitions.json` 一致，另补全 16 字节 IV）。

---

## 8. 最终回答（对应任务问题）

- **(a) key 获取：已解决**——key=服务模式槽 0x88AB4E88 常驻值 `194364775255595d04e48de2b15e5c2c`，配 5 轮 AES 解开全部 41 加密条目（§9.1；破案=5 轮语义 + 16B 窗口双轮数重扫）。
- **(b) key 替换**：ECDSA 公钥在 program 分区明文内（0x06F53722），理论上刷一次自制 program 即可永久换成自己的 key；但“第一次刷写”本身被签名挡住，只能靠 O3（主动调用免验签更新器）或硬件。
- **(c) 最小刷机包**：**官方更新流程内不可行**（签名+SHA 双重绑定，§5 O5 表）。可行的替代：① **主动调用 program 侧免验签更新器**（O3：真机代码执行 + 全 41 分区官方明文包【已齐备】+ 5 轮 AES 可造合法密文，不需要 ECDSA 私钥）；② O2 实验可先无风险探明复位后阶段的接受面。
- 附带红利：装机 boot 链已闭环（§9.2）；zboot/dtb 装机明文已恢复；**全 41 分区官方明文在手（output/decrypted/）**；官方容器签名链已完全离线复现——任何自制包都能在真机测试**之前**离线验签+按 5 轮 AES 造合法密文。

---

## 9. 2026-11-24 真机实测修正（flash 取证轮，全部有实证）

> ⚠️ 本节修正上面 §0/§8 的过时结论。本轮工具：NAND 页读原语 `ll 0x86407618`（Thumb 调 0x86407619；r0=起始页, r1=页数, r2=缓冲；自初始化；每页 2176B 传输、缓冲 2112 步进，页数据=buffer[i*2112..+2048)；门全开；缓冲须 bit31=0 形式）。三轮实测共读 1152+ 页零错误。完整技术细节见 `VERIFIED_FACTS.md` §0/§0.1。

### 9.1 对 §0 第 3 条 / §8(a)（key 槽）的修正

- **槽理论平反**：0x08AB4E88/98/A8 三槽**真实存在且各有唯一字面量消费者**——
  - `0x88AB4E88` ← full updater `0x86867578` → 拷贝助手 `0x868c69ec`（memcpy 到 ctx+0x34；ctx+0x54=len、ctx+0x69=加密开关）→ `set_key 0x868550EC`（obj+0x170）。
  - `0x88AB4E98` ← 驱动更新器 `0x868c7480`。
  - `0x88AB4EA8` ← postboot `0x87f54150`（更新链请求构造器：拷 16B 到消息结构 sp+0x2c，经消息 **0xC005** 发给 program 侧）。
- **🔑 终判（2026-11-24，三次独立全量验证）**：**key 已恢复** —— 槽 88 服务模式 live 值 `194364775255595d04e48de2b15e5c2c` **就是 V29 容器真 key**，松下用 **5 轮 AES**（GM1/GX9 同款缩轮实现）。slot88 + rounds=5 → **41/41 加密条目全 PASS**（CBC、IV=条目+0x3C、SHA-256 对照签名表；另全容器解密 47/47 复验，明文在 output/decrypted/）。0x88AB4E88 槽在服务模式**常驻**真 key——该区 256B 实为 ThreadX 全局信息区（双 magic C48BC30A、64B 版本串、五个 0x7F058x00 指针、72 字符 base64 token）与 key 槽共存，旧“269 候选×41 零命中判负”系 **10 轮 AES 误验**。**路线 12（控制性更新抓 key）已取消**。槽 98（32AC1ADB…）/槽 A8 对 V29 零覆盖（驱动包/设备相关，另有用途）。
- **静态写入者猎取负结果仍成立但语义反转**：三槽无字面量写入者——因为 **key 常驻**（无需运行时写入；写入者猎取的前提“仅更新时写入”本身错了）。
- **key 已在手（两条伪造路线均打开）**：flash 全明文已实证（9.2）+ slot88 key + 5 轮 AES → flags=2 明文+签名跳过（O3）与伪造加密容器两条路线均可用；仅剩“授权”墙（ECDSA 签名不可自造）。

### 9.2 对 §0 第 5/6 条 / §8 附带红利（boot 链/flash）的修正与加强

- **装机 boot 链实测重建**（≠ V29 容器布局！）：
  - loader1@0x0（四冗余拷贝 + Thumb stub 页 + 向量表变体页）
  - 真 loader2@**0x5800**（20480B，页 11..20；描述符表驱动拷贝；SHA 3ce5d06b ≠ 容器 loader2 SHA 4a925f2e）——**此前基于"轮 1 错拼 loader2"（38912B Frankenstein）的字面量池分析全部作废**
  - **image3@0x15800**（40KB，孪生 0x2E800）= 装机版 boot 程序：ARM 向量表入口 0x50、pinmux 表（0x1a0 项→0x70029cf0）、PLIC 初始化（0x7f08xxxx）、IRQ 注册、**建 MMU 平铺页表 @0x86270000（字面量与在线实测 TTBR0 完全一致）**、**装 program @0x86280000**
  - program@0x80000 → RAM 0x86280000：**首 u32 0xe59ff070 == program RAM dump 首字**（明文+同版双重实证）
- **旧假设作废**：容器 loader3@0xA800 区装机版大部分擦除；zboot@0x3B00000 区有内容但首字 ≠ V29 zboot；**"zboot→主核跳 0x82300000 更新器阶段"退役**（0x82300000 实测=Linux 守护进程堆）→ §8 附带红利的"boot 链末级缺口收敛到 0x82300000"不再成立——装机链已完整闭环，无未知阶段。
- **§0 第 6 条加强**：flash 存明文从"推断"升为"实证"——NAND 直读回来的 loader1/2、image3 全是真 ARM 代码，program 首字与 RAM 明文逐字节一致。
- B@0x3B0000（64 页）= 分层记录区（熵带 6.3/1.1/6.0/1.1 交替、4 字符 tag 碎片"CHTK"样），身份未定，非均一压缩包；loader2 描述符表 src 值指向 0x200000..0x620000 未 dump 区（下轮候选）。

### 9.3 方法论教训（新增勘误）

- **字面量池条目直接当 Thumb 反汇编会产生"貌似合理的指令对"**——0x86867750 曾被误判为 `ldr r6,[pc,#0x220]`+`lsrs` 假阳性，后经 pc 相对 ldr 回扫平反（消费者 0x86867578 实在）。**判池条目真伪的唯一可靠方法=回扫 pc 相对引用。**
- 16 位 `ldr rX,[pc,#imm]`：判据 `(hw&0xF800)==0x4800`，imm8=`hw&0xff`，rt=`(hw>>8)&7`；32 位 LDR.W 字面量：`(hw&0xFF7F)==0xF85F`（U 位=hw1 bit7，0xF8DF 为加法形）。
- IEEE-754 双精度常量的高半字会伪装成消息 ID/小整数（"0xC005"五处命中全是镜头/曝光浮点表）。
- WORKLOG 的 7 位地址简写会丢前导 0（"0x68C6E9C"实为 0x868C6E9C）。
- GCC -O2 会重排函数顺序、拆分大立即数（mov.w+movt 组合地址）——payload 构建必须用 `.text.entry` 链接脚本钉住入口。
