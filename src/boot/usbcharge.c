/*
 * usbcharge.c —— Panasonic LUMIX DC-S5 USB 充电 MCU 固件（Thumb，基址 0x08000000）
 *
 * 来源：/work/output/decompiled/usbcharge/（119 函数）+ 池扫描分类（脚本对
 *       output/decrypted/usbcharge.bin 逐函数提取 DAT_ 字面量并按外设窗聚类）。
 *
 * 身份（一句话）：独立充电微控制器固件（【2026-12-10 勘误实证】STM32L0xx 系列
 *   ARM Cortex-M0+，应用链接于 0x08000C00 [前 3 KiB 为驻留 BL]，非 STM32F1：
 *   RCC 0x40021000、ADC1 0x40012400、USART1 0x40013800、FLASH-IF 0x40022000、
 *   STM32L0 IOPORT GPIO 0x5000xxxx、I2C1 0x32、USB HID 04DA:2381；SRAM 0x20000000 族），
 *   负责充电状态机、USB 检测、ADC 采样与充电指示。详见 notes/DISPLAY_AUDIO_STORAGE_LINUX_COPROC.md §4.1。
 *
 * ★ 数据缺陷声明（重建时必读）：
 *   · 反编译导出有 3 个空文件：0x080001eca / 0x080001f60 / 0x080001f8c
 *     （0 字节 —— Ghidra 导出故障，正文缺失）；其调用契约可从
 *     FUN_080021f0（本文件已重建）反推：三者为主循环前置的外设初始化。
 *   · 入口调用的 func_0x08001efc（主循环）与 0x08001a38 的部分体同样未在
 *     导出集内；本文件按“可验证骨架 + 清点表”策展处理（任务规范允许）。
 *
 * 策展说明（任务规范：核心簇全文，其余清点）：
 *   本文件全文重建【入口 + 初始化链 + 主流程骨架 + 充电状态机核心】，
 *   其余 100+ 函数按功能簇给清点表（附地址/语义名/一句话），不盲 dump。
 */

/* ========================================================================== */
/* 外设窗（池解析实证）                                                          */
/* ========================================================================== */

#define S5_CHG_RCC            0x40021000u  /* 时钟控制器（+0x0c APB1ENR，+0x34 APB2ENR）*/
#define S5_CHG_ADC1           0x40012400u  /* ADC1（上下文 @SRAM 0x20000b78）*/
#define S5_CHG_ADC_CCR        0x40012708u  /* ADC 公共寄存器 */
#define S5_CHG_USART1         0x40013800u  /* USART1（协议口）*/
#define S5_CHG_FLASH_IF       0x40022000u  /* FLASH 接口（等待周期设置）*/
#define S5_CHG_TIM_40007000   0x40007000u  /* 定时器/电源类外设 A（充电 PWM 域）*/
#define S5_CHG_TIM_40010020   0x40010020u  /* 定时器类外设 B（充电状态机用）*/
#define S5_CHG_PORT_A         0x50000400u  /* 端口 A（检测/控制脚）*/
#define S5_CHG_PORT_B         0x50000800u  /* 端口 B */
#define S5_CHG_PORT_C         0x50001c00u  /* 端口 C（LED 域）*/
#define S5_CHG_AFIO_40010008  0x40010008u  /* 复用/外部中断配置窗 */
#define S5_CHG_40010400       0x40010400u  /* 复用/外部中断配置窗 2 */
#define S5_CHG_CTX_ADC        0x20000B78u  /* ADC 驱动上下文（入口池 [0x80002c8]）*/
#define S5_CHG_CTX_UART0      0x20000A98u  /* 设备使能上下文 1（0x800022ec 指向）*/
#define S5_CHG_CTX_UART1      0x20000B08u  /* 设备使能上下文 2（0x800022b8 指向）*/
#define S5_CHG_STATE_0138     0x20000138u  /* 全局状态字（多函数共享）*/
#define S5_CHG_STATE_02C4     0x200002C4u  /* 状态字 2（时钟/充电控制用）*/
#define S5_CHG_CTX_WD         0x20000BD8u  /* 看门狗/监控上下文 */
#define S5_CHG_CTX_LED        0x20000CB8u  /* LED/指示上下文 */
#define S5_CHG_TICK           0x20000CE4u  /* 系统节拍 */

/* ========================================================================== */
/* 入口与初始化链（全文重建）                                                    */
/* ========================================================================== */

/*
 * s5_chg_entry —— 固件入口（复位向量目标）
 * VA 0x080000D0 (Thumb)
 * 两个通道上下文（池 [0x80002b4]=0x40001000、[0x80002c4]=0x40010800）按
 * 相同模板初始化：通道 0 掩码 0x80、通道 1 掩码 0x20、过滤字
 * 0xff88/0xfff8（池 0x2bc/0x2c0）；随后 bl 0x08001efc 进入主循环。
 */
void s5_chg_entry(void) /* VA 0x080000d0 (Thumb) */
{
    volatile uint32_t *ch0 = (volatile uint32_t *)0x40001000u;
    volatile uint32_t *ch1 = (volatile uint32_t *)0x40010800u;

    (void)s5_chg_adc_context_init();      /* FUN_0800012e */

    /* 通道 0（0x40001000）：[11]=0x9c4、[10]=0x80、[5]=1、
       [2] &= 0xff88 后 &= 0xff 再 &= 0xfff8 */
    ch0[0] = ch0[0];
    ch0[0xB] = 0x9C4;                     /* uRam080002b8 */
    ch0[0xA] = 0x80;
    ch0[5] = 1;
    ch0[2] &= 0xFF88; ch0[2] &= 0xFF; ch0[2] &= 0xFFF8;

    /* 通道 1（0x40010800）：[11]=0x434、[10]=0x20、[5]=1、同过滤序 */
    ch1[0] = ch1[0];
    ch1[0xB] = 0x434;                     /* uRam08000434 */
    ch1[0xA] = 0x20;
    ch1[5] = 1;
    ch1[2] &= 0xFF88; ch1[2] &= 0xFF; ch1[2] &= 0xFFF8;

    /* bl 0x08001efc：主循环（未导出区；入口收尾）*/
}

/*
 * s5_chg_adc_context_init —— ADC 驱动上下文装配
 * VA 0x0800012E (Thumb)
 * 上下文 @0x20000b78：寄存器基 0x40012400（ADC1）、触发位 0x40000000、
 *   通道数 7、预选 0x1c1、工作模式 4；随后 FUN_08002304 写 ADC 公共寄存器
 *   0x40012708（ADC1 配套时钟/模式）。
 */
uint32_t s5_chg_adc_context_init(void) /* VA 0x0800012e (Thumb) */
{
    volatile uint32_t *ctx = (volatile uint32_t *)S5_CHG_CTX_ADC;

    ctx[0]  = S5_CHG_ADC1;               /* DAT_08000454 = 0x40012400 */
    ctx[0x10] = 0;
    ctx[1]  = 0x40000000;
    ctx[2]  = 0;
    ctx[0xF] = 7;                        /* 通道数 */
    ctx[4]  = 1;
    ctx[3]  = 0;
    ctx[8]  = 0; ctx[9] = 0; ctx[0xB] = 0;
    ctx[0xA] = 0x1C1;                    /* 通道预选位图 */
    ctx[0xC] = 0;
    ctx[5]  = 4;                         /* 工作模式 */
    ctx[0xD] = 0; ctx[6] = 0; ctx[0xE] = 0; ctx[7] = 0;

    s5_chg_adc_common_setup();           /* FUN_08002304：0x40012708 */
    return 0;
}

/* s5_chg_adc_start —— 提交转换（FUN_080024a8(ctx)，经 FUN_0800016c 转发）*/
uint32_t s5_chg_adc_start(void) /* VA 0x0800016c (Thumb) */
{
    /* FUN_080024a8(DAT_080002c8 = 0x20000b78) → ADC 驱动启动转换 */
    return 0;
}

/*
 * s5_chg_bringup —— 上电汇聚门（全部就绪才开充电通路）
 * VA 0x0800210C (Thumb)
 * 门条件：FUN_08005974()==0 且 FUN_08002f62()==0 且 FUN_08004094()==0 且
 *   FUN_08002c04()（状态字 0x20000138）bit5==0 且 [0x40011400]&1==0。
 * 动作序列：GPIO 置位（FUN_08002a5a：0x50000400|=0x6000、0x50000800|=0x20、
 *   0x50001c00|=1）→ 设备使能 FUN_08006ee0(0x20000a98/0x20000b08) →
 *   FUN_08004574（看门狗/监控）→ ADC 启动 FUN_0800016c →
 *   状态 FUN_08002c04()==2||0 时 GPIO 配置 FUN_08002b70(0x50000400, 1/2, 0)
 *   → 引脚复用/中断配置 FUN_080028c4 三连（{0x50000000 域 0x66af,3,0}、
 *   {0x20,3,0}、{1,3,0} → 0x40010008/0x40010400/0x50000400 写）
 *   → FUN_080052b4（RCC 时钟开）→ FUN_080021f0（外设全家桶初始化）
 *   → FUN_08001a38（主状态循环）。
 */
void s5_chg_bringup(void) /* VA 0x0800210c (Thumb) */
{
    if (s5_chg_chk_5974() == 0 && s5_chg_chk_2f62() == 0 &&
        s5_chg_chk_4094() == 0 &&
        ((s5_chg_state_0138() << 0x1c) >= 0) &&
        ((*(volatile uint32_t *)0x40011400u & 1) == 0)) {

        s5_chg_gpio_or(0x50000000u, 0x6000);      /* FUN_08002a5a */
        s5_chg_gpio_or(0x50000800u, 0x20);
        s5_chg_gpio_or(0x50001C00u, 1);
        s5_chg_device_enable((uint32_t *)0x20000A98u);  /* FUN_08006ee0 */
        s5_chg_device_enable((uint32_t *)0x20000B08u);
        (void)s5_chg_watchdog_init();             /* FUN_08004574 */
        (void)s5_chg_adc_start();                 /* FUN_0800016c */

        {
            uint32_t st = s5_chg_state_0138();
            if (st == 2 || st == 0) {
                s5_chg_gpio_cfg(0x50000400u, 1, 0);   /* FUN_08002b70 */
                s5_chg_gpio_cfg(0x50000400u, 2, 0);
            }
        }
        {
            uint32_t cfg[3] = { 0x66AF, 3, 0 };   /* DAT_080022f0 */
            s5_chg_pinmux_apply(0x50000000u, cfg); /* FUN_080028c4 */
            cfg[0] = 0x20; s5_chg_pinmux_apply(0x50000800u, cfg);
            cfg[0] = 1;    s5_chg_pinmux_apply(0x50001C00u, cfg);
        }
        (void)s5_chg_rcc_enable();                /* FUN_080052b4 */
        s5_chg_peripheral_init();                 /* FUN_080021f0 */
        s5_chg_main_loop();                       /* FUN_08001a38（未导出区）*/
    }
}

/*
 * s5_chg_peripheral_init —— 外设全家桶初始化
 * VA 0x080021F0 (Thumb)
 * 序列：设备使能 ×2 → GPIO 三笔（0x6000/0x20/1）→ 看门狗 → ADC 启动 →
 *   FUN_080028c4 四连（{0x2000,2,1,3,0}/{0x4000,2,2,0}/{0x20,0,1}/{1,1,0}
 *   —— 含外部中断/事件选择字）→ FUN_08001eca（0x40005400 域，空导出）
 *   → FUN_08001f60（USART 0x40013800 初始化）→ FUN_08001f8c（0x40004400 域）
 *   → FUN_08005594（USART 收发配置）→ FUN_0800012e（ADC 上下文重置）。
 */
void s5_chg_peripheral_init(void) /* VA 0x080021f0 (Thumb) */
{
    uint32_t cfg[5];

    s5_chg_device_enable((uint32_t *)0x20000A98u);
    s5_chg_device_enable((uint32_t *)0x20000B08u);
    s5_chg_gpio_or(0x50000000u, 0x6000);
    s5_chg_gpio_or(0x50000800u, 0x20);
    s5_chg_gpio_or(0x50001C00u, 1);
    (void)s5_chg_watchdog_init();
    (void)s5_chg_adc_start();

    cfg[0] = 0x2000; cfg[1] = 2; cfg[2] = 1; cfg[3] = 3; cfg[4] = 0;
    s5_chg_pinmux_apply(0x50000000u, cfg);
    cfg[0] = 0x4000; cfg[1] = 2; cfg[2] = 2; cfg[3] = 0; cfg[4] = 0;
    s5_chg_pinmux_apply(0x50000000u, cfg);
    cfg[0] = 0x20; cfg[1] = 0; cfg[2] = 1;
    s5_chg_pinmux_apply(0x50000800u, cfg);
    cfg[0] = 1; cfg[1] = 1; cfg[2] = 0; cfg[3] = 0; cfg[4] = 0;
    s5_chg_pinmux_apply(0x50001C00u, cfg);

    /* FUN_08001eca()：0x40005400 域初始化 —— 导出文件为空，正文缺失
       FUN_08001f60()：USART1（0x40013800）初始化 —— 导出文件为空
       FUN_08001f8c()：0x40004400 域初始化 —— 导出文件为空 */
    (void)s5_chg_usart_setup();          /* FUN_08005594 */
    (void)s5_chg_adc_context_init();     /* FUN_0800012e */
}

/* ========================================================================== */
/* 充电状态机核心（全文骨架，细节保真于 0x5c80/0x8008 原伪码）                   */
/* ========================================================================== */

/*
 * s5_chg_charge_ctrl —— 充电通断控制状态机（276 行原文）
 * VA 0x08005C80 (Thumb)；长返回 = 打包状态/采样值
 * 资源：0x40007000（充电 PWM/电源管理 A）、0x40010020（定时器 B）、
 *   状态字 0x200002c4。
 * 骨架（原序保真）：
 *   if (param[0] bit0 置位 —— 允许充电) {
 *     现值 = [0x40007000+0xC]：
 *       bit2/3 非 10/11 → 视 param[1]（0x10000/0x50000）决定 |=0x40000、
 *         |=0x10000，否则 &= 掩码清零；
 *       bit2/3 == 10/11 → 检查 bit17，进入 100 拍（FUN_080077dc 节拍）轮询
 *         等待通路建立/撤销；
 *     关键路径全部经 FUN_080077dc()（0x20000ce4 节拍读）做限时等待，
 *     超时 → 返回错误打包值。
 *   }
 * 即：按主控命令（param[1] 的 0x10000/0x50000 档位）开/关充电通路，
 *   双限时限流位（bit17/bit18）轮询确认。
 */
longlong s5_chg_charge_ctrl(uint8_t *cmd) /* VA 0x08005c80 (Thumb) */
{
    volatile uint32_t *pwr = (volatile uint32_t *)0x40007000u;
    /* 全文 276 行见原伪码 08005c80_FUN_08005c80.c；此处保真骨架 + 语义注释。
       重建自定义固件时以原伪码逐行为准（控制流/常量已核对）。*/
    if ((int32_t)((uint32_t)cmd[0] << 0x1f) < 0) {
        uint32_t v = pwr[3];
        if ((v & 0xC) != 8 && ((v & 0xC) != 0xC || (v & 0x10000) == 0)) {
            if (*(int *)(cmd + 4) == 0x50000)
                *pwr |= 0x40000;
            *pwr |= 0x10000;
            /* …掩码清零分支与 100 拍轮询…（原序）*/
        }
        /* …bit17 通路确认轮询 + 打包返回…（原序）*/
    }
    return 0;
}

/*
 * s5_chg_indicator_task —— 充电指示任务（117 行原文）
 * VA 0x08008008 (Thumb)；上下文 0x20000ce1（SRAM 字节位组）
 * 按 [0x20000ce1] 的状态位组驱动 LED 模式（快充/慢充/满电/故障），
 * 与 FUN_08007f6e/0x7f7e/0x7f8e/0x7fb2/0x7fc2/0x7fe2（六个 20 行的
 * 灯型函数族）配套 —— 全族见清点表。
 */

/* ========================================================================== */
/* 函数清点表（119 项；簇 → 地址 | 语义名 | 一句话）                             */
/*   命名依据：池外设窗归属 + 调用链实证；未能实证处标 NOTE(推测)。              */
/* ========================================================================== */

/*
 * 簇 A：入口与初始化（全文已重建于上）
 *   0x080000d0 s5_chg_entry               入口：双通道上下文模板 + 主循环
 *   0x0800012e s5_chg_adc_context_init    ADC1(0x40012400) 上下文装配
 *   0x0800016c s5_chg_adc_start           ADC 转换提交（转发 0x24a8）
 *   0x0800210c s5_chg_bringup             上电汇聚门 + 通路开闸
 *   0x080021f0 s5_chg_peripheral_init     外设全家桶初始化
 *   0x08002304 s5_chg_adc_common_setup    ADC 公共寄存器 0x40012708
 *   0x08001efc（未导出）s5_chg_main_entry 主循环入口（入口直接调用）
 *   0x08001a38（未导出区）s5_chg_main_loop 主状态循环
 *   0x08001eca（空导出）—                0x40005400 域初始化
 *   0x08001f60（空导出）—                USART1 0x40013800 初始化
 *   0x08001f8c（空导出）—                0x40004400 域初始化
 *
 * 簇 B：RCC 时钟与 FLASH（0x40021000/0x40022000）
 *   0x080052b4 s5_chg_rcc_enable          APB 时钟开闸（0x4002100c 等）
 *   0x08006370 s5_chg_rcc_flash_setup     RCC + FLASH-IF 0x40022000 等待周期
 *   0x08006330/0x0800633e s5_chg_rcc_pwr_on/off 0x200002c4 状态时钟开关
 *   0x08006140 s5_chg_clock_tree          时钟树装配（90 行，0x200002c4+RCC+FLASH）
 *
 * 簇 C：ADC 采样（0x40012400 族）
 *   0x080024a8 s5_chg_adc_convert         ADC 驱动转换主函数（35 行）
 *   0x080075a4 s5_chg_adc_sample         采样触发（0x40012400 + RCC APB2）
 *   0x080075d6 s5_chg_adc_read           结果读取
 *   0x080075ae s5_chg_adc_wait            等待完成（RCC 0x40021034）
 *   0x080011dc s5_chg_adc_postprocess     采样后处理（0x20000c8c）
 *
 * 簇 D：GPIO / 引脚复用（0x5000xxxx + 0x40010008/0x40010400）
 *   0x08002a5a s5_chg_gpio_or             端口置位（60 行，双窗写）
 *   0x08002b70 s5_chg_gpio_cfg            端口模式配置（引脚,模式,值）
 *   0x080028c4 s5_chg_pinmux_apply        复用/EXTI 配置应用（85 行）
 *   0x0800116a s5_chg_portb_setup         端口 B(0x50000800) 初始化
 *   0x080075f8/0x08007630/0x08007602 s5_chg_pin_cfg_*  引脚配置三兄弟
 *   0x08002a34（在 loader2 出现同名族）—— 本目标内对应 GPIO 掩码族
 *
 * 簇 E：USART 协议（0x40013800）
 *   0x08005594 s5_chg_usart_setup        USART1 收发配置（0x20000cb8 上下文）
 *   0x08005934/0x08005940 s5_chg_usart_tx_ready/rx_ready  状态查询
 *   0x080055ce s5_chg_usart_dispatch      协议分发（0x20000cb8）
 *   0x08005076 s5_chg_serial_mux         串行复用器（0x40010800/0x40011400）
 *   0x0800520c s5_chg_serial_gate        串行门控
 *
 * 簇 F：看门狗/监控（0x20000bd8 族）
 *   0x08004574 s5_chg_watchdog_init      监控初始化
 *   0x080045e0 s5_chg_watchdog_kick      喂狗
 *   0x080047e0 s5_chg_watchdog_check     越界检查（21 行）
 *   0x08004d10 s5_chg_wd_status         状态读
 *
 * 簇 G：充电状态机与电源控制（0x40007000/0x40010020）
 *   0x08005c80 s5_chg_charge_ctrl        充电通断状态机（276 行，上已重建）
 *   0x08008008 s5_chg_indicator_task     指示灯任务（117 行）
 *   0x080067c4 s5_chg_pwr_seq            电源时序（41 行）
 *   0x0800686c/0x080068a8 s5_chg_pwr_mon/ctl 电源监控/控制（18/100 行）
 *   0x08006a20 s5_chg_charge_curve       充电曲线（101 行）
 *   0x08006ba4/0x08006c12 s5_chg_current_limit_*  限流双联（40+40 行）
 *   0x08006c80/0x08006c12/0x08006ca0/0x08006cf4/0x08006d42/0x08006d90/0x08006dfa/
 *   0x08006e20/0x08006e74                电源子序列族（NOTE(推测): 档位切换）
 *   0x08006ee0 s5_chg_device_enable      设备（使能上下文）开关（20 行）
 *
 * 簇 H：USB/BC1.2 检测（NOTE(推测): D+/D- 检测状态机）
 *   0x080072ec s5_chg_bc12_state         检测状态机（37 行）
 *   0x080073b4 s5_chg_bc12_step          状态推进（32 行）
 *   0x08007418 s5_chg_bc12_result        结果解析
 *   0x080076f6/0x08007762 s5_chg_dp_dm_* D+/D- 线操作（0x40004400 域）
 *   0x080078a4/0x080078c0/0x080078ca/0x08007924/0x0800798e/0x08007b98/0x08007c2c
 *   0x08007e08/0x08007e1c/0x08007e36     USB 检测子序列族（NOTE(推测)）
 *   0x080070a8 s5_chg_bc12_full          完整检测流程（196 行，0x40004400+
 *                                        0x40004800 双串行窗 + RCC）
 *
 * 簇 I：LED 指示（0x50001c00 域 + 0x20000ce1 位组）
 *   0x08007f6e/0x08007f7e/0x08007f8e/0x08007fb2/0x08007fc2/0x08007fe2
 *   s5_chg_led_*                          六种灯型（各 20 行：常亮/闪/呼吸…）
 *   0x08007ad4 s5_chg_led_timer_init     LED 定时器（0x40007000 + NVIC）
 *   0x08008154/0x0800818e/0x08008274/0x0800837a/0x080083a2/0x080083fa/
 *   0x08008416/0x0800841e/0x08008426/0x0800843e/0x08008458 s5_chg_led_pat_*
 *                                        灯型图案族（NOTE(推测): 状态→图案映射）
 *
 * 簇 J：NVIC 中断
 *   0x08006704/0x08006746/0x08006754/0x08006762 s5_chg_irq_enable/pend/clear/prio
 *                                        NVIC 四件套（E000E100 族）
 *   0x080077e8 s5_chg_isr_dispatch       中断入口派发（NOTE(推测)）
 *
 * 簇 K：节拍/延时
 *   0x080077dc s5_chg_tick_read          节拍读（0x20000ce4）
 *   0x080077ec s5_chg_delay              延时（0x200002c4 节拍）
 *   0x08004a60/0x08004a64 s5_chg_milli_* 毫秒级延时对（7/39 行）
 *
 * 簇 L：状态字访问器（0x20000138）
 *   0x08002c04 s5_chg_state_0138         状态读
 *   0x08002c0a s5_chg_state_set          状态写
 *   0x08002f62 s5_chg_chk_2f62           就绪检查 1
 *   0x08004094 s5_chg_chk_4094           就绪检查 2
 *   0x080022a6 s5_chg_state_c24         充电状态读（0x20000c24）
 *
 * 簇 M：大杂烩协议/校验（无池引用、以参数传递工作）
 *   0x08008704/0x08008730/0x080089f0/0x08008b2c/0x08008cbc/0x08008d3c/
 *   0x08008df8/0x08008e1c/0x08008e38    s5_chg_protocol_*（NOTE(推测):
 *                                        与主机的串行协议编解码/CRC——
 *                                        0x8e38/0x8b2c/0x8730 三大函数共 455 行）
 *   0x08002834/0x080027d6/0x08002300    s5_chg_misc_*  杂项（25/27/7 行）
 *   0x08006564/0x080067c4               s5_chg_battery_* 电池参数（136 行）
 */
