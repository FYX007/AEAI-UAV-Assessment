/**
 * @file    cli.c
 * @brief   调试串口命令行
 *
 * 为什么需要它：电池坏了/车架空的时候，地面站只能看到「换算后的 mm」，
 * 而**标定每米脉冲必须看原始计数**；用命令行就能边推车边读 encoder_total。
 *
 * 命令一览（`help` 可打印）：
 *   help              打印命令表
 *   stat              一行汇总（帧数/CRC/ESP/模式/位姿/轮速/脉冲总数）
 *   enc               读左右编码器累计脉冲与 10 ms 窗口速度
 *   enc reset         累计脉冲清零（每米脉冲标定前先清零）
 *   imu               IMU 是否应答 + 航向/横滚/俯仰 + 陀螺 Z 轴
 *   pose              位姿（x/y/yaw/v/w）
 *   yaw0              航向置零并清空 odom（起步前调用）
 *   pwm <L> <R>       直接给左右占空比 -1000~1000（**仅 APP_BENCH_MODE=1 可用**）
 *   stop              立即停车
 *   pid <id> <val>    在线改参数（id 见协议文档 §4.3；val 为 Q8.8 定点）
 *   mode              打印当前状态机模式
 *
 * 说明：所有浮点都按定点整数打印（yaw×100、速度 mm/s），避免 %f 拉大代码体积。
 */
#include "cli.h"
#include "app_config.h"
#include "uart_port.h"
#include "delay.h"
#include "motor.h"
#include "encoder.h"
#include "odom.h"
#include "control.h"
#include "fsm.h"
#include "link.h"
#include "imu.h"
#include "imu_fusion.h"
#include "esp8266.h"
#include "protocol.h"
#include "motor_test.h"
#include "main.h"
#include <string.h>

#define CLI_LINE_MAX        96U
#define CLI_ARG_MAX         5U
#define BENCH_PWM_TIMEOUT   5000U       /* 桌面模式 pwm 指令超时自动停车 */

static char     s_line[CLI_LINE_MAX];
static uint8_t  s_len;
static uint8_t  s_bench_active;
static uint32_t s_bench_ms;

/* ---------------- 小工具 ---------------- */
static int cli_atoi(const char *s)
{
    int sign = 1, v = 0, got = 0;

    if (s == 0) { return 0; }
    while (*s == ' ') { s++; }
    if (*s == '-') { sign = -1; s++; }
    else if (*s == '+') { s++; }
    while (*s >= '0' && *s <= '9')
    {
        v = v * 10 + (*s - '0');
        s++;
        got = 1;
    }
    return got ? v * sign : 0;
}

static const char *mode_name(uint8_t m)
{
    switch (m)
    {
    case FSM_IDLE:      return "IDLE";
    case FSM_MANUAL:    return "MANUAL";
    case FSM_GOTO:      return "GOTO";
    case FSM_EMERGENCY: return "EMERGENCY";
    default:            return "?";
    }
}

/* ---------------- 各命令 ---------------- */
static void cmd_help(void)
{
    uart_port_printf("commands:\r\n");
    uart_port_printf("  help | stat | enc [reset] | imu | pose | yaw0\r\n");
    uart_port_printf("  pwm <L> <R>  (bench only) | stop | pid <id> <val> | mode\r\n");
    uart_port_printf("  motor test | motor dead   (direction+encoder self-test)\r\n");
    uart_port_printf("  motor raw <L> <R>         (manual duty -1000..1000)\r\n");
    uart_port_printf("  motor pins                (read back PWM/dir pins)\r\n");
    uart_port_printf("  led on | off | auto       (check PC13 LED)\r\n");
    uart_port_printf("  enc watch [n]             (encoder pin/level/counter watch)\r\n");
    uart_port_printf("  cal <mm>                  (compute mm/count from pushed distance)\r\n");
    uart_port_printf("  esp                       (ESP8266 AT state)\r\n");
    uart_port_printf("  srv <ip>                  (set TCP server ip at runtime)\r\n");
    uart_port_printf("  debug on | off | status    (bench mode: no control loop, ignore heartbeat)\r\n");
}

/* debug on | off | status：调试模式（不跑闭环、忽略心跳超时） */
static void cmd_debug(const char *arg)
{
    if (arg != 0 && strcmp(arg, "on") == 0)
    {
        debug_mode_set(1U);
        uart_port_printf("[dbg] DEBUG MODE ON -- LIFT THE WHEELS! control loop off, heartbeat ignored\r\n");
    }
    else if (arg != 0 && strcmp(arg, "off") == 0)
    {
        motor_test_cancel();
        motor_stop();
        debug_mode_set(0U);
        uart_port_printf("[dbg] DEBUG MODE OFF -- normal control + heartbeat protection\r\n");
    }
    else
    {
        uart_port_printf("[dbg] debug mode = %s\r\n", debug_mode_is_on() ? "ON" : "OFF");
    }
}

static void cmd_stat(void)
{
    pose_t p;
    odom_get(&p);
    uart_port_printf("[stat] imu=%u esp=%u mode=%s dbg=%u frames=%lu crc=%lu hblost=%lu\r\n",
                     (unsigned)imu_is_ok(), (unsigned)esp_is_ready(),
                     mode_name(fsm_mode()),
                     (unsigned)debug_mode_is_on(),
                     (unsigned long)proto_frame_count(),
                     (unsigned long)proto_error_count(),
                     (unsigned long)link_hb_lost_count());
    uart_port_printf("[stat] x=%dmm y=%dmm yaw=%d.%02d v=%dmm/s\r\n",
                     (int)p.x_mm, (int)p.y_mm,
                     (int)p.yaw_deg,
                     (int)((p.yaw_deg < 0.0f ? -p.yaw_deg : p.yaw_deg) * 100.0f) % 100,
                     (int)p.v_mmps);
    uart_port_printf("[stat] encL=%ld encR=%ld vL=%dmm/s vR=%dmm/s\r\n",
                     (long)encoder_total(ENC_LEFT), (long)encoder_total(ENC_RIGHT),
                     (int)encoder_speed_mmps(ENC_LEFT),
                     (int)encoder_speed_mmps(ENC_RIGHT));
}

static void cmd_enc(const char *arg)
{
    if (arg != 0 && strcmp(arg, "reset") == 0)
    {
        encoder_reset_total();
        odom_reset();
        uart_port_printf("[enc] totals cleared\r\n");
        return;
    }
    uart_port_printf("[enc] L total=%ld delta=%d v=%dmm/s | R total=%ld delta=%d v=%dmm/s\r\n",
                     (long)encoder_total(ENC_LEFT), (int)encoder_delta(ENC_LEFT),
                     (int)encoder_speed_mmps(ENC_LEFT),
                     (long)encoder_total(ENC_RIGHT), (int)encoder_delta(ENC_RIGHT),
                     (int)encoder_speed_mmps(ENC_RIGHT));
    uart_port_printf("[enc] mm/count=%d (x0.0001) counts/m=%d (theory)\r\n",
                     (int)(MM_PER_COUNT * 10000.0f),
                     (int)(1000.0f / MM_PER_COUNT));
}

static void cmd_imu(void)
{
    uart_port_printf("[imu] ok=%u yaw=%d.%02d roll=%d.%01d pitch=%d.%01d gz=%d(0.01dps)\r\n",
                     (unsigned)imu_is_ok(),
                     (int)fusion_yaw_deg(),
                     (int)((fusion_yaw_deg() < 0.0f ? -fusion_yaw_deg() : fusion_yaw_deg()) * 100.0f) % 100,
                     (int)fusion_roll_deg(),
                     (int)((fusion_roll_deg() < 0.0f ? -fusion_roll_deg() : fusion_roll_deg()) * 10.0f) % 10,
                     (int)fusion_pitch_deg(),
                     (int)((fusion_pitch_deg() < 0.0f ? -fusion_pitch_deg() : fusion_pitch_deg()) * 10.0f) % 10,
                     (int)(fusion_yaw_rate_dps() * 100.0f));
}

/* enc watch [n]：采样 n 个点（每点 100 ms），打印编码器引脚电平与定时器计数。
 * 判读：手转轮子时，对应 PA0/PA1（左）或 PA6/PA7（右）的电平应翻转，计数应变化；
 *       若电平不变、计数不动 -> 编码器没供电 / A、B 没接到这两个脚 / 线断。
 *       若电平在变但计数不动 -> 引脚不是定时器通道（接错到别的脚）。 */
static void cmd_enc_watch(const char *n_s)
{
    int n = (n_s != 0) ? cli_atoi(n_s) : 20;
    int i;

    if (n < 1)  { n = 1; }
    if (n > 50) { n = 50; }

    uart_port_printf("enc watch: rotate LEFT wheel by hand, then RIGHT. %d samples @100ms\r\n", n);
    uart_port_printf("smp | PA0 PA1 cnt2 | PA6 PA7 cnt3 | totL totR\r\n");
    for (i = 0; i < n; i++)
    {
        uint8_t a0 = GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0);
        uint8_t a1 = GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_1);
        uint8_t a6 = GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_6);
        uint8_t a7 = GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_7);

        uart_port_printf("%3d |  %u   %u  %5d |  %u   %u  %5d | %ld %ld\r\n",
                         i,
                         (unsigned)a0, (unsigned)a1, (int)TIM_GetCounter(TIM2),
                         (unsigned)a6, (unsigned)a7, (int)TIM_GetCounter(TIM3),
                         (long)encoder_total(ENC_LEFT), (long)encoder_total(ENC_RIGHT));
        uart_port_flush(UART_DBG, 60U);
        delay_ms(100);
    }
    uart_port_printf("enc watch done\r\n");
}

/* motor raw <L> <R>：接管电机，直接给占空比（-1000~1000）。
 * 用 motor_test_begin() 让控制环不再覆盖；5 s 无新指令由 cli_watchdog 自动停车。 */
static void cmd_motor_raw(const char *l_s, const char *r_s)
{
    int li = cli_atoi(l_s);
    int ri = cli_atoi(r_s);

    if (li > MOTOR_PWM_MAX)  { li = MOTOR_PWM_MAX; }
    if (li < -MOTOR_PWM_MAX) { li = -MOTOR_PWM_MAX; }
    if (ri > MOTOR_PWM_MAX)  { ri = MOTOR_PWM_MAX; }
    if (ri < -MOTOR_PWM_MAX) { ri = -MOTOR_PWM_MAX; }

    debug_mode_set(1U);                 /* 手动给占空比：进入调试模式 */
    motor_test_begin();                 /* 控制环让位 */
    motor_set_bench((int16_t)li, (int16_t)ri);
    s_bench_active = 1;
    s_bench_ms = millis();
    uart_port_printf("[motor] raw L=%d R=%d applied (5 s auto-stop, 'stop' to end)\r\n", li, ri);
}

/* motor pins：回读 PWM 比较值、方向脚电平、定时器是否在跑。
 * 判读：给了占空比后 CCR 应该变大、方向脚应有电平翻转；
 *       若 CCR=0 -> PWM 没写进寄存器（固件问题）；若 CCR 对但 IN 全 0 -> 方向脚没输出。 */
static void cmd_motor_pins(void)
{
    uint8_t in1 = GPIO_ReadOutputDataBit(MOTOR_L_PORT, MOTOR_L_IN1);
    uint8_t in2 = GPIO_ReadOutputDataBit(MOTOR_L_PORT, MOTOR_L_IN2);
    uint8_t in3 = GPIO_ReadOutputDataBit(MOTOR_R_PORT, MOTOR_R_IN3);
    uint8_t in4 = GPIO_ReadOutputDataBit(MOTOR_R_PORT, MOTOR_R_IN4);

    uart_port_printf("[pins] TIM4 CR1=%u  CCR1=%u CCR2=%u  ARR=%u\r\n",
                     (unsigned)(MOTOR_TIM->CR1 & 0x01U),
                     (unsigned)TIM_GetCapture1(MOTOR_TIM),
                     (unsigned)TIM_GetCapture2(MOTOR_TIM),
                     (unsigned)MOTOR_TIM->ARR);
    uart_port_printf("[pins] IN1=%u IN2=%u IN3=%u IN4=%u | applied L=%d R=%d | TIM4 EN=%u\r\n",
                     (unsigned)in1, (unsigned)in2, (unsigned)in3, (unsigned)in4,
                     (int)motor_get_left(), (int)motor_get_right(),
                     (unsigned)((MOTOR_TIM->CR1 & 0x01U) ? 1U : 0U));
}

/* cal <距离mm>：用当前累计脉冲算出 mm/count，并打印可直接粘贴的宏定义。
 * 用法：yaw0 清零 -> 手推车走已知距离（过程中不需要串口）-> 插线 -> cal 5000 */
static void cmd_cal(const char *mm_s)
{
    int   dist = cli_atoi(mm_s);
    long  tl   = (long)encoder_total(ENC_LEFT);
    long  tr   = (long)encoder_total(ENC_RIGHT);
    long  avg;
    long  mmpc_x10000;

    if (dist < 100)
    {
        uart_port_printf("usage: yaw0 -> push car a known distance -> cal <distance_mm>\r\n");
        return;
    }
    if (tl == 0L && tr == 0L)
    {
        uart_port_printf("[cal] totals are 0 -> did you run yaw0 and actually push the car?\r\n");
        return;
    }

    avg = (tl + tr) / 2L;
    if (avg == 0L) { avg = (tl != 0L) ? tl : tr; }
    if (avg < 0L)  { avg = -avg; }

    mmpc_x10000 = (long)(((int64_t)dist * 10000) / avg);

    uart_port_printf("[cal] distance=%d mm  counts: L=%ld R=%ld  avg=%ld\r\n",
                     dist, tl, tr, avg);
    uart_port_printf("[cal] mm/count: L=%ld R=%ld avg=%ld (x0.0001)\r\n",
                     (long)(tl != 0L ? ((int64_t)dist * 10000 / tl) : 0),
                     (long)(tr != 0L ? ((int64_t)dist * 10000 / tr) : 0),
                     mmpc_x10000);
    if (tl != 0L && tr != 0L)
    {
        long d = tl - tr;
        if (d < 0L) { d = -d; }
        uart_port_printf("[cal] L/R count diff = %ld/1000 (%ld permille)\r\n",
                         (long)(d * 1000L / avg), (long)(d * 1000L / avg));
    }
    uart_port_printf("[cal] paste into app_config.h:\r\n");
    uart_port_printf("      #define MM_PER_COUNT_MEASURED   %ld.%04ldf\r\n",
                     mmpc_x10000 / 10000L, mmpc_x10000 % 10000L);
    uart_port_printf("[cal] then: yaw0; push 2000 mm; pose  -> x should be ~2000\r\n");
}

/* esp：打印 ESP8266 AT 状态机的当前状态（诊断蓝牙/AT 问题） */
static void cmd_esp(void)
{
    esp_dump_status();
}

/* srv <ip>：运行时改 WiFi/TCP 服务器地址（手机热点 IP 变化时用，不用重烧） */
static void cmd_srv(const char *ip)
{
    if (ip != 0 && ip[0] != '\0')
    {
        esp_set_server_ip(ip);
    }
    else
    {
        uart_port_printf("usage: srv <ip>   e.g. srv 192.168.43.1\r\n");
    }
}

static void cmd_pose(void)
{
    pose_t p;
    odom_get(&p);
    uart_port_printf("[pose] x=%d y=%d yaw=%d.%02d v=%d w=%d(0.01dps)\r\n",
                     (int)p.x_mm, (int)p.y_mm,
                     (int)p.yaw_deg,
                     (int)((p.yaw_deg < 0.0f ? -p.yaw_deg : p.yaw_deg) * 100.0f) % 100,
                     (int)p.v_mmps, (int)(p.w_dps * 100.0f));
}

static void cmd_yaw0(void)
{
    fusion_set_yaw(0.0f);
    odom_reset();
    odom_set(0.0f, 0.0f, 0.0f);
    encoder_reset_total();
    uart_port_printf("[yaw0] yaw=0, odom cleared\r\n");
}

static void cmd_pwm(const char *l, const char *r)
{
#if APP_BENCH_MODE
    int li = cli_atoi(l);
    int ri = cli_atoi(r);

    if (li > MOTOR_PWM_MAX)  { li = MOTOR_PWM_MAX; }
    if (li < -MOTOR_PWM_MAX) { li = -MOTOR_PWM_MAX; }
    if (ri > MOTOR_PWM_MAX)  { ri = MOTOR_PWM_MAX; }
    if (ri < -MOTOR_PWM_MAX) { ri = -MOTOR_PWM_MAX; }

    motor_set_bench((int16_t)li, (int16_t)ri);
    s_bench_active = 1;
    s_bench_ms = millis();
    uart_port_printf("[pwm] L=%d R=%d  (auto-stop after 5 s idle)\r\n", li, ri);
#else
    (void)l; (void)r;
    uart_port_printf("[pwm] disabled: set APP_BENCH_MODE=1 in app_config.h and rebuild\r\n");
#endif
}

static void cmd_pid(const char *id_s, const char *val_s)
{
    int id = cli_atoi(id_s);
    int val = cli_atoi(val_s);

    if (id < 1 || id > 5)
    {
        uart_port_printf("[pid] id must be 1..5\r\n");
        return;
    }
    control_set_param((uint8_t)id, (int32_t)val);
    uart_port_printf("[pid] id=%d val=%d applied\r\n", id, val);
}

/* led on|off|auto：强制点亮/熄灭/恢复心跳，用来确认板上 LED 到底接在哪个脚 */
static void cmd_led(const char *arg)
{
    if (arg != 0 && strcmp(arg, "on") == 0)        { board_led_set(1U); uart_port_printf("[led] forced ON\r\n"); }
    else if (arg != 0 && strcmp(arg, "off") == 0)  { board_led_set(2U); uart_port_printf("[led] forced OFF\r\n"); }
    else if (arg != 0 && strcmp(arg, "auto") == 0) { board_led_set(0U); uart_port_printf("[led] back to heartbeat\r\n"); }
    else { uart_port_printf("usage: led on | led off | led auto\r\n"); }
}

/* motor test / motor dead：电机方向 + 编码器自检 */
static const char *g_arg1 = "0";
static const char *g_arg2 = "0";

static void cmd_motor(const char *sub)
{
    if (sub == 0)
    {
        uart_port_printf("usage: motor test | motor dead\r\n");
        return;
    }
    if (strcmp(sub, "test") == 0)
    {
        motor_test_start_dir();
    }
    else if (strcmp(sub, "dead") == 0)
    {
        motor_test_start_deadzone();
    }
    else if (strcmp(sub, "raw") == 0)
    {
        cmd_motor_raw(g_arg1, g_arg2);
    }
    else if (strcmp(sub, "pins") == 0)
    {
        cmd_motor_pins();
    }
    else
    {
        uart_port_printf("[motor] unknown sub: %s (use test | dead)\r\n", sub);
    }
}

/* ---------------- 分发 ---------------- */
static void cli_exec(void)
{
    char *argv[CLI_ARG_MAX];
    uint8_t argc = 0;
    char *p = s_line;

    s_line[s_len] = '\0';
    s_len = 0;

    while (*p != '\0' && argc < CLI_ARG_MAX)
    {
        while (*p == ' ' || *p == '\t') { *p++ = '\0'; }
        if (*p == '\0') { break; }
        argv[argc++] = p;
        while (*p != '\0' && *p != ' ' && *p != '\t') { p++; }
    }
    if (argc == 0) { return; }

    if (strcmp(argv[0], "help") == 0)      { cmd_help(); }
    else if (strcmp(argv[0], "stat") == 0) { cmd_stat(); }
    else if (strcmp(argv[0], "enc") == 0)  { if (argc > 1 && strcmp(argv[1], "watch") == 0)
                                             { cmd_enc_watch((argc > 2) ? argv[2] : 0); }
                                             else { cmd_enc((argc > 1) ? argv[1] : 0); } }
    else if (strcmp(argv[0], "imu") == 0)  { cmd_imu(); }
    else if (strcmp(argv[0], "pose") == 0) { cmd_pose(); }
    else if (strcmp(argv[0], "yaw0") == 0) { cmd_yaw0(); }
    else if (strcmp(argv[0], "pwm") == 0)  { cmd_pwm((argc > 1) ? argv[1] : "0",
                                                   (argc > 2) ? argv[2] : "0"); }
    else if (strcmp(argv[0], "stop") == 0) { motor_test_cancel(); motor_stop(); s_bench_active = 0;
                                             uart_port_printf("[stop] ok\r\n"); }
    else if (strcmp(argv[0], "pid") == 0)  { cmd_pid((argc > 1) ? argv[1] : "0",
                                                   (argc > 2) ? argv[2] : "0"); }
    else if (strcmp(argv[0], "mode") == 0) { uart_port_printf("[mode] %s\r\n", mode_name(fsm_mode())); }
    else if (strcmp(argv[0], "debug") == 0) { cmd_debug((argc > 1) ? argv[1] : 0); }
    else if (strcmp(argv[0], "esp") == 0)  { cmd_esp(); }
    else if (strcmp(argv[0], "srv") == 0)  { cmd_srv((argc > 1) ? argv[1] : 0); }
    else if (strcmp(argv[0], "cal") == 0)  { cmd_cal((argc > 1) ? argv[1] : "0"); }
    else if (strcmp(argv[0], "led") == 0)  { cmd_led((argc > 1) ? argv[1] : 0); }
    else if (strcmp(argv[0], "motor") == 0) { g_arg1 = (argc > 2) ? argv[2] : "0";
                                             g_arg2 = (argc > 3) ? argv[3] : "0";
                                             cmd_motor((argc > 1) ? argv[1] : 0); }
    else { uart_port_printf("[cli] unknown: %s (try help)\r\n", argv[0]); }
}

void cli_init(void)
{
    s_len = 0;
    s_line[0] = '\0';
    s_bench_active = 0;
    s_bench_ms = 0;
}

void cli_feed(const uint8_t *data, uint16_t len)
{
    uint16_t i;

    if (data == 0) { return; }

    for (i = 0; i < len; i++)
    {
        char c = (char)data[i];

        if (c == '\r' || c == '\n')
        {
            uart_port_printf("\r\n");
            cli_exec();
            continue;
        }
        if (c == 0x08 || c == 0x7F)          /* 退格：删一个字符并回显 */
        {
            if (s_len > 0U)
            {
                s_len--;
                uart_port_printf("\b \b");
            }
            continue;
        }
        if (c < 0x20 || c > 0x7E) { continue; }   /* 忽略不可打印字符 */

        if (s_len < CLI_LINE_MAX - 1U)
        {
            s_line[s_len++] = c;
            (void)uart_port_write(UART_DBG, (const uint8_t *)&c, 1U);   /* 本地回显 */
        }
    }
}

void cli_watchdog(void)
{
    if (s_bench_active != 0U)
    {
        if ((millis() - s_bench_ms) > BENCH_PWM_TIMEOUT)
        {
            motor_stop();
            motor_test_end();          /* 交还电机控制权 */
            s_bench_active = 0;
            uart_port_printf("[pwm] no new command in 5 s -> auto stop\r\n");
        }
    }
}
