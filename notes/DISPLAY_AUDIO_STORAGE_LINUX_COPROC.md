# Panasonic LUMIX DC-S5 (MC801 / V2.90) 显示/GPU/OSD/输入、音频/存储/USB、Core-3 Linux/无线与协处理器/MCU 子系统全量逆向工程技术文档

> **文档基线**：官方解密镜像 `/work/output/decrypted/*`（`S5___V29.bin`，SHA-256 `b2ec4aeec209693b874df8dfdf11fc85b38fa4675b44ec554b7a167f430827e1`，全部 48 分区经 5 轮 AES-128-CBC 复验 PASS）。  
> **证据标注规范**：`[反汇编]`（静态二进制/指令级反汇编实证）、`[SquashFS]`（`rootfs1/2` 镜像文件树/脚本/模块实证）、`[真机转储]`（`s5_*_ram.bin` 或真机实测对照实证）、`[推测]`（基于硬件指纹或协议特征的工程推断，均显式标明边界）。  
> **目标受众**：接手 Panasonic LUMIX DC-S5 (`panasonic,pvc03v`) 定制固件/底层驱动开发的工程团队。

---

## 目录

1. [显示、DMP SMAPH-H GPU (EGL / OpenVG / GLES 1.1)、AVIO、OSD 与输入子系统](#1-显示dmp-smaph-h-gpu-egl--openvg--gles-11avioosd-与输入子系统)
2. [音频、存储/SDHI/64-bit VFS 与 USB-C DWC3 / PTP 子系统](#2-音频存储sdhi64-bit-vfs-与-usb-c-dwc3--ptp-子系统)
3. [Core-3 Linux (`vmlinux` + `dtb` + `rootfs1/2`) 与无线 (MT6630 Wi-Fi / BLE) 子系统](#3-core-3-linux-vmlinux--dtb--rootfs12-与无线-mt6630-wi-fi--ble-子系统)
4. [协处理器集群 (`CEVA-XM4` / `IPU/RC/NR/HR` / `0x7B`) 与外部充电 MCU (`usbcharge.bin` — STM32L0xx Cortex-M0+)](#4-协处理器集群-ceva-xm4--ipurcnrhr--0x7b-与外部充电-mcu-usbchargebin--stm32l0xx-cortex-m0)
5. [全仓库历史文档与源码勘误总表（Errata & Discrepancies）](#5-全仓库历史文档与源码勘误总表errata--discrepancies)

---

## 1. 显示、DMP SMAPH-H GPU (EGL / OpenVG / GLES 1.1)、AVIO、OSD 与输入子系统

### 1.1 DMP SMAPH-H GPU 架构与命令列表提交机制 `[反汇编][真机转储]`

- **硬件身份**：Digital Media Professionals Inc. **`SMAPH-H`**（字符串位于 `0x06FF4344` / `0x0701F008` `"SMAPH-H"`，`0x06FF434C` / `0x0701F010` `"Digital Media Professionals Inc."`），固定管线 2D/3D 图形核，**无 Shader、无 Compute** `[反汇编]`。
- **MMIO 与中断**：
  - 寄存器基址 **`0x7C168000`**（硬编码于 `0x064C0CD4` 及 `.data` 初始镜像 `0x070D58D0`），映射窗 `0x3000` B，GICv2 绝对中断号 **`INTID 256 / 257 / 258`** `[反汇编]`。
  - 双帧缓冲（FB0 / FB1）：**`0x0DA0A800`** 与 **`0x0DD0A800`**（各 3 MiB，`1024 × 768 × 4 B`，stride = `4096 B`），像素格式为自顶向下 **`0xRRGGBBAA`（小端字节序 `[A, B, G, R]`）**；`05_postboot1` 在 `0x072ED68C` 字面量直接引用 `0x0DA0A800`，并与 `0x0B14BF78` 全局 EGL 显示上下文绑定 `[反汇编][真机转储]`。
- **支持标准与专有扩展字符串（原固件静态串完整提取）** `[反汇编]`：
  - **EGL 1.4 (`0x06FF4248`)**：`EGL_DMP_display_query`, `EGL_DMP_commandbuffer_attributes`, `EGL_DMP_limit_resource`, `EGL_DMP_colorbuffer_format_attribute`, `EGL_DMP_YUV_semiplanar_buffer`, `EGL_DMPX_YUV_attributes_hw_raw_setting`, `EGL_DMPX_query_cross_error`, `EGL_DMPX_dump_reference_colorbuffer`。
  - **OpenVG 1.1 (`0x06FF436D`)**：`VG_DMP_LA_88`, `VG_DMP_image_native_format`, `VG_DMP_image_native_format_direct_load`, `VG_DMP_image_standard_format_direct_load`, `VG_DMP_limit_resource`, `VG_DMP_color_buffer_dither`, `VG_DMP_draw_subimage`, `VG_DMP_multi_draw_image`, `VG_DMP_draw_path_data`, `VG_DMP_debug_query`, `VG_DMPX_clear_linear_gradient_vertical`, `VG_DMPX_paint_non_affine_matrix`, `VG_DMPX_max_cross_config`, `VG_DMPX_conversion_YUV_hw_raw_setting`, `VG_DMP_YUV_422_420_semiplanar`。
  - **OpenGL ES-CM 1.1 (`0x0701F031` / `0x0701F042`)**：`GL_OES_read_format`, `GL_OES_compressed_paletted_texture`, `GL_OES_point_size_array`, `GL_OES_point_sprite`, `GL_OES_byte_coordinates`, `GL_OES_blend_equation_separate`, `GL_OES_blend_func_separate`, `GL_OES_blend_subtract`, `GL_OES_compressed_ETC1_RGB8_texture`, `GL_OES_fixed_point`, `GL_OES_framebuffer_object`, `GL_OES_matrix_get`, `GL_OES_matrix_palette`, `GL_OES_packed_depth_stencil`, `GL_OES_stencil_wrap`, `GL_OES_texture_mirrored_repeat`, `GL_OES_query_matrix`, `GL_OES_single_precision`, `GL_OES_draw_texture`, `GL_OES_texture_env_crossbar`, `GL_OES_vertex_array_object`, `GL_EXT_blend_minmax`, `GL_ARM_rgba8`, `GL_DMP_blend_color`, `GL_DMP_texture_lod_bias`, `GL_DMP_rg8`, `GL_DMP_line_stipple`, `GL_DMP_debug_query`, `GL_APPLE_texture_2D_limited_npot`, `GL_DMP_texture_native_format_direct_load`, `GL_DMP_texture_standard_format_direct_load`, `GL_DMP_texture_YUV_422_420_semiplanar`, `GL_DMP_read_format_YUV`, `GL_DMPX_conversion_YUV_hw_raw_setting`, `GL_DMP_texture_2D_limited_npot`。
- **底层命令列表提交流程 (`0x064E5C0A`, Thumb-2)** `[反汇编]`：
  - 原型：`void dmp_submit_cmdlist(const DmpCmdBuf *buf, uint32_t irq_flag)`，其中 `buf` 为 `{ u32 cmd1_pa @+0, u32 cmd1_words @+4, u32 cmd2_pa @+8, u32 cmd2_words @+12 }`。
  - 寄存器写原语：`0x064C0C86(reg_off, val, byte_mask=0xF, zero)`（写 `0x7C168000 + reg_off`）。
  - 执行序列：
    1. `0x064D2B8A()` + `0x064C0CBE()`：获取 GPU 锁并确保电源/时钟就绪；
    2. 写中断屏蔽/清除 `reg 0x1214` = `irq_flag ? 0x0100FFFF : 0x0000FFFF`，再清 `reg 0x1298 = 0`；
    3. **Stream 1 (`cmd1`, 几何流)**：若 `buf->cmd1_words != 0`，写 `reg 0x10D4 = cmd1_pa`、`reg 0x10DC = cmd1_words >> 1`（双字/8B 包计数）、写触发寄存器 `reg 0x10D0 = 0x00010001`；
    4. **Stream 2 (`cmd2`, 着色/光栅流)**：若 `buf->cmd2_words != 0`，写 `reg 0x10E4 = cmd2_pa`、`reg 0x10EC = cmd2_words >> 1`，并写对应启动触发位。

---

### 1.2 完整运行期 GPU 符号表（`0x070D58E4..0x070D7A44`，共 126 项全量解码）`[反汇编]`

`03_program.bin` `.data` 初始镜像（`0x070879B8..0x070DC95C`，启动由 `crt0` 拷贝至 RAM `0x08A67000..0x08ABBFA4`，偏移差 `+0x019DF648`）内置完整的 `eglGetProcAddress (0x064C4122)` 运行期符号解析表。反汇编 `0x064C4122` 确认其三路分发逻辑 `[反汇编]`：
- 前缀 `"egl"` (`0x064C423C`) → 直接线性查 **36 项 EGL 表**（ROM `0x070D58E4..0x070D5A03` / RAM `0x08AB4F2C`，以 `NULL, NULL` 终止于 `0x070D5A04`）；
- 前缀 `"vg"` (`0x064C4240`) → 调 `0x064D33C6` 查 **7 项 OpenVG DMP 扩展表**（ROM `0x070D7A0C..0x070D7A43` / RAM `0x08AB7054`）；
- 前缀 `"gl"` (`0x064C4244`) → 调 `0x064D8858` 查 **83 项 OpenGL ES 1.1 扩展表**（ROM `0x070D7774..0x070D7A0B` / RAM `0x08AB6DBC`，其中 81 项 OES + 2 项 DMP）。
- 表间区域 `0x070D5A04..0x070D7773` 为 EGLConfig 静态配置阵列与 DMP 内部状态初值，非符号表。以下列出全部 **126 项**（结构体 `{ const char *name; void *fn_thumb; }`，Thumb 调用地址已含 bit 0 = 1）：

#### 表 1.2A：EGL 1.4 与 DMP 扩展符号表（36 项，`0x070D58E4..0x070D5A03`）`[反汇编]`

| # | 表项 ROM VA | 函数名 | Thumb 入口 (bit0=1) | 偶对齐 VA |
|---:| :---: | :--- | :---: | :---: |
| 0 | `0x070D58E4` | `eglGetError` | `0x064C0D75` | `0x064C0D74` |
| 1 | `0x070D58EC` | `eglGetDisplay` | `0x064C0D91` | `0x064C0D90` |
| 2 | `0x070D58F4` | `eglInitialize` | `0x064C0DAB` | `0x064C0DAA` |
| 3 | `0x070D58FC` | `eglTerminate` | `0x064C111D` | `0x064C111C` |
| 4 | `0x070D5904` | `eglGetConfigs` | `0x064C1267` | `0x064C1266` |
| 5 | `0x070D590C` | `eglChooseConfig` | `0x064C13BB` | `0x064C13BA` |
| 6 | `0x070D5914` | `eglGetConfigAttrib` | `0x064C19A7` | `0x064C19A6` |
| 7 | `0x070D591C` | `eglCreateWindowSurface` | `0x064C1CE7` | `0x064C1CE6` |
| 8 | `0x070D5924` | `eglCreatePbufferSurface` | `0x064C1ED9` | `0x064C1ED8` |
| 9 | `0x070D592C` | `eglCreatePixmapSurface` | `0x064C20E9` | `0x064C20E8` |
| 10 | `0x070D5934` | `eglDestroySurface` | `0x064C20F9` | `0x064C20F8` |
| 11 | `0x070D593C` | `eglQuerySurface` | `0x064C2181` | `0x064C2180` |
| 12 | `0x070D5944` | `eglBindAPI` | `0x064C2345` | `0x064C2344` |
| 13 | `0x070D594C` | `eglQueryAPI` | `0x064C2387` | `0x064C2386` |
| 14 | `0x070D5954` | `eglWaitClient` | `0x064C23A3` | `0x064C23A2` |
| 15 | `0x070D595C` | `eglReleaseThread` | `0x064C23C7` | `0x064C23C6` |
| 16 | `0x070D5964` | `eglCreatePbufferFromClientBuffer` | `0x064C2879` | `0x064C2878` |
| 17 | `0x070D596C` | `eglSurfaceAttrib` | `0x064C288F` | `0x064C288E` |
| 18 | `0x070D5974` | `eglBindTexImage` | `0x064C2E13` | `0x064C2E12` |
| 19 | `0x070D597C` | `eglReleaseTexImage` | `0x064C2E63` | `0x064C2E62` |
| 20 | `0x070D5984` | `eglSwapInterval` | `0x064C2EB1` | `0x064C2EB0` |
| 21 | `0x070D598C` | `eglCreateContext` | `0x064C2F63` | `0x064C2F62` |
| 22 | `0x070D5994` | `eglDestroyContext` | `0x064C33EF` | `0x064C33EE` |
| 23 | `0x070D599C` | `eglMakeCurrent` | `0x064C3479` | `0x064C3478` |
| 24 | `0x070D59A4` | `eglGetCurrentContext` | `0x064C38F7` | `0x064C38F6` |
| 25 | `0x070D59AC` | `eglGetCurrentSurface` | `0x064C3953` | `0x064C3952` |
| 26 | `0x070D59B4` | `eglGetCurrentDisplay` | `0x064C39DD` | `0x064C39DC` |
| 27 | `0x070D59BC` | `eglQueryContext` | `0x064C3A2D` | `0x064C3A2C` |
| 28 | `0x070D59C4` | `eglWaitGL` | `0x064C3C33` | `0x064C3C32` |
| 29 | `0x070D59CC` | `eglWaitNative` | `0x064C3C59` | `0x064C3C58` |
| 30 | `0x070D59D4` | `eglSwapBuffers` | `0x064C3CDB` | `0x064C3CDA` |
| 31 | `0x070D59DC` | `eglCopyBuffers` | `0x064C3E3D` | `0x064C3E3C` |
| 32 | `0x070D59E4` | `eglGetProcAddress` | `0x064C4123` | `0x064C4122` |
| 33 | `0x070D59EC` | `eglQueryDisplayDMP` | `0x064C41A1` | `0x064C41A0` |
| 34 | `0x070D59F4` | `eglQueryFrameDMP` | `0x064C4363` | `0x064C4362` |
| 35 | `0x070D59FC` | `eglDumpReferenceColorBufferDMPX` | `0x064C441F` | `0x064C441E` |

#### 表 1.2B：OpenGL ES 1.1 OES/DMP 扩展符号表（83 项，`0x070D7774..0x070D7A0B`）`[反汇编]`

| # | 表项 ROM VA | 函数名 | Thumb 入口 | # | 表项 ROM VA | 函数名 | Thumb 入口 |
|---:| :---: | :--- | :---: |---:| :---: | :--- | :---: |
| 0 | `0x070D7774` | `glPointSizePointerOES` | `0x064CF6E1` | 42 | `0x070D78C4` | `glPolygonOffsetxOES` | `0x064CF9CD` |
| 1 | `0x070D777C` | `glBlendEquationSeparateOES` | `0x064CF713` | 43 | `0x070D78CC` | `glRotatexOES` | `0x064CF9D1` |
| 2 | `0x070D7784` | `glBlendFuncSeparateOES` | `0x064CF741` | 44 | `0x070D78D4` | `glSampleCoveragexOES` | `0x064CF9D3` |
| 3 | `0x070D778C` | `glBlendEquationOES` | `0x064CF773` | 45 | `0x070D78DC` | `glScalexOES` | `0x064CF9D5` |
| 4 | `0x070D7794` | `glDrawTexsOES` | `0x064CF79F` | 46 | `0x070D78E4` | `glTexEnvxOES` | `0x064CF9D7` |
| 5 | `0x070D779C` | `glDrawTexiOES` | `0x064CF7D7` | 47 | `0x070D78EC` | `glTexEnvxvOES` | `0x064CF9D9` |
| 6 | `0x070D77A4` | `glDrawTexxOES` | `0x064CF80F` | 48 | `0x070D78F4` | `glTexParameterxOES` | `0x064CF9DB` |
| 7 | `0x070D77AC` | `glDrawTexsvOES` | `0x064CF847` | 49 | `0x070D78FC` | `glTexParameterxvOES` | `0x064CF9DD` |
| 8 | `0x070D77B4` | `glDrawTexivOES` | `0x064CF871` | 50 | `0x070D7904` | `glTranslatexOES` | `0x064CF9DF` |
| 9 | `0x070D77BC` | `glDrawTexxvOES` | `0x064CF89B` | 51 | `0x070D790C` | `glIsRenderbufferOES` | `0x064CF9E1` |
| 10 | `0x070D77C4` | `glDrawTexfOES` | `0x064CF8C5` | 52 | `0x070D7914` | `glBindRenderbufferOES` | `0x064CFA05` |
| 11 | `0x070D77CC` | `glDrawTexfvOES` | `0x064CF90B` | 53 | `0x070D791C` | `glDeleteRenderbuffersOES` | `0x064CFA33` |
| 12 | `0x070D77D4` | `glAlphaFuncxOES` | `0x064CF935` | 54 | `0x070D7924` | `glGenRenderbuffersOES` | `0x064CFA61` |
| 13 | `0x070D77DC` | `glClearColorxOES` | `0x064CF939` | 55 | `0x070D792C` | `glRenderbufferStorageOES` | `0x064CFA8F` |
| 14 | `0x070D77E4` | `glClearDepthxOES` | `0x064CF93D` | 56 | `0x070D7934` | `glGetRenderbufferParameterivOES` | `0x064CFAF9` |
| 15 | `0x070D77EC` | `glClipPlanexOES` | `0x064CF941` | 57 | `0x070D793C` | `glIsFramebufferOES` | `0x064CFB2B` |
| 16 | `0x070D77F4` | `glColor4xOES` | `0x064CF945` | 58 | `0x070D7944` | `glBindFramebufferOES` | `0x064CFB4F` |
| 17 | `0x070D77FC` | `glDepthRangexOES` | `0x064CF949` | 59 | `0x070D794C` | `glDeleteFramebuffersOES` | `0x064CFB7D` |
| 18 | `0x070D7804` | `glFogxOES` | `0x064CF94D` | 60 | `0x070D7954` | `glGenFramebuffersOES` | `0x064CFBAB` |
| 19 | `0x070D780C` | `glFogxvOES` | `0x064CF951` | 61 | `0x070D795C` | `glCheckFramebufferStatusOES` | `0x064CFBD9` |
| 20 | `0x070D7814` | `glFrustumxOES` | `0x064CF955` | 62 | `0x070D7964` | `glFramebufferRenderbufferOES` | `0x064CFBFD` |
| 21 | `0x070D781C` | `glGetClipPlanexOES` | `0x064CF965` | 63 | `0x070D796C` | `glFramebufferTexture2DOES` | `0x064CFC2F` |
| 22 | `0x070D7824` | `glGetFixedvOES` | `0x064CF969` | 64 | `0x070D7974` | `glGetFramebufferAttachmentParameterivOES` | `0x064CFC99` |
| 23 | `0x070D782C` | `glGetLightxvOES` | `0x064CF96D` | 65 | `0x070D797C` | `glGenerateMipmapOES` | `0x064CFCFD` |
| 24 | `0x070D7834` | `glGetMaterialxvOES` | `0x064CF971` | 66 | `0x070D7984` | `glCurrentPaletteMatrixOES` | `0x064CFD23` |
| 25 | `0x070D783C` | `glGetTexEnvxvOES` | `0x064CF975` | 67 | `0x070D798C` | `glLoadPaletteFromModelViewMatrixOES` | `0x064CFD4D` |
| 26 | `0x070D7844` | `glGetTexParameterxvOES` | `0x064CF979` | 68 | `0x070D7994` | `glMatrixIndexPointerOES` | `0x064CFD73` |
| 27 | `0x070D784C` | `glLightModelxOES` | `0x064CF97D` | 69 | `0x070D799C` | `glWeightPointerOES` | `0x064CFDA5` |
| 28 | `0x070D7854` | `glLightModelxvOES` | `0x064CF981` | 70 | `0x070D79A4` | `glQueryMatrixxOES` | `0x064CFDD7` |
| 29 | `0x070D785C` | `glLightxOES` | `0x064CF985` | 71 | `0x070D79AC` | `glDepthRangefOES` | `0x064CFDFF` |
| 30 | `0x070D7864` | `glLightxvOES` | `0x064CF989` | 72 | `0x070D79B4` | `glFrustumfOES` | `0x064CFE03` |
| 31 | `0x070D786C` | `glLineWidthxOES` | `0x064CF98D` | 73 | `0x070D79BC` | `glOrthofOES` | `0x064CFE15` |
| 32 | `0x070D7874` | `glLoadMatrixxOES` | `0x064CF991` | 74 | `0x070D79C4` | `glClipPlanefOES` | `0x064CFE27` |
| 33 | `0x070D787C` | `glMaterialxOES` | `0x064CF995` | 75 | `0x070D79CC` | `glGetClipPlanefOES` | `0x064CFE2B` |
| 34 | `0x070D7884` | `glMaterialxvOES` | `0x064CF999` | 76 | `0x070D79D4` | `glClearDepthfOES` | `0x064CFE2F` |
| 35 | `0x070D788C` | `glMultMatrixxOES` | `0x064CF99D` | 77 | `0x070D79DC` | `glBindVertexArrayOES` | `0x064CFE33` |
| 36 | `0x070D7894` | `glMultiTexCoord4xOES` | `0x064CF9A1` | 78 | `0x070D79E4` | `glDeleteVertexArraysOES` | `0x064CFE5D` |
| 37 | `0x070D789C` | `glNormal3xOES` | `0x064CF9AD` | 79 | `0x070D79EC` | `glGenVertexArraysOES` | `0x064CFE8B` |
| 38 | `0x070D78A4` | `glOrthoxOES` | `0x064CF9B1` | 80 | `0x070D79F4` | `glIsVertexArrayOES` | `0x064CFEB9` |
| 39 | `0x070D78AC` | `glPointParameterxOES` | `0x064CF9C1` | 81 | `0x070D79FC` | `glLineStippleDMP` | `0x064CFF0F` |
| 40 | `0x070D78B4` | `glPointParameterxvOES` | `0x064CF9C5` | 82 | `0x070D7A04` | `glBlendColorDMP` | `0x064CFEDD` |
| 41 | `0x070D78BC` | `glPointSizexOES` | `0x064CF9C9` | | | | |

#### 表 1.2C：OpenVG 1.1 DMP 专有扩展符号表（7 项，`0x070D7A0C..0x070D7A43`）`[反汇编]`

| # | 表项 ROM VA | 函数名 | Thumb 入口 | 偶对齐 VA | 说明 |
|---:| :---: | :--- | :---: | :---: | :--- |
| 0 | `0x070D7A0C` | `vgCreateImageDataDMP` | `0x065DA95B` | `0x065DA95A` | DMP 原生格式 Zero-Copy 图像创建 |
| 1 | `0x070D7A14` | `vgDrawSubImageDMP` | `0x065DA76F` | `0x065DA76E` | 子矩形图像绘制 |
| 2 | `0x070D7A1C` | `vgDrawSubImagesDMP` | `0x065DA7CB` | `0x065DA7CA` | 批量子图像绘制 |
| 3 | `0x070D7A24` | `vgMultiDrawImageDMP` | `0x065DA831` | `0x065DA830` | 多图合批绘制 |
| 4 | `0x070D7A2C` | `vgDrawPathDataDMP` | `0x065DA885` | `0x065DA884` | 预编译路径直绘 |
| 5 | `0x070D7A34` | `vgDrawPathDataArraysDMP` | `0x065DA8EF` | `0x065DA8EE` | 多路径数组直绘 |
| 6 | `0x070D7A3C` | `vgCreateImageStandardDataDMP` | `0x065DA993` | `0x065DA992` | 标准格式 Zero-Copy（强要求 128B 对齐） |

> 注：核心 OpenVG 1.1 静态链接入口位于 `0x065D9280..0x065DA76C`（如 `vgGetError 0x065D9280`, `vgFlush 0x065D92A2`, `vgFinish 0x065D92CA`, `vgClear 0x065D9B0C`, `vgDrawPath 0x065D9D4E`）；核心 OpenGL ES 1.1 静态链接实现紧邻 `0x064C4500..0x064CF6DF`（可经 `eglBindAPI(EGL_OPENGL_ES_API)` 调用）`[反汇编]`。

---

### 1.3 AVIO LCD / EVF / HDMI 显示路由与 WFM / Vectorscope `[反汇编]`

- **AVIO 硬件显示同步寄存器与中断**：
  - 提交触发寄存器：`0x7C051C00`（引用点 `0x064896F4`），显示输出控制窗 `0x7C050EF0`（`program.bin` 引用 `0x0647D834 / 0x06481F04 / 0x0648FFF8 / 0x064A60C8`；`postboot1.bin` 引用 `0x072DCC2C / 0x072DE770`）。
  - GIC 中断：Sensor VD `INTID 192 / 193`；AVIO LCD/EVF/HDMI VD `INTID 196, 224, 226, 230..233`。
- **显示管线路由与 `avio_lcdevf_driver_*` 函数族** `[反汇编]`：
  - 主格式切换：`AVIO_ChangeVFmt` (`0x0646DCAC`) / `AVIO_ChangeVFmt_SLR` (`0x0646E2CD`)；
  - LCD/EVF 底层驱动：`avio_lcdevf_driver_set_videotype(lcdevf, system, all, no_wait)` (`0x06E39734`)、`avio_lcdevf_venus_MTX` (`0x0647C41C`)、`avio_lcdevf_seq_tb_exec_sync` (`0x0647DF30`)、`avio_lcdevf_npal_change(_before)` (`0x0647DF5C/DFF8`)、`avio_evf_set_backlight` (`0x06483A4C`)、`avio_lcdtv_mute_internal` (`0x06E3AE10`)；
  - 物理初始化通道：EVF 走 **PL022 SPI4 (`0x7F044000`)**，LCD 初始化走 **PL022 SPI6 (`0x7F046000`)**（参数源 `eep_fix + 0x1A000`）；
  - HDMI 输出与 CEC：`HDMI_output` (`0x0646DCBC`)、`HDMI_GetColorSpace` (`0x0646DD44`)、`HDMI_SetYCLevelClip` (`0x066C34E0`)、`HDMI_Check_TVResolution` (`0x067593A0`)、`CEC_hdmihotplug` (`0x0673D564`)。
- **`05_postboot1` 运行期显示描述表 (`0x0B352DE8`, `.bss`)** `[反汇编]`：
  - 位于 `postboot1` BSS 段（`0x0B1CD014..0x0B3C5434`），由 `0x0728857C / 0x072889C8 / 0x07288DB4 / 0x07289A8C / 0x07289EB8 / 0x0728A488` 六处读取/更新，维护当前活动视口几何（物理帧缓冲 `1024×768` 中：后屏 LCD 可见裁剪区 **`960×640`**、EVF **`1024×768`**、HDMI **`1280×720` / `1920×1080`**）。
- **硬件波形图 / 矢量示波器（WFM / Vectorscope）** `[反汇编]`：
  - 控制接口：`AVIO_SetWfm` @ **`0x0678DA82`**（日志串 `0x0678DB9C` `"AVIO_SetWfm"`），经 `0x0678DA1A` 写硬件示波器引擎；配套静音门控 `AVIO_WfmForceMute` (`0x0678DBD8`) 与 `avio_wfm_mute_by_vfmt_quick` (`0x0678DBF8`)；`postboot1` 侧刷新逻辑位于 `0x0733E5C8` (`pb1_wfm_update`)。

---

### 1.4 `20_osdover.bin`（10 MiB）与 `21_osddata.bin`（10.5 MiB）二进制结构全解码 `[反汇编]`

#### A. `20_osdover.bin`（精确 `10,485,760 B = 0xA00000`，运行期映射 VA **`0x0F000000..0x0F9FFFFF`**）

> **内存警告**：`0x0F000000..0x0F9FFFFF`（及其 Uncached 别名 `0x8F000000..0x8F9FFFFF`）是 `20_osdover.bin` 的常驻映射区，**绝对禁止当作 Scratch RAM 写入**！

`osdover.bin` 分为三大连续区段 `[反汇编]`：

1. **区段 1（`+0x000000..+0x2FFFFF`，3.0 MiB）：7 套 `FDL Font\0` 矢量字库**（均由 `05_postboot1 @ 0x072821E8..0x07282610` 按需索引；另 `postboot1 +0x170BA4` / VA `0x073D7BA4` 内置 1 套 2,411 字形的基础 ASCII/标点 FDL 字库）：

| # | `osdover` 偏移 | 映射 VA | 跨度 (B) | 头部魔数 | 字符集 / 覆盖范围 `[反汇编]` |
|---:| :---: | :---: | ---: | :---: | :--- |
| 0 | `0x000000` | `0x0F000000` | 105,152 | `FDL Font\0` | 阿拉伯文 / 波斯文 (`U+0600..U+06FF`, cmap 起 `0x060C..0x0670`) |
| 1 | `0x019AC0` | `0x0F019AC0` | 799,568 | `FDL Font\0` | 日文 JIS / CJK 扩展字库 |
| 2 | `0x0DCE10` | `0x0F0DCE10` | 290,148 | `FDL Font\0` | 韩文 Hangul / 扩展拉丁（含 `'info'` 扩展块） |
| 3 | `0x123B74` | `0x0F123B74` | 31,096 | `FDL Font\0` | 泰文 (`U+0E00..U+0E5B`) |
| 4 | `0x12B4EC` | `0x0F12B4EC` | 1,039,076 | `FDL Font\0` | 简体中文（21,107 字形，含全量 20,902 `U+4E00..U+9FA5` 汉字） |
| 5 | `0x228FD0` | `0x0F228FD0` | 234,032 | `FDL Font\0` | 印地文 Devanagari / 扩展脚本 |
| 6 | `0x262200` | `0x0F262200` | 646,656 | `FDL Font\0` | 繁体中文 Big5 / 扩展 CJK（含 `'info'` 扩展块） |

2. **区段 2（`+0x300000..+0x473ECB`，~1.45 MiB）：多语言 UTF-16LE 字符串指针表区**
   - 每个语言包含 **`13,622`** 条指针（索引 `0..0x3535`，见 `osd_get_str @ 0x073636F2`: `movw r0, #0x3535`），切换语言时 `postboot1` 将对应语言的指针表 DMA 至 **`0x0D171800`**、字符串池 DMA 至 **`0x0D131800`**（`0x40000 B` 窗）。
   - 指针 `< 0x0F000000`（如 `0x0748xxxx`）直接指向 `postboot1` 内的语言无关常量串（数字/型号/符号）；指针 `>= 0x0F000000` 则按 `0x0D131800 + (ptr - str_pool_base[lang_id])` 动态重定位。
3. **区段 3（`+0x473ECC..+0x9FFFFF`，~5.55 MiB）：29 语种 UTF-16LE 字符串池**
   - `postboot1 @ 0x0747B070` 存 `ptr_tbl_ram[29]`（全为 `0x0D171800`），紧随其后 **`0x0747B0E4` (`+0x74`)** 存全部 **29 个语种的字符串池基址**（当前语言 ID 存 `*(uint8_t*)0x0B1C3D68`）：

| Lang ID | `str_pool` VA | `osdover` 偏移 | 池大小 (B) | 语种判定 `[反汇编]` | 样本串（实读 UTF-16LE） |
|---:| :---: | :---: | ---: | :--- | :--- |
| 0 | `0x0F73DE4C` | `0x73DE4C` | 117,288 | 日语 (ja) | `終了` / `中止` |
| 1 | `0x0F5511C0` | `0x5511C0` | 218,728 | 英语 (en) | `Cancel` |
| 2 | `0x0F5FACBC` | `0x5FACBC` | 241,924 | 德语 (de) | `Abbr.` |
| 3 | `0x0F5BC51C` | `0x5BC51C` | 255,904 | 法语 (fr) | `Sort.` / `Annul.` |
| 4 | `0x0F889CC4` | `0x889CC4` | 249,096 | 西班牙语 (es) | `Supr.` |
| 5 | `0x0F6FF620` | `0x6FF620` | 256,044 | 意大利语 (it) | `Annull.` |
| 6 | `0x0F8761E4` | `0x8761E4` | 80,608 | 简体中文 (zh-CN) | `退出` / `取消`（含 `+0x880208` `"在线使用手册"`） |
| 7 | `0x0F92DB94` | `0x92DB94` | 82,640 | 繁体中文 (zh-TW) | `退出` / `取消` |
| 8 | `0x0F83D2F0` | `0x83D2F0` | 233,204 | 俄语 (ru) | `Отмен.` |
| 9 | `0x0F78D428` | `0x78D428` | 239,832 | 波兰语 (pl) | `Anuluj` |
| 10 | `0x0F4ACF18` | `0x4ACF18` | 216,136 | 捷克语 (cs) | `Zrušit` |
| 11 | `0x0F6C5EA8` | `0x6C5EA8` | 235,384 | 匈牙利语 (hu) | `Mégse` |
| 12 | `0x0F5174C4` | `0x5174C4` | 236,796 | 荷兰语 (nl) | `Annul` |
| 13 | `0x0F672B9C` | `0x672B9C` | 118,288 | 韩语 (ko) | `취소` |
| 14 | `0x0F8FBF14` | `0x8FBF14` | 203,904 | 泰语 (th) | `เลิก` |
| 15 | `0x0F941E64` | `0x941E64` | 222,760 | 土耳其语 (tr) | `İptal` |
| 16 | `0x0F7C7D00` | `0x7C7D00` | 239,576 | 葡萄牙语 (pt) | `Cancel` |
| 17 | `0x0F473ECC` | `0x473ECC` | 200,780 | 阿拉伯语 (ar) | `إلغاء` |
| 18 | `0x0F75A874` | `0x75A874` | 207,796 | 波斯语 (fa) | `لغو` |
| 19 | `0x0F4A8F18` | `0x4A8F18` | 16,384 | 预留空桩 (stub) | `Not Found` |
| 20 | `0x0F586828` | `0x586828` | 220,404 | 芬兰语 (fi) | `Peru` |
| 21 | `0x0F4E1B60` | `0x4E1B60` | 219,492 | 丹麦语 (da) | `Annul.` |
| 22 | `0x0F8C69CC` | `0x8C69CC` | 218,440 | 瑞典语 (sv) | `Avbryt` |
| 23 | `0x0F4A4F18` | `0x4A4F18` | 16,384 | 预留空桩 (stub) | `Not Found` |
| 24 | `0x0F635DC0` | `0x635DC0` | 249,308 | 希腊语 (el) | `Ακύρ.` |
| 25 | `0x0F9B2ED8` | `0x9B2ED8` | 315,688 | 越南语 (vi) | `Hủy` |
| 26 | `0x0F68F9AC` | `0x68F9AC` | 222,460 | 印地语 (hi) | `रद्द` |
| 27 | `0x0F8024D8` | `0x8024D8` | 241,176 | 罗马尼亚语 (ro) | `Anulare` |
| 28 | `0x0F97848C` | `0x97848C` | 240,204 | 乌克兰语 (uk) | `Скасув.` |

#### B. `21_osddata.bin`（精确 `11,010,048 B = 0xA80000`，链接/加载 VA **`0x07FE7000..0x08A66FFF`**）`[反汇编]`

- **地址连续性实证**：紧接 `09_postboot5`（`0x07F07000..0x07FE6FFF`，`0xE0000 B`）之后、RTOS `.data`（`0x08A67000`）之前。有效数据止于 `+0x9F97F7`（VA `0x089E07F7`），尾部 `+0x9F97F8..+0xA7FFFF`（`550,920 B`）为 `0xFF` 空闲填充。
- **零 PNG / 零 JPEG 实证**：全文件 `PNG`/`JFIF`/`FDL` 魔数计数均为 `0`。取而代之，它由 **`05_postboot1 @ 0x074E461C..0x074FB638` 的 23,560 项主资产指针表**直接按 VA 索引（`postboot1` 总计含 26,652 个指向 `0x07FE7000..0x08A66FFF` 的指针）。
- **内部资产格式（直接解码 `+0x000000` 首记录）**：
  - **预编译 OpenVG 矢量图标记录**（覆盖 `+0x000000..+0x07FFFF` 及 `+0x280000..+0x97FFFF` 主体）：
    - `+0x00`: `u32 flags (0)`, `+0x04`: `u16 width (0x000B) / u16 height (0x000E)`, `+0x08`: `u32 paint_or_style_id (0x13)`, `+0x0C`: `u32 num_paths (1)`, `+0x10`: `u32 next_or_desc_va (0x07FE7084)`；
    - 紧随其后为 **`VGPathSegment` 命令字节数组**（如 `+0x14`: `02 06 08 08 08 0C 04 04 04 06 08 00` = `MOVE_TO_ABS, HLINE, VLINE×3, CUBIC, LINE×3, HLINE, VLINE, CLOSE`）与 **IEEE-754 `float32` 顶点坐标数组**（如 `+0x20`: `0x41046666 = 8.275f`, `0x417FDB23 = 15.991f`）；
    - 末尾为 OpenVG 绘制描述符 `{ u32 seg_count (0x0C), u32 seg_ptr (0x07FE7014), u32 data_ptr (0x07FE7020), u32 mode (7) }`，直接喂给 `vgDrawPathDataDMP (0x065DA884)`！
  - **原始光栅位图/纹理块**（`+0x080000..+0x27FFFF` 及 `+0x980000..+0x9F97F7`）：RGBA8888 / 索引 Alpha 纹理（供 `vgCreateImageStandardDataDMP` / `vgCreateImageDataDMP` 使用）。

---

### 1.5 触摸屏控制器、触摸软键表 (`0x06F0FD8C`) 与 `keyevent_tbl` (`0x06F1003C`, 129 项全量校验) `[反汇编]`

- **触摸屏硬件与事件流** `[反汇编]`：
  - SoC 5 路 I²C 控制器基址表位于 `0x06FF1188`（`0x7F058000..0x7F058400`, GIC INTID `282..286`）；主程序内未包含第三方开源触摸 IC 厂商名字符串（如 FocalTech/Goodix/Synaptics/Elan/Cypress 等均 0 命中），触摸管理通过 `touch_control` (`0x06E396AE`)、`touch_af_pos` (`0x0667F7FB`)、`touch_shutter_on` (`0x0667F81B`) 将坐标/软键事件汇总进入 `0x58` B 统一输入包（偏移 `+0x4C` 为触摸软键位图）。
  - **触摸软键映射表 @ `0x06F0FD8C`**（由 **`0x0663F3F6`** 通过字面量池 `0x0663F440` 直接加载；关联扩展表 `0x06F0FD84` 由 `0x06643CF4` 加载）：
    - 每项 8 字节 `{ uint32_t touch_mask; uint32_t ui_event_id; }`，遍历 `r4[+0x4C] & entry.touch_mask` 将触摸屏软键位掩码映射到标准 UI 按键事件码（`0x06F0FD8C..0x06F0FE9F` 映射位掩码 `0x10, 0x04, 0x08, 0x01, 0x02, 0x20, 0x40, 0x200, 0x100, 0x400..0x40000` 至逻辑键 ID `0x07, 0x05, 0x06, 0x03, 0x04, 0x09, 0x0A, 0x69, 0x10, 0x11, 0x6D..0x73`），并针对 **GUI 屏态 `0x066C1958()` (`*(u16*)0x08A9288C`, 非机型码!)** 对 `0x40` (`DISP`) 做屏态条件过滤。真实电容触摸屏驱动位于 **`I2C2 (0x7F058200)` `0x48` (`7-bit 0x24`, Cypress TrueTouch Gen4/5/6) + `EXTI4 (INTID 404)`**，实时坐标在 **`0x090CD4F4` / `0x08DBD28C`**，详见 [`CAMERA_STATE_TELEMETRY_AND_TOUCH.md`](CAMERA_STATE_TELEMETRY_AND_TOUCH.md) §5。
- **`keyevent_tbl`（`0x06F1003C..0x06F10443`，129 项）静态消费者终破案** `[反汇编]`：
  - **重要勘误（推翻 `RE_SUBSYSTEMS.md` / `src/input/README.md`“零静态引用”结论）**：`0x06F1003C` 存在直接静态字面量池引用 **`0x0664C04C`**！消费者函数 **`0x0664BF94(int argc, char **argv)`** 是 UART/工程脚本按键注入命令处理函数：
    1. 检查 `argc >= 3`；若 `argv[1]` 非纯数字，则加载 `r8 = 0x06F1003C`，循环 **`0..0x7C`（125 项，`cmp r4, #0x7d`）** 调用 `strcmp(table[i].name, argv[1])`（`0x066BDD24`）；
    2. 匹配后构造 8 字节载荷并打包消息 ID **`0x0011F002`**，调 `0x067F0DDA(0x115, ...)` 投递至 GUI 输入队列 **`0x115`**；若 `argc >= 4` 则按 `argv[3]` 调 `dly_tsk (0x066C23E8)` 延时；
    3. 末尾 4 项（索引 **`125..128`**：`0x06F10424..0x06F10443`）为按键动作模式枚举字典（`OPEN=2, TRIGGER=0, REPEAT=1, ONE_SHOT=3`）。

#### 表 1.5：`keyevent_tbl @ 0x06F1003C` 全部 129 项精确解码（`{ uint32_t code; const char *name; }`）`[反汇编]`

| 分类 | 索引范围 | 完整条目 (`[idx] NAME = 0xCODE`) |
| :--- | :---: | :--- |
| **A. 系统/脚本控制** | `0..2` | `[0] WAIT=0x0`, `[1] CAPTURE_SCREEN=0x20000000`, `[2] POWER_OFF=0x0` |
| **B. 物理按键位图 (cooked bitmask)** | `3..34` | `[3] KEY_UP=0x4`, `[4] KEY_DOWN=0x8`, `[5] KEY_LEFT=0x1`, `[6] KEY_RIGHT=0x2`, `[7] KEY_CENTER=0x10`, `[8] KEY_PLAY=0x20`, `[9] KEY_DISPLAY=0x40`, `[10] KEY_DELETE=0x80`, `[11] KEY_SHUTTER_HALF=0x100`, `[12] KEY_SHUTTER_FULL=0x200`, `[13] KEY_MOVIE=0x800`, `[14] KEY_AF_AE_LOCK=0x400`, `[15] KEY_Q_MENU=0x2000`, `[16] KEY_LCD_EVF=0x4000`, `[17] KEY_FILM=0x8000`, `[18] KEY_LPSW=0x10000`, `[19] KEY_AF_MF=0x20000`, `[20] KEY_IA=0x40000`, `[21] KEY_FUNCTION_1=0x80000`, `[22] KEY_FUNCTION_2=0x100000`, `[23] KEY_FUNCTION_3=0x200000`, `[24] KEY_FUNCTION_4=0x400000`, `[25] KEY_FUNCTION_5=0x80000000`, `[26] KEY_ISO=0x800000`, `[27] KEY_WB=0x1000000`, `[28] KEY_EXPOSE=0x2000000`, `[29] KEY_KURU_PON=0x1000`, `[30] CONTROL_DIAL_LEFT=0x4000000`, `[31] CONTROL_DIAL_RIGHT=0x8000000`, `[32] ZOOM_LEVER_WIDE=0x10000000`, `[33] ZOOM_LEVER_TELE=0x20000000`, `[34] KEY_STROBO_POP_UP=0x40000000` |
| **C. 拨轮/拨杆/手柄/遥控扩展键** | `35..61` | `[35] FRONT_DIAL_LEFT=0x1`, `[36] FRONT_DIAL_RIGHT=0x2`, `[37] REAR_DIAL_LEFT=0x4`, `[38] REAR_DIAL_RIGHT=0x8`, `[39] GRIP_FRONT_DIAL_LEFT=0x10`, `[40] GRIP_FRONT_DIAL_RIGHT=0x20`, `[41] GRIP_REAR_DIAL_LEFT=0x40`, `[42] GRIP_REAR_DIAL_RIGHT=0x80`, `[43] GRIP_FUNCTION=0x400`, `[44] FUNCTION_LEVER_LEFT=0x100`, `[45] FUNCTION_LEVER_RIGHT=0x200`, `[46] KEY_WIFI=0x800`, `[47] KEY_DELETE_LONG_PRESS=0x1000`, `[48] KEY_OIS=0x2000`, `[49] RING_DIAL_LEFT=0x0`, `[50] RING_DIAL_RIGHT=0x0`, `[51] RING_DIAL2_LEFT=0x0`, `[52] RING_DIAL2_RIGHT=0x0`, `[53] REMOCON_ZOOM_WIDE=0x10000`, `[54] REMOCON_ZOOM_TELE=0x20000`, `[55] KEY_MODE=0x40000`, `[56] KEY_CREATIVE_CONTROL=0x80000`, `[57] KEY_RESET=0x100000`, `[58] KEY_SET=0x200000`, `[59] KEY_TRIELMAR=0x400000`, `[60] KEY_4K_PHOTO=0x800000`, `[61] ND_FILTER=0x0` |
| **D. 机身与竖拍手柄摇杆 (8 向+中心)** | `62..71`, `116..123` | `[62] JOYSTICK_UP=0x4`, `[63] JOYSTICK_DOWN=0x8`, `[64] JOYSTICK_LEFT=0x1`, `[65] JOYSTICK_RIGHT=0x2`, `[66] JOYSTICK_CENTER=0x10`, `[67] GRIP_JOYSTICK_UP=0x80`, `[68] GRIP_JOYSTICK_DOWN=0x100`, `[69] GRIP_JOYSTICK_LEFT=0x20`, `[70] GRIP_JOYSTICK_RIGHT=0x40`, `[71] GRIP_JOYSTICK_CENTER=0x200`, `[116] JOYSTICK_LEFT_UP=0x400`, `[117] JOYSTICK_RIGHT_UP=0x1000`, `[118] JOYSTICK_LEFT_DOWN=0x800`, `[119] JOYSTICK_RIGHT_DOWN=0x2000`, `[120] GRIP_JOYSTICK_LEFT_UP=0x4000`, `[121] GRIP_JOYSTICK_RIGHT_UP=0x10000`, `[122] GRIP_JOYSTICK_LEFT_DOWN=0x8000`, `[123] GRIP_JOYSTICK_RIGHT_DOWN=0x20000` |
| **E. 模式转盘档位 (`MODE_DIAL_*`)** | `72..83` | `[72] IA=0x16`, `[73] P=0x0B`, `[74] A=0x10`, `[75] S=0x11`, `[76] M=0x12`, `[77] MOVIE=0x0D`, `[78] CUSTOM_1=0x17`, `[79] CUSTOM_2=0x18`, `[80] CUSTOM_3=0x1A`, `[81] PANORAMA=0x1E`, `[82] SCENE=0x13`, `[83] CREATIVE_CONTROL=0x09` |
| **F. 驱动拨盘档位 (`DRIVE_DIAL_*`)** | `84..89`, `112` | `[84] SINGLE=0x2`, `[85] BURST=0x0`, `[86] 4K_PHOTO=0x5`, `[87] POST_FOCUS=0x6`, `[88] SELF=0x3`, `[89] INTERVAL=0x4`, `[112] BURST2=0x7` |
| **G. 隐藏工程/产线测试与控制命令** | `90..111`, `113..115`, `124` | `[90] NEXT_LANGUAGE=0x1`, `[91] PREV_LANGUAGE=0x0`, `[92] SET_OSDDSPMODE=0x0`, `[93] SET_OSDPC=0x1`, `[94] SET_OSDMSG_ONE_SHOT=0x2`, `[95] SET_OSDMSG=0x3`, `[96] CLEAR_OSDMSG=0x4`, `[97] SET_OSDMD=0x5`, `[98] LED_POWER=0x0`, `[99] LED_SELF=0x1`, `[100] LED_WIFI=0x2`, `[101] LED_SD_CARD1=0x3`, `[102] LED_SD_CARD2=0x4`, `[103] COLOR_BAR=0x0`, `[104] TEST_TONE=0x0`, `[105] FORMAT_SD_CARD=0x0`, `[106] SYSTEM_FREQUENCY=0x0`, `[107] ASPECT=0x0`, `[108] PICTURE_SIZE=0x0`, `[109] PICTURE_QUALITY=0x0`, `[110] MOVIE_FORMAT=0x0`, `[111] NOTIFY_OVERHEAT=0x0`, `[113] FRONT_FN_LEVER=0x0`, `[114] KEY_VIEW_MODE=0x0`, `[115] STATUS_LCD_BACKLIGHT_SWITCH=0x0`, `[124] FUNCTION_SW=0x100000` |
| **H. 动作修饰枚举（`0x06F10424..43`）** | `125..128` | `[125] OPEN=0x2`, `[126] TRIGGER=0x0`, `[127] REPEAT=0x1`, `[128] ONE_SHOT=0x3` |

---

## 2. 音频、存储/SDHI/64-bit VFS 与 USB-C DWC3 / PTP 子系统

### 2.1 音频子系统：28 槽提示音表、SP804 Timer #3、HPAMP DRC、XLR1 与 `19_music.bin` `[反汇编][真机转储]`

#### A. 28 槽内置提示音表 (`0x06E35100`，32 B/项，原生 48,000 Hz 16-bit signed LE Mono) `[反汇编]`

每项布局：`{ u32 id; u32 bankA_p1; u32 bankA_p2; u32 bankB_p1; u32 bankB_p2; u32 size_bytes; u32 cfg_hw_ptr; u32 flags; }`（`0x06479E5E` 查表，`0x0646E6A0` 判双库开关，Bank B 供 `type == 3` 时长×2 模式，增益/包络半字表分列 `0x0631ACB0..DE` 与 `0x0631AEE0..F0`）：

| ID | Bank A 主/备 VA (`+0x04`/`+0x08`) | Bank B 主/备 VA (`+0x0C`/`+0x10`) | 字节长 (`+0x14`) | 48kHz 时长 | `cfg_ptr` (`+0x18`) | `flags` |
|---:| :---: | :---: | ---: | ---: | :---: | :---: |
| 0 | `0x06A97580` / `0x06A9D380` | `0x06BE7D80` / `0x06BF3980` | `0x005E00` (24,064) | 250.7 ms | `0x0631ACB0` | `0` |
| 1 | `0x06AA3180` / `0x06AA6A00` | `0x06BFF580` / `0x06C06680` | `0x003880` (14,464) | 150.7 ms | `0x0631ACB2` | `1` |
| 2 | `0x06AAA280` / `0x06AADB00` | `0x06C0D780` / `0x06C14800` | `0x003880` (14,464) | 150.7 ms | `0x0631ACB4` | `1` |
| 3 | `0x06AB1380` / `0x06AB4C00` | `0x06C1B900` / `0x06C22A00` | `0x003880` (14,464) | 150.7 ms | `0x0631ACB6` | `1` |
| 4 | `0x06B22980` / `0x00000000` | `0x06CFEB00` / `0x00000000` | `0x00A100` (41,216) | 429.3 ms | `0x0631ACBA` | `1` |
| 5 | `0x06B51F00` / `0x00000000` | `0x06D5D600` / `0x00000000` | `0x017380` (95,104) | 990.7 ms | `0x0631ACBC` | `0` |
| 6 | `0x06B2CA80` / `0x00000000` | `0x06D12D00` / `0x00000000` | `0x025480` (152,704) | 1590.7 ms | `0x0631ACBE` | `0` |
| 7 | `0x06B69280` / `0x00000000` | `0x06D8BD00` / `0x00000000` | `0x031000` (200,704) | 2090.7 ms | `0x0631ACC0` | `0` |
| 8 | `0x06A82500` / `0x00000000` | `0x06BBDC80` / `0x00000000` | `0x004780` (18,304) | 190.7 ms | `0x0631ACC2` | `0` |
| 9 | `0x06A86C80` / `0x00000000` | `0x06BC6B80` / `0x00000000` | `0x00B800` (47,104) | 490.7 ms | `0x0631ACC2` | `0` |
| 10 | `0x06A92480` / `0x00000000` | `0x06BDDB80` / `0x00000000` | `0x005100` (20,736) | 216.0 ms | `0x0631ACC4` | `0` |
| 11 | `0x06AD4780` / `0x06AD6700` | `0x06C62100` / `0x06C66100` | `0x001F80` (8,064) | 84.0 ms | `0x0631ACC6` | `1` |
| 12 | `0x06AF9C80` / `0x06AFBC00` | `0x06CACD00` / `0x06CB0D00` | `0x001F80` (8,064) | 84.0 ms | `0x0631ACC8` | `1` |
| 13 | `0x06B1EA80` / `0x06B20A00` | `0x06CF6B00` / `0x06CFAB00` | `0x001F80` (8,064) | 84.0 ms | `0x0631ACCA` | `1` |
| 14 | `0x06ACB180` / `0x06ACFC80` | `0x06C4F500` / `0x06C58B00` | `0x004B00` (19,200) | 200.0 ms | `0x0631AEE0` | `1` |
| 15 | `0x06AF0680` / `0x06AF5180` | `0x06C9A100` / `0x06CA3700` | `0x004B00` (19,200) | 200.0 ms | `0x0631AEE2` | `1` |
| 16 | `0x06B17980` / `0x06B1B200` | `0x06CE8900` / `0x06CEFA00` | `0x003880` (14,464) | 150.7 ms | `0x0631AEE4` | `1` |
| 17 | `0x06AC1B80` / `0x06AC6680` | `0x06C3C900` / `0x06C45F00` | `0x004B00` (19,200) | 200.0 ms | `0x0631AEE6` | `1` |
| 18 | `0x06AE4A80` / `0x06AEA880` | `0x06C82900` / `0x06C8E500` | `0x005E00` (24,064) | 250.7 ms | `0x0631AEE8` | `1` |
| 19 | `0x06B0BD80` / `0x06B11B80` | `0x06CD1100` / `0x06CDCD00` | `0x005E00` (24,064) | 250.7 ms | `0x0631AEEA` | `1` |
| 20 | `0x06AB8480` / `0x06ABD000` | `0x06C29B00` / `0x06C33200` | `0x004B80` (19,328) | 201.3 ms | `0x0631AEEC` | `1` |
| 21 | `0x06AD8680` / `0x06ADE880` | `0x06C6A100` / `0x06C76500` | `0x006200` (25,088) | 261.3 ms | `0x0631AEEE` | `1` |
| 22 | `0x06AFDB80` / `0x06B04C80` | `0x06CB4D00` / `0x06CC2F00` | `0x007100` (28,928) | 301.3 ms | `0x0631AEF0` | `1` |
| 23 | `0x06B9A280` / `0x00000000` | `0x06DEDD00` / `0x00000000` | `0x000C00` (3,072) | 32.0 ms | `0x0631ACD2` | `0` |
| 24 | `0x06A82500` / `0x00000000` | `0x06BBDC80` / `0x00000000` | `0x004780` (18,304) | 190.7 ms | `0x0631ACD4` | `0` |
| 25 | `0x06B9AE80` / `0x00000000` | `0x06DEF500` / `0x00000000` | `0x004680` (18,048) | 188.0 ms | `0x0631ACD6` | `1` |
| 26 | `0x06B9F500` / `0x00000000` | `0x06DF8200` / `0x00000000` | `0x019000` (102,400) | 1066.7 ms | `0x0631ACDC` | `1` |
| 27 | `0x06BB8500` / `0x00000000` | `0x06E2A200` / `0x00000000` | `0x005780` (22,400) | 233.3 ms | `0x0631ACDE` | `0` |

#### B. 播放引擎、SP804 Timer #3、主动停止与循环原语 `[反汇编]`

- **SP804 Timer #3 (`0x064C034A`, 常量池 `0x064C0584 = 0x00044AA2`)**：`281,250 ticks @ 27 MHz = 10.4167 ms/页`（对应 500 sample @ 48,000 Hz），用于按 `size` 计算精准 DMA 完成定时；播 ID 1/2/3 时 DMA 缓冲设为 `2×size`，须在 PCM 尾部保留 `>= 2 KiB` 全零静音垫且 128 B 对齐。
- **核心控制原语**：
  - 单次播放：`AUDIO_PlaySound (0x06479B38(id, vol))`（`vol=0` 由 `0x06479E3C` 过滤）；内部包装 `0x0647994C(id, arg)`。
  - **循环播放**：`AUDIO_PlaySoundLoopStart (0x06479B96)` 置循环标志并投递队列 `#17`（`0x064783B0`），配套重播节拍 `0x06479C56 / 0x06479C22 / 0x06479C8A` 与清循环 `0x06479BEC`。
  - **主动取消/停止链**：`0x064783DA`（向队列 `#17` 投递 `type=1` 取消消息）→ 消费线程 `0x064783EA` 调用 `0x06479ACE` (`s5_sound_cancel_handle`) → 调 `0x064A5D94` (`avio_audio_play_stop`，停止双通道轮询并关闭 SP804 Timer #3) → 状态机归零并经 `0x0647C450` 通知队列 `#15`。
  - **低层 AVIO PCM DMA**：`0x064A5C76` (`init`) / `0x064A5D18` (`start`) / `0x064A55E0` (`playmute`) / `0x064BD750`（向 `0x7C140618 / 0x7C140844` 写入通道命令块）。

#### C. 耳机功放 DRC、DMW-XLR1 麦克风手柄、`19_music.bin` 与视频音频编码 `[反汇编]`

- **耳机功放 & DRC (`I2C0 0x30`)**：经 I²C 总线 0（`0x7F058000`）从地址 **`0x30`** 控制，复位 GPIO `0x7F081C14`。驱动函数簇位于 `0x0649E8B8..0x064A0D84`：`audio_hpamp_hp_set_volume(_mute)`、`audio_hpamp_drc_set` (`0x064A07B4` / `0x064A07E0`，分扬声器 `drc_on_sp` 与耳机 `drc_on_hp` 两套 EEPROM 开关)、`audio_hpamp_{hp,sp}_play_start`、`audio_hpamp_hpsp_play_stop`、`audio_hpamp_on/off_sync`、`audio_hpamp_set_samplefreq_sync`。
- **DMW-XLR1 扩展模块 (`0x06510000..0x06520000`)**：热靴数字音频扩展任务 `XLR_Task` (`0x0651D068 / 0x0651D56C`)，配套 `XLR_power_on/off_notify`、`XLR_force_power_off` (`0x0651D0FC`)、`XLR_audio_stop`、`XLR_isControl`、`XLR_RCV_KEY_CHECK`、`AVIO_AUDIO_SetInputfromXLR` (`0x06478B4C`)、`AUD_AvuRecMute_For_XLR` (`0x064A5A74`)。
- **视频音频编解码（C++ RTTI 实证）**：主程序静态链接 **`11ARecAACCtrl`** (`0x0707EE93`)、**`6AACEnc`** (`0x0707FF0B`)（MP4 AAC-LC 录音）、**`14APlyAACSBRCtrl`** / **`9AACSBRDec`** (`0x0707EEDD/FF39`，HE-AAC/SBR 解码）及 **`19ALibAPI_CtrlRecLPCM`** (`0x0707F3CB`，MOV 48 kHz 16/24-bit LPCM 录音)。
- **`19_music.bin`（`3,538,944 B = 0x360000`）二进制结构**：无文件头/无采样表，整段为连续的 **unsigned 8-bit PCM（静音中点 `0x80`，均值 `128.0`，前 64 B 为 `0x80` 静音引子，有效波形延伸至尾部全 `0x00` 填充前）**，仅用于相册幻灯片背景音乐（与 `0x06E35100` 16-bit 提示音表完全独立）`[反汇编]`。

---

### 2.2 存储、SDHI / UHS-II 与 64-bit VFS 完整 ABI `[反汇编][真机转储]`

- **底层 SD 块驱动 `SDD_*` (`0x063B0000..0x063D0000`) & UHS-II (`0x06650000..0x06660000`)**：
  - 双卡槽控制器：`0x7C300000` (Slot 1 / `A:\`, GIC `87/88`) 与 `0x7C302000` (Slot 2 / `B:\`, GIC `89/90`)，插卡检测低有效 GPIO `0x7F080410` / `0x7F080094` bit 4。
  - 核心入口：`SDD_Read (0x063C0504)`、`SDD_Write (0x063C09BE)`、共用引擎 `0x063C259E`（强检 SDMA 缓冲地址 `bit31 == 0`，经 `0x066C1BF4 -> 0x06680838` 查 `0x06FF11B0` 窗口表）、`SDD_Ioctl (0x063BFE16)`。
  - **`SDD_Ioctl` 分发表 @ `0x06A17AD4`**：精确 **53 项**（`cmd 0..52`，全部为有效奇数 Thumb 函数指针 `0x063C014D..0x063C40C7`，0 个空槽）；其中 `cmd 8` (`0x063C22F0`) 读扇区大小 `0x200`，`cmd 0x1D` (`0x063C2C16`) 结构体读。
  - **UHS-II PHY / 激活 (`0x06650000..0x06660000`)**：Slot 1 支持 UHS-II（`Sddr_UHS2EnaActv` @ `0x064B345D`，错误日志上送 `0x066511E8(unit, __LINE__, prev, err)`）。
  - **`sdd_card_info_t @ 0x08AF57C8`**（全局槽 `0x08AB0774+0x30` 正常模式直指此体，服务模式存 `ctx`）：`+0x04/+0x08` 驱动缓冲/总容量界、`+0x0C` 扇区大小 (`0x200`)、`+0xAC` phys 缓冲、`+0xD4` 总 LBA、`+0xE8` 速度模式、`+0xF8` (u16) 卡类型/SDHC 标志 (`0x0202`)。
- **FAT32 vs exFAT 文件系统双引擎 (`0x0642xxxx` / `0x067Dxxxx`)**：
  - 挂载顺序 (`0x06429E1C`)：主 VBR 先试 FAT (`0x06429052`) 再试 exFAT (`0x06429DB2`)，失败自动切备用 VBR 重试；字段解析 `0x0642978A`。
  - **FAT32 硬限制**：`FS_OPEN (0x067DC0D4)` → `0x067DBF38` → `0x06678908` 严格强制 **ASCII 8.3 短名（无 VFAT LFN，超长返 `0xA402`）**；只读模式必须传 `0x0001`（传 `0x0401` 触发 `0x067DBE96` 返 `0xA403`）。exFAT 分支 (`0x067DC15C -> 0x067DB28A`) 原生支持长文件名。
- **64-bit VFS 完整 ABI (`0x0685C660..0x0685C960`) + `unlink` + `fstat`** `[反汇编]`：
  - 突破传统 32-bit `FS_SEEK (0x067ADAC8)` 4 GiB 文件上限，面向大体积 4K/6K 视频与 UPD 容器，使用调用方分配的 **28 字节句柄结构体 `vfs64_file_t`**（虚表指针位于 **`0x06F52C10`**）：

```c
/* 28-byte 64-bit VFS handle (populated by vfs64_open @ 0x0685C660) [反汇编] */
typedef struct vfs64_file {
    const void *vtable;     /* +0x00: 固定写入 0x06F52C10 (12 项虚表见下) */
    uint8_t     is_open;    /* +0x04: 1 = 已打开 */
    uint8_t     can_read;   /* +0x05: 1 = 允许读 (mode 0 或 2) */
    uint8_t     can_write;  /* +0x06: 1 = 允许写 (mode 1 或 2) */
    uint8_t     can_seek;   /* +0x07: 1 = 允许 seek/size */
    uint8_t     eof_or_err; /* +0x08: 0 初始化 */
    uint8_t     _pad[3];    /* +0x09..+0x0B */
    uint32_t    res0;       /* +0x0C: 0 初始化 */
    uint32_t    res1;       /* +0x10: 0 初始化 */
    uint32_t    raw_fd;     /* +0x14: 底层 0x065D36AE 返回的原生文件句柄 */
    uint32_t    reserved;   /* +0x18..+0x1B */
} vfs64_file_t;             /* sizeof == 28 B */
```

| 函数 | Thumb VA | 虚表 `0x06F52C10` 偏移 | 精确原型与返回语义 `[反汇编]` |
| :--- | :---: | :---: | :--- |
| `vfs64_open` | `0x0685C661` | — | `int32_t (vfs64_file_t *f, const char *path, uint32_t disp, uint32_t access)`：`disp` (`0..3`: `1=CREATE_ALWAYS, 2=OPEN_EXISTING, 3=OPEN_ALWAYS`)、`access` (`0=RO, 1=WO, 2=RW`)；调 `0x065C6C06` 解析路径 + `0x065D36AE` 开文件；错误返回 `0x80000001 + code`（如 `0xA503 -> 0x80000011`, `0xA404 -> 0x80000012`, `0xA409 -> 0x80000013`） |
| `vfs64_close` | `0x0685C813` | `+0x00` | `int32_t (vfs64_file_t *f)`：若 `f->is_open` 调 `0x0685C7F6` 关闭并清零 |
| `vfs64_read` | `0x0685C821` | `+0x04` | `int32_t (vfs64_file_t *f, void *buf, uint32_t len)`：验 `is_open`/`can_read`，调 `0x065D376C(f->raw_fd, buf, len, &nread, 0, 0)`；成功返回实读字节数，失败返 `0x8000000B`（未开 `0x80000005` / 无权限 `0x80000006`） |
| `vfs64_write` | `0x0685C851` | `+0x08` | `int32_t (vfs64_file_t *f, const void *buf, uint32_t len)`：验 `is_open`/`can_write`，调 `0x065D380C`；失败返 `0x8000000C` |
| `vfs64_seek` | `0x0685C881` | `+0x0C` | `int64_t (vfs64_file_t *f, uint32_t _pad, int64_t offset, uint32_t whence)`（AAPCS 8B 对齐，offset 在 `r2:r3`，`whence` 在 `[sp]`: `0=SET, 1=CUR, 2=END`）：负偏移自动取反设方向位 `1`，调 `0x065D3892` + `0x065D38F4` 返 64-bit 新位置 `r0:r1`（失败返 `(0x8000000D, -1)`） |
| `vfs64_is_open` | `0x0685C8F7` | `+0x10` | `int32_t (vfs64_file_t *f)`：打开返 `0`，未开返 `0x80000005` |
| `vfs64_size` | `0x0685C905` | `+0x18` | `int64_t (vfs64_file_t *f)`：调 `0x065D3D8E(f->raw_fd, &sz64)`，成功返 `int64_t` 字节长（失败返 `(0x80000010, -1)`） |
| `vfs64_truncate` | `0x0685C937` | `+0x1C` | `int32_t (vfs64_file_t *f, uint32_t _pad, int64_t new_size)`：校验 `new_size >= 0` 并对比当前 `vfs64_size` |
| `vfs_unlink` | `0x065C6CD3` | — | 删除文件（`program` 便捷层，位于 Safe-Updater `sd_file_exists_api` 红线内禁止 Hook，可直接调用） |
| `vfs_fstat` | `0x063EBA6F` | — | 按卷控制块（`0x8C2C41C0 + unit*0x120F10 + 0x40`）加信号量 `0x066C23AC` 后查挂载表状态（`type 7` / `0x10`），返回错误码 `0xA301` / `0xA101` |

---

### 2.3 USB-C DWC3、PTP/MTP 完整操作码表、Service Mode USB 与 UVC/Tether `[反汇编]`

- **硬件控制器 (`dtb.bin` 实证)**：
  - 外壳节点 `usb@7C100000` (`compatible = "panasonic,pvc03v-dwc3"`, reg `0x02680000`, `status = "disabled"` 对 Linux 屏蔽)，内部 **Synopsys DWC3** 核心位于 **`0x7C200000`（长度 `0x70000`, GIC SPI `0x77` = 绝对 INTID `151`, `dr_mode = "peripheral"`）**，由 RTOS 侧独占驱动。
- **USB 工作模式与 VID/PID**：
  - 正常模式（PTP/MTP/PC Tether）：`04DA:2382`（三种 DeviceInfo 配置表分列 `09_postboot5 @ 0x07FB173C` 标准 PTP / `0x07FB1768` MTP / `0x07FB180C` PC Remote Tether）。
  - 服务模式（`PLAY + AF-ON` 单拍开机）：**`04DA:2370`**（USB 2.0 High-Speed，Class `ff/a0/b0`，仅支持 `0x5C` 1KiB 块读、`0x9B` 半字读、`0x9C` 半字写；USB 3.0 SuperSpeed 会触发总线复位）。
  - 关机 USB 充电枚举：由外部 STM32L0xx MCU 直连 USB D+/D- 枚举为 **`04DA:2381`** HID 电源设备（详见 §4.1）。
  - **UVC / 直播推流说明**：全量检索 `03_program.bin` 与 `09_postboot5.bin`，**未发现原生 USB UVC (`Video Class`) 驱动或描述符**——DC-S5 的官方电脑直播功能（LUMIX Webcam Software）实为通过 **USB PTP Tether 专有操作码 (`0x94xx` / `0x96xx` / `0x97xx`)** 拉取 MJPEG 实时取景流 `[反汇编]`。
- **`09_postboot5` PTP 完整操作码分发器 (`0x07F6943E -> 0x07F81578 -> 0x07F810E8`)** `[反汇编]`：
  - 消息队列钩子位于 `0x07F6943E (BL 0x07F81578)`，主 PTP 命令对象位于 `0x0C2232C0`（`+0x06` 为 16-bit `OpCode`）。
  - `0x07F81578` 收到事件 `0x0009C037` 时尾调 **`0x07F810E8`**（平衡二叉比较 + 双 `TBB` 跳转表），不支持的操作码统一落入 `0x07F812D2` 返回 `0x2005 (Operation_Not_Supported)`。经逐条指令反汇编验证，**全部 64 个受支持 PTP 操作码**如下：

| 类别 | 数量 | 全部受支持 OpCode 与 `postboot5` 分发入口 `[反汇编]` |
| :--- | :-: | :--- |
| **标准 PTP 1.0/1.1** (`0x10xx`) | **22** | `0x1001` GetDeviceInfo (`0x07F812E6`→三档案 `07F804D8`/`07F808C6`/`07F80C9E`), `0x1002` OpenSession (`07F80410`), `0x1003` CloseSession (`07F803DA`), `0x1004` GetStorageIDs (`07F8038C`), `0x1005` GetStorageInfo (`07F802B6`), `0x1006` GetNumObjects (`07F8015C`), `0x1007` GetObjectHandles (`07F7FFD8`), `0x1008` GetObjectInfo (`07F7FD80`), `0x1009` GetObject (`07F7FADE`), `0x100A` GetThumb (`07F81360`), `0x100B` DeleteObject (`07F813A4`), `0x100C` SendObjectInfo (`07F8136A`), `0x100D` SendObject (`07F81370`), `0x100E` InitiateCapture (`07F813A2`), `0x100F` FormatStore (`07F813A0`), `0x1010` ResetDevice (`07F81380`), `0x1014` GetDevicePropDesc (`07F81386`), `0x1015` GetDevicePropValue (`07F813AE`), `0x1016` SetDevicePropValue (`07F813C4`), `0x1017` ResetDevicePropValue (`07F813CA`), `0x1018` TerminateOpenCapture (`07F8144E`), `0x101B` GetPartialObject (`07F81412`), `0x101C` InitiateOpenCapture (`07F81448`) *(注：共 23 项，`0x1001..0x1010` 16 项 + `0x1014..0x1018` 5 项 + `0x101B..0x101C` 2 项)* |
| **MTP 扩展** (`0x98xx`) | **4** | `0x9801` GetObjectPropsSupported (`07F81396`), `0x9802` GetObjectPropDesc (`07F8139C`), `0x9803` GetObjectPropValue (`07F8139E`), `0x9805` GetObjectPropList (`07F813A6`) |
| **Panasonic 厂商扩展 `0x91xx`**（远程控制/快取/大对象） | **8** | `0x9102` (`07F8151A`), `0x9103` (`07F81520`), `0x9104` (`07F8152C`) *(DeviceInfo `07FB180C` 公开宣告)*；隐藏分发：`0x9107` (`07F81534`), `0x9108` (`07F8153A`), `0x9110` (别名 `GetObjectInfo` `07F81346`), `0x9112` (别名 `GetPartialObject` `07F81412`, 64-bit/大块拉取), `0x9113` (`07F8143A`) |
| **Panasonic 厂商扩展 `0x94xx`**（LUMIX Tether / LiveView / 参数读写主簇） | **22** | `0x9401` (`07F8145C`), `0x9402` (`07F81466`), `0x9403` (`07F8154C`), `0x9404` (`07F81438`), `0x9405` (`07F81436`), `0x9406` (`07F81434`), `0x9408` (`07F81432`), `0x9409` (`07F81430`), `0x940A` (`07F8142E`), `0x940B` (`07F8142C`), `0x940C` (`07F8142A`), `0x940D` (`07F81428`), `0x940E` (`07F81426`), `0x940F` (`07F81424`), `0x9410` (`07F81422`), `0x9411` (`07F81420`), `0x9412` (`07F8141E`), `0x9414` (`07F8141C`), `0x9415` (别名 `0x9403` `07F8129A`), `0x9416` (`07F81552`), `0x9421` (`07F81564`), `0x9422` (`07F8156C`), `0x9423` (`07F8137A`) *(注：`0x9407` 与 `0x9413` 显式回退 `0x2005`)* |
| **Panasonic 厂商扩展 `0x96xx` / `0x97xx`**（相机状态/事件/产线/远程同步） | **9** | `0x9601` (`07F81454`), `0x9605` (`07F81500`), `0x9606` (`07F8137C`), `0x9607` (`07F8137E`), `0x9703` (`07F81494`), `0x9704` (`07F814C4`), `0x9705` (`07F81398`), `0x9706` (`07F8139A`), `0x9707` (`07F81558`) |

- 另在 `0x07FB183C..0x07FB1856` 宣告了 13 个厂商设备属性/事件码：`0xC101, 0xC102, 0xC103, 0xC104, 0xC106, 0xC107, 0xC108, 0xC109, 0xC201, 0xC202, 0xC205, 0xC212`（及 `0xD406/0xD407`, `0x5001` 等）`[反汇编]`。

---

## 3. Core-3 Linux (`vmlinux` + `dtb` + `rootfs1/2`) 与无线 (MT6630 Wi-Fi / BLE) 子系统

### 3.1 `28_dtb.bin` 与 `29_zimage.bin` (`vmlinux`) 内核实证 `[反汇编]`

- **内核元数据**：`zimage.bin` (`2,621,440 B`) 在偏移 `0x406F` 含标准 gzip 载荷，解压得 **`vmlinux` (`4,851,232 B`)**，内嵌完整 `kallsyms`（`kallsyms_addresses @ 0x369680`, `num_syms = 28,401 @ 0x385250`, `names @ 0x385260..0x3D4672`, `token_table @ 0x3D4840`, `token_index @ 0x3D4BD0`），未开启 `CONFIG_IKCONFIG`。
  - **Banner**：`Linux version 3.18.18 (img.yamashita.seiya@imglinux125) (gcc version 4.8.5 (Buildroot 2017.02) ) #1 SMP Thu Jun 12 14:54:26 JST 2025`
  - **Command Line (`dtb.bin` `chosen/bootargs`)**：`root=/dev/mtdblock0 slram=slram0,0x83100000,+0x00300000,slram1,0x83400000,+0x00A00000 console=ttyAMA,115200 lpj=6213632`
  - **内存与 CPU**：仅暴露 `/cpus/cpu@3`（`reg = <3>`）与 `memory@80200000`（`0x02F00000 = 47 MiB`），时钟 `apb_pclk = 13.5 MHz (0xCDFE60)`、`tim_clk = 27 MHz (0x19BFCC0)`。
- **关键驱动编译状态全量核验（基于全部 28,401 个 `kallsyms` 符号 + `.ko` 审计）** `[反汇编][SquashFS]`：

| 驱动 / 能力 | 核验状态 | 二进制实证证据 |
| :--- | :---: | :--- |
| **`amba-pl011` UART 驱动** | **❌ 确实未编入（确认 `hardware-and-fw.md` L111 为真）** | 虽然 `dtb.bin` 中 **`uart@7f050000` 为 `status="okay"`**（其余 4 路 `7f051000..7f054000` 为 `disabled`）、`bootargs` 传 `console=ttyAMA,115200`、且 `rootfs1` 含 `/dev/ttyAMA (c 204,64)` 和 `inittab` 的 `getty ttyAMA`，但全量 28,401 个 `kallsyms` 中 **0 个 `pl011` / `uart_register_driver` / `serial_core` 符号**（仅保留 AMBA 总线核心 `amba_driver_register @ 0xc018c5a4`），且 `rootfs1/2` 均无串口 `.ko`！量产内核已裁剪 PL011 串口驱动。 |
| **`slram` & `mtdblock` & `squashfs`** | **✅ 内置 (`y`)** | `slram_read/write/point` (`0xc01b7438..c4`)、`init_slram` (`0xc0460c90`)、`mtdblock_*` (`0xc01b6744+`)、`squashfs_*` (352 符号，LZO 压缩)；映射 `mtdblock0` (`rootfs1` 3 MiB @ `0x83100000`) 与 `mtdblock1` (`rootfs2` 10 MiB @ `0x83400000`)。 |
| **`arm,sp804` 定时器** | **✅ 内置 (`y`)** | `sp804_of_init` (`0xc0452cd8`) 等 10 符号，驱动 `timer@7f02a000`（SPI `0x18/0x19` = INTID `56/57`）。 |
| **`panasonic,pvc03v` 板级码** | **✅ 内置 (`y`)** | `pvc_init_early` (`0xc0453170`)、`pvc_map_io` (`0xc0453194`, 静态映射 `0x7F038000->0xFE001000`, `0x80200000->0xFE000000`, `0x00060000->0xFE002000`)、`pvc_smp_*` (`0xc001701c/10c/168`)。 |
| **`panasonic,sdhci` (`pvc_sdio.ko`)** | **✅ 模块 (`m`, `rootfs2`)** | 内核内置 `mmc_core` (`mmc_add_host @ 0xc01c5d04`)；宿主驱动位于 `rootfs2/lib/modules/3.18.18/kernel/drivers/mmc/host/pvc_sdio.ko` (`11,340 B`)，驱动 `sdio@7c304000` (`status="okay"`, `max-frequency = 49.5 MHz`, SPI `0x3B/0x3C` = INTID `91/92`) 接 MT6630；SD 卡槽 `7c300000/7c302000` 在 DTB 中 `disabled`。 |
| **`/dev/mem` (`CONFIG_STRICT_DEVMEM`)** | **✅ 开放无限制** | 存在 `mmap_mem @ 0xc01a513c` 与 `phys_mem_access_prot @ 0xc001532c`，无 `devmem_is_allowed`，用户态 `O_RDWR|O_SYNC` 可直接非缓存映射物理 DRAM。 |
| **`cfg80211` / `mac80211` / `bluetooth` / `netfilter`** | **✅ 内置 (`y`) + 模块 (`m`)** | 内核内置 `cfg80211_init` (`0xc0466754`)、`mac80211_*`、`bt_init` (`0xc0466404`)、`hci_register_dev` (`0xc02c5db8`)、**`ip_tables_init` (`0xc0465090`, 18 符号)**、Crypto (`aes`/`sha256`/`ccm`/`cmac`)；`rootfs2` 另带 40+ 个 `nf_*`/`xt_*`/`ipt_*` Netfilter 模块（默认空规则，无防火墙拦截）。 |
| **`cpu_iccdrv.ko` / `cpu_icsmdrv.ko` / `pvc_eepromdrv.ko`** | **✅ 模块 (`m`, `rootfs1`)** | 位于 `rootfs1/lib/modules/3.18.18/extra/`，开机由 `S03-modules` 按 `/etc/modules` 加载 `cpu_iccdrv` 与 `cpu_icsmdrv`。 |
| **USB / DWC3 / CIFS / FUSE** | **❌ 未编入 (`0` 符号)** | 全内核无 `dwc3`/`xhci`/`usb_register_driver`/`cifs_`/`fuse_` 符号（注：`RE_SUBSYSTEMS.md` §5.4 提及 “CIFS 365” 实为 `squashfs` 352 符号误记，经本次全量 kallsyms 解码实证 `cifs_* = 0`）。 |

---

### 3.2 `cpu_iccdrv.ko` / `cpu_icsmdrv.ko` / `pvc_eepromdrv.ko` 设备节点与精确 IOCTL ABI `[反汇编][SquashFS]`

- **关键 `/dev/*` 静态设备节点（`rootfs1` `unsquashfs -ll` 全量实证）**：
  - `/dev/icc0`..`/dev/icc15` (`c 123, 0..15`) → `cpu_iccdrv.ko`（原厂 `nwa` 仅占用 `/dev/icc1` = `0xC001`；`/dev/icc2..15` 空闲）
  - `/dev/icsm` (`c 124, 0`) → `cpu_icsmdrv.ko`（跨核共享内存池块分配器）
  - `/dev/pvc_eeprom` (`c 251, 0`) → `pvc_eepromdrv.ko`；`/dev/pvc_gpio` (`c 247, 0`)；`/dev/pvc_pci_power` (`c 126, 0`)；`/dev/nvmd` (`c 125, 0`)；`/dev/sdd` (`c 80, 0`)；`/dev/smt` (`c 250, 0`)；`/dev/usb_mem` (`c 240, 0`)
  - MT6630 节点：`/dev/stpwmt` (`c 190, 0`)、`/dev/stpbt` (`c 192, 0`)、`/dev/wmtWifi` (`c 153, 0`)
  - MTD / 根文件系统：`/dev/mtd0..3` (`c 90, 0/2/4/6`)、`/dev/mtdblock0..3` (`b 31, 0..3`)、`/dev/mem` (`c 1, 1`)
- **精确 IOCTL 命令字（ELF `.text` 反汇编实证）** `[反汇编]`：
  - **`cpu_iccdrv.ko` (`iccdrv_ioctl @ +0x16B4`)**：
    - **`0x00005C01`**：设置接收读超时（`-1` 永久阻塞睡眠 `iccdrv_read_wait`，`0` 非阻塞）
    - **`0x00005C02`**：查询/设置发送或缓冲参数
    - **`0xC0085C03`** (`_IOWR(0x5C, 3, 8B)`)：跨核目标/队列状态查询（按 `0x0000 / 0x4000 / 0x8000 / 0xC000` 映射 4 核 `0..3`）
    - **`0x00005C04`**：通道复位/队列清理
  - **`cpu_icsmdrv.ko` (`icsmdrv_ioctl @ +0x0370`)**：
    - **`0x40145D02`** (`_IOW(0x5D, 2, 20B)`)：释放块 (`icsm_core_free_block`)
    - **`0x80145D03`** (`_IOR(0x5D, 3, 20B)`)：查询/获取块属性
    - **`0xC0145D01`**（由 `0x80145D03 - 0xC0000002` 推导实为 **`0xC0145D01`** `_IOWR(0x5D, 1, 20B)`）：分配跨核共享块 (`icsm_core_get_block`)
    - **`0x40085D04`** (`_IOW(0x5D, 4, 8B)`)：池初始化/控制
  - **`pvc_eepromdrv.ko` (`pvc_eeprom_ioctl @ +0x0010`)**：
    - **`0xC0105E01`** (`_IOWR(0x5E, 1, 16B)`)：读取 16 B EEPROM 参数块。

---

### 3.3 Core-3 Linux 完整系统图谱：启动序列、全部守护进程、网络/IPC 与 MT6630 无线栈 `[SquashFS]`

#### A. 启动顺序（`/etc/inittab` → `/etc/init.d/rcS`）`[SquashFS]`
1. `inittab` 挂载 `/proc`, `mkdir /dev/pts`, `mount -a`（`/tmp`, `/dev/pts`, `/dev/shm`, `/run` 均为 `tmpfs`）, 设置 `hostname`, 执行 `/etc/init.d/rcS`；
2. **`S02-mount`**：挂载 `/proc`, `/sys`, 为 `/usr/pvc/etc` 挂可写 `tmpfs`, 建 `/tmp/var` 与 `/usr/pvc/etc/network/run`, 转储 `dmesg`；
3. **`S03-modules`**：读取 `/etc/modules`，执行 `modprobe cpu_iccdrv` 与 `modprobe cpu_icsmdrv`；
4. **`S10-ifup`**：后台拉起唯一驻留 `rootfs1` 的核心代理 **`/usr/pvc/bin/nwa &`**（`15,344 B` 实体；其余 26 个 `/usr/pvc/bin/*` 均软链到 `/mnt/rfs2/usr/pvc/bin/*`）；
5. **`S20urandom`**：检测到只读根文件系统后直接退出（种子不回写）；
6. **按需激活（RTOS 通过 ICC `0xC001` 通知 `nwa`）**：
   - `nwa` 执行 **`/etc/init.d/netstart`** → `mount -t squashfs -n -r /dev/mtdblock1 /mnt/rfs2` → 拉起 **`/usr/pvc/bin/net &`**（网络守护总控）；
   - 开启 Wi-Fi/BT 硬件时执行 **`/etc/init.d/netdevstart`**：
     1. 依次 `modprobe mtk_hif_sdio` → `mtk_stp_wmt` → `mtk_stp_sdio` → `mtk_wmt_wifi` → `wlan_gen3` → **`pvc_sdio ch=0`**；
     2. `./wmt_tool /dev/stpwmt 3` → 后台启动 **`./wmt_launcher_sdio -m 4 -p /lib/firmware -n mt6630_patch_e3_0_hdr.bin -d /dev/stpwmt &`** → `./wmt_tool /dev/stpwmt 1`；
   - 开启 Wi-Fi 接口执行 **`wifidevstart`**：`echo 1 > /dev/wmtWifi` → `iwpriv wlan0 set_p2p_mode 0 0` → `/etc/init.d/network start`；
   - 开启原厂蓝牙执行 **`btdevstart`**：`modprobe mtk_stp_bt` → `./mtkbt &`（MediaTek BlueAngel 闭源协议栈，依赖 `libbluetooth.blueangel.so`, `libbtdrv.so`, `libbtcust.so`）。

#### B. MT6630 固件与驱动栈（`rootfs2`）`[SquashFS]`
- **内核模块（6 个，总计 `1.29 MiB`）**：`pvc_sdio.ko` (11K), `mtk_hif_sdio.ko` (45K), `mtk_stp_wmt.ko` (275K), `mtk_stp_sdio.ko` (46K), `mtk_wmt_wifi.ko` (9.2K), `mtk_stp_bt.ko` (10.6K), **`wlan_gen3.ko` (887K)**。
- **固件资产 (`/mnt/rfs2/lib/firmware/`)**：
  - `mt6630_patch_e3_0_hdr.bin` (`36,264 B`) / `mt6630_patch_e3_1_hdr.bin` (`63,880 B`)：MT6630 E3 RAM 补丁；
  - `WMT.cfg` (`87 B`)：`coex_wmt_ant_mode=1`, `wmt_gps_lna_pin=0`, `wmt_gps_lna_enable=0`, `sdio_driving_cfg=0x00077777`；
  - `WIFI_org`（原始 NVRAM 校准，运行时由 `libnetutil.so` 拷贝至 `/tmp/mediatek/WIFI` 并置 `nv[0xCA]=1`）、`entropy.bin` (`21 B`)、`wifi.cfg` (`0 B`)。
- **Wi-Fi 模式与 WPA3-SAE / BLE GATT 说明**：
  - 原厂 `/usr/pvc/bin/hostapd` (`566 KiB`) 与 `wpa_supplicant` (`1.1 MiB`) 由 `link` 生成 `/tmp/hostapd.conf` 与 `/tmp/wpa_supplicant.conf` 驱动，原厂 `wlan_gen3.ko` 仅支持 **WPA2-PSK**（不支持 WPA3-SAE；Luminol `s5_sae.ko` 经 11 处热补丁扩展实现 5 GHz WPA3-SAE AP）；
  - 原厂 BLE GATT 由 `mtkbt` (`1.5 MiB`) + `bt` 进程承载，独占 `/dev/stpbt`（与直通 HCI H4 的自定义 BLE GATT 互斥）。

#### C. 全部用户态守护进程、端口、AF_UNIX 套接字与 IPC 映射 `[SquashFS][反汇编]`

| 进程/组件 | 路径与大小 | 监听/连接端口与 AF_UNIX 套接字 | 核心职责与 IPC 拓扑 |
| :--- | :--- | :--- | :--- |
| **`nwa`** | `rfs1/usr/pvc/bin/nwa` (15K) | `/dev/icc1` (`0xC001`), `/tmp/unix_sockstream_nwa` | CPU3 唯一常驻 ICC 网关，桥接 RTOS 与 Linux 全部业务进程 |
| **`net`** | `rfs2/usr/pvc/bin/net` (5.5K) | — | 网络服务管理器，按需拉起 `nws`/`link`/`psm`/`lvdp`/`ptpip`/`dlna`/`picm`/`bt` |
| **`lighttpd` + `cam.fcgi`** | `rfs1/etc/www/cam.fcgi` (10.6K) | **TCP `:80`**, `/tmp/cam.fcgi.socket`, `/tmp/unix_sockstream_psm_cgi` | Web/HTTP 控制面；`lighttpd.conf` 将 `/cam.cgi` 路由至 1~2 进程 `cam.fcgi`（支持 `X-LIGHTTPD-send-file`）；若 `/tmp/NETUTIL_Config_ServiceMode == 1` 切换 `/etc/lighttpd_servicemode.conf` |
| **`psm`** | `rfs2/usr/pvc/bin/psm` (465K) | `/tmp/unix_sockstream_psm_{cgi,dlna,lvdp,picmate,fugu,inside,lldpd,overnat,ustream}`, `/tmp/unix_sockstream_nws_psm`, `/tmp/unix_sockstream_ptpip`, `/tmp/unix_sockstream_nwa` | 全量相机状态/遥控中枢（28 mode / 236 CGI type / 238 NetType）；与 `cam.fcgi` 走固定 488 B 帧 + SysV SHM |
| **`nws`** | `rfs2/usr/pvc/bin/nws` (12K) | `/tmp/unix_sockstream_nwa`, `_nws_link`, `_nws_psm`, `/dev/mem` | 网络会话状态协调器 |
| **`link`** | `rfs2/usr/pvc/bin/link` (123K) | `/tmp/unix_sockstream_nwa`, `_nws_link`, `_link_lldpd`, `_pwlcallback`, `/tmp/wpa_ctrl_*` | Wi-Fi 链路管理器（控制 `wpa_supplicant` / `hostapd` / RSSI 门限 `/tmp/NETUTIL_Config_RSSI_LVL0..4`） |
| **`lvdp`** | `rfs2/usr/pvc/bin/lvdp` (45K) | **动态 UDP 端口**（向 `psm` 上报 `NET_EVT_FNC_LVDP_NOTIFY_MYPORT`）, `/tmp/unix_sockstream_psm_lvdp`, `_lvdp_inside`, `/dev/mem`, POSIX `/mq_jpeg` & `/mq_audio` | LiveView 实时 MJPEG/音频 UDP 推流守护（从共享内存直读 RTOS 帧） |
| **`ptpip`** | `rfs2/usr/pvc/bin/ptpip` (44K) | **TCP `:15740`**（PTP/IP 标准端口，由 `dlna` XML `<pana:X_PTPPortNo>15740` 宣告）, `/tmp/unix_sockstream_ptpip` | 无线 PTP/IP 服务端（命令/事件双连接，13 API + 12 RPC 对接 `psm`） |
| **`dlna`** | `rfs2/usr/pvc/bin/dlna` (1.1M) | **UDP `239.255.255.250:1900` (SSDP)** + UPnP/HTTP 媒体端口, `/tmp/unix_sockstream_psm_dlna`, `/tmp/nce_socks`, `/dev/mem` | UPnP AV / DLNA 媒体发现与照片视频传输 |
| **`picm`** | `rfs2/usr/pvc/bin/picm` (58K) | `/tmp/unix_sockstream_psm_picmate`, `/tmp/unix_socket_picm_client_sockt` | LUMIX CLUB / PicMate 云同步客户端 |
| **`bt` / `mtkbt`** | `rfs2/usr/pvc/bin/{bt,mtkbt}` (1.5M) | `/dev/stpbt`, `/tmp/unix_sockstream_nwa`, `/tmp/mtkbt/*` | 蓝牙管理与 MediaTek BlueAngel 协议栈（BLE 配对/远程唤醒/GPS） |
| **`linuxutil`** | `rfs2/usr/pvc/bin/linuxutil` (12K) | `/tmp/unix_sockstream_nwa`, `/dev/mem` | Linux 侧系统辅助/杂项工具代理 |
| 辅助工具 | `rfs2/usr/pvc/bin/` | — | `wmt_launcher_sdio`, `wmt_tool`, `wpa_supplicant`, `wpa_cli`, `hostapd`, `hostapd_cli`, `hci_cmd`, `bt_drv`, `wifitest`, `ipdiagDup`, `get_noise`, `myMsleep`, `mySleep`, `myTouch`, `usleep` |

---

## 4. 协处理器集群 (`CEVA-XM4` / `IPU/RC/NR/HR` / `0x7B`) 与外部充电 MCU (`usbcharge.bin` — STM32L0xx Cortex-M0+)

### 4.1 外部电源/USB-PD 充电 MCU (`32_usbcharge.bin`) 深度逆向 `[反汇编]`

> **重大芯片架构勘误**：此前文档（`hardware-and-fw.md` L61、`VERIFIED_FACTS.md` §14 #4）均将该 MCU 标为 `STM32 Cortex-M0`（常被默认归类为 `STM32F0xx`）。经本次完整外设寄存器与 `SystemInit` 反汇编验证，该芯片**实为 `STM32L0xx` 系列（ARM Cortex-M0+ 内核）**，绝非 `STM32F0xx`！

- **容器与链接布局**：
  - 16 字节头：`55 53 42 43 48 41 52 47 45 00 01 01 42 97 00 00` = `"USBCHARGE\0"`, 版本 `0x0101`, 载荷长 **`0x9742 = 38,722 B`**（后部补 `0xFF` 至 128 KiB）。
  - **精确 Flash 加载基址 = `0x08000C00`**（双重独立实证：① 6 个连续默认中断桩 `b .` (`0xE7FE`) 位于载荷 `+0x9594`，对应向量表 `IRQ22..29 = 0x0800A195..A1A1` → `0x0800A194 - 0x9594 = 0x08000C00`；② 字面量 `+0x16EC = 0x0800A174` 精确指向位于载荷 `+0x9574` 的字符串 `"UsbCharging"` → `0x0800A174 - 0x9574 = 0x08000C00`）。
  - **推论**：该 MCU Flash 前 **3 KiB (`0x08000000..0x08000BFF`)** 驻留出厂受保护的驻留 Bootloader，UPD 更新器 Phase D 仅擦写 `0x08000C00+` 应用区。
- **7 项 `STM32L0xx`（Cortex-M0+）铁证**：
  1. **IOPORT GPIO 总线 `0x50000000+`**：全部 GPIO 均位于 `0x50000400` (`GPIOB`, 40x)、`0x50000800` (`GPIOC`, 40x)、`0x50000C00` (`GPIOD`, 2x)、**`0x50001C00` (`GPIOH`, 7x)**（`STM32F0xx` GPIO 在 `0x48000000` 且无 `GPIOH`，`0x50000000` IOPORT + `GPIOH` 为 `STM32L0xx` 独有！）。
  2. **`SCB->VTOR @ 0xE000ED08`**（2 次写入，含 `SystemInit @ 0x0800A01A`）：仅 **Cortex-M0+** 支持 VTOR，Cortex-M0 无此寄存器！
  3. **`RCC (0x40021000)` 寄存器布局**：`+0x2C = RCC_IOPENR`、`+0x34 = RCC_APB2ENR`、`+0x38 = RCC_APB1ENR`；且 `SystemInit @ 0x08009FE0` 置 `RCC_CR bit 8 (MSION)`、清 `RCC_CRRCR (+0x08)` HSI48——为 `STM32L0xx` 独有时钟架构。
  4. **`STM32L0xx` 独有定时器与低功耗串口**：`LPTIM1 (0x40007C00)`、`TIM21 (0x40010800)`、`TIM22 (0x40011400)`、**`LPUART1 (0x40004800)`**（与 `TIM2 0x40000000`, `TIM6 0x40001000`, `USART1 0x40013800`, `USART2 0x40004400` 共存）。
  5. **`ADC1->CCR @ 0x40012708`**（`ADC_BASE + 0x308`）与内部参考/电池检测 ADC (`0x40012400`)。
  6. **无晶振全速 USB FS (`0x40005C00`, `USB_CNTR 0x40005C40`) + `CRS`**：内置完整 USB Device 栈。
  7. **SRAM 与 Flash 边界**：`Initial_SP = 0x200010E8`（最高静态 SRAM 引用 `0x20000CE4`），代码末端 `0x0800A342`（~41 KiB 含 3 KiB BL）→ **精准锁定芯片族为 `STM32L052x8`（64 KiB Flash / 8 KiB SRAM）或 `STM32L072x8/B/Z`（64–192 KiB Flash / 20 KiB SRAM）**（最匹配 **STM32L052C8 / STM32L052K8 / STM32L072CB**，均支持 USB+USART1/2+LPUART1+I2C1+GPIOB/C/D/H）`[反汇编]`。
- **向量表与外设接口完整解析** `[反汇编]`：
  - `Initial_SP = 0x200010E8`, `Reset = 0x0800A165`（调 `SystemInit 0x08009FE1` → `__main 0x0800A181`）, `NMI = 0x0800899F`, `HardFault = 0x080089A7`, `SVC = 0x08002EF3`, `PendSV = 0x080037A7`, `SysTick = 0x0800889B`；
  - 活跃硬件中断：`WWDG` (`08005653`), `PVD` (`0800568B`), `RTC` (`08006183`), `FLASH` (`080073B3`), `RCC_CRS` (`080083DB`), `EXTI0_1/2_3/4_15` (`08008887/A7/B5`), `TSC` (`080089AF`), `DMA1` (`08009047/4B/A143`), `ADC_COMP` (`0800A14F`), `LPTIM1` (`080088DF`), `TIM2` (`08008943`), `TIM6_DAC` (`080088F9`), `TIM21` (`08008907`), `USART1` (`0800895B`), `USB` (`08008969`)。
  - **I²C1 (`0x40005400`, `PB6/PB7 AF1 OD`, `TIMINGR = 0x00707CBB`, 句柄 `0x20000BD8`)**：
    - 在 `0x08005170..0x080054A2` 通过 `HAL_I2C_Mem_Read (0x08007610)` 与 `HAL_I2C_Mem_Write (0x08007498)`（1000 ms 超时）周期读写 **7-bit I²C 地址 `0x32`（8-bit 写地址 `0x64`）** 的寄存器 **`0x03, 0x04, 0x05, 0x06, 0x07`**（控制/充电电流/电压配置）与 **`0x1A, 0x1B, 0x1C, 0x1D`**（状态/中断/USB-PD 电源角色与 VBUS 遥测）`[反汇编]`。该 `0x32` 从机为板载充电/电源管理 IC（`[推测]` 如 Ricoh RC5T619/RN5T618 或松下/罗姆定制 Type-C 充电管理芯片，未见型号字符串）。
  - **USB 设备枚举（`0x0800A2DA` / `0x0800A30A`）**：
    - `bcdUSB = 2.00`, **`VID = 0x04DA` (Panasonic), `PID = 0x2381`**, `bcdDev = 0x0200`, **`bNumConfigurations = 2`**（Config 1 总线供电 `500 mA` `0xFA` + Config 2 自供电 `2 mA`）, 1 个 HID 接口 (`EP 0x81 IN Interrupt`, 4 B / 10 ms) 与 2 字节哑 HID 报告描述符 (`05 01`, `0x08009E50`)；字符串描述符：`0x08009F10` `"DSC Bus powered device"`, `"Panasonic"`, `"000000000000"`, `"HID Config"`, `"HID Interface"`。完整 19 条 `USART1` ↔ SoC `UART2` 协议指令见 [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §2。
  - **SoC ↔ MCU 通信协议**：
    - **USART1 (`0x40013800`, 句柄 `0x20000A98`, `0x08002B50`)**：配置为 **`115,200 bps` (`0xE1 << 9`), 9-bit 字长 + 偶校验 (`8E1`)**, 1 Stop, TX+RX 中断驱动（`USART1_IRQHandler @ 0x0800895A`）——与 STM32 串口 Bootloader 帧格式（`8E1`）完全一致，同时承担运行期主 SoC 与 MCU 的命令/状态通信与 Phase D 在线烧录；
    - **USART2 (`0x40004400`, 句柄 `0x20000B08`, `0x08002B7C`)**：配置为 **`921,600 bps` (`0xE1 << 12`), `8N1`**，用于高速调试日志/诊断通道；
    - **LPUART1 (`0x40004800`)**：用于 Stop 低功耗休眠态下的串口唤醒；
    - **主 SoC 侧版本看门狗 (`0x06448EA6`)**：对比更新控制块 `*(u16*)(0x06318000 + 0x0A)` 与 `eep_ow` 镜像 `*(u16*)(0x062A9000 + 0x288)`；版本不一致则触发 `0x06772E6C(0x30000020)` 上报，并在固件更新 Phase D（`0x0686740E` 匹配 `"USBCHARGE"`）优先重烧 MCU。

---

### 4.2 CEVA-XM4 视觉 DSP 与全部 15 个图像协处理器分区 (`hm_*`, `hr_*`, `ipu_*`, `rc_*`, `nr_*`) `[反汇编]`

> **架构级核心突破**：通过比对全部 15 个协处理器分区的 48 字节头部与原始指令字，确认 **`ipu_code`、`rc_code`、`nr_code`、`hm_c_prog`/`hm_c_ddr`、`hr_c_prog`/`hr_c_ddr` 共享完全同源的 CEVA-XM4 VLIW DSP 指令编码**（如 `0x3CC0` VLIW NOP/跳转包、`0xE8352914`、`0xBC07FCC0`、`0xC401049B` 同时出现在 `hm_c_ddr` 与 `hr_c_ddr` 开头！）。此前 `src/coproc/` 将 `rc_code/nr_code/hr_c_ddr` 误判为“弱 ARM Thumb”或将 48 B 头部中的 `0x92A0C000` 误认作 ARM 加载基址，均系未识别 CEVA-XM4 VLIW 指令集所致。

#### A. 全部 15 个协处理器分区统一头部与内存映射总表 `[反汇编]`

| 分区名 | 大小 | `+0x00..+0x08` | `+0x0C` | `+0x28` | `+0x2C` | 非零率 | 真实角色与加载地址 `[反汇编]` |
| :--- | ---: | :---: | :---: | :---: | :---: | ---: | :--- |
| `ipu_code` | 64 KiB | `0, 0, 0` | `0x92A0C000` | `0x3CC00000` | `0x30000000` | 6.0% | **CEVA-XM4 片上 PMEM 程序** — 高像素 96MP 多帧合成（`HandHeldModeSW` 结构 `0x865BC0BC`） |
| `ipu_data` | 256 KiB | `0, 0, 0` | `0x00000000` | `0x00000000` | `0x00000000` | 0.0% | 全零 DMEM 占位 |
| `rc_code` | 64 KiB | `0, 0, 0` | `0x92A0C000` | `0x3CC00000` | `0x92A00000` | 69.1% | **CEVA-XM4 PMEM 程序** — RAW/镜头校正（含 64B 描述符表 `0x95780080`/`0x95480080`） |
| `rc_data` | 256 KiB | `1, 1, 1` | `0x00000001` | `0x00000000` | `0x00000000` | 0.0% | RC 初始参数表（`+0x10 = 0xFFFFFFF8`） |
| `nr_code` | 64 KiB | `0, 0, 0` | `0x92A0C000` | `0x3CC00000` | `0x92A00000` | 38.7% | **CEVA-XM4 PMEM 程序** — 多帧/空间降噪 (`nr_init`, `nr_update_gain`, `nr_block`) |
| `nr_data` | 256 KiB | `0, 0, 0x01010101` | `0x01010101` | `0x00FF0010` | `0x00FF0020` | 0.2% | NR 阶梯查表参数 |
| `hm_c_prog` | 64 KiB | `0, 0, 0` | `0x92A0C000` | `0x3CC00000` | `0x92A00000` | 2.7% | **CEVA-XM4 AI 主体识别 PMEM 启动桩**（`0x067E0800` 从 SVA `0x439A0000` 读 128 KiB 载入 **`0x83E90000`**） |
| `hm_d_prog` | 256 KiB | `0, 0, 0` | `0x00000000` | `0x00000000` | `0x00000000` | 3.3% | AI 主体识别 DMEM 初始段（`0x067E080E` 从 SVA `0x439C0000` 读 256 KiB 载入 `0x83EA0000`） |
| `hm_c_ddr` | 3 MiB | `3828F800 E8352914 BC07FDC0` | `0xC401049B` | `0x380CF8FF` | `0xE838F380` | 81.4% | **CEVA-XM4 CDNN 主代码段**（直接加载至 DRAM **`0x84268000`**，`0x067E0858`） |
| `hm_d_ddr` | 1 MiB | `"proposal0\0..."` | `C:/Users/...` | `"MC891_100"` | `"/trunk/..."` | 92.5% | **CEVA-XM4 CDNN 运行时数据/RTTI**（前 128 KiB 载入 **`0x84568000`**，`0x067E085C`；含 `C:/CEVA_DEV/InV/dev_xm4/frameworks/DeepLearning/CDNN/...` 与 `MC891_100/trunk/hudet/src/detect.c`） |
| `hm_d_nw` | 4 MiB | `"CDNN"`, `0x801F`, `0x100` | `0x01C00000` | `0x61625F5F` | `0x72676B63` | 91.2% | **CDNN 6 类多主体网络权重 (`PVANET-lite`)** |
| `hm_d_nw_sng` | 4 MiB | `"CDNN"`, `0x801F`, `0x100` | `0x00F00000` | `0x61625F5F` | `0x72676B63` | 91.7% | **CDNN 2 类单人像精简网络权重 (`PVANET-lite`)** |
| `hr_c_prog` | 64 KiB | `0, 0, 0` | `0x92A0C000` | `0x3CC00000` | `0x92A00000` | 32.2% | **CEVA-XM4 PMEM 程序** — 高分辨率/手持高像素模式 (`hr_start` / `hr_stop` @ `0x064B1154/90`) |
| `hr_d_prog` | 256 KiB | `0, 0, 0` | `0x00000000` | `0x00000000` | `0x00000000` | 1.0% | HR DMEM 初始数据 |
| `hr_c_ddr` | 512 KiB | `EC354300 E8354320 FF805812` | `0xFF802004` | `0xFF812010` | `0xFB8E38E3` | 69.3% | **CEVA-XM4 HR DDR 主代码段**（与 `hm_c_ddr` 同源 VLIW 指令集） |

#### B. `hm_d_nw.bin` vs `hm_d_nw_sng.bin` CDNN 神经网络二进制结构对比 `[反汇编]`

| 头偏移 | 字段语义 | `hm_d_nw.bin`（多主体全量版） | `hm_d_nw_sng.bin`（单人像精简版） |
| :---: | :--- | :--- | :--- |
| `+0x00` | `magic` | `"CDNN"` (`0x4E4E4443`) | `"CDNN"` (`0x4E4E4443`) |
| `+0x04` | `version / flags` | `0x0000801F` | `0x0000801F` |
| `+0x08` | `header_size` | `0x00000100` (256 B) | `0x00000100` (256 B) |
| `+0x0C` | `workspace / scratch_size` | **`0x01C00000` (28 MiB)** | **`0x00F00000` (15 MiB)** |
| `+0x10` | `u16 num_fg_classes` | **`6` 前景类（共 7 类含背景）** | **`2` 前景类（共 3 类含背景）** |
| `+0x12` | `u16 class_name_stride` | `0x0020` (32 B/类) | `0x0020` (32 B/类) |
| `+0x14` | `class_table_offset` | `0x00000020` | `0x00000020` |
| `+0x20..` | 类别名表（32 B 定长） | `__background__`, `person`, `person_face`, `animal`, `animal_face`, **`bird`**, `bird_face` *(注：旧文档漏掉 `bird`!)* | `__background__`, `person`, `person_face` |
| `+0x120` | 骨干网络标识 | `"PVANET-lite"` | `"PVANET-lite"` |
| `+0x465+` | 层拓扑描述（**117 vs 97 层**单阶段多头 RPN） | `data -> conv1..3 -> inc3a..3e -> rpn_cls_score1..6 + rpn_bbox_pred -> proposal1..6`（**无 `ROIPooling`/`DetectionOutput`**，完整 0 字节误差结构见 [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §1） | `data -> conv1..3 -> inc3a..3e -> rpn_cls_score1..2 + rpn_bbox_pred -> proposal1..2` |

- **ARM ↔ CEVA-XM4 装载与全局控制块 (`0x08AA7AD8`)**：`0x067E07B0..0x067E086C` 负责从 FTL 逻辑存储地址（`0x439A0000` / `0x439C0000`）经 `nand_read_cached (0x068099B6)` 载入 `hm_c_prog` (**`0x83E90000`**), `hm_d_prog` (`0x83EA0000`), `hm_c_ddr` (`0x84268000`), `hm_d_ddr` (`0x84568000`) 及双 4 MiB 网络权重（访问器 `0x067E0822..0x067E084E` 返回基址与 `0x400000` 尺寸；ARM/XM4 零 CRC/签名校验）。

---

### 4.3 双核 `0x7B` 伴随 DSP 集群（Core #0 IBIS/Gyro & Core #1 L 卡口镜头）`[反汇编]`

> 完整双核指令集画像、邮箱布局与协议拆解见 [`COPROC_CDNN_USBCHARGE_AND_FORMATS.md`](COPROC_CDNN_USBCHARGE_AND_FORMATS.md) §3 与 [`LENS_AF_MOTOR_AND_XM4_BOXES.md`](LENS_AF_MOTOR_AND_XM4_BOXES.md) §2。

- **Core #0（5 轴 IBIS / 陀螺仪 / 96MP 移轴 `BIMC_HRS` 与快门同步伺服 DSP）**：
  - 数据 SRAM：**`0x7B000000..0x7B01FFFF` (128 KiB)** ← `03_program @ 0x06A3D918`；代码 SRAM：**`0x7B020000..0x7B02FFFF` (64 KiB)** ← `03_program @ 0x06A2D918`；入口 `0x7C14071C/778 = 0x1000`；`INTID 182`（路由至 CPU1）；独占 **`SPI2 0x7F042000`**；共享邮箱 `0x7B004000..18`（7 段指针 `0x08A9DBDC..F8`）。
- **Core #1（L 卡口高速镜头通讯 DSP `"LDAFR"`）**：
  - 数据 SRAM：**`0x7B040000..0x7B04FFFF` (64 KiB)** ← `03_program @ 0x06A6D918`；代码 SRAM：**`0x7B060000..0x7B06FFFF` (64 KiB)** ← `03_program @ 0x06A5D918`；入口 `0x7C140720/77C = 0x1000`；`INTID 183 & 185`；共享邮箱 `0x7B044000` / 门铃 `0x7C140750/60`。
- **指令集特征**：两核为同构 16-bit 字寻址哈佛结构 DSP，64-bit 取指包内 4 个 LE16 逆序存储（`word[i] = LE16(code[2*(i^3)])`），变长 16/32/64-bit 指令（`0x0000` NOP、`0xC140` RET/RETI、`0xC0A7` 现场保存、`0xD7Ex` 64-bit 扩展）。

---

## 5. 全仓库历史文档与源码勘误总表（Errata & Discrepancies）

以下每一条均由本次对官方 V2.90 解密二进制逐字节反汇编/解码独立实证，标注原错误文档位置与二进制真值：

| # | 受影响文档 / 源码 | 原文错误或遗漏描述 | 本次二进制实证真值（附精确证据） |
|---:| :--- | :--- | :--- |
| **1** | `notes/RE_SUBSYSTEMS.md` L288, L338；`src/input/README.md` L18-28, L35 | 宣称 `keyevent_tbl` 在 `program.bin` 内**“零静态引用”**（因早期误扫错位地址 `0x06F10040`） | **存在直接静态字面量池引用 `0x0664C04C -> 0x06F1003C`！** 消费者函数 **`0x0664BF94`** 是 UART/脚本按键注入处理器，遍历 `[0..124]` (`cmp r4, #0x7d`) 匹配名字并向队列 `0x115` 投递消息 `0x0011F002`。 |
| **2** | `notes/RE_SUBSYSTEMS.md` L290-316；`src/input/keyevent_tbl.c` & `README.md` L9-16 | 正文表格仍保留旧 4 字节错位码值（如 `KEY_UP=0x8`, `SHUTTER_HALF=0x200`, `MODE_DIAL_IA=0xB`, `DRIVE_DIAL_SINGLE=0`, `NOTIFY_OVERHEAT=7`, `FUNCTION_4=0x80000000`），且未区分后 4 项动作模式枚举 | 真实布局自 `0x06F1003C` 起为 `{u32 code; char *name}`：`KEY_UP=0x4, KEY_SHUTTER_HALF=0x100, KEY_FUNCTION_5=0x80000000, MODE_DIAL_IA=0x16, DRIVE_DIAL_SINGLE=0x2, DRIVE_DIAL_BURST2=0x7, NOTIFY_OVERHEAT=0x0`；且 `[0..124]` 为 125 个事件、`[125..128]` (`0x06F10424`) 为 4 个动作修饰（`OPEN/TRIGGER/REPEAT/ONE_SHOT`）。 |
| **3** | `Luminol/docs/reference/hardware-and-fw.md` L61；`notes/VERIFIED_FACTS.md` §14 #4 | 将 `[32] usbcharge` 外部 MCU 归类为 **“STM32 Cortex-M0”**（且常被误认为 STM32F0xx） | 实为 **STM32L0xx 系列（ARM Cortex-M0+ 内核，如 STM32L052x8 / L072xB）**，应用链接基址 **`0x08000C00`**（前 3 KiB 为驻留 BL）。铁证：IOPORT GPIO `0x50000400/800/C00/1C00 (GPIOB/C/D/H)`、`SCB->VTOR (0xE000ED08)`、`RCC_IOPENR (+0x2C)`/`APB2ENR (+0x34)`/`APB1ENR (+0x38)`、`MSION`、`LPUART1 (0x40004800)`、`LPTIM1 (0x40007C00)`、`TIM21/22`。 |
| **4** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` L96 | 称 `dtb` 仅含 4 个 UART (`7f050000..7f053000`) 且 **“其中 `7f050000` 标 `disabled`”** | `dtc` 反编译 `dtb.bin` 实证：存在 **5 个** UART 节点（`7f050000..7f054000`），且 **`uart@7f050000` 标为 `status = "okay"`**，其余 4 个（`7f051000..7f054000`）才是 `status = "disabled"`！同时证实 `hardware-and-fw.md` L111 关于 “Linux 无 PL011 驱动” 结论准确（全 `vmlinux` 28,401 符号中 `pl011` / `serial_core` 均为 0）。 |
| **5** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` L143；`src/coproc/coproc_family.md` | 列出 `hm_d_nw` 的类别串为 `__background__ person person_face animal animal_face bird_face`（**遗漏 `bird`**，只数了 5 个前景类却标为 6 类） | 实读 `hm_d_nw.bin +0x20..+0xFF`（32 B 步进）：共有 **7 项** = `__background__`, `person`, `person_face`, `animal`, `animal_face`, **`bird`** (`+0xC0`), `bird_face` (`+0xE0`)，`+0x10 = 6` 为前景类别数。 |
| **6** | `src/coproc/coproc_family.md` & `src/coproc/seed_*.c` | 将 `rc_code`/`nr_code`/`hr_c_ddr` 归为“弱 Thumb 代码”/“参数表”，并将 48 B 头 `+0x0C = 0x92A0C000` 当作 ARM 镜像加载 VA 对其强行 Thumb 反汇编 | `ipu_code`, `rc_code`, `nr_code`, `hm_c_prog`/`hm_c_ddr`, `hr_c_prog`/`hr_c_ddr` **全部同属 CEVA-XM4 VLIW DSP 指令集**（共用 `0x3CC0`, `0xE8352914`, `0xBC07FCC0`, `0xC401049B` VLIW 指令模式）；`0x92A0C000` 并非 ARM 加载地址（实际 ARM 载 `hm_c_ddr` 至 `0x84268000`、`hm_d_ddr` 至 `0x84568000`、`hm_c_prog`/`hm_d_prog` 至 `0x83E90000`/`0x83EA0000`）。 |
| **7** | `src/sound/README.md` L50 | 建议把自定义 PCM 放在 **“`0x8F000000` 暂存区”** | **严重危险！** `0x0F000000..0x0F9FFFFF`（及高别名 `0x8F000000..0x8F9FFFFF`）为 `20_osdover.bin` 实时映射区，写入必毁 OSD 字库与多语言字符串表；自定义 PCM 须走官方动态分配器 `0x067E2E80 (tag=1)` 或 `postboot3` 尾洞。 |
| **8** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` L166 & L229 | 称 `19_music.bin` “与 `0x86E35100` 配合 = 对焦/快门音源实物” | **完全错误！** `0x06E35100` 28 槽提示音（对焦/快门等）是内嵌在 `03_program.bin`（`0x06A82500..0x06E350FF`）的 **16-bit signed LE 48 kHz PCM**；`19_music.bin` 为完全独立的 **8-bit unsigned (`0x80` 中心) 相册幻灯片背景音乐**。 |
| **9** | `notes/RE_SUBSYSTEMS.md` L695（`RE_VMLINUX` §4） | 提及 `vmlinux` 内含 “CIFS 365 符号群” | 全量解码 28,401 个 `kallsyms` 实证 **`cifs_* = 0`（内核未编译 CIFS）**；该 352~365 符号群实为 **`squashfs_*`**（352 个符号）与 `mmc_*` 混淆误记。 |
| **10** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` L48 | 表中把 `postboot1` 标为 “LOAD 段（Linux 侧 boot 程序）” | `05_postboot1.bin` 是 **RTOS 侧核心 GUI / OpenVG / FDL 字库 / OSD 多语言与 HLG 转换模块**（加载至 `0x07267000`, `.data` VMA `0x0B147000`, `.bss` `0x0B1CD014`），与 Core-3 Linux 完全无关。 |
| **11** | `Luminol/docs/reference/net-and-bt.md` L13 | 称 Linux 内核“无 `iptables` 防火墙拦截” | 需精确表述：Linux 3.18.18 内核**实际已编译内置 `ip_tables` (`ip_tables_init @ 0xc0465090`, 18 符号)** 并在 `rootfs2` 附带 40+ 个 `ipt_*`/`xt_*`/`nf_*` 模块；只是原厂启动脚本**未配置任何默认拦截规则**（默认 `ACCEPT` 策略），而非内核缺少 Netfilter/iptables。 |
| **12** | `notes/DECRYPTED_PRODUCTS_ANALYSIS.md` L167-168 & L230 | 称 `osddata` / `osdover` 头部结构未解 | 本次已完整解码：`osddata.bin` 直接链接于 VA **`0x07FE7000..0x08A66FFF`**，内含预编译 OpenVG 矢量路径描述符（`VGPathSegment[]` + `float32[]`）与原始光栅图标，由 `postboot1 @ 0x074E461C` 23,560 项指针表直引；`osdover.bin` (`0x0F000000`) 含 7 套 `FDL Font\0`（`+0x000000..+0x2FFFFF`）+ 29 语种指针表（`+0x300000..`）+ 29 语种 UTF-16LE 字符串池（`+0x473ECC..`，基址表在 `postboot1 @ 0x0747B0E4`）。 |
