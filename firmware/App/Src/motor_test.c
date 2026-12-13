/**
 * @file    motor_test.c
 * @brief   电机旋转方向 + 编码器功能自检（非阻塞状态机）
 *
 * 为什么要非阻塞：PWM 输出靠 motor_update() 每次主循环刷 1 ms，
 * 如果在命令行里 delay_ms() 卡住，motor_update 不跑，电机根本转不起来。
 * 所以整个自检拆成状态机，由 scheduler 每 10 ms 推进一步。
 *
 * 判定逻辑：
 *   驱动「左通道」正转 900 ms → 左编码器计数应显著 **增加**；
 *   驱动「左通道」反转 900 ms → 左编码器计数应显著 **减少**；
 *   右轮同理。两个方向都符合 → 方向与编码器一致（OK）；
 *   两个方向都反 → 编码器 A/B 接反（或编码器装反）；
 *   两个方向都不动 → 编码器无信号 / 电机没电 / ENA 跳线帽没拔；
 *   只有单向异常 → 接线或机械问题。
 *
 * 输出全部 ASCII（Keil AC5 对中文字符串字面量会报 #870-D）。
 */
#include "motor_test.h"
#include "app_config.h"
#include "motor.h"
#include "encoder.h"
#include "uart_port.h"
#include "delay.h"

#define MT_POLL_MS          10U
#define MT_WARN_MS          3000U       /* 先倒计时 3 s，让人来得及把轮子架空 */
#define MT_TIMEOUT_MS       45000U      /* 总超时兜底 */
#define MT_DIR_DUTY         500         /* 50% 占空比：低速电机也能产生足够脉冲 */
#define MT_DIR_RUN_MS       1200U       /* 1.2 s：给慢速轮子足够转数 */
#define MT_DIR_PAUSE_MS     400U
#define MT_ENC_MIN          150L        /* 判定「确实转了」的最小计数 */
#define MT_CROSS_MIN        120L        /* 判定「另一轮也转了」的阈值 */

#define MT_DEAD_MIN_CNT     20L
#define MT_DEAD_START       60
#define MT_DEAD_STEP        30
#define MT_DEAD_END         420
#define MT_DEAD_MS          400U

typedef enum { MT_IDLE = 0U, MT_WARN = 1U, MT_RUN = 2U } mt_state_t;
typedef enum { MTM_NONE = 0U, MTM_DIR = 1U, MTM_DEAD = 2U } mt_mode_t;

typedef struct
{
    int16_t  duty_l;
    int16_t  duty_r;
    uint16_t ms;
    uint8_t  capture;       /* 0 = 不采样；1..4 = 存到 s_delta[capture-1] */
    uint8_t  prompt;        /* 0 = 不提示；1..4 = 打印观察指引 */
} mt_step_t;

/* 9 步：停 → 左正 → 停 → 左反 → 停 → 右正 → 停 → 右反 → 停 */
static const mt_step_t s_dir_steps[] =
{
    {    0,    0, MT_DIR_PAUSE_MS, 0, 0 },
    { MT_DIR_DUTY, 0, MT_DIR_RUN_MS, 1, 1 },
    {    0,    0, MT_DIR_PAUSE_MS, 0, 0 },
    {-MT_DIR_DUTY, 0, MT_DIR_RUN_MS, 2, 2 },
    {    0,    0, MT_DIR_PAUSE_MS, 0, 0 },
    {    0, MT_DIR_DUTY, MT_DIR_RUN_MS, 3, 3 },
    {    0,    0, MT_DIR_PAUSE_MS, 0, 0 },
    {    0, -MT_DIR_DUTY, MT_DIR_RUN_MS, 4, 4 },
    {    0,    0, MT_DIR_PAUSE_MS, 0, 0 },
};

#define MT_DIR_NSTEPS   (sizeof(s_dir_steps) / sizeof(s_dir_steps[0]))

static mt_state_t s_state;
static mt_mode_t  s_mode;
static uint32_t   s_start_ms;       /* 整个自检的起点（超时用） */
static uint32_t   s_step_ms;        /* 当前这一步的起点 */
static uint8_t    s_step;
static int32_t    s_cnt_l;          /* 进入采样窗口时的计数 */
static int32_t    s_cnt_r;
static int32_t    s_delta[4][2];    /* [0]L正 [1]L反 [2]R正 [3]R反 -> {左计数, 右计数} */
static int16_t    s_dead_l;
static int16_t    s_dead_r;

/* ---------------- 小工具 ---------------- */
static const char *verdict_text(int32_t fwd, int32_t bwd)
{
    if (fwd >= MT_ENC_MIN && bwd <= -MT_ENC_MIN)  { return "OK"; }
    if (fwd <= -MT_ENC_MIN && bwd >= MT_ENC_MIN)  { return "ENC REVERSED"; }
    if (fwd < MT_ENC_MIN && fwd > -MT_ENC_MIN &&
        bwd < MT_ENC_MIN && bwd > -MT_ENC_MIN)    { return "NO ENC SIGNAL"; }
    return "INCONSISTENT";
}

static int32_t abs32(int32_t v) { return (v < 0) ? -v : v; }

static void prompt_observe(uint8_t code)
{
    switch (code)
    {
    case 1: uart_port_printf("[mt] LEFT wheel FORWARD  (+300) ... watch: only LEFT, toward car front\r\n"); break;
    case 2: uart_port_printf("[mt] LEFT wheel BACKWARD (-300) ... watch: only LEFT, toward car rear\r\n");  break;
    case 3: uart_port_printf("[mt] RIGHT wheel FORWARD (+300) ... watch: only RIGHT, toward car front\r\n"); break;
    case 4: uart_port_printf("[mt] RIGHT wheel BACKWARD(-300) ... watch: only RIGHT, toward car rear\r\n");  break;
    default: break;
    }
}

static void finish(void)
{
    motor_set_bench(0, 0);
    motor_stop();
    motor_test_end();
    s_state = MT_IDLE;
    s_mode  = MTM_NONE;
}

/* ---------------- 方向 + 编码器：逐步骤执行 ---------------- */
static void dir_enter_step(void)
{
    const mt_step_t *st = &s_dir_steps[s_step];

    motor_set_bench(st->duty_l, st->duty_r);
    s_step_ms = millis();

    if (st->capture != 0U)
    {
        s_cnt_l = encoder_total(ENC_LEFT);
        s_cnt_r = encoder_total(ENC_RIGHT);
    }
    if (st->prompt != 0U)
    {
        uart_port_printf("[mt] step %u/%u ", (unsigned)(s_step + 1), (unsigned)MT_DIR_NSTEPS);
        prompt_observe(st->prompt);
    }
}

static void dir_finish_step(void)
{
    const mt_step_t *st = &s_dir_steps[s_step];

    if (st->capture != 0U)
    {
        uint8_t idx = (uint8_t)(st->capture - 1U);
        s_delta[idx][0] = encoder_total(ENC_LEFT)  - s_cnt_l;
        s_delta[idx][1] = encoder_total(ENC_RIGHT) - s_cnt_r;
        uart_port_printf("[mt]   dL=%ld dR=%ld counts\r\n",
                         (long)s_delta[idx][0], (long)s_delta[idx][1]);
    }

    s_step++;
    if (s_step >= MT_DIR_NSTEPS) { s_step = MT_DIR_NSTEPS; }
}

static void dir_report(void)
{
    int32_t fl = s_delta[0][0], bl = s_delta[1][0];
    int32_t fr = s_delta[2][1], br = s_delta[3][1];
    int32_t cross_l = s_delta[0][1];    /* 左通道正转时右轮的增量 */
    int32_t cross_r = s_delta[2][0];    /* 右通道正转时左轮的增量 */
    const char *vl = verdict_text(fl, bl);
    const char *vr = verdict_text(fr, br);

    uart_port_printf("\r\n================ MOTOR / ENCODER SELF-TEST ================\r\n");
    uart_port_printf("wheel |  fwd window  |  bwd window  | verdict\r\n");
    uart_port_printf("------+--------------+--------------+---------------------\r\n");
    uart_port_printf("LEFT  | %+10ld   | %+10ld   | %s\r\n", (long)fl, (long)bl, vl);
    uart_port_printf("RIGHT | %+10ld   | %+10ld   | %s\r\n", (long)fr, (long)br, vr);
    uart_port_printf("----------------------------------------------------------\r\n");
    uart_port_printf("rot est  : L=%ld.%02ld rev  R=%ld.%02ld rev   (per %u ms window)\r\n",
                     (long)(fl / (long)ENC_CPR),
                     (long)(((fl < 0 ? -fl : fl) * 100L / (long)ENC_CPR) % 100L),
                     (long)(fr / (long)ENC_CPR),
                     (long)(((fr < 0 ? -fr : fr) * 100L / (long)ENC_CPR) % 100L),
                     (unsigned)MT_DIR_RUN_MS);
    uart_port_printf("speed est: L=%ld mm/s  R=%ld mm/s  (mm/count=%ld/10000)\r\n",
                     (long)((fl * MM_PER_COUNT) * 1000.0f / MT_DIR_RUN_MS),
                     (long)((fr * MM_PER_COUNT) * 1000.0f / MT_DIR_RUN_MS),
                     (long)(MM_PER_COUNT * 10000.0f));

    /* 通道接反检测：驱动左通道时右轮反而动得更多 */
    if (abs32(cross_l) >= MT_CROSS_MIN && abs32(cross_l) > 2L * abs32(fl))
    {
        uart_port_printf("!! LEFT channel drove the RIGHT encoder -> check PB6/PB7 & IN1-IN4 wiring\r\n");
    }
    if (abs32(cross_r) >= MT_CROSS_MIN && abs32(cross_r) > 2L * abs32(fr))
    {
        uart_port_printf("!! RIGHT channel drove the LEFT encoder -> check PB6/PB7 & IN1-IN4 wiring\r\n");
    }

    uart_port_printf("\r\nhow to fix:\r\n");
    uart_port_printf("  ENC REVERSED  -> swap that encoder's A/B wires (or negate sign in encoder.c)\r\n");
    uart_port_printf("  NO ENC SIGNAL -> check encoder VCC/GND/A/B, L298N 12V, ENA/ENB jumpers removed\r\n");
    uart_port_printf("  wheel spins the wrong way (by eye) -> swap that motor's two power wires\r\n");
    uart_port_printf("  both OK and wheels turn correctly  -> direction chain is good\r\n");
    uart_port_printf("==========================================================\r\n");
}

/* ---------------- 死区扫描 ---------------- */
static void dead_enter_step(void)
{
    int16_t level = (int16_t)(MT_DEAD_START + (int16_t)s_step * MT_DEAD_STEP);

    motor_set_bench(level, level);
    s_step_ms = millis();
    s_cnt_l = encoder_total(ENC_LEFT);
    s_cnt_r = encoder_total(ENC_RIGHT);
}

static uint8_t dead_finish_step(void)
{
    int16_t level = (int16_t)(MT_DEAD_START + (int16_t)s_step * MT_DEAD_STEP);
    int32_t dl = abs32(encoder_total(ENC_LEFT)  - s_cnt_l);
    int32_t dr = abs32(encoder_total(ENC_RIGHT) - s_cnt_r);

    uart_port_printf("[mt] duty %3d -> dL=%ld dR=%ld\r\n", level, (long)dl, (long)dr);

    if (s_dead_l < 0 && dl >= MT_DEAD_MIN_CNT) { s_dead_l = level; }
    if (s_dead_r < 0 && dr >= MT_DEAD_MIN_CNT) { s_dead_r = level; }

    s_step++;
    if (s_dead_l >= 0 && s_dead_r >= 0) { return 1U; }              /* 两轮都起转了 */
    if ((int16_t)(MT_DEAD_START + (int16_t)s_step * MT_DEAD_STEP) > MT_DEAD_END) { return 1U; }
    return 0U;
}

static void dead_report(void)
{
    uart_port_printf("\r\n=============== DEADZONE SCAN RESULT ===============\r\n");
    if (s_dead_l >= 0)
    {
        uart_port_printf("LEFT  starts at duty %d (%d.%d%%)\r\n",
                         (int)s_dead_l, (int)(s_dead_l / 10), (int)(s_dead_l % 10));
    }
    else
    {
        uart_port_printf("LEFT  did not start up to %d -> check power/wiring\r\n", MT_DEAD_END);
    }
    if (s_dead_r >= 0)
    {
        uart_port_printf("RIGHT starts at duty %d (%d.%d%%)\r\n",
                         (int)s_dead_r, (int)(s_dead_r / 10), (int)(s_dead_r % 10));
    }
    else
    {
        uart_port_printf("RIGHT did not start up to %d -> check power/wiring\r\n", MT_DEAD_END);
    }
    uart_port_printf("suggest: MOTOR_DEADZONE = %d  (slightly above the larger value)\r\n",
                     (int)(((s_dead_l > s_dead_r) ? s_dead_l : s_dead_r) + 20));
    uart_port_printf("===================================================\r\n");
}

/* ---------------- 对外接口 ---------------- */
uint8_t motor_test_is_running(void)
{
    return (s_state != MT_IDLE) ? 1U : 0U;
}

static void test_start(mt_mode_t mode)
{
    if (motor_test_is_running())
    {
        uart_port_printf("[mt] already running, type 'stop' first\r\n");
        return;
    }

    s_mode     = mode;
    s_state    = MT_WARN;
    s_step     = 0;
    s_start_ms = millis();
    s_step_ms  = millis();
    s_dead_l   = -1;
    s_dead_r   = -1;
    s_delta[0][0] = s_delta[0][1] = 0;
    s_delta[1][0] = s_delta[1][1] = 0;
    s_delta[2][0] = s_delta[2][1] = 0;
    s_delta[3][0] = s_delta[3][1] = 0;

    motor_test_begin();          /* 接管电机，控制环的说法不算数 */
    motor_set_bench(0, 0);
    motor_stop();
    encoder_reset_total();

    uart_port_printf("\r\n[mt] starting in %u s -- LIFT THE WHEELS OFF THE GROUND!\r\n",
                     (unsigned)(MT_WARN_MS / 1000U));
    uart_port_printf("[mt] mode: %s\r\n",
                     (mode == MTM_DIR) ? "direction + encoder" : "deadzone scan");
}

void motor_test_start_dir(void)      { test_start(MTM_DIR); }
void motor_test_start_deadzone(void) { test_start(MTM_DEAD); }

void motor_test_cancel(void)
{
    if (motor_test_is_running())
    {
        uart_port_printf("[mt] cancelled by user\r\n");
    }
    finish();
}

void motor_test_poll(void)
{
    uint32_t now = millis();

    if (s_state == MT_IDLE) { return; }

    if ((now - s_start_ms) > MT_TIMEOUT_MS)
    {
        uart_port_printf("[mt] TIMEOUT -> stop\r\n");
        finish();
        return;
    }

    if (s_state == MT_WARN)
    {
        if ((now - s_start_ms) >= MT_WARN_MS)
        {
            uart_port_printf("[mt] GO\r\n");
            s_state   = MT_RUN;
            s_step    = 0;
            s_step_ms = now;
            if (s_mode == MTM_DIR) { dir_enter_step(); }
            else                   { dead_enter_step(); }
        }
        return;
    }

    /* ---- MT_RUN ---- */
    if (s_mode == MTM_DIR)
    {
        if ((now - s_step_ms) >= s_dir_steps[s_step].ms)
        {
            dir_finish_step();
            if (s_step >= MT_DIR_NSTEPS)
            {
                dir_report();
                finish();
                return;
            }
            dir_enter_step();
        }
    }
    else
    {
        if ((now - s_step_ms) >= MT_DEAD_MS)
        {
            if (dead_finish_step() != 0U)
            {
                dead_report();
                finish();
                return;
            }
            dead_enter_step();
        }
    }
}
