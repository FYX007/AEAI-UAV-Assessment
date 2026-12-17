/**
 * @file    app_config.h
 * @brief   鍏ㄥ眬纭欢鏄犲皠涓庡彲璋冨弬鏁帮紙鏀瑰紩鑴?闄愬箙/鏁村畾鍊煎彧鏀硅繖閲岋級
 * @note    鐩爣 MCU锛歋TM32F103RCT6锛堥珮瀵嗗害锛?56K Flash / 48K RAM锛?2 MHz锛?
 */
#ifndef __APP_CONFIG_H
#define __APP_CONFIG_H

/* ========================= 鏃堕挓 ========================= */
#define HSE_VALUE_HZ            8000000U
#define SYSCLK_HZ               72000000U
#define TICK_HZ                 1000U        /* SysTick 1 ms 鏃跺熀 */

/* ========================= 鐢垫満 / PWM =========================
 * L298N锛欵NA(宸?鈫怲IM4_CH1(PB6)  ENB(鍙?鈫怲IM4_CH2(PB7)
 *        IN1=PB12 IN2=PB13 (宸?  IN3=PB14 IN4=PB15 (鍙?
 * PWM 16 kHz锛?2 MHz / (ARR+1) = 16 kHz -> ARR = 4499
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

#define MOTOR_PWM_MAX           1000        /* 褰掍竴鍖栧崰绌烘瘮涓婇檺锛堝崈鍒嗘瘮锛?*/
#define MOTOR_DEADZONE          150         /* 实测 12.5V 起转 120（12%），取 150 */

/* 左右轮占空比微调（千分比）：1000 = 不变；用于补偿左右轮个体差异
 * 若右轮明显更"冲"，可把 MOTOR_R_TRIM_PM 调小（如 850）或 L 调大 */
#define MOTOR_L_TRIM_PM         1000
#define MOTOR_R_TRIM_PM         1000
#define MOTOR_SLEW_PER_MS       8           /* 鍗犵┖姣旀枩鍧￠檺骞咃紙闃插啿鍑荤數娴侊級 */

/* ========================= 缂栫爜鍣?=========================
 * 宸︼細TIM2_CH1/CH2 = PA0/PA1     鍙筹細TIM3_CH1/CH2 = PA6/PA7
 * 缂栫爜鍣ㄦ帴鍙ｆā寮忥紙TI1+TI2 鍙岃竟娌匡紝4 鍊嶉锛?
 */
#define ENC_L_TIM               TIM2
#define ENC_R_TIM               TIM3
#define ENC_GEAR_RATIO          30.0f       /* 鍑忛€熸瘮 1:30锛圝GB520-333rpm锛?*/
#define ENC_PPR                 11.0f       /* 鐢垫満灏捐酱缂栫爜鍣ㄧ嚎鏁?*/
#define ENC_QUADRATURE          4.0f        /* 4 鍊嶉 */
/* 姣忚浆锛堣疆杞达級璁℃暟 = PPR * 鍑忛€熸瘮 * 鍊嶉 = 1320锛堢悊璁哄€硷級 */
#define ENC_CPR                 (ENC_PPR * ENC_GEAR_RATIO * ENC_QUADRATURE)
#define WHEEL_DIAMETER_MM       65.0f
#define WHEEL_CIRC_MM           (3.14159265f * WHEEL_DIAMETER_MM)

/* 鐞嗚 mm/count锛堟湭鏍囧畾鍓嶄娇鐢級 */
#define MM_PER_COUNT_THEORY     (WHEEL_CIRC_MM / ENC_CPR)

/* 瀹炴祴鏍囧畾鍊硷紙mm/count锛夛細鎺ㄨ溅 5 m 鍚庡～杩欓噷锛?.0f = 杩樻病鏍囧畾銆?
 * 鏍囧畾娴佺▼瑙?docs/妗岄潰鑱旇皟鍓ф湰.md 搂3锛?
 *   enc reset -> 鐩存帹 5 m -> enc 璇荤疮璁¤剦鍐?-> mm/count = 5000 / counts */
#define MM_PER_COUNT_MEASURED   0.1615f

#define MM_PER_COUNT            ((MM_PER_COUNT_MEASURED > 0.0f) ? MM_PER_COUNT_MEASURED : MM_PER_COUNT_THEORY)
#define ENC_WINDOW_MS           10U         /* M 娉曟祴閫熺獥鍙?*/

/* 编码器计数方向翻转：实测本车两轮"正转时计数为负"（A/B 相序与电机方向相反），
 * 都置 1 即可在软件里取反，不必拆线。某轮若不需要，改成 0。 */
#define ENC_LEFT_INVERT         1
#define ENC_RIGHT_INVERT        0

/* ========================= IMU锛圡PU6050锛岃蒋浠?I2C锛?========================= */
#define IMU_I2C_ADDR            0xD0U       /* 7bit 0x68 宸︾Щ */
#define IMU_SCL_PORT            GPIOB
#define IMU_SCL_PIN             GPIO_Pin_10
#define IMU_SDA_PORT            GPIOB
#define IMU_SDA_PIN             GPIO_Pin_11
#define IMU_I2C_DELAY_US        3U          /* 绾?100 kHz */
#define IMU_CALIB_MS            2000U       /* 涓婄數闈欐闆跺亸鏍囧畾 */

/* ========================= 閫氫俊 =========================
 * ESP8266锛歎SART2 PA2(TX)/PA3(RX)锛孯ST=PB0锛孋H_PD=PB1
 * 璋冭瘯涓插彛锛歎SART1 PA9(TX)/PA10(RX)
 */
#define ESP_UART                USART2
#define ESP_BAUDRATE            115200U
#define ESP_RST_PORT            GPIOB
#define ESP_RST_PIN             GPIO_Pin_0
#define ESP_CHPD_PORT           GPIOB
#define ESP_CHPD_PIN            GPIO_Pin_1

#define DBG_UART                USART1
#define DBG_BAUDRATE            115200U

/* WiFi / TCP 鐩爣锛堝湴闈㈢珯浣?TCP Server锛?*/
#define WIFI_SSID               "YOUR_WIFI_SSID"   /* 改成你自己的热点/路由名 */

/* 1 = ESP 自己开热点（AP 模式，推荐：现场不需要路由器）
 *     PC 连 "AEAI-CAR" 后获得 192.168.4.2，地面站跑 tcp_server 监听 8899
 * 0 = ESP 加入已有热点（STA 模式，需要 WIFI_SSID 那个路由器存在） */
#define ESP_WIFI_AP             0
#define WIFI_PASSWORD           "YOUR_WIFI_PASSWORD"  /* 改成你自己的密码 */
#define TCP_SERVER_IP           "192.168.1.100"   /* 改成地面站那台 PC 的 IP */
#define TCP_SERVER_PORT         8899

/* ========================= 鎺у埗鍙傛暟锛圦 鍊兼暣瀹氳捣鐐癸級 ========================= */
#define LOOP_SPEED_HZ           50U         /* 閫熷害鐜?50 Hz */
#define LOOP_CONTROL_HZ         50U         /* 鑸悜鐜?50 Hz */
#define LOOP_TELEMETRY_HZ       20U         /* 閬ユ祴 20 Hz -> 50 ms */
#define LOOP_GOTO_HZ            20U         /* 浣嶇疆鐜?20 Hz */

#define DEFAULT_CRUISE_MMPS     250.0f
#define MAX_SPEED_MMPS          600.0f
#define ACCEL_LIMIT_MMPS2       800.0f
#define ARRIVE_TOL_MM           50.0f
#define HEADING_TOL_DEG         1.5f

#define SPD_KP_Q8               384         /* 1.5 * 256 */
#define SPD_KI_Q8               26          /* 0.1 * 256 */
#define HDG_KP_Q8               1024        /* 4.0 * 256 */
#define HDG_KI_Q8               26
#define HDG_KD_Q8               256         /* 1.0 * 256：角速率阻尼 */

/* ========================= 涓婁笅闄?========================= */
#define LINK_TIMEOUT_MS         4000U       /* 1 s 鏃犲抚 -> 鍋滆溅 */

/* 链路恢复后：1 = 恢复急停前的模式（GOTO 自动续跑），0 = 一律回 IDLE（需重新下发目标） */
#define LINK_RESUME_MODE        1
#define TELEMETRY_TX_BUF        96U
#define UART_RING_SIZE          512U        /* 2 鐨勫箓 */

/* ========================= 妗岄潰璋冭瘯妯″紡 =========================
 * APP_BENCH_MODE = 1 鏃讹細
 *   1. control_tick 涓嶅啀鍐欑數鏈猴紙閬垮厤娌＄數姹?鏋剁┖鏃舵帶鍒堕噺涔辫緭鍑猴級锛?
 *   2. 鍏佽璋冭瘯涓插彛鐨?`pwm <L> <R>` 鎸囦护鐩存帴椹卞姩鐢垫満锛? s 鏃犳柊鎸囦护鑷姩鍋滆溅锛夛紱
 *   3. 鍏朵綑鍔熻兘锛圛MU銆佺紪鐮佸櫒銆侀仴娴嬨€佸懡浠よ锛夊叏閮ㄧ収甯革紝渚夸簬鏈夌嚎鑱旇皟涓庢爣瀹氥€?
 * 姝ｅ紡瑁呰溅/楠屾敹鏃剁疆鍥?0銆?
 */
#define APP_BENCH_MODE          0

/* 调试模式默认值：0 = 上电进正常模式（闭环 + 心跳保护）
 * 运行时用串口命令 'debug on' 切换（复位后回到这里） */
#define DEBUG_MODE_DEFAULT      0

/* 璋冭瘯鐢細缃?1 鍒欒烦杩?imu_init()锛堢敤浜庢帓鏌?涓€杩?I2C 鍒濆鍖栧氨澶嶄綅"锛夛紝姝ｅ父浣跨敤缃?0 */
#define APP_SKIP_IMU            0

/* 诊断用：置 1 时 imu_init() 完全不访问 I2C 引脚（PB10/PB11），只延时并返回失败。
 * 用于确认"复位是否由访问这两个引脚引起"。正常使用置 0。 */
#define APP_IMU_NO_I2C          0

/* 璇婃柇鐢細缃?1 鏃跺彧鍋氫覆鍙?+ LED 蹇冭烦锛屼笉鍒濆鍖栦换浣曞璁撅紙鐢垫満/缂栫爜鍣?IMU/ESP 閮戒笉纰帮級銆?
 * 鐢ㄤ簬浜屽垎"鏄笉鏄煇涓璁惧紩鑴氱殑鎺ョ嚎鎶?NRST 鎷変綆瀵艰嚧澶嶄綅寰幆"銆傛甯镐娇鐢ㄧ疆 0銆?*/
#define APP_SAFE_BOOT           0

#endif /* __APP_CONFIG_H */
