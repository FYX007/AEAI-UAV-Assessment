/**
 * @file    app_config.h
 * @brief   全局硬件映射与可调参数（改引脚/限幅/整定值只改这里）
 * @note    目标 MCU：STM32F103RCT6（高密度，256K Flash / 48K RAM，72 MHz）
 */
#ifndef __APP_CONFIG_H
#define __APP_CONFIG_H

/* ========================= 时钟 ========================= */
#define HSE_VALUE_HZ            8000000U
#define SYSCLK_HZ               72000000U
#define TICK_HZ                 1000U        /* SysTick 1 ms 时基 */

/* ========================= 电机 / PWM =========================
 * L298N：ENA(左)←TIM4_CH1(PB6)  ENB(右)←TIM4_CH2(PB7)
 *        IN1=PB12 IN2=PB13 (左)  IN3=PB14 IN4=PB15 (右)
 * PWM 16 kHz：72 MHz / (ARR+1) = 16 kHz -> ARR = 4499
 */
#define MOTOR_TIM               TIM4
#define MOTOR_TIM_CLK           RCC_APB1Periph_TIM4
#define MOTOR_PWM_ARR           4499U
#define MOTOR_PWM_FREQ_HZ       16000U

#define MOTOR_L_PORT            GPIOB
#define MOTOR_L_IN1             GPIO_Pin_12
#define MOTOR_L_IN2             GPIO_Pin_13
#define MOTOR_R_PORT            GPIOB
#define MOTOR_R_IN3             GPIO_Pin_14
#define MOTOR_R_IN4             GPIO_Pin_15

#define MOTOR_PWM_MAX           1000        /* 归一化占空比上限（千分比） */
#define MOTOR_DEADZONE          120         /* 死区：低于此占空比不出力 */
#define MOTOR_SLEW_PER_MS       8           /* 占空比斜坡限幅（防冲击电流） */

/* ========================= 编码器 =========================
 * 左：TIM2_CH1/CH2 = PA0/PA1     右：TIM3_CH1/CH2 = PA6/PA7
 * 编码器接口模式（TI1+TI2 双边沿，4 倍频）
 */
#define ENC_L_TIM               TIM2
#define ENC_R_TIM               TIM3
#define ENC_GEAR_RATIO          30.0f       /* 减速比 1:30（JGB520-333rpm） */
#define ENC_PPR                 11.0f       /* 电机尾轴编码器线数 */
#define ENC_QUADRATURE          4.0f        /* 4 倍频 */
/* 每转（轮轴）计数 = PPR * 减速比 * 倍频 = 1320（理论值） */
#define ENC_CPR                 (ENC_PPR * ENC_GEAR_RATIO * ENC_QUADRATURE)
#define WHEEL_DIAMETER_MM       65.0f
#define WHEEL_CIRC_MM           (3.14159265f * WHEEL_DIAMETER_MM)

/* 理论 mm/count（未标定前使用） */
#define MM_PER_COUNT_THEORY     (WHEEL_CIRC_MM / ENC_CPR)

/* 实测标定值（mm/count）：推车 5 m 后填这里，0.0f = 还没标定。
 * 标定流程见 docs/桌面联调剧本.md §3：
 *   enc reset -> 直推 5 m -> enc 读累计脉冲 -> mm/count = 5000 / counts */
#define MM_PER_COUNT_MEASURED   0.0f

#define MM_PER_COUNT            ((MM_PER_COUNT_MEASURED > 0.0f) ? MM_PER_COUNT_MEASURED : MM_PER_COUNT_THEORY)
#define ENC_WINDOW_MS           10U         /* M 法测速窗口 */

/* ========================= IMU（MPU6050，软件 I2C） ========================= */
#define IMU_I2C_ADDR            0xD0U       /* 7bit 0x68 左移 */
#define IMU_SCL_PORT            GPIOB
#define IMU_SCL_PIN             GPIO_Pin_10
#define IMU_SDA_PORT            GPIOB
#define IMU_SDA_PIN             GPIO_Pin_11
#define IMU_I2C_DELAY_US        3U          /* 约 100 kHz */
#define IMU_CALIB_MS            2000U       /* 上电静止零偏标定 */

/* ========================= 通信 =========================
 * ESP8266：USART2 PA2(TX)/PA3(RX)，RST=PB0，CH_PD=PB1
 * 调试串口：USART1 PA9(TX)/PA10(RX)
 */
#define ESP_UART                USART2
#define ESP_BAUDRATE            115200U
#define ESP_RST_PORT            GPIOB
#define ESP_RST_PIN             GPIO_Pin_0
#define ESP_CHPD_PORT           GPIOB
#define ESP_CHPD_PIN            GPIO_Pin_1

#define DBG_UART                USART1
#define DBG_BAUDRATE            115200U

/* WiFi / TCP 目标（地面站作 TCP Server） */
#define WIFI_SSID               "AEAI-CAR"
#define WIFI_PASSWORD           "12345678"
#define TCP_SERVER_IP           "192.168.4.2"
#define TCP_SERVER_PORT         8899

/* ========================= 控制参数（Q 值整定起点） ========================= */
#define LOOP_SPEED_HZ           50U         /* 速度环 50 Hz */
#define LOOP_CONTROL_HZ         50U         /* 航向环 50 Hz */
#define LOOP_TELEMETRY_HZ       20U         /* 遥测 20 Hz -> 50 ms */
#define LOOP_GOTO_HZ            20U         /* 位置环 20 Hz */

#define DEFAULT_CRUISE_MMPS     200.0f
#define MAX_SPEED_MMPS          600.0f
#define ACCEL_LIMIT_MMPS2       800.0f
#define ARRIVE_TOL_MM           50.0f
#define HEADING_TOL_DEG         1.5f

#define SPD_KP_Q8               384         /* 1.5 * 256 */
#define SPD_KI_Q8               26          /* 0.1 * 256 */
#define HDG_KP_Q8               1024        /* 4.0 * 256 */
#define HDG_KI_Q8               26
#define HDG_KD_Q8               0

/* ========================= 上下限 ========================= */
#define LINK_TIMEOUT_MS         1000U       /* 1 s 无帧 -> 停车 */
#define TELEMETRY_TX_BUF        96U
#define UART_RING_SIZE          512U        /* 2 的幂 */

/* ========================= 桌面调试模式 =========================
 * APP_BENCH_MODE = 1 时：
 *   1. control_tick 不再写电机（避免没电池/架空时控制量乱输出）；
 *   2. 允许调试串口的 `pwm <L> <R>` 指令直接驱动电机（5 s 无新指令自动停车）；
 *   3. 其余功能（IMU、编码器、遥测、命令行）全部照常，便于有线联调与标定。
 * 正式装车/验收时置回 0。
 */
#define APP_BENCH_MODE          0

/* 调试用：置 1 则跳过 imu_init()（用于排查"一进 I2C 初始化就复位"），正常使用置 0 */
#define APP_SKIP_IMU            0

/* 诊断用：置 1 时只做串口 + LED 心跳，不初始化任何外设（电机/编码器/IMU/ESP 都不碰）。
 * 用于二分"是不是某个外设引脚的接线把 NRST 拉低导致复位循环"。正常使用置 0。 */
#define APP_SAFE_BOOT           0

#endif /* __APP_CONFIG_H */
