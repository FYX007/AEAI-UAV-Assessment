/**
 * @file    main.c
 * @brief   小车端主程序（STM32F103RCT6 + L298N + MPU6050 + ESP8266）
 *
 * 任务划分（全部跑在非阻塞时间片里，见 scheduler.c）：
 *   1 kHz   motor_update   占空比斜坡 -> PWM                  （保证平稳起步）
 *   100 Hz  task_imu       MPU6050 读取 + 姿态互补滤波
 *   100 Hz  encoder_update M 法测速（10 ms 窗口）
 *    50 Hz  control_tick   航向环 + 速度环 + 位置环
 *    20 Hz  link_task_20hz 遥测上报
 *     2 Hz  task_health    调试口打印健康信息（帧率/CRC 错误）
 *   2 ms    link_poll      串口搬运 + ESP AT 状态机 + 心跳监护
 */
#include "main.h"
#include "delay.h"
#include "motor.h"
#include "encoder.h"
#include "imu.h"
#include "imu_fusion.h"
#include "uart_port.h"
#include "esp8266.h"
#include "protocol.h"
#include "odom.h"
#include "control.h"
#include "fsm.h"
#include "link.h"
#include "cli.h"
#include "motor_test.h"
#include "scheduler.h"

static imu_data_t s_imu;
static float      s_dt_imu = 0.01f;      /* 100 Hz */

/* ---------------- 任务实现 ---------------- */

static void task_motor(void)
{
    motor_update();
}

static void task_imu(void)
{
    uint8_t moving;
    float gx, gy, gz;

    if (imu_read(&s_imu) != 0U) { return; }

    /* 静止判据要同时看陀螺：车被原地转（或手转）时轮子不滚动，
     * 只看编码器会误判为静止 -> ZUPT 把陀螺积分衰减 20 倍（转 90° 只剩 8°）。 */
    gx = s_imu.gyro_dps[0]; if (gx < 0.0f) { gx = -gx; }
    gy = s_imu.gyro_dps[1]; if (gy < 0.0f) { gy = -gy; }
    gz = s_imu.gyro_dps[2]; if (gz < 0.0f) { gz = -gz; }

    moving = encoder_is_moving();
    if (gx > 1.5f || gy > 1.5f || gz > 1.5f) { moving = 1U; }

    fusion_zupt((moving == 0U) ? 1U : 0U);
    fusion_update(s_imu.gyro_dps[0], s_imu.gyro_dps[1], s_imu.gyro_dps[2],
                  s_imu.acc_g[0], s_imu.acc_g[1], s_imu.acc_g[2],
                  s_dt_imu);
}

static void task_encoder(void)
{
    static uint32_t last;
    uint32_t now = millis();

    if ((now - last) >= ENC_WINDOW_MS)
    {
        last = now;
        encoder_update();
    }
}

static void task_control(void)
{
    static uint32_t last;
    uint32_t now = millis();
    float dt;

    if (last == 0U) { last = now - 20U; }
    dt = (float)(now - last) / 1000.0f;
    if (dt <= 0.0f) { return; }
    last = now;

    /* 位姿推算：编码器线速度 + IMU 航向 */
    odom_update(encoder_speed_mmps(ENC_LEFT), encoder_speed_mmps(ENC_RIGHT),
                fusion_yaw_deg(), fusion_yaw_rate_dps(), dt);

    control_tick(dt);
}

/* LED 控制：0 = 自动心跳（默认），1 = 强制点亮，2 = 强制熄灭。
 * 板上 LED 是低电平点亮（PC13 → LED 阴极），所以"点亮"= 输出低。 */
static uint8_t s_led_mode = 0;

void board_led_set(uint8_t mode)
{
    s_led_mode = mode;
    if (mode == 1U)      { GPIO_ResetBits(GPIOC, GPIO_Pin_13); }   /* 点灯 */
    else if (mode == 2U) { GPIO_SetBits(GPIOC, GPIO_Pin_13); }     /* 灭灯 */
}

uint8_t board_led_get(void)
{
    return s_led_mode;
}

/* 主循环里调用：自动模式下 512 ms 翻转一次（≈1 Hz 心跳） */
void board_led_poll(void)
{
    if (s_led_mode == 0U)
    {
        GPIO_WriteBit(GPIOC, GPIO_Pin_13, (millis() & 0x200U) ? Bit_SET : Bit_RESET);
    }
}

static void task_health(void)
{
    pose_t p;
    odom_get(&p);
    uart_port_printf("[car] x=%dmm y=%dmm yaw=%d.%02d deg v=%dmm/s mode=%u frames=%lu crc=%lu esp=%u\r\n",
                     (int)p.x_mm, (int)p.y_mm,
                     (int)(p.yaw_deg), (int)((p.yaw_deg < 0 ? -p.yaw_deg : p.yaw_deg) * 100) % 100,
                     (int)p.v_mmps, (unsigned)fsm_mode(),
                     (unsigned long)proto_frame_count(),
                     (unsigned long)proto_error_count(),
                     (unsigned)esp_is_ready());
    /* LED 自证：PC13 实际输出电平（1=高=灭，0=低=亮）+ 当前模式 + 毫秒计数。
     * 若这里 led 在 1/0 之间跳变而肉眼看不到亮，就是硬件侧问题（灯不在 PC13/坏了/跳线帽没插）。 */
    uart_port_printf("[led] out=%u mode=%u ms=%lu\r\n",
                     (unsigned)GPIO_ReadOutputDataBit(GPIOC, GPIO_Pin_13),
                     (unsigned)s_led_mode,
                     (unsigned long)millis());
}

/* ---------------- 初始化 ---------------- */

/* 打印并清除本次复位的原因：能直接区分"看门狗复位/引脚复位/上电/软件复位"。
 * 反复打印横幅 = 复位循环，这一行就是判据。 */
static void print_reset_reason(void)
{
    uart_port_printf("[rst] reason:");
    if (RCC_GetFlagStatus(RCC_FLAG_PORRST) != RESET)  { uart_port_printf(" POR(power-on)"); }
    if (RCC_GetFlagStatus(RCC_FLAG_PINRST) != RESET)  { uart_port_printf(" PIN(nRST)"); }
    if (RCC_GetFlagStatus(RCC_FLAG_SFTRST) != RESET)  { uart_port_printf(" SW"); }
    if (RCC_GetFlagStatus(RCC_FLAG_IWDGRST) != RESET) { uart_port_printf(" IWDG(watchdog)"); }
    if (RCC_GetFlagStatus(RCC_FLAG_WWDGRST) != RESET) { uart_port_printf(" WWDG"); }
    if (RCC_GetFlagStatus(RCC_FLAG_LPWRRST) != RESET) { uart_port_printf(" LPWR"); }
    uart_port_printf("\r\n");
    RCC_ClearFlag();
}

static void board_init(void)
{
    GPIO_InitTypeDef gpio;

    /* 调试指示灯：PC13，低电平点亮（板载 LED 负极接 PC13） */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOC, ENABLE);
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_Pin   = GPIO_Pin_13;
    GPIO_Init(GPIOC, &gpio);
    GPIO_SetBits(GPIOC, GPIO_Pin_13);
}

/* 同步标记：把一行发完再返回。这样即使随后发生复位，最后一条也一定已经发出去了，
 * 复盘时"最后一条 [mN]"就是复位发生的精确位置。 */
static void mark(const char *s)
{
    uart_port_printf("%s", s);
    uart_port_flush(UART_DBG, 80U);
}

int main(void)
{
    uint8_t i;

    /* 1) 基础时基（SystemInit 已在启动文件里把 HCLK 配到 72 MHz） */
    delay_init();
    board_init();

    /* 2) 驱动层 */
    motor_init();
    encoder_init();
    uart_port_init();

    print_reset_reason();   /* 先报复位原因，再看后面走到哪 */
    mark("[m1] uart ok\r\n");

    /* 2.5) 上电横幅：USART1 与 USART2 同时发 3 遍。
     * 目的：不管 USB-TTL 接的是调试口(PA9/PA10) 还是通信口(PA2/PA3)，
     *       都能立刻看到输出，避免"烧录成功但串口没字"时无从下手。
     * 同时也打印 SystemCoreClock：72000000 说明 HSE+PLL 正常，
     * 如果是 8000000 说明外部晶振没起振（回落到了内部 HSI）。 */
    for (i = 0; i < 3U; i++)
    {
        uart_port_printf("\r\n==== AEAI car boot ==== (%u/3)\r\n", (unsigned)(i + 1U));
        uart_port_printf("sysclk=%u Hz  bench=%u\r\n",
                         (unsigned)SystemCoreClock, (unsigned)APP_BENCH_MODE);
        (void)uart_port_write(UART_ESP, (const uint8_t *)"\r\n[UART2] AEAI car boot\r\n", 23U);
        uart_port_poll();                 /* 立刻把 DMA 推起来 */
        delay_ms(120);
        uart_port_poll();
    }

    mark("[m2] banner done\r\n");

#if APP_SAFE_BOOT
    /* ---- 最小安全启动：不碰任何外设引脚，只做 LED 心跳 + 心跳打印 ---- */
    mark("[safe] SAFE BOOT: no peripherals will be touched\r\n");
    while (1)
    {
        static uint32_t last_ms = 0;
        uint32_t now = millis();
        if ((now - last_ms) >= 500U)
        {
            last_ms = now;
            uart_port_printf("[safe] alive ms=%lu led=%u\r\n",
                             (unsigned long)now,
                             (unsigned)GPIO_ReadOutputDataBit(GPIOC, GPIO_Pin_13));
            uart_port_flush(UART_DBG, 50U);
        }
        board_led_poll();
        IWDG->KR = 0x0000AAAAU;
    }
#endif

    /* 3) 传感器（imu_init 内部做 2 s 静止零偏标定，必须先保证车不动）
     *    这块最耗时（约 3 s）：若复位循环发生在这里，最后看到的就是 "[init] imu start"。 */
    mark("[m3] imu start\r\n");
#if APP_SKIP_IMU
    uart_port_printf("[init] imu SKIPPED by APP_SKIP_IMU=1\r\n");
#else
    (void)imu_init();
#endif
    mark("[m4] imu done\r\n");
    fusion_init();
    fusion_set_yaw(0.0f);

    /* 4) 应用层 */
    mark("[m5] app start\r\n");
    odom_init();
    odom_reset();
    fsm_init();
    control_init();
    mark("[m6] odom/fsm/control done\r\n");
    link_init();
    cli_init();
    mark("[m7] link/cli done\r\n");
    esp_init();
    mark("[m8] esp_init done\r\n");
    uart_port_printf("[init] app done\r\n");

    uart_port_printf("\r\n---- init done ----\r\n");
    uart_port_printf("imu=%u cpr=%d mm/count=%d/10000 bench=%u\r\n",
                     (unsigned)imu_is_ok(),
                     (int)(ENC_CPR),
                     (int)(MM_PER_COUNT * 10000.0f),
                     (unsigned)APP_BENCH_MODE);
    uart_port_printf("debug_mode=%u (type 'debug on' for bench testing)\r\n",
                     (unsigned)debug_mode_is_on());
    uart_port_printf("type 'help' + Enter for commands\r\n");

    /* 5) 时间片注册 */
    sched_init();
    (void)sched_add(task_motor,   1U);
    (void)sched_add(task_imu,     10U);
    (void)sched_add(task_encoder, 10U);
    (void)sched_add(task_control, 20U);
    (void)sched_add(link_task_20hz, 50U);
    (void)sched_add(task_health,  500U);
    (void)sched_add(cli_watchdog, 100U);      /* 桌面模式 pwm 超时自动停车 */
    (void)sched_add(motor_test_poll, 10U);    /* 电机/编码器自检状态机 */

    /* 6) 主循环 */
    mark("[m9] sched registered, loop start\r\n");

    while (1)
    {
        sched_run();
        link_poll();            /* 2 ms 级别的搬运，放在主循环里每圈都跑 */
        board_led_poll();       /* 自动心跳 / 命令行强制点亮 */
        IWDG->KR = 0x0000AAAAU; /* 喂硬件看门狗（未启用时无副作用） */
    }
}
