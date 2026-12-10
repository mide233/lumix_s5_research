# Panasonic LUMIX DC-S5 (MC801 / V2.90) Wave-2 Deep Reverse Engineering Manual: CEVA-XM4 CDNN Format, STM32L0 `usbcharge` Protocol, Dual-Core `0x7B` Companion DSP, `koutei_kao` (`DYC0`) & Remaining Serial Buses (`I2C2..4`, `SPI0/2/5`)

> **Verification Baseline**: Official decrypted V2.90 partitions under `/work/output/decrypted/*` (`program.bin`, `postboot1/3/5.bin`, `loader2.bin`, `hm_d_nw.bin`, `hm_d_nw_sng.bin`, `hm_d_ddr.bin`, `hm_c_ddr.bin`, `usbcharge.bin`, `koutei_kao.bin`) — strictly READ-ONLY audit.
> **Evidence Tags**: `[反汇编]` = static ARM/Thumb/Thumb-2 disassembly; `[二进制解码]` = exact byte-level format parsing / zero-byte-remainder structural verification; `[推测]` = engineering inference explicitly bounded by binary evidence.

---

## Table of Contents

1. [CEVA-XM4 CDNN Binary Format (`hm_d_nw.bin` & `hm_d_nw_sng.bin`) Full Specification](#1-ceva-xm4-cdnn-binary-format-hm_d_nwbin--hm_d_nw_sngbin-full-specification)
2. [STM32L0xx `usbcharge.bin` ↔ Main SoC `UART2` (`0x7F052000`) Protocol, Charger IC (`I2C1 0x32`) & USB HID (`04DA:2381`)](#2-stm32l0xx-usbchargebin--main-soc-uart2-0x7f052000-protocol-charger-ic-i2c1-0x32--usb-hid-04da2381)
3. [Dual-Core `0x7B` Companion DSP Cluster (`Core #0 @ 0x7B000000` & `Core #1 @ 0x7B040000`), Mailbox ABI & ISA Profile](#3-dual-core-0x7b-companion-dsp-cluster-core-0--0x7b000000--core-1--0x7b040000-mailbox-abi--isa-profile)
4. [`koutei_kao.bin` (`DYC0`) Binary Format & Remaining Serial Buses (`I2C2..4`, `SPI0/2/5`)](#4-koutei_kaobin-dyc0-binary-format--remaining-serial-buses-i2c24-spi025)
5. [Wave-2 New Errata & Discrepancies Against Existing Repository Documentation](#5-wave-2-new-errata--discrepancies-against-existing-repository-documentation)

---

## 1. CEVA-XM4 CDNN Binary Format (`hm_d_nw.bin` & `hm_d_nw_sng.bin`) Full Specification

Both `hm_d_nw.bin` (multi-subject detector, 6 foreground classes) and `hm_d_nw_sng.bin` (single-person/face detector, 2 foreground classes) are 4 MiB (`0x400000` B) flash partitions containing a **256-byte Panasonic outer wrapper (`0x000..0x0FF`)** immediately followed by a **native CEVA-XM4 CDNN v3 network binary (`0x100..end`)** and `0xFF` erased-flash padding to `0x400000` `[二进制解码]`. Every single byte of both files has been parsed and accounted for with **0 bytes remainder**.

### 1.1 Outer Panasonic Wrapper (`+0x000..+0x0FF`, 256 Bytes) `[二进制解码][反汇编]`

| Offset | Type | `hm_d_nw.bin` (6 fg classes) | `hm_d_nw_sng.bin` (2 fg classes) | Verified Semantics |
| :---: | :---: | :--- | :--- | :--- |
| `+0x00` | `char[4]` | `"CDNN"` (`0x4E4E4443`) | `"CDNN"` (`0x4E4E4443`) | Magic word (checked by ARM loader `0x067E0770/79C` on warm resume) |
| `+0x04` | `u32` | `0x0000801F` | `0x0000801F` | Format version / wrapper flags |
| `+0x08` | `u32` | `0x00000100` | `0x00000100` | Byte offset to native CEVA-XM4 CDNN header (`256 B`) |
| `+0x0C` | `u32` | **`0x01C00000`** (28.0 MiB) | **`0x00F00000`** (15.0 MiB) | Required XM4 external scratch/workspace RAM size (ARM enforces `<= 0x01D08000` = 29.03 MiB at `0x067E0782/7AE`!) |
| `+0x10` | `u16` | **`6`** (`0x0006`) | **`2`** (`0x0002`) | Number of foreground detection classes (ARM enforces exact `== 6` for `hm_d_nw` at `0x067E0788`, exact `== 2` for `hm_d_nw_sng` at `0x067E07B4`!) |
| `+0x12` | `u16` | `0x0020` (32) | `0x0020` (32) | Class name table entry stride in bytes |
| `+0x14` | `u32` | `0x00000020` | `0x00000020` | Class name table offset from start of file |
| `+0x18..+0x1F` | `u8[8]` | `32 00 00 31 00 31 04 00` | `00 00 00 00 00 00 00 00` | Model build tag / reserved metadata (unchecked by ARM) `[二进制解码][推测]` |
| `+0x20..+0xFF` | `char[7][32]` | `[0] "__background__"`<br>`[1] "person"`<br>`[2] "person_face"`<br>`[3] "animal"`<br>`[4] "animal_face"`<br>`[5] "bird"`<br>`[6] "bird_face"` | `[0] "__background__"`<br>`[1] "person"`<br>`[2] "person_face"`<br>(`+0x80..+0xFF` zero-filled) | Fixed-stride 32 B NUL-terminated class name table (`num_fg_classes + 1` entries) |

### 1.2 Native CEVA-XM4 CDNN Container Header (`+0x100..+0x53F` / `+0x44F`) `[二进制解码]`

```c
/* Native CEVA-XM4 CDNN v3 Header starting at file offset 0x100 [二进制解码] */
struct cdnn_preamble {
    uint32_t format_version;    /* +0x100: 3 */
    char     target_arch[12];   /* +0x104: "XM4\0..." (12 bytes) */
}; /* 16 bytes -> graph_section starts at 0x110 */

struct cdnn_graph_header {
    uint32_t sub_version;       /* +0x110: 1 */
    uint32_t graph_size;        /* +0x114: 0x000087B0 (34,736 B) / 0x000077E0 (30,688 B) */
                                /*         weights_start = 0x110 + graph_size = 0x88C0 / 0x78F0 */
    uint32_t weights_size;      /* +0x118: 0x003336A0 (3,356,320 B) / 0x00304F20 (3,165,984 B) */
                                /*         payload_end = 0x110 + graph_size + weights_size = 0x33BF60 / 0x30C810 */
    uint32_t net_name_len;      /* +0x11C: 12 (includes NUL) */
    char     net_name[12];      /* +0x120: "PVANET-lite\0" */
    uint32_t num_layers;        /* +0x12C: 117 (0x75) in hm_d_nw / 97 (0x61) in hm_d_nw_sng */
    uint8_t  global_flags[24];  /* +0x130: 01 01 01 00 00 00 01 00 00 00 01 00 00 00 01 00 00 00 01 01 00 00 00 00 */
    uint32_t num_outputs;       /* +0x148: 12 (6 proposals × 2 ports: rois, scores) / 4 (2 proposals × 2 ports) */
    struct { uint32_t layer_idx; uint32_t port_idx; } outputs[num_outputs];
                                /* hm_d_nw: (111,0),(111,1)..(116,0),(116,1); hm_d_nw_sng: (95,0),(95,1),(96,0),(96,1) */
    uint32_t num_exec_groups;   /* +0x1AC (hm_d_nw): 37 (0x25) / +0x16C (hm_d_nw_sng): 29 (0x1D) */
    /* Repeated num_exec_groups times (execution schedule / sub-network grouping): */
    /*   uint32_t count; uint32_t group_id; uint32_t target_id (0=XM4); uint32_t layer_indices[count]; */
};
/* Followed immediately at 0x540 (hm_d_nw) / 0x450 (hm_d_nw_sng) by num_layers layer descriptors,
 * padded with 0x00 to 16-byte boundary at 0x110 + graph_size (0x88C0 / 0x78F0). */
```

- **Exact End-of-Blob & Padding Verification** `[二进制解码]`:
  - `hm_d_nw.bin`: `0x110 + 0x87B0 + 0x3336A0 = 0x33BF60` (`3,391,328 B`); bytes `0x33BF60..0x3FFFFF` are pure `0xFF` flash padding.
  - `hm_d_nw_sng.bin`: `0x110 + 0x77E0 + 0x304F20 = 0x30C810` (`3,196,944 B`); bytes `0x30C810..0x3FFFFF` are pure `0xFF` flash padding.

### 1.3 Layer Descriptor Binary Schema (All 8 Active Layer Types) `[二进制解码]`

Every layer record begins with a **21-byte + `name_len` common header**:

```c
struct cdnn_layer_hdr {
    uint32_t orig_caffe_id;   /* Original compiler/Caffe node ID (0..311) */
    uint8_t  reserved0;       /* Always 0x00 */
    uint32_t has_weights;     /* 1 for Conv (type 1), 0 for all other types */
    uint32_t layer_type;      /* Enum: 1=Conv/Deconv, 5=Pool, 6=Input, 8=Reshape,
                               *       9=Concat, 10=Slice, 24=Proposal, 29=Softmax */
    uint32_t struct_ver;      /* Always 0x1C (28) */
    uint32_t name_len;        /* String length including NUL */
    char     name[name_len];  /* NUL-terminated ASCII layer name */
    /* Type-specific body immediately follows (no padding): */
};
```

| Type ID | Layer Class (`hm_d_ddr` RTTI) | Count (`nw` / `sng`) | Body Size (B) | Exact Binary Body Layout (Offsets Relative to Start of Body) `[二进制解码]` |
| :---: | :--- | :---: | :---: | :--- |
| **`0x06`** | `InputLayer` | 1 / 1 | `195` | `+0x00`: `u8 f0, f1`, `u32 slot(0)`, `u8 n_in(1)`, `i32 src(-1,-1)`, `u8 n_out(1)`, `u32 out_fl(1)`, `u8 n_sc(1)`, `u8 bits(16)`, `f32 out_scale[10]` (`+0x16`: `6.3173e-3`); `+0x5A`: `u16 H(256), u16 W(384)`; `+0x6C`: `u32 stride_w(386=0x182)`; `+0x74`: `u32 dt(5), u32 bits(8)`, `f32 mean_scale[10]` (`+0x7C`: `1/128 = 0.0078125f` = Q7, followed by nine `1.0f`); `+0xA2`: `u32 hist_sz(0x40)`, `dims(1,1,1,16)`, `dt(5)`, `bits(16)`. |
| **`0x01`** | `ConvLayer` / `CNNHAConvLayer` | 66 / 62 | `374` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 n_in(1)`, `u32 src_idx, src_port`, `u8 n_out(1)`, `u32 out_fl`, `u8 n_sc(1)`, `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x16`); `+0x48`: `u32 C_out`, `u8 kw, kh`, `u32 sw, sh, dw, dh, px, py`; `+0x66`: `u32 is_deconv, deconv_px, deconv_py`; `+0x72`: `u16 groups` (`1` or `256` for `upsample`); `+0x74`: `u8 has_relu` (`1`=ReLU, `0`=linear); `+0x7A`: `u16 pack_group` (`4` for 3×3 SIMD, `1` for 1×1/4×4); `+0x7C`: `u8 conv_mode` (`1`=conv, `2`=deconv); `+0x82`: **Weight Tensor Desc** `{u32 byte_sz, u32 d0, d1, d2, d3, u32 dtype(24), u32 qbits(8), f32 w_scale[10]}`; `+0xC6`: **Bias Tensor Desc** `{u32 byte_sz, u32 d0(C_out), d1(1), d2(1), d3(2), u32 dtype(25), u32 bits(32), f32 b_scale[10]}`; `+0x10E`: `f32 out_scale_dup[10]`; `+0x15E`: `u32 relu_type` (`1`=ReLU, `0`=None); `+0x162`: `16 B` saturation clamp constants (`FFFF7FFF FFFF7F7F ×2`), `+0x172`: `u32 trailing(8)`. |
| **`0x05`** | `PoolLayer` | 3 / 3 | `151` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 pool_type(1=MAX)`, `u8 n_in(1)`, `u32 src_idx, src_port`, `u8 n_out(1)`, `u32 out_fl`, `u8 n_sc(1)`, `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x17`); `+0x4D`: `u32 kw(3), kh(3), sw(2), sh(2), px(0), py(0)`; `+0x69`: `f32 out_scale_dup[10]`; `+0x93`: `u32 trailing(8)`. |
| **`0x0A`** | `SliceLayer` | 11 / 11 | `93` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 n_in(1)`, `u32 src_idx, src_port`, `u8 n_out(2)` (port 0 & port 1), `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x22`); `+0x54`: `u8 axis(1=channel)`, `u32 n_pts(1)`, `u32 slice_point` (`16`, `32`, or `64`). |
| **`0x09`** | `ConcatLayer` | 12 / 12 | `89` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 n_in(3)`, `3×{u32 src_idx, src_port}`, `u8 n_out(1)`, `u32 out_fl(0x11)`, `u8 n_sc(1)`, `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x26`), `+0x58`: `u8 axis(1=channel)`. |
| **`0x08`** | `ReshapeLayer` | 12 / 4 | `89` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 n_in(1)`, `u32 src_idx, src_port`, `u8 n_out(1)`, `u32 out_fl`, `u8 flag`, **`+0x15`: `u32 N(1), C, H, W`** (`1×2×400×24` pre-softmax, `1×50×16×24` post-softmax), `u8 n_sc(1)`, `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x27`). |
| **`0x1D`** | `CrossChannelOperationLayer` (Softmax) | 6 / 2 | `78` | `+0x00`: `u8 f0, f1`, `u32 slot`, `u8 n_in(1)`, `u32 src_idx, src_port`, `u8 n_out(1)`, `u32 out_fl(0)`, `u8 n_sc(1)`, `u8 act_bits(16)`, `f32 out_scale[10]` (`+0x16`: `0x38800000 = 2^-14 = 6.1035e-5` = Q14); `+0x48`: `u8 op(2=Softmax), u32 mode(4), u8 axis(1)`. |
| **`0x18`** | `ProposalLayer` | 6 / 2 | `132` | `+0x00`: `u8 f0(1), f1(1)`, `u32 slot(0x41)`, `u8 n_in(3)`, `3×{u32 src_idx, src_port}` (`[rpn_cls_probK_reshape, rpn_bbox_pred, (-1,-1)]`), `u8 n_out(2)` (`rois`, `scores`), `u32 out_fl[2] = {1, 1}`, `u8 n_sc(1)`, `u8 bits(16)`, `f32 out_scale[10]` (`+0x2A`: `0.125f` = Q3); **`+0x5C`: `u32 feat_stride(16), base_size(16), min_size(16), num_ratios(5), num_scales(5), pre_nms_top_n(3000), post_nms_top_n(30), f32 nms_thresh(0.30f), u32 reserved[2] = {4, 4}`**. |

### 1.4 Weight Storage, Quantization & Proposal Anchor/LUT Layout (`0x88C0..0x33BF60`) `[二进制解码]`

All constant blobs are packed **strictly sequentially in layer index order** starting at `weights_start = 0x110 + graph_size`, with **zero gaps or internal headers**:

1. **Input Mean-Subtraction Plane (`0x0088C0`, `0x30400 = 197,632 B`)**:
   - Single-channel grayscale Y input (`1 × 256 × 384`, row-padded to stride **`386`** pixels = `0x304` B/row; `256 × 386 × 2 = 0x30400` B).
   - Stored as **16-bit signed LE Q7 fixed point**: every active pixel is `0x3A80 = 14,976` → `14,976 × (1/128) = 117.0` (ImageNet luma mean). The 2 trailing pad pixels per row hold uninitialized generator bytes.
2. **Input 16-Bin Calibration Histogram (`0x038CC0`, `0x40 = 64 B`)**:
   - `16 × uint32_t`: `{0, 0, 0, 7, 1271, 6077, 8533, 17801, 43493, 16373, 2229, 1692, 520, 308, 0, 0}` (identical in both models).
3. **Conv Weights & Biases (`0x038D00..0x33B1DF`, `0x3024E0 = 3,155,168 B` in `hm_d_nw`; `0x2D4660 = 2,967,136 B` in `hm_d_nw_sng`)**:
   - **Weights (`dtype = 24`)**: Stored as **16-bit signed LE (`int16_t`, 2 bytes/element)** despite the `qbits = 8` metadata tag (the XM4 MAC consumes 16-bit pre-expanded SIMD tiles). Layout:
     - `3×3` Conv (`pack_group = 4`): **`[C_out, C_in / 4, 1, 4 × 3 × 3 = 36]`** (`int16_t`).
     - `1×1` Conv (`pack_group = 1`): **`[C_out_aligned4, C_in, 1, 1]`** (`int16_t`; `rpn_cls_score1..6` pads `C_out = 50 → 52` for 4-lane alignment).
     - `4×4` Conv (`conv1`, `C_in = 1`): **`[32, 1, 1, 16]`** (`int16_t`); `upsample` (`deconv`, `groups = 256`): **`[256, 1, 1, 16]`** (`int16_t`, bilinear upsampling kernel).
   - **Biases (`dtype = 25`, `bits = 32`)**: Stored as **`[C_out, 1, 1, 2]` of `int32_t`** (`8 bytes` per output channel — **two identical copies of each `int32_t` bias** for XM4 dual-lane SIMD accumulator preload!). Dequantization relation verified across all layers: `b_scale ≈ in_scale × w_scale` (symmetric zero-point = `0` everywhere).
   - **Activations**: All intermediate feature maps use **symmetric 16-bit signed fixed-point (`act_bits = 16`, zero-point = `0`)** with per-layer `float32 out_scale` (`real_val = int16_val × out_scale`; e.g., `rpn_cls_score*` uses exact Q11 `2^-11 = 4.8828e-4`, `rpn_cls_prob*` uses exact Q14 `2^-14 = 6.1035e-5`, `rpn_bbox_pred` uses exact Q15 `2^-15 = 3.0518e-5`).
4. **Proposal Anchor & `exp()` LUT Blocks (`0x33B1E0..0x33BF5F`, `6 × 0x240 = 0xD80 B` in `hm_d_nw`; `2 × 0x240 = 0x480 B` in `hm_d_nw_sng`)**:
   - Identical 576-byte (`0x240`) block repeated once per `proposalK` head:
     - `+0x000..+0x01F` (`float32[8]`): **5 Anchor Aspect Ratios** = **`[0.5, 0.667, 1.0, 1.5, 2.0]`** (+ 3 zeros).
     - `+0x020..+0x03F` (`float32[8]`): **5 Anchor Scales** = **`[3.0, 6.0, 9.0, 16.0, 32.0]`** (+ 3 zeros) → `5 × 5 = 25` anchors/cell (`base_size = 16`, spanning `48 px .. 512 px` over `16 × 24` RPN grid = `9,600` raw anchors per class).
     - `+0x040..+0x13F` (`uint16_t[128]`): Fixed-point **`exp(x)` lookup table** (`84, 89, 95, ..., 63168, 0xFFFF` saturated; step ratio `exp(1/16) ≈ 1.0645`) for `dw`/`dh` bounding-box decoding.
     - `+0x140..+0x23F` (`int16_t[128]`): Secondary 128-entry fixed-point interpolation/tail LUT (`584 .. 32758 .. 0`) used by `XM4ProposalKernel`.

### 1.5 Complete 117-Layer PVANET-lite Architecture Table (`hm_d_nw.bin`) `[二进制解码]`

> **Topology Finding**: Contrary to earlier notes (`DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` L561), neither model uses Faster R-CNN `ROIPooling` + `DetectionOutput`! Both are **single-stage multi-head RPN detectors**: shared PVANET-lite backbone (layers `0..85`, **100% structurally identical across `hm_d_nw` and `hm_d_nw_sng`**, producing a fused multi-scale `544×16×24` → `448×16×24` feature map) feeding **`K` class-specific RPN classification heads** (`rpn_cls_score1..K → Reshape → Softmax → Reshape`, `K=6` or `2`), **1 shared class-agnostic `rpn_bbox_pred` head** (`100×16×24`), and **`K` independent `Proposal` NMS heads** (`proposal1..K`, `post_nms_top_n = 30`, `nms_thresh = 0.30`).

| Idx | Type | Layer Name | Inputs | In `(C×H×W)` | Out `(C×H×W)` | Kernel | Stride/Pad | Attrs | Out Scale (`float32`) | Weight/Param Off / Size | Bias Off / Size |
|---:|:---|:---|:---|:---|:---|:---:|:---:|:---|:---:|:---|:---|
| 0 | Input | `data` | `-1:-1` | `1×256×384` | `1×256×384` | - | - | - | `6.3173e-03` | `0x0088C0` / `0x30440` | — |
| 1 | Conv | `conv1` | `0` | `1×256×384` | `32×128×192` | 4x4 | 2/1 | ReLU=1 | `3.9101e-04` | `0x038D00` / `0x400` | `0x039100` / `0x100` |
| 2 | Conv | `conv2` | `1` | `32×128×192` | `48×64×96` | 3x3 | 2/1 | ReLU=1 | `4.3257e-04` | `0x039200` / `0x6C00` | `0x03FE00` / `0x180` |
| 3 | Conv | `conv3` | `2` | `48×64×96` | `96×32×48` | 3x3 | 2/1 | ReLU=1 | `1.5653e-04` | `0x03FF80` / `0x14400` | `0x054380` / `0x300` |
| 4 | Pool | `inc3a/pool1` | `3` | `96×32×48` | `96×16×24` | 3x3 | 2/0 | MAX | `2.3018e-04` | — | — |
| 5 | Conv | `inc3a/conv1` | `4` | `96×16×24` | `96×16×24` | 1x1 | 1/0 | ReLU=1 | `2.2176e-04` | `0x054680` / `0x4800` | `0x058E80` / `0x300` |
| 6 | Conv | `uconv312` | `3` | `96×32×48` | `32×32×48` | 1x1 | 1/0 | ReLU=1 | `2.7220e-04` | `0x059180` / `0x1800` | `0x05A980` / `0x100` |
| 7 | Slice | `slice313` | `6` | `32×32×48` | `16×32×48` | - | - | sp=16 | `2.7220e-04` | — | — |
| 8 | Conv | `inc3a/conv3_2` | `7` | `16×32×48` | `64×16×24` | 3x3 | 2/1 | ReLU=1 | `2.2176e-04` | `0x05AA80` / `0x4800` | `0x05F280` / `0x200` |
| 9 | Conv | `inc3a/conv5_2` | `7:1` | `16×32×48` | `32×32×48` | 3x3 | 1/1 | ReLU=1 | `2.1408e-04` | `0x05F480` / `0x2400` | `0x061880` / `0x100` |
| 10 | Conv | `inc3a/conv5_3` | `9` | `32×32×48` | `32×16×24` | 3x3 | 2/1 | ReLU=1 | `2.2176e-04` | `0x061980` / `0x4800` | `0x066180` / `0x100` |
| 11 | Concat | `inc3a` | `5,8,10` | `96×16×24` | `192×16×24` | - | - | n=3 | `2.2176e-04` | — | — |
| 12 | Conv | `inc3b/conv1` | `11` | `192×16×24` | `96×16×24` | 1x1 | 1/0 | ReLU=1 | `2.5022e-04` | `0x066280` / `0x9000` | `0x06F280` / `0x300` |
| 13 | Conv | `uconv314` | `11` | `192×16×24` | `32×16×24` | 1x1 | 1/0 | ReLU=1 | `3.0535e-04` | `0x06F580` / `0x3000` | `0x072580` / `0x100` |
| 14 | Slice | `slice315` | `13` | `32×16×24` | `16×16×24` | - | - | sp=16 | `3.0535e-04` | — | — |
| 15 | Conv | `inc3b/conv3_2` | `14` | `16×16×24` | `64×16×24` | 3x3 | 1/1 | ReLU=1 | `2.5022e-04` | `0x072680` / `0x4800` | `0x076E80` / `0x200` |
| 16 | Conv | `inc3b/conv5_2` | `14:1` | `16×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `2.0163e-04` | `0x077080` / `0x2400` | `0x079480` / `0x100` |
| 17 | Conv | `inc3b/conv5_3` | `16` | `32×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `2.5022e-04` | `0x079580` / `0x4800` | `0x07DD80` / `0x100` |
| 18 | Concat | `inc3b` | `12,15,17` | `96×16×24` | `192×16×24` | - | - | n=3 | `2.5022e-04` | — | — |
| 19 | Conv | `inc3c/conv1` | `18` | `192×16×24` | `96×16×24` | 1x1 | 1/0 | ReLU=1 | `5.6969e-04` | `0x07DE80` / `0x9000` | `0x086E80` / `0x300` |
| 20 | Conv | `uconv316` | `18` | `192×16×24` | `32×16×24` | 1x1 | 1/0 | ReLU=1 | `2.6300e-04` | `0x087180` / `0x3000` | `0x08A180` / `0x100` |
| 21 | Slice | `slice317` | `20` | `32×16×24` | `16×16×24` | - | - | sp=16 | `2.6300e-04` | — | — |
| 22 | Conv | `inc3c/conv3_2` | `21` | `16×16×24` | `64×16×24` | 3x3 | 1/1 | ReLU=1 | `5.6969e-04` | `0x08A280` / `0x4800` | `0x08EA80` / `0x200` |
| 23 | Conv | `inc3c/conv5_2` | `21:1` | `16×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `1.6466e-04` | `0x08EC80` / `0x2400` | `0x091080` / `0x100` |
| 24 | Conv | `inc3c/conv5_3` | `23` | `32×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `5.6969e-04` | `0x091180` / `0x4800` | `0x095980` / `0x100` |
| 25 | Concat | `inc3c` | `19,22,24` | `96×16×24` | `192×16×24` | - | - | n=3 | `5.6969e-04` | — | — |
| 26 | Conv | `inc3d/conv1` | `25` | `192×16×24` | `96×16×24` | 1x1 | 1/0 | ReLU=1 | `8.5840e-04` | `0x095A80` / `0x9000` | `0x09EA80` / `0x300` |
| 27 | Conv | `uconv318` | `25` | `192×16×24` | `32×16×24` | 1x1 | 1/0 | ReLU=1 | `4.5364e-04` | `0x09ED80` / `0x3000` | `0x0A1D80` / `0x100` |
| 28 | Slice | `slice319` | `27` | `32×16×24` | `16×16×24` | - | - | sp=16 | `4.5364e-04` | — | — |
| 29 | Conv | `inc3d/conv3_2` | `28` | `16×16×24` | `64×16×24` | 3x3 | 1/1 | ReLU=1 | `8.5840e-04` | `0x0A1E80` / `0x4800` | `0x0A6680` / `0x200` |
| 30 | Conv | `inc3d/conv5_2` | `28:1` | `16×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `2.7985e-04` | `0x0A6880` / `0x2400` | `0x0A8C80` / `0x100` |
| 31 | Conv | `inc3d/conv5_3` | `30` | `32×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `8.5840e-04` | `0x0A8D80` / `0x4800` | `0x0AD580` / `0x100` |
| 32 | Concat | `inc3d` | `26,29,31` | `96×16×24` | `192×16×24` | - | - | n=3 | `8.5840e-04` | — | — |
| 33 | Conv | `inc3e/conv1` | `32` | `192×16×24` | `96×16×24` | 1x1 | 1/0 | ReLU=1 | `1.3499e-03` | `0x0AD680` / `0x9000` | `0x0B6680` / `0x300` |
| 34 | Conv | `uconv320` | `32` | `192×16×24` | `32×16×24` | 1x1 | 1/0 | ReLU=1 | `6.6847e-04` | `0x0B6980` / `0x3000` | `0x0B9980` / `0x100` |
| 35 | Slice | `slice321` | `34` | `32×16×24` | `16×16×24` | - | - | sp=16 | `6.6847e-04` | — | — |
| 36 | Conv | `inc3e/conv3_2` | `35` | `16×16×24` | `64×16×24` | 3x3 | 1/1 | ReLU=1 | `1.3499e-03` | `0x0B9A80` / `0x4800` | `0x0BE280` / `0x200` |
| 37 | Conv | `inc3e/conv5_2` | `35:1` | `16×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `7.8491e-04` | `0x0BE480` / `0x2400` | `0x0C0880` / `0x100` |
| 38 | Conv | `inc3e/conv5_3` | `37` | `32×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `1.3499e-03` | `0x0C0980` / `0x4800` | `0x0C5180` / `0x100` |
| 39 | Concat | `inc3e` | `33,36,38` | `96×16×24` | `192×16×24` | - | - | n=3 | `1.3499e-03` | — | — |
| 40 | Pool | `inc4a/pool1` | `39` | `192×16×24` | `192×8×12` | 3x3 | 2/0 | MAX | `1.5104e-03` | — | — |
| 41 | Conv | `inc4a/conv1` | `40` | `192×8×12` | `128×8×12` | 1x1 | 1/0 | ReLU=1 | `1.0006e-03` | `0x0C5280` / `0xC000` | `0x0D1280` / `0x400` |
| 42 | Conv | `uconv322` | `39` | `192×16×24` | `48×16×24` | 1x1 | 1/0 | ReLU=1 | `1.3499e-03` | `0x0D1680` / `0x4800` | `0x0D5E80` / `0x180` |
| 43 | Slice | `slice323` | `42` | `48×16×24` | `32×16×24` | - | - | sp=32 | `1.3499e-03` | — | — |
| 44 | Conv | `inc4a/conv3_2` | `43` | `32×16×24` | `96×8×12` | 3x3 | 2/1 | ReLU=1 | `1.0006e-03` | `0x0D6000` / `0xD800` | `0x0E3800` / `0x300` |
| 45 | Conv | `inc4a/conv5_2` | `43:1` | `16×16×24` | `32×16×24` | 3x3 | 1/1 | ReLU=1 | `1.0559e-03` | `0x0E3B00` / `0x2400` | `0x0E5F00` / `0x100` |
| 46 | Conv | `inc4a/conv5_3` | `45` | `32×16×24` | `32×8×12` | 3x3 | 2/1 | ReLU=1 | `1.0006e-03` | `0x0E6000` / `0x4800` | `0x0EA800` / `0x100` |
| 47 | Concat | `inc4a` | `41,44,46` | `128×8×12` | `256×8×12` | - | - | n=3 | `1.0006e-03` | — | — |
| 48 | Conv | `inc4b/conv1` | `47` | `256×8×12` | `128×8×12` | 1x1 | 1/0 | ReLU=1 | `8.7311e-04` | `0x0EA900` / `0x10000` | `0x0FA900` / `0x400` |
| 49 | Conv | `uconv324` | `47` | `256×8×12` | `48×8×12` | 1x1 | 1/0 | ReLU=1 | `7.4803e-04` | `0x0FAD00` / `0x6000` | `0x100D00` / `0x180` |
| 50 | Slice | `slice325` | `49` | `48×8×12` | `32×8×12` | - | - | sp=32 | `7.4803e-04` | — | — |
| 51 | Conv | `inc4b/conv3_2` | `50` | `32×8×12` | `96×8×12` | 3x3 | 1/1 | ReLU=1 | `8.7311e-04` | `0x100E80` / `0xD800` | `0x10E680` / `0x300` |
| 52 | Conv | `inc4b/conv5_2` | `50:1` | `16×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `4.8863e-04` | `0x10E980` / `0x2400` | `0x110D80` / `0x100` |
| 53 | Conv | `inc4b/conv5_3` | `52` | `32×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `8.7311e-04` | `0x110E80` / `0x4800` | `0x115680` / `0x100` |
| 54 | Concat | `inc4b` | `48,51,53` | `128×8×12` | `256×8×12` | - | - | n=3 | `8.7311e-04` | — | — |
| 55 | Conv | `inc4c/conv1` | `54` | `256×8×12` | `128×8×12` | 1x1 | 1/0 | ReLU=1 | `8.6924e-04` | `0x115780` / `0x10000` | `0x125780` / `0x400` |
| 56 | Conv | `uconv326` | `54` | `256×8×12` | `48×8×12` | 1x1 | 1/0 | ReLU=1 | `8.9061e-04` | `0x125B80` / `0x6000` | `0x12BB80` / `0x180` |
| 57 | Slice | `slice327` | `56` | `48×8×12` | `32×8×12` | - | - | sp=32 | `8.9061e-04` | — | — |
| 58 | Conv | `inc4c/conv3_2` | `57` | `32×8×12` | `96×8×12` | 3x3 | 1/1 | ReLU=1 | `8.6924e-04` | `0x12BD00` / `0xD800` | `0x139500` / `0x300` |
| 59 | Conv | `inc4c/conv5_2` | `57:1` | `16×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `4.7202e-04` | `0x139800` / `0x2400` | `0x13BC00` / `0x100` |
| 60 | Conv | `inc4c/conv5_3` | `59` | `32×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `8.6924e-04` | `0x13BD00` / `0x4800` | `0x140500` / `0x100` |
| 61 | Concat | `inc4c` | `55,58,60` | `128×8×12` | `256×8×12` | - | - | n=3 | `8.6924e-04` | — | — |
| 62 | Conv | `inc4d/conv1` | `61` | `256×8×12` | `128×8×12` | 1x1 | 1/0 | ReLU=1 | `1.1535e-03` | `0x140600` / `0x10000` | `0x150600` / `0x400` |
| 63 | Conv | `uconv328` | `61` | `256×8×12` | `48×8×12` | 1x1 | 1/0 | ReLU=1 | `1.6714e-03` | `0x150A00` / `0x6000` | `0x156A00` / `0x180` |
| 64 | Slice | `slice329` | `63` | `48×8×12` | `32×8×12` | - | - | sp=32 | `1.6714e-03` | — | — |
| 65 | Conv | `inc4d/conv3_2` | `64` | `32×8×12` | `96×8×12` | 3x3 | 1/1 | ReLU=1 | `1.1535e-03` | `0x156B80` / `0xD800` | `0x164380` / `0x300` |
| 66 | Conv | `inc4d/conv5_2` | `64:1` | `16×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `8.9709e-04` | `0x164680` / `0x2400` | `0x166A80` / `0x100` |
| 67 | Conv | `inc4d/conv5_3` | `66` | `32×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `1.1535e-03` | `0x166B80` / `0x4800` | `0x16B380` / `0x100` |
| 68 | Concat | `inc4d` | `62,65,67` | `128×8×12` | `256×8×12` | - | - | n=3 | `1.1535e-03` | — | — |
| 69 | Conv | `inc4e/conv1` | `68` | `256×8×12` | `128×8×12` | 1x1 | 1/0 | ReLU=1 | `1.4819e-03` | `0x16B480` / `0x10000` | `0x17B480` / `0x400` |
| 70 | Conv | `uconv330` | `68` | `256×8×12` | `48×8×12` | 1x1 | 1/0 | ReLU=1 | `1.4366e-02` | `0x17B880` / `0x6000` | `0x181880` / `0x180` |
| 71 | Slice | `slice331` | `70` | `48×8×12` | `32×8×12` | - | - | sp=32 | `1.4366e-02` | — | — |
| 72 | Conv | `inc4e/conv3_2` | `71` | `32×8×12` | `96×8×12` | 3x3 | 1/1 | ReLU=1 | `1.4819e-03` | `0x181A00` / `0xD800` | `0x18F200` / `0x300` |
| 73 | Conv | `inc4e/conv5_2` | `71:1` | `16×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `3.3039e-03` | `0x18F500` / `0x2400` | `0x191900` / `0x100` |
| 74 | Conv | `inc4e/conv5_3` | `73` | `32×8×12` | `32×8×12` | 3x3 | 1/1 | ReLU=1 | `1.4819e-03` | `0x191A00` / `0x4800` | `0x196200` / `0x100` |
| 75 | Concat | `inc4e` | `69,72,74` | `128×8×12` | `256×8×12` | - | - | n=3 | `1.4819e-03` | — | — |
| 76 | Conv | `upsample` | `75` | `256×8×12` | `256×16×24` | 4x4 | 2/1 | Deconv g=256 | `1.3499e-03` | `0x196300` / `0x8000` | `0x19E300` / `0x800` |
| 77 | Pool | `downsample` | `3` | `96×32×48` | `96×16×24` | 3x3 | 2/0 | MAX | `1.3499e-03` | — | — |
| 78 | Concat | `concat` | `77,39,76` | `96×16×24` | `544×16×24` | - | - | n=3 | `1.3499e-03` | — | — |
| 79 | Conv | `uconv332` | `78` | `544×16×24` | `192×16×24` | 1x1 | 1/0 | ReLU=1 | `3.4817e-04` | `0x19EB00` / `0x33000` | `0x1D1B00` / `0x600` |
| 80 | Slice | `slice333` | `79` | `192×16×24` | `64×16×24` | - | - | sp=64 | `3.4817e-04` | — | — |
| 81 | Conv | `rpn_5_1_conv` | `80` | `64×16×24` | `128×16×24` | 3x3 | 1/1 | ReLU=1 | `6.4565e-05` | `0x1D2100` / `0x24000` | `0x1F6100` / `0x400` |
| 82 | Conv | `rpn_5_2_conv` | `81` | `128×16×24` | `128×16×24` | 3x3 | 1/1 | ReLU=1 | `2.7707e-04` | `0x1F6500` / `0x48000` | `0x23E500` / `0x400` |
| 83 | Conv | `rpn_3_1_conv` | `80:1` | `128×16×24` | `256×16×24` | 3x3 | 1/1 | ReLU=1 | `2.7707e-04` | `0x23E900` / `0x90000` | `0x2CE900` / `0x800` |
| 84 | Conv | `rpn_1_conv` | `78` | `544×16×24` | `64×16×24` | 1x1 | 1/0 | ReLU=1 | `2.7707e-04` | `0x2CF100` / `0x11000` | `0x2E0100` / `0x200` |
| 85 | Concat | `concat2` | `82,83,84` | `128×16×24` | `448×16×24` | - | - | n=3 | `2.7707e-04` | — | — |
| 86 | Conv | `rpn_cls_score1` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x2E0300` / `0xB600` | `0x2EB900` / `0x1A0` |
| 87 | Reshape | `rpn_cls_score1_reshape` | `86` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 88 | Softmax | `rpn_cls_prob1` | `87` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 89 | Reshape | `rpn_cls_prob1_reshape` | `88` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 90 | Conv | `rpn_cls_score2` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x2EBAA0` / `0xB600` | `0x2F70A0` / `0x1A0` |
| 91 | Reshape | `rpn_cls_score2_reshape` | `90` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 92 | Softmax | `rpn_cls_prob2` | `91` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 93 | Reshape | `rpn_cls_prob2_reshape` | `92` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 94 | Conv | `rpn_cls_score3` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x2F7240` / `0xB600` | `0x302840` / `0x1A0` |
| 95 | Reshape | `rpn_cls_score3_reshape` | `94` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 96 | Softmax | `rpn_cls_prob3` | `95` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 97 | Reshape | `rpn_cls_prob3_reshape` | `96` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 98 | Conv | `rpn_cls_score4` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x3029E0` / `0xB600` | `0x30DFE0` / `0x1A0` |
| 99 | Reshape | `rpn_cls_score4_reshape` | `98` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 100 | Softmax | `rpn_cls_prob4` | `99` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 101 | Reshape | `rpn_cls_prob4_reshape` | `100` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 102 | Conv | `rpn_cls_score5` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x30E180` / `0xB600` | `0x319780` / `0x1A0` |
| 103 | Reshape | `rpn_cls_score5_reshape` | `102` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 104 | Softmax | `rpn_cls_prob5` | `103` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 105 | Reshape | `rpn_cls_prob5_reshape` | `104` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 106 | Conv | `rpn_cls_score6` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x319920` / `0xB600` | `0x324F20` / `0x1A0` |
| 107 | Reshape | `rpn_cls_score6_reshape` | `106` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 108 | Softmax | `rpn_cls_prob6` | `107` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 109 | Reshape | `rpn_cls_prob6_reshape` | `108` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 110 | Conv | `rpn_bbox_pred` | `85` | `448×16×24` | `100×16×24` | 1x1 | 1/0 | ReLU=0 | `3.0518e-05` | `0x3250C0` / `0x15E00` | `0x33AEC0` / `0x320` |
| 111 | Proposal | `proposal1` | `89,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33B1E0` / `0x240` | — |
| 112 | Proposal | `proposal2` | `93,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33B420` / `0x240` | — |
| 113 | Proposal | `proposal3` | `97,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33B660` / `0x240` | — |
| 114 | Proposal | `proposal4` | `101,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33B8A0` / `0x240` | — |
| 115 | Proposal | `proposal5` | `105,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33BAE0` / `0x240` | — |
| 116 | Proposal | `proposal6` | `109,110,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x33BD20` / `0x240` | — |

#### `hm_d_nw_sng.bin` Difference Summary (97 Layers Total) `[二进制解码]`

- Layers **`0..85`** have **identical topology, dimensions, kernel/stride/pad, and weight byte sizes** to `hm_d_nw.bin` (with separately trained weights/scales and Caffe auto-names `uconv292..312` / `slice293..313` instead of `uconv312..332` / `slice313..333`; weight base shifted by `-0xFD0` to `0x0078F0`).
- Layers **`86..96`** contain only **2 class heads** (`person`, `person_face`) + shared `rpn_bbox_pred` + `proposal1..2`:

| Idx | Type | Layer Name | Inputs | In `(C×H×W)` | Out `(C×H×W)` | Kernel | Stride/Pad | Attrs | Out Scale (`float32`) | Weight/Param Off / Size | Bias Off / Size |
|---:|:---|:---|:---|:---|:---|:---:|:---:|:---|:---:|:---|:---|
| 86 | Conv | `rpn_cls_score1` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x2DF330` / `0xB600` | `0x2EA930` / `0x1A0` |
| 87 | Reshape | `rpn_cls_score1_reshape` | `86` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 88 | Softmax | `rpn_cls_prob1` | `87` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 89 | Reshape | `rpn_cls_prob1_reshape` | `88` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 90 | Conv | `rpn_cls_score2` | `85` | `448×16×24` | `50×16×24` | 1x1 | 1/0 | ReLU=0 | `4.8828e-04` | `0x2EAAD0` / `0xB600` | `0x2F60D0` / `0x1A0` |
| 91 | Reshape | `rpn_cls_score2_reshape` | `90` | `50×16×24` | `2×400×24` | - | - | - | `4.8828e-04` | — | — |
| 92 | Softmax | `rpn_cls_prob2` | `91` | `2×400×24` | `2×400×24` | - | - | ax=1 | `6.1035e-05` | — | — |
| 93 | Reshape | `rpn_cls_prob2_reshape` | `92` | `2×400×24` | `50×16×24` | - | - | - | `6.1035e-05` | — | — |
| 94 | Conv | `rpn_bbox_pred` | `85` | `448×16×24` | `100×16×24` | 1x1 | 1/0 | ReLU=0 | `3.0518e-05` | `0x2F6270` / `0x15E00` | `0x30C070` / `0x320` |
| 95 | Proposal | `proposal1` | `89,94,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x30C390` / `0x240` | — |
| 96 | Proposal | `proposal2` | `93,94,-1:-1` | `50×16×24` | `1×30×5` | 5x5 | s=16 | nms=0.3 | `1.2500e-01` | `0x30C5D0` / `0x240` | — |

### 1.6 ARM + XM4 Loading, Validation & Custom Model Packing Requirements `[反汇编][二进制解码]`

Disassembly of `program.bin @ 0x067E05BC..0x067E088C` (global control block **`0x08AA7AD8`**) paired with `hm_d_ddr.bin` strings (`C:/Users/4034139/Desktop/MC891_100/trunk/hudet/src/detect.c`, `C:/CEVA_DEV/InV/dev_xm4/frameworks/DeepLearning/CDNN/Temp-idosw10-115410/CDNNTarget/...`, 20 CEVA layer classes) reveals the exact load and validation path:

1. **Memory Allocation (`0x067E05BC`)**:
   - Fixed DDR code/data segments: `hm_c_ddr` (`3 MiB`, SVA `0x43A00000`) → **`0x84268000`** (`[0x08AA7AD8+4]`); `hm_d_ddr` (`128 KiB`, SVA `0x43D00000`) → **`0x84568000`** (`[0x08AA7AD8+8]`).
   - XM4 PMEM/DMEM (`0x067E0702` & `0x067E07FE`): `hm_c_prog` (`0x20000` B from SVA `0x439A0000`) → **`0x83E90000`** *(ERRATUM: previously misdocumented as `0x83E80000`!)*; `hm_d_prog` (`0x40000` B from SVA `0x439C0000`) → **`0x83EA0000`**.
   - Network weight buffers: dynamically allocated (`2 × 4 MiB`, `tag = 0xA` via `0x067E2E80`) into `[0x08AA7AD8+0x0C]` (`hm_d_nw`, SVA `0x43E00000`) and `[0x08AA7AD8+0x10]` (`hm_d_nw_sng`, SVA `0x44200000`).
   - ARM ↔ XM4 IPC command/result buffers (`0x067E0642`): `0x180` B (`[+0x1C]`, accessed at `+0x40` via `0x067E0822`) and `0x440` B (`[+0x20]`, accessed at `+0x40` via `0x067E082A`).
2. **Exact ARM Validation Rules (`0x067E0758..0x067E07C0`)** `[反汇编]`:
   - **NO CRC, NO hash, and NO cryptographic signature check** is performed on `hm_d_nw` or `hm_d_nw_sng`! (`0x067E069E` only runs a 1 KiB warm-boot cache check `0x06844494` on `hm_c_ddr`/`hm_d_ddr` against RAM cache `0x062A8A00..06`).
   - On warm resume (`0x0642C0FA() != 0`), ARM checks **`*(uint32_t*)(buf + 0x00) == 0x4E4E4443` (`"CDNN"`)** to avoid re-reading NAND.
   - After load, ARM executes **only two hard checks**:
     1. **`*(uint32_t*)(buf + 0x0C) <= 0x01D08000`** (`30,441,472 B` = **29.03 MiB** max workspace budget; `cmp r1, r8; bhi fail`).
     2. **`*(uint16_t*)(buf + 0x10) == 6`** (for `hm_d_nw`) or **`*(uint16_t*)(buf + 0x10) == 2`** (for `hm_d_nw_sng`).
3. **Checklist to Pack a Custom CEVA-XM4 Detection Model** `[反汇编][二进制解码]`:
   - Total file size `<= 4,194,304 B` (`0x400000`), padded with `0xFF` after `0x110 + graph_size + weights_size`.
   - Outer header (`0x00..0xFF`): `magic = "CDNN"`, `ver = 0x801F`, `hdr_sz = 0x100`, `scratch_size <= 0x01D08000`, `num_fg_classes = 6` (multi-slot) or `2` (single-slot), `stride = 0x20`, `class_off = 0x20`, followed by `num_fg_classes + 1` 32-byte class strings.
   - Native CDNN v3 block (`0x100+`): `ver = 3`, `arch = "XM4"`, exact `graph_size` (16 B aligned from `0x110`) and `weights_size` (exact byte sum of `0x30400` mean + `0x40` hist + all Conv `int16` weights + all duplicated `int32` biases + `K × 0x240` Proposal blocks).
   - **Runtime Constraint (`hudet/src/detect.c`)**: `hm_d_ddr.bin` enforces fixed-point 16-bit activations (`"Error: Floating point is not supported for costumers"`) and exact output dimension alignment (`"Error: User Output buffer doesn't align with network output dimensions"`), so custom models must preserve `1×256×384` grayscale Y input and `K` Proposal outputs (`2×K` output ports: `rois` + `scores`, `post_nms_top_n <= 30`).

---

## 2. STM32L0xx `usbcharge.bin` ↔ Main SoC `UART2` (`0x7F052000`) Protocol, Charger IC (`I2C1 0x32`) & USB HID (`04DA:2381`)

### 2.1 STM32L0xx Memory Map & Decompressed `.data` Layout `[反汇编][二进制解码]`

- **Container (`usbcharge.bin`, 128 KiB)**: 16-byte header `"USBCHARGE\0"`, version `0x0101`, payload length `0x9742` (`38,722 B`) → linked at **`0x08000C00..0x0800A341`** (leaving `0x08000000..0x08000BFF` = 3 KiB for the resident STM32L0 serial Bootloader).
- **ARMCC Scatter-Load Table (`0x0800A0F8..0x0800A117`)**:
  - `.bss` zero-init (`__scatterload_zeroinit @ 0x0800A095`): `0x20000398`, size `0x0950` (`0x20000398..0x20000CE7`).
  - `.data` LZ77-decompression (`__decompress1 @ 0x08009F61`): compressed stream `0x0800A1A2..0x0800A341` (`0x1A0` B) decompresses to **exact `728 B` (`0x2D8`) at `0x200000C0..0x20000397`** (`0`-byte gap to `.bss`!) `[二进制解码]`:
    - `0x200000DC..0x20000103`: 10-entry GPIO power/control callback table (`0x080060D9..0x08006125`).
    - `0x2000016C..0x200002C3`: 43-state charging/USB-PD FSM entry (`0x08003E37..0x080050B9`) and exit/tick (`0x08003EB5..0x080050F9`) handler tables.
    - `0x200002C4`: `SystemCoreClock = 0x001E8480` (2,000,000 Hz MSI reset clock).
    - `0x200002C8..0x20000397`: Complete USBD Descriptor & HID Class tables (see §2.4).

### 2.2 Bidirectional SoC `UART2` (`0x7F052000`) ↔ STM32L0 `USART1` (`0x40013800`) Wire Protocol `[反汇编]`

- **Physical Link**:
  - **Main SoC (`program.bin`)**: ARM PL011 **`UART2` (`0x7F052000`, `INTID 294`)** driven by ISR `0x0648F51C(2)`, framed by `0x067FC08C` (`0x0644D988(2, ...)`), master state struct **`0x08AB1218`**, static 16-entry command template table **`0x08AB1270..0x08AB146F`** (ROM `.data` `0x070D1C28`).
  - **STM32L0 (`usbcharge.bin`)**: **`USART1` (`0x40013800`, `huart1 @ 0x20000A98`)** configured at `0x08002B50` to **`115,200 bps`, 9-bit word + Even Parity (`8E1`), 1 Stop** (matching STM32 System/Resident Bootloader framing!). RXNE ISR `0x080061DA` appends up to 6 bytes into `0x20000CC4` (`[0x20000CB8 + 0x0C]`), and state machine `0x0800621C` matches byte 0 against the **19-entry command table at `0x08006320`** (24 B/entry).
  - **Framing & Error Semantics**:
    - **Master-Slave Request/Response (No start/end delimiter, no CRC)**: SoC transmits `rx_len` raw bytes `[opcode, payload...]`. Once `rx_count == entry.rx_len`, STM32L0 calls `entry.handler(buf + 1)`.
    - On success (`ret == 0`): STM32L0 echoes `buf[0] = opcode` followed by `tx_len - 1` response bytes via blocking TX `0x080065E0` (`USART1->ISR` TXE/TC).
    - On invalid opcode, timeout/overrun, or `handler() != 0`: STM32L0 transmits single-byte **NACK `0xFE`** (`0x080062CA`) and resets the RX buffer!
- **`USART2` (`0x40004400`, `huart2 @ 0x20000B08`)**: Initialized by `0x08002B7C` to **`921,600 bps`, `8N1`**, with **zero runtime TX/RX callers** in release firmware (error logger `0x08005650` is compiled down to `bx lr`).

#### Complete 19-Command Cross-Verified Protocol Table (`usbcharge @ 0x08006320` ↔ `program @ 0x08AB1270`) `[反汇编]`

| # | Opcode | SoC→MCU (`rx_len`) | MCU→SoC (`tx_len`) | STM32L0 Handler | SoC Handler / RAM Dest | Exact Protocol Semantics & Telemetry Encoding |
|---:|:---:|:---:|:---:|:---:|:---:|:---|
| 0 | **`0x31`** | 1 B `[31]` | 3 B `[31, hi, lo]` | `0x08001EC1` | `0x06448B72` → `[0x08AB1218+0x0C]` (`u16`), `[0x08C9A198+0x27C]` | **Read Battery/VBUS ADC Telemetry**: STM32L0 reads internal ADC ch 2 (`0x08001EF0(2)` → `[0x20000C8C+0x22]`), sends big-endian 16-bit `[hi, lo]`. SoC stores `((hi<<8\|lo) >> 2) \| 0x8000` (12-bit value exposed at `0x08C9A198+0x27C`). |
| 1 | **`0x32`** | 1 B `[32]` | 3 B `[32, st, flg]` | `0x08004C31` | `0x06448B92` → `[0x08AB1218+0x12]` (`u16`), `[0x08C9A198+0x20E]` | **Read Charging State & USB-PD / Adapter Role**: `st = [0x20000138+2]` (FSM charging state), `flg = ([0x20000138+3] & 0xF3)` ORed with `bit 2` (USB-PD/adapter class 1 or 3 from `0x080027D2`) and `bit 3` (power-supply present). SoC stores `(st << 8) \| flg`. |
| 2 | **`0x33`** | 1 B `[33]` | 4 B `[33, r05, r1C, r1D]` | `0x08002729` | `0x06448BEE` → `[0x08C9A198+0x278/27A]` | **Dump ChargerIC (`0x32`) Registers `0x05`, `0x1C`, `0x1D`**: Reads I²C `0x32` regs `0x05`, `0x1C`, `0x1D` live. *(Firmware quirk at `0x06448C00`: SoC stores `(r05<<8)\|r1C` to `+0x278` and `r05<<8` instead of `r1D` to `+0x27A`.)* |
| 3 | **`0x34`** | 1 B `[34]` | 5 B `[34, 04, 01, 00, 01]` | `0x08004C19` | `0x06448BC8` → `0x062A9288` (`u16`), `[0x08C9A198+0x20C]` | **Query MCU Firmware Version**: Returns 4 fixed bytes at `0x08004C2C` = **`{0x04, 0x01, 0x00, 0x01}`**. SoC writes `b1` (`0x04`) to **`*(u16*)0x062A9288`** and `(b2<<8)\|b4` (`0x0101`) to `[0x08C9A198+0x20C]`. **Watchdog (`0x06448EA6`)** compares `*(u16*)0x0631800A` (`0x0004` in V2.90 `program.bin`) against `*(u16*)0x062A9288`; mismatch calls `0x06772E6C(0x30000020)`! |
| 4 | **`0x4B`** | 1 B `[4B]` | 1 B `[4B]` | `0x0800653D` | `0x06448C22` (ACK bit `0x008`) | **Camera Main Power ON / Active Notification**: Sets `[0x20000CB8+4] = 1` (SoC awake). |
| 5 | **`0x4C`** | 1 B `[4C]` | 1 B `[4C]` | `0x0800654D` | `0x06448C22` (ACK bit `0x010`) | **Camera Power OFF / Standby Notification**: Calls `0x08002764` (`0x08001C30`, `0x08003B58`, clears event bit `0x20`) to transition STM32L0 into standalone USB-off charging mode. |
| 6 | **`0x41`** | 1 B `[41]` | 1 B `[41]` | `0x0800657F` | UPD Phase D (`0x0686740E`) | **Enter Resident STM32L0 Bootloader (`0x08000000`)**: Stops `TIM6/21/2`, disconnects USB (`0x0800844C`), disables `USART1` RXNE & IRQs (`cpsid i`), delays `0x032DCD55` ticks, loads `MSP = *(u32*)0x08000000`, and branches to `*(u32*)0x08000004`! |
| 7 | **`0x37`** | 1 B `[37]` | 5 B `[37, d0..d3]` | `0x080064E9` | Template `0x08AB1330` | **Read 4-Byte MCU Retention Scratchpad**: Returns `[0x20000CB8 + 0x14..0x17]`. |
| 8 | **`0x38`** | 5 B `[38, d0..d3]` | 1 B `[38]` | `0x08006507` | Template `0x08AB1350` | **Write 4-Byte MCU Retention Scratchpad**: Stores 4 bytes into `[0x20000CB8 + 0x14..0x17]`. |
| 9 | **`0x24`** | 1 B `[24]` | 1 B `[24]` | `0x0800263F` | `0x06448C22` (ACK bit `0x001`) | **Charging LED ON**: Drives `GPIOC` pin 7 (`0x50000800`, mask `0x80`) **LOW** (active-low LED). |
| 10 | **`0x25`** | 1 B `[25]` | 1 B `[25]` | `0x08002659` | `0x06448C22` (ACK bit `0x002`) | **Charging LED OFF**: Drives `GPIOC` pin 7 **HIGH**; if `[0x20000104+0x11] == 1`, stops TIM22 blink (`0x08001D96/0E0E/2AEC`). |
| 11 | **`0x26`** | 2 B `[26, hi\|lo]` | 1 B `[26]` | `0x08002685` | `0x06448C22` (ACK bit `0x004`) | **Charging LED Blink Pattern**: High nibble = OFF units, low nibble = ON units (scaled by `0x30D = 781` ticks on **`TIM22 @ 0x40011404`**; `0x0x` solid OFF, `0xx0` solid ON). |
| 12 | **`0x27`** | 1 B `[27]` | 4 B `[27, e0, e1, t]` | `0x080026F3` | `0x06448C08` → `[0x08C9A198+0x20A]` | **Read & Clear Fault/Charge-Timer Counters**: Returns `{[0x20000C8C+0xA], [0x20000104+0], [0x20000C8C+0x28] / 300}` and clears all three to 0. SoC packs `(e0<<12)\|(e1<<8)\|t`. |
| 13 | **`0x4D`** | 2 B `[4D, mode]` | 1 B `[4D]` | `0x0800660D` | `0x06448F7E` (`mode=0/1`) | **Force USB Charging / Power-Supply Mode (`0` or `1`)**: Calls `0x080067DE(mode)`: updates ChargerIC `reg 0x04[2:0]` and sets `reg 0x05 = (mode ? 0xC0 : 0x00) \| (old & 1) \| 0x08`. |
| 14 | **`0x4E`** | 1 B `[4E]` | 1 B `[4E]` | `0x08006625` | `0x06448F7E` (`arg=2/4`) | **Release Forced Mode / Re-Init ChargerIC**: Calls `0x0800683A` → `0x08001E44` (full ChargerIC re-init) + clears `0x20000CDC[0..4]`. |
| 15 | **`0x28`** | 2 B `[28, val]` | 1 B `[28]` | `0x08006633` | `0x06448C22` (ACK bit `0x040`) | **Reserved Mode Stub**: Validates `val <= 1`, calls empty stub `0x080027B2` (`bx lr`). |
| 16 | **`0x4F`** | 2 B `[4F, prof]` | 1 B `[4F]` | `0x0800664B` | `0x06448C22` (ACK bit `0x020`) | **Set Battery / Thermal Profile (`0..2`)**: Validates `prof <= 2`, stores to `[0x20000104+0x12]`. |
| 17 | **`0x50`** | 2 B `[50, pwr]` | 1 B `[50]` | `0x0800665F` | `0x06448C22` (ACK bit `0x080`) | **Set USB Power-Delivery / Supply Level (`0..4`)**: If `pwr == 2`, reads ChargerIC `reg 0x1A`; if `(reg1A & 0x0F) == 3`, upgrades `pwr = 3` before storing via `0x080027BA`. |
| 18 | **`0x51`** | 2 B `[51, flg]` | 1 B `[51]` | `0x080066C9` | `0x06448C22` (ACK bit `0x100`) | **Set SoC Host-Ready Flag (`0` or `1`)**: Stores to `[0x20000CB8+8]` (`2` = uninitialized). |

### 2.3 `I2C1` (`0x40005400`) Charger IC (`7-bit 0x32` / `8-bit 0x64`) Register Map `[反汇编]`

- **Hardware Interface**: `I2C1` on `PB6/PB7` (`TIMINGR = 0x00707CBB`), presence/enable GPIO `PC6` (`0x50000800`, mask `0x40`, polled `== 1` in `0x08001E52`), assertion module tag **`"ChargerIC"`** (`0x08005504`). Every write accessor (`0x08005320..0x08005480`) executes `HAL_I2C_Mem_Write(hi2c1, 0x64, reg, 1, &val, 1, 1000)` followed by an immediate **readback verification**.
- **Silicon Identification**: No part-number string exists in firmware. Its 7-bit address `0x32` (`0x64` W / `0x65` R), 8-bit register space (`0x03..0x07` R/W + `0x1A..0x1D` RO), and 2-cell (7.2V/8.4V `DMW-BLK22`) USB-C 5V/9V boost/buck-boost charging control do **not** match TI BQ2588x/BQ2589x (`0x6B`), ROHM BD99954 (16-bit regs), or Ricoh RC5T619 (`0x32` but charger regs at `0xB3..0xBD`); it is consistent with a **Panasonic/Japanese vendor custom or OEM 2S USB-C boost/buck-boost charger ASIC** `[推测]`.

| Reg | Access | Accessor VA(s) | Init Value (`0x08001E5E`) | Binary-Verified Bitfields & Runtime Usage `[反汇编]` |
| :---: | :---: | :---: | :---: | :--- |
| **`0x03`** | R/W | `0x08005172` / `0x08005320` | `0xB0` | `bits [7:3]` written `0xB0` at init and `0x90` during active charging (`0x0800146E`); `bits [2:0]` preserved (charge voltage / termination threshold config). |
| **`0x04`** | R/W | `0x080051A0` / `0x08005378` | `0xB0` | `bits [7:3]` written `0xA8` or `0xB8` (`0x08001442/4C` based on `[0x20000104+0x18]`); **`bits [2:0]`** (`0..4`) = **Input/Charge Current Limit Selector** (modified via RMW `& 0xF8 \| val` at `0x080013E2`, `0x08006786`, `0x080067C8`; value `4` triggers mode `3` at `0x08006778`). |
| **`0x05`** | R/W | `0x080051D0` / `0x080053D0` | `0xC0` | **`bit 3` (`0x08`) = Charge / Power-Path Enable** (`0x080014C2`, `0x0800681A`); **`bits [7:6]` (`0xC0`) = Buck-Boost / USB-PD Supply Mode** (`0xC0` enabled vs `0x00` in cmd `0x4D(0)` at `0x08006804/0C`); `bit 0` preserved. Dumped in cmd `0x33` byte 1. |
| **`0x06`** | R/W | `0x08005200` / `0x0800542C` | `0x00` → `0xE8` | Cleared to `0x00` then configured to `0xE8` at init (`0x08001E62/82`); frequently RMW'd (`0x08000F9A..0x08002844`) for safety timer / interrupt mask / OTG / termination control. |
| **`0x07`** | R/W | `0x08005230` / `0x08005480` | `0x00` | Cleared to `0x00` at init (`0x08001E70`) and modified at `0x08001AF2..0x08001B08` (secondary control / fault clear). |
| **`0x1A`** | RO | `0x08005260` | — | **Status 0**: **`bits [3:0]`** = detected USB/PD source type (`== 3` checked in cmd `0x50 @ 0x08006678`); **`bits [7:6]` (`0xC0`)** = latched charging/adapter event flags (`0x080025E4` saves to `[0x20000104+0x15]`). |
| **`0x1B`** | RO | `0x08005290` | — | **Status 1**: **`bits [7:5]` (`0xE0`)** checked `== 0xE0` at `0x08002786` (charge/VBUS state flags; also polled at `0x080017EE`, `0x0800248E`, `0x08003E68`, `0x08004228`). |
| **`0x1C`** | RO | `0x080052C0` | — | **Status 2**: Polled at `0x08002588`, `0x08002808`, `0x080044EC`; dumped verbatim in cmd `0x33` byte 2. |
| **`0x1D`** | RO | `0x080052F0` | — | **Status 3**: Polled at `0x08000F4C`, `0x08001124`, `0x08001646`, `0x08002430`; dumped verbatim in cmd `0x33` byte 3. |

### 2.4 USB FS HID Device (`04DA:2381`) Full Decompressed Descriptors & Handler `[反汇编][二进制解码]`

From decompressed `.data` (`0x200002E4..0x20000397`) and `USBD_HID_Setup @ 0x08009DEC..0x08009EB0`:
- **Device Descriptor (`0x200002E4`, 18 B)**: `12 01 00 02 00 00 00 40 DA 04 81 23 00 02 01 02 00 02` (`bcdUSB=2.00`, `VID=0x04DA`, `PID=0x2381`, `bcdDev=0x0200`, `iMfg=1 "Panasonic"`, `iProd=2 "DSC Bus powered device"`, `iSer=0`, **`bNumConfigurations=2`**).
- **Two Configurations** (selected by `0x08009E88` based on `r1`):
  - **Config 1 (`0x20000334`, 34 B)**: `bConfigValue = 1`, `bmAttributes = 0x80` (**Bus-Powered**), **`bMaxPower = 0xFA` (`500 mA`)**, Interface 0 HID (`03/00/00`), HID Desc (`bcdHID 1.11`, `wDescLen = 0x0013`), EP `0x81` Interrupt IN (`4 B`, `10 ms`).
  - **Config 2 (`0x20000358`, 34 B)**: `bConfigValue = 2`, `bmAttributes = 0xC0` (**Self-Powered**), **`bMaxPower = 0x01` (`2 mA`)**, identical HID interface & EP `0x81`.
- **HID Report Descriptor Stub (`0x2000037C` & `0x08009E50`)**: Even though the HID descriptor advertises `19` bytes (`0x13`), `GET_DESCRIPTOR(0x22)` at `0x08009E50` clamps the transfer length to **`2 bytes`** (`cmp r2, #2; movs r2, #2`) and returns **`05 01`** (`Usage Page (Generic Desktop)`). No actual HID reports are exchanged — the sole purpose of the USB stack is standard USB host enumeration to legally draw 500 mA VBUS charging power when the main SoC is powered off.

---

## 3. Dual-Core `0x7B` Companion DSP Cluster (`Core #0 @ 0x7B000000` & `Core #1 @ 0x7B040000`), Mailbox ABI & ISA Profile

### 3.1 Major Architecture Discovery: Dual-Core Real-Time Companion DSP Cluster `[反汇编]`

Disassembly of the shared hardware loader **`0x064B12F6`** (wrapper `0x064E6B34`) and reset releaser **`0x064B1424`** (`0x064E6B38`) proves the `0x7B` aperture hosts **two identical 16-bit word-addressed DSP cores**, each with its own dedicated code/data SRAM, boot image embedded inside `program.bin`, hardware reset/boot-PC registers in `0x7C140700..0x7C1407FF`, and GIC interrupts:

| Property | **`0x7B` Core #0 (`id = 0`)** | **`0x7B` Core #1 (`id = 1`)** *(newly decoded!)* |
| :--- | :--- | :--- |
| **Data SRAM (ARM VA / Size)** | `0x7B000000..0x7B01FFFF` (**128 KiB** = 64K × 16-bit words) | `0x7B040000..0x7B04FFFF` (**64 KiB** = 32K × 16-bit words) |
| **Code SRAM (ARM VA / Size)** | `0x7B020000..0x7B02FFFF` (**64 KiB** = 32K × 16-bit words) | `0x7B060000..0x7B06FFFF` (**64 KiB** = 32K × 16-bit words) |
| **Static Firmware in `program.bin`** | Code: `0x06A2D918` (`64 KiB`, 69.0% nz)<br>Data: `0x06A3D918` (`128 KiB`, 0.2% nz) | Code: **`0x06A5D918`** (`64 KiB`, 12.7% nz)<br>Data: **`0x06A6D918`** (`64 KiB`, 0.0% nz) |
| **Control / Boot-PC / IRQ-Mux MMIO** | Ctrl: `0x7C14071C` (`bit 1/2/3`)<br>Boot PC: `0x7C140778 = 0x1000` (`0x2000 >> 1`)<br>IRQ Mux: `0x7C14074C = 0x156013FF`, En `0x7C14075C` | Ctrl: `0x7C140720` (`bit 1/2/3`)<br>Boot PC: `0x7C14077C = 0x1000` (`0x2000 >> 1`)<br>IRQ Mux: `0x7C140750 = 0xFF0AFFFF`, En `0x7C140760` |
| **PMU Clock/Reset Gate (`0x7C0150A8`)** | `bit 0` (PMU ID `0x20F`) | `bit 1` (PMU ID `0x20E`) |
| **GIC Interrupts** | **`INTID 182`** (**CPU1**, Edge) → `0x0663744C` | **`INTID 183`** (CPU0, Edge) → `0x064AB5CE`<br>**`INTID 185`** (CPU0, Edge) → `0x0653C318/324` |
| **ARM Boot & Init Chain** | `0x0657BB98 → 0x065491E4 → 0x065493C0`;<br>3-stage init `0x0657C126 → 0x065492EA` (`0→0x0652E846→1→2→0x06549428→3`) | `0x0676EE30 → 0x06658C2A → 0x064AB520` (`0x064E6B34(1)`) → `0x064AB808` |
| **Direct SoC Hardware Handed to Core** | **`SPI2` (`0x7F042000`)**, GPIOs `0x7F081C04/10/1C/28/3C/44`, `0x7F082028`, EXTIs `0x7F085004/0C` (via `0x0652E8C0`) | 5 SoC GPIOs: `0x7F081C10`, `0x7F081C1C`, `0x7F081C28`, `0x7F080014`, `0x7F080C00` (via `0x064AB58A..A0`); HW ctrl regs `0x7B04003C..+0x9C` (`0x064B15C0..0x064B168A`) |
| **Verified Real-Time Camera Role** | **Real-Time 5-Axis IBIS (In-Body Image Stabilizer) / Gyro / High-Res Sensor-Shift (`BIMC` / `BIMC_HRS`) & Shutter-Sync Servo DSP!** `[反汇编]` | **Secondary Real-Time Optical / Lens / Actuator Timing & Media-Sync Coprocessor** (booted alongside `0x7B19696C` sensor timing & `0x06663050` high-speed engine) `[反汇编][推测]` |

- **Proof of Core #0's Exact IBIS / Gyro / Shutter-Sync Role** `[反汇编]`:
  1. `0x06549354` (Core #0 runtime monitor, toggling GPIO `0x7F081C58` and posting `0xBF`/`0xA2` to `0x06715CBC`) is called directly by **`0x0658671C`** inside the **SP804 Timer #24 (`0x7F02C000`, 8 kHz / 500 Hz Gyro/IBIS polling)** driver (`0x065867B2`).
  2. `0x065491E4` (Core #0 boot) is called by **`0x0657BB98`** inside the **`MSHUT` / `IBIS` real-time module** (`0x0657AA3E..0x0657C200`), which runs alongside `INTID 61` (MSHUT timer) and `INTID 402` (`0x0652E7F0` EXTI2) on **dedicated CPU1**!
  3. `0x0652E8C0` hands **`SPI2` (`0x7F042000`, configured 16-bit Mode 3 at `0x0652E674`)** directly to Core #0 for zero-jitter gyro/Hall/actuator SPI polling.
  4. `0x06637466` (immediately adjacent to `INTID 182` ISR `0x0663744C`) transforms **3-axis IEEE-754 double-precision vectors** (`vmla.f64` ×3 = Pitch / Yaw / Roll!) directly into Core #0 shared SRAM region `[0x08A9DBE4]` (`base + 0x473C`), and all 15 consumers of `0x08A9DB90` (`0x06637850..0x0663BB48`) implement the 5-axis IBIS actuator/Hall/gyro control interface.

### 3.2 Exact ARM ↔ `0x7B` Core #0 Shared SRAM Mailbox Layout (`0x7B004000`) `[反汇编]`

Because the `0x7B` DSP is **16-bit word-addressed**, every pointer published by the DSP is converted by ARM via **`arm_va = 0x7B000000 + (dsp_word_addr << 1)`** (`0x065491FC/20C`, `0x064AB584`).

1. **Handshake & Control Header (`0x7B004000..0x7B00401B`)**:
   - `0x7B004000` (`u32`): **DSP Boot Ready Flag** — ARM spins at `0x065491EE` until `!= 0`.
   - `0x7B004004` (`u32`): **ARM Init Done Flag** — ARM writes `1` at `0x0654928A` after writing `SPI2`/GPIO config via `0x0652E8C0`.
   - `0x7B004008` (`u32`): **DSP Ready Ack Flag** — ARM spins at `0x0654928C` until `!= 0`.
   - `0x7B00400C` (`u32`): **DSP Word-Address of Hardware Config Struct (`hw_cfg_ptr`)** → converted to `arm_va` and saved at RAM **`0x08A9EA94`** (`0x0652E8C0` populates `+0x04..+0x34` with `SPI2 = 0x7F042000`, GPIOs, and EXTIs).
   - `0x7B004010` (`u32`): **DSP Word-Address of Shared Data Block Base (`shm_base`)** → converted to `arm_va` and saved at RAM **`0x08A9DBE8`**!
   - `0x7B004018` (`u32`): **CPU1 `INTID 182` Sync Request Flag** — `0x0663744C` checks `== 1` and immediately asserts GPIO `0x7F081C58 = 0x10000001` (hardware sync / shutter / flash strobe trigger!).
2. **6 Canary Sentinels Verified by ARM (`0x06549216..0x0654927E`, Failure → `0x06772E6C(0x28000090)`)**:
   - `hw_cfg_ptr + 0x0068` (`u16`) == **`0x1234`**;
   - `shm_base + 0x0160` (`u32`) == **`0x1234`**; `shm_base + 0x3208` == **`0x5678`**; `shm_base + 0x40E8` == **`0x9012`**; `shm_base + 0x4370` == **`0x3456`**; `shm_base + 0x4524` == **`0x7890`**; `shm_base + 0x79F0` == **`0x5678`**.
3. **All 7 Shared Region Pointers Published by `0x06549292..0x065492D6` (Indexed via Base `0x08A9DB90`)**:

| ARM Global VA | Offset from `0x08A9DB90` | Computed Shared SRAM Address | Verified Span / Role `[反汇编]` |
| :---: | :---: | :--- | :--- |
| `0x08A9DBE8` | `+0x58` | `shm_base` (`0x7B000000 + 2*[0x7B004010]`) | Root shared data block (total size `>= 0x79F4` B) |
| `0x08A9DBF4` | `+0x64` | **`shm_base + 0x0168`** | Region A (`0x0168..0x196F`, 6,152 B; preceded by sentinel `0x1234` at `+0x0160`) |
| `0x08A9DBF8` | `+0x68` | **`shm_base + 0x1970`** | Region B (`0x1970..0x3207`, 6,296 B; followed by sentinel `0x5678` at `+0x3208`) |
| `0x08A9DBE4` | `+0x54` | **`shm_base + 0x473C`** | Region C (**3-Axis Double→Fixed Target & Control Struct**, written by `0x0663745C` at `+0x196` and `0x06637466` 3× `vmla.f64`!) |
| `0x08A9DBDC` | `+0x4C` | **`shm_base + 0x62B8`** | Region D (`0x62B8..0x6ADF`, 2,088 B) |
| `0x08A9DBEC` | `+0x5C` | **`shm_base + 0x6AE0`** | Region E (`0x6AE0..0x6CE7`, 520 B) |
| `0x08A9DBF0` | `+0x60` | **`shm_base + 0x6CE8`** | Region F (`0x6CE8..0x6EEF`, 520 B) |
| `0x08A9DBE0` | `+0x50` | **`shm_base + 0x6EF0`** | Region G (`0x6EF0..0x79EF`, 2,816 B; closed by sentinel `0x5678` at `+0x79F0`) |

- **Core #1 Handshake (`0x064AB572..0x064AB5B2`)**: Polls `*(u32*)0x7B044200 != 0`, computes `cfg = 0x7B040000 + ([0x7B044200] << 1)` (saved at `0x08AA94E8`), populates 5 SoC GPIO addresses (`+0x00..+0x10`) and parameters (`+0x81E`, `+0x828`), writes `*(u32*)0x7B044204 = 1`, and enables `INTID 183 / 185`. Additionally, `0x064B15C0..0x064B168A` drives hardware control registers `0x7B040014..0x7B04009C` (trigger `0x7B04008C = 1`, poll `!= 1`).

### 3.3 De-Swapped 64 KiB Instruction Stream & Architectural ISA Profile (`0x06A2D918` & `0x06A5D918`) `[二进制解码]`

Applying the verified 64-bit fetch-packet halfword reversal `word[i] = LE16(raw[2 * (i ^ 3)])` to **both** Core #0 (`0x06A2D918`) and Core #1 (`0x06A5D918`) reveals **byte-for-byte identical startup vectors (`0x0000..0x0080`) and CRT0 prologues (`0x1000..0x102F`)**:

- **Vector Table (`word 0x0000..0x0028`)**:
  - `0x0000`: `A700 002A` (`JMP 0x002A` → `0x002A: D7EE 3300 0000 1000` = long `BR 0x00001000`!)
  - `0x0002`: `A700 0101` (IRQ0), `0x0004`: `A700 002E` (Stub: `0000 C140` = `NOP; RETI`), `0x0006`: `A700 01D4`, `0x000E`: `A700 02A7`, `0x0016`: `A700 037A`, `0x0020`: `A700 044D`.
  - Interrupt Context Save Routine (`0x0037..0x0075`, called via `D7EA 3360 0000 0032` / `0048`): pushes 8 consecutive GPRs (`C0A7 3B48 .. C0A7 3B4F`) plus 11 status/accumulator/pointer registers (`C0A7 3C63..3C71`, `1C5E..1C62`).
- **Variable-Length 16 / 32 / 64-Bit Instruction Encoding Patterns**:

| Length | Pattern / Opcode | Frequency (Core0 / Core1) | Verified Structural Role `[二进制解码]` |
| :---: | :--- | :---: | :--- |
| **16-bit** | `0x0000` | Very High | `NOP` (also appears in 1-word branch/return delay slots before `C140`) |
| **16-bit** | `0xC140` | 30+ / 48 | `RETI` / `RET` (terminates empty ISR stubs at `0x002E..0x0035` and function epilogues) |
| **32-bit** | `0xA700 xxxx` | Vector table | Short 16-bit absolute `JMP target16` (`0x0000..0x0021`) |
| **32-bit** | `0xC0A7 xxxx` | 276 / 248 | Register push / indirect store (`C0A7 3B48..3B4F` saves 8 sequential registers) |
| **32-bit** | `0xC0A6 xxxx 0000` | Entry `0x1000` | Control/mode register init (`C0A6 8020`, `C0A6 802C`) |
| **64-bit** | **`0xD7EE 3300 0000 xxxx`** | 745 / 184 (`D7EE`) | **Unconditional Long Branch `JMP addr32`** (e.g., `0x1058 → main`: `0x6691` Core0 / `0x16E9` Core1; `0x105C → 0x1019` loop) |
| **64-bit** | **`0xD7EE {F301, F303, 1322} 0000 xxxx`** | Common | **Conditional Long Branch `Jcc addr32`** (seen inside `main` loops at `0x66A5/66B0` & `0x1701/1707`) |
| **64-bit** | **`0xD7EA {3360, 7360} 0000 xxxx`** | 230 / 96 (`D7EA`) | **Subroutine Call `CALL addr32`** (19 unique targets in Core0, 15 in Core1; `7360` at `main` entry calls stack-frame setup) |
| **64-bit** | **`0xD7E6 xxxx 0000 xxxx`** | 1,121 / 181 (`D7E6`) | **32-Bit Immediate / Address Load `MOV imm32, reg`** (e.g., `0x104C: D7E6 CB10 0000 690C` loads Core0 data table word-addr `0x690C` → ARM `0x7B00D218`; Core1 loads `0x2646` → ARM `0x7B044C8C`!) |
| **16/32-bit** | `0xEDB0/EDB1`, `0xC26F/C26E/C266`, `0xF787/F79D`, `0xC09E`, `0xCE06` | Top 10 Core0 | High-density ALU/MAC/Load-Store operations (heavy in Core0 IBIS 5-axis PID/filter math vs sparse in Core1 control code) |

- **Architectural Attribution** `[二进制解码][推测]`:
  - **Positively Ruled Out**: ARM/Thumb, Matsushita **MN103 / AM33** (byte-addressed 8/16/24/32-bit, different opcodes), **CEVA-Teak / TeakLite-II (Teakra)**, **GNU Toshiba MeP**, **Cadence Tensilica Xtensa** (24-bit byte-addressed), **Synopsys ARC** (32-bit byte-addressed), **CEVA-XM4** (128-bit VLIW bundles used in `hm_c_ddr`/`ipu_code`/`rc_code`/`nr_code`).
  - **Architectural Profile**: A **16-bit word-addressed Harvard DSP with 64-bit word-reversed instruction fetch packets (`4 × 16-bit`), 8 general registers (`3B48..3B4F`), 1-word branch/return delay slots, and a `0xD7Ex` 64-bit long-immediate/branch prefix** — matching a **proprietary Panasonic/Socionext Venus Engine real-time control DSP** (or heavily customized CEVA-X/TeakLite-4-class 16-bit word-addressed licensee core with custom opcode encoding) `[推测]`.

---

## 4. `koutei_kao.bin` (`DYC0`) Binary Format & Remaining Serial Buses (`I2C2..4`, `SPI0/2/5`)

### 4.1 `koutei_kao.bin` (`DYC0`) Full Binary Specification `[反汇编][二进制解码]`

- **Important Erratum on `0x06771864`**: Disassembly proves `0x06771864` is **NOT** a `DYC0` header parser — it is a live-buffer **Face-Crop & Resize Y-Plane Extractor** (`320 × 240`, calling `0x067C0D7A / E24 / F7A`). The **real `koutei_kao` / `A:\koutei.dyc` consumer** is **`0x06772B8C..0x06772CB0`** (specifically `0x06772BDC..0x06772CA2`), which loads `koutei_kao` (or `A:\koutei.dyc` from SD), parses the `DYC0` header fields, feeds the raw Y-plane directly into the **Factory Face-Detection Self-Test (`0x067874E6`)**, and records the detected face count to `*(uint16_t*)0x062E1CFA`!
- **Exact `DYC0` Binary Layout (`koutei_kao.bin`, 112 KiB = `0x1C000` B)** `[二进制解码][反汇编]`:

| Offset | Type | Value in `koutei_kao.bin` | Consumer Instruction (`0x06772C52..68`) | Verified Field Meaning |
| :---: | :---: | :---: | :--- | :--- |
| `+0x00` | `char[4]` | `"DYC0"` (`0x30435944`) | — | Panasonic Engineering Image Dump Magic |
| `+0x04` | `u32` | `0x00000100` | — | Format Version `1.00` (`0x100`) |
| `+0x08` | `u32` | `0x00000003` | — | Pixel Format ID (`3` = **Uncompressed 8-bit Planar Y-Only Grayscale**, matching `[sp+0x892] = 3`!) |
| `+0x0C` | **`u16`** | **`0x0140` (`320`)** | `ldrh r0, [r5, #0xc]` (`0x06772C60`) | **Image Width in pixels (`320`)** *(ERRATUM: NOT a 32-bit VA `0x00F00140`!)* |
| `+0x0E` | **`u16`** | **`0x00F0` (`240`)** | `ldrh r0, [r5, #0xe]` (`0x06772C66`) | **Image Height in pixels (`240`)** |
| `+0x10` | `u32` | `0x00000200` (`512`) | — | Header Size / Total Payload Start Offset (`512 B`) |
| `+0x14` | `u32` | `0x00012C00` (`76,800`) | — | Payload Byte Size (`320 × 240 × 1 = 76,800 B`, exact!) |
| `+0x18` | `u32` | `0x00000200` (`512`) | `ldr r0, [r5, #0x18]; add r0, r7` (`0x06772C52`) | **Y-Plane Byte Offset from start of file (`+0x200`)** |
| `+0x1C` | `u32` | `0x00000140` (`320`) | `ldr r0, [r5, #0x1c]` (`0x06772C5A`) | **Y-Plane Line Stride in bytes (`320`)** |
| `+0x20..+0x1FF` | `u8[480]` | All `0x00` | — | Zero padding to 512-byte sector boundary |
| `+0x200..+0x12DFF` | `u8[76800]` | Raw Y pixels (`min=0, max=255, mean=152.8`) | Passed to `0x067874E6` | **Uncompressed 320×240 8-bit Grayscale Human Face Portrait** (`koutei_kao` = 工程・顔 = Factory Face Calibration Test Image; vertical row autocorrelation `r = 0.98861` @ stride=320 vs `0.00407` @ stride=384 — zero JPEG/RLE compression!) |
| `+0x12E00..+0x1BFFF` | `u8[37376]` | All `0xFF` | — | Erased flash partition tail padding |

- **Related `DYC0BGGR` Variant (`0x0675A11C..0x0675A248`)** `[反汇编]`: Engineering screen/sensor dumper (`A:\TV_PIC2\%08d.DYC`, `%c:\LCD_PIC1\%08d.DYC`) uses a 1 KiB (`0x400`) header with `"DYC0BGGR"`, `"MANUFACTURE_NAME"`, `"Panasonic"`, `"CAMERA_NAME"` for Bayer RAW / YCbCr engineering dumps.

### 4.2 Complete Verified Slave Device Directory for Remaining Serial Buses (`I2C2..4` & `SPI0/2/5`) `[反汇编]`

Exhaustive BL-caller and MMIO-literal scans across `program.bin`, `postboot1.bin`, `postboot3.bin`, `postboot5.bin`, and `loader2.bin` close **all remaining unknown I²C and SPI buses** (all runtime callers reside in `program.bin`; `postboot1/3/5` contain 0 direct I²C/SPI controller accesses):

#### A. Complete 5-Channel I²C Bus Map (`0x7F058000..0x7F058400`, `INTID 282..286`) `[反汇编]`

| Bus | Base VA | INTID | 8-bit Addr (7-bit) | Verified Connected Slave Device & Driver Evidence |
| :-: | :---: | :-: | :---: | :--- |
| **I2C0** | `0x7F058000` | `282` | `0x30` (`0x18`), `0x38` (`0x1C`), `0x60`/`0xA0` (`0x30`/`0x50`), `0x70` (`0x38`), `0xD0` (`0x68`), `0xD6` (`0x6B`) | `0x30`: HP/SP Audio Amp (`0x064A0C44`); `0x38`: Proximity/Eye-Sensor or Aux Sensor (`0x0671CD52..D544`, EXTI14 `INTID 414` — **NOT** the touchscreen, see I2C2!); `0x60/0xA0`: HDMI E-DDC/EDID (`0x06406536`); `0x70`: Battery/EVF Sensor (`0x067710F6`, `0x06831D68`); `0xD0` & `0xD6`: System/LCD PMIC Power Sequencers (shutdown polled write `0x0644DC42(mode=1, bus=0, addr, reg=0x0C)` at `0x0644FA24/3A`). |
| **I2C1** | `0x7F058100` | `283` | dynamic (`[0x08AA7A60]`) | HDMI / Display PHY Control Bus #2 (`0x06406570 → 0x066CE434(bus=1)`). |
| **I2C2** | `0x7F058200` | `284` | **`0x48` (`0x24`)** *(newly identified!)* | **Capacitive Multi-Touch Screen Controller** (`0x0681CD60..0x0681D550` → `0x066CE2A2`, `[sp+8]=2`, `[sp+9]=0x48`; EXTI4 `0x7F085010` / `INTID 404` → `0x0681D526`; Reset/Pwr GPIOs `0x7F08280C` & `0x7F081C34`). Decodes 2-finger coordinates normalized `640×480 → 0..4095` with 180° Vari-Angle flip inversion (`0x27F - x`, `0x1DF - y`)! *(7-bit `0x24` is standard Cypress TrueTouch TMA4xx/TMA5xx address `[推测]`.)* |
| **I2C3** | `0x7F058300` | `285` | **`0x42` (`0x21`)** *(newly identified!)* | **16-Bit I²C GPIO Expander for External Buttons / Battery Grip (`DMW-BGS5`)** (`0x06517F22..0x0651801E`, template `0x06EC2668`: `bus=3`, `addr8=0x42`, 2-byte read; EXTI17 `0x7F087004` / `INTID 417`; enable GPIO `0x7F08041C`; called directly from main key scanner `0x06544ADE`; `0x0651800C` returns inverted 16-bit active-low key bitmap `~u16` — PCA9535/TCA9535/PCF8575 class at 7-bit `0x21` `[推测]`). |
| **I2C4** | `0x7F058400` | `286` | **None (Unused)** | Hardware initialized at boot (`0x063C912C: 0x0648A0A4(4)` & `0x066CE50C: 0x066CDF1C(4)`), `INTID 286` bound, **0 static runtime transaction callers** in `program.bin` or `postboot1/3/5`. |

#### B. Complete 7-Channel PL022 SPI Bus Map (`0x7F040000..0x7F046000`) `[反汇编]`

| Ch | Base VA | Mode / Width / Clock (`0x064E69F4`) | Verified Connected Slave Device & Driver Evidence |
| :-: | :---: | :--- | :--- |
| **SPI0** | `0x7F040000` | Mode 3, 8-bit, dynamic `3.85 / 13.5 / 27.0 MHz` | **CMOS Image Sensor / Frontend Companion Serial Control** (`0x06546C80..0x06546F98`, called at boot from `0x063C8A6C` inside ISP init; 5-byte `{cmd, d0, d1, d2, 0xA0}` packets from table `0x06FB2190`; enable GPIO `0x7F080418`, ready/busy input GPIO `0x7F081C00 bit 4`). |
| **SPI1** | `0x7F041000` | Mode 3, 8-bit (`0x064AC564/582/5A0`) | **IBIS / OIS Gyro & Calibration SPI** (`0x064AC564..5A6` + `0x065695EC` → `0x06EC2D88`, paired with `BIMC_*.CSV` calibration). |
| **SPI2** | `0x7F042000` | **Mode 3, 16-bit** (`0x0652E674`) | **Dedicated `0x7B` Core #0 Real-Time IBIS Gyro / Hall / Actuator Bus** (`0x0652E8E2` passes `0x7F042000` directly into `0x7B` Core #0's hardware config SRAM; ARM drains RX FIFO & disables SSE at `0x0652E91C` alongside `0x0663B706`). |
| **SPI3** | `0x7F043000` | Mode 3, 8-bit, `13.5 MHz` (`0x0647BF32`, `0x06753088`), CS `0x7F081C0C` | **Multi-Function PMIC + RTC + Audio Codec (`CDC_*`) + Aux ADC + 4-ch LED PWM ASIC** (3-byte `{addr_hi, addr_lo\|rd, data}` via `0x0670B2BA/F0`, `0x0647BF56..88`, `0x06752FB0/3036`). |
| **SPI4** | `0x7F044000` | Mode 3, 8-bit (`0x06484F3C`) | **EVF OLED Panel Driver IC** (`0x06484F9C`, reset GPIOs `0x7F082C40/301C`). |
| **SPI5** | `0x7F045000` | **None (Unused)** | Present in SoC base tables (`0x06EC2D9C`, `0x06FF4098`, `0x070C9EB8`, `0x070D50F8`) and `loader2` (`0x0D64/5C10`), **0 static `0x064E69F4` init calls and 0 runtime transfer callers** across `program.bin` & `postboot1/3/5`. |
| **SPI6** | `0x7F046000` | Mode 0, 8-bit (`0x06483B0C`) | **Rear LCD Panel Driver IC** (init stream from `eep_fix + 0x1A000`, reset GPIOs `0x7F081C20/2818`). |

---

## 5. Wave-2 New Errata & Discrepancies Against Existing Repository Documentation

| # | Affected Document & Location | Existing Erroneous / Incomplete Claim | Wave-2 Binary-Verified Ground Truth |
|---:|:---|:---|:---|
| **1** | `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.2 L538 & L563 | Claims `hm_c_prog` is loaded to **`0x83E80000`** | Disassembly of `0x067E070A` & `0x067E07FE` (literal `[0x067E0860]`) proves `hm_c_prog` (`SVA 0x439A0000`, `0x20000` B) is loaded to **`0x83E90000`** (NOT `0x83E80000`)! `[反汇编]` |
| **2** | `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.2 L561 | Claims `hm_d_nw` / `hm_d_nw_sng` have `114` vs `90` layers and end in `ROI Pool -> DetectionOutput` | Exact binary parse proves **`117` (`0x75`)** vs **`97` (`0x61`)** layers, with **zero `ROIPooling` or `DetectionOutput` layers** — both models are single-stage multi-head RPN detectors (`rpn_cls_score1..K → Reshape → Softmax → Reshape` + `rpn_bbox_pred` + `proposal1..K`)! `[二进制解码]` |
| **3** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` §3.8 L168 | Claims `koutei_kao.bin +0x0C = 0x00F00140` is a 32-bit `koutei` parse buffer VA referenced by `program.bin` | `0x06772C60/66` (`ldrh r0, [r5, #0xc]`; `ldrh r0, [r5, #0xe]`) proves `+0x0C` is two `uint16_t` dimensions: **`width = 320 (0x0140)`** and **`height = 240 (0x00F0)`**, and the payload (`+0x200..+0x12DFF`) is an **uncompressed 320×240 8-bit grayscale Y-luma portrait** (`76,800 B`, `r = 0.98861`), NOT compressed data! `[反汇编][二进制解码]` |
| **4** | Wave-2 prompt / legacy symbol label `koutei_parser @ 0x06771864` | Labels `0x06771864` as the `DYC0` header parser | `0x06771864` is a live **Face-Crop & Resize `320×240` Y-Plane Extractor** (`0x067C0D7A/E24/F7A`); the actual `koutei_kao` / `A:\koutei.dyc` `DYC0` parser & Factory Face-Detection Self-Test is **`0x06772BDC..0x06772CA2`** (`0x067874E6`), and raw engineering `.DYC` (`DYC0BGGR`) writer is **`0x0675A11C..0x0675A248`**. `[反汇编]` |
| **5** | `notes/SOC_HARDWARE_AND_MMIO_MANUAL.md` §7.2 L435 | Labels `I2C0 0x38 (7-bit 0x1C)` as *"Capacitive Touchscreen / Proximity Controller"* | **`I2C2` (`0x7F058200`) slave `0x48` (`7-bit 0x24`)** (`0x0681CD60..0x0681D550`, `INTID 404`) is the actual **Capacitive Multi-Touch Screen Controller** (`640×480` 2-finger + 180° flip inversion); `I2C0 0x38` (`INTID 414`) is a separate proximity/sensor IC. `[反汇编]` |
| **6** | `notes/SOC_HARDWARE_AND_MMIO_MANUAL.md` §3.2 L162–163 & `DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.3 | Documents only one `0x7B` firmware image (`0x06A2D918`) and treats `0x7B040000` as an auxiliary peripheral window | `0x064AB520..0x064AB5B2` proves **`0x7B` is a Dual-Core DSP cluster**: Core #1 has its own complete **64 KiB PMEM (`0x7B060000` ← `0x06A5D918`)** and **64 KiB DMEM (`0x7B040000` ← `0x06A6D918`)**, identical ISA/vectors, boot PC `0x7C14077C = 0x1000`, PMU `0x7C0150A8 bit 1`, and `INTID 183 / 185`! `[反汇编]` |
| **7** | `notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md` §4.1 L515 | Describes `usbcharge.bin` USB descriptor as a single 500 mA HID configuration | Exact LZ77 decompression of `usbcharge.bin` `.data` (`0x200000C0..0x20000397`) proves **`bNumConfigurations = 2`** (Config 1 Bus-Powered `500 mA` @ `0x20000334` + Config 2 Self-Powered `2 mA` @ `0x20000358`) and a deliberately truncated **2-byte dummy HID Report Descriptor (`05 01`)** at `0x2000037C` (`0x08009E50`). `[反汇编][二进制解码]` |
