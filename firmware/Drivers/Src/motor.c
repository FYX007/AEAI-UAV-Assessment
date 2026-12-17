/**
 * @file    motor.c
 * @brief   L298N 差速驱动实现
 *
 * 逻辑：占空比 -(1000)~+1000  ->  方向引脚 + CCR(0~ARR)
 *       1) 死区补偿：|duty| < MOTOR_DEADZONE 时抬到死区，避免 L298N 起转不灵
 *       2) 斜坡限幅：每 ms 最多变化 MOTOR_SLEW_PER_MS，抑制起步冲击电流导致的主控复位
 */
#include "motor.h"
#include "app_config.h"

static motor_chan_t s_l;
static motor_chan_t s_r;
static int16_t s_out_l;     /* 已含死区补偿、送进 CCR 的占空比 */
static int16_t s_out_r;

static void motor_gpio_init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Pin   = MOTOR_L_IN1 | MOTOR_L_IN2 | MOTOR_R_IN3 | MOTOR_R_IN4;
    GPIO_Init(GPIOB, &gpio);

    GPIO_ResetBits(GPIOB, MOTOR_L_IN1 | MOTOR_L_IN2 | MOTOR_R_IN3 | MOTOR_R_IN4);
}

static void motor_pwm_init(void)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef tb;
    TIM_OCInitTypeDef oc;

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(MOTOR_TIM_CLK, ENABLE);

    /* PB6 = TIM4_CH1（左）, PB7 = TIM4_CH2（右）：复用推挽 */
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Pin   = GPIO_Pin_6 | GPIO_Pin_7;
    GPIO_Init(GPIOB, &gpio);

    tb.TIM_Prescaler         = 0;
    tb.TIM_CounterMode       = TIM_CounterMode_Up;
    tb.TIM_Period            = MOTOR_PWM_ARR;
    tb.TIM_ClockDivision     = TIM_CKD_DIV1;
    tb.TIM_RepetitionCounter = 0;
    TIM_TimeBaseInit(MOTOR_TIM, &tb);

    TIM_OCStructInit(&oc);
    oc.TIM_OCMode      = TIM_OCMode_PWM1;
    oc.TIM_OutputState = TIM_OutputState_Enable;
    oc.TIM_Pulse       = 0;
    oc.TIM_OCPolarity  = TIM_OCPolarity_High;
    TIM_OC1Init(MOTOR_TIM, &oc);
    TIM_OC2Init(MOTOR_TIM, &oc);
    TIM_OC1PreloadConfig(MOTOR_TIM, TIM_OCPreload_Enable);
    TIM_OC2PreloadConfig(MOTOR_TIM, TIM_OCPreload_Enable);
    TIM_ARRPreloadConfig(MOTOR_TIM, ENABLE);
    TIM_Cmd(MOTOR_TIM, ENABLE);
}

void motor_init(void)
{
    motor_gpio_init();
    motor_pwm_init();
    s_l.target = s_l.applied = 0;
    s_r.target = s_r.applied = 0;
    s_out_l = s_out_r = 0;
}

/* 方向 + 占空比写到硬件；duty 已经是「含死区补偿后的幅值」，符号决定方向 */
static void motor_apply(int is_left, int16_t duty)
{
    uint16_t ccr;
    int16_t  mag;

    /* 左右轮占空比微调（千分比），补偿个体差异 */
    duty = (int16_t)(((int32_t)duty * (is_left ? MOTOR_L_TRIM_PM : MOTOR_R_TRIM_PM)) / 1000);
    mag  = duty;

    if (mag < 0) { mag = (int16_t)(-mag); }
    if (mag > MOTOR_PWM_MAX) { mag = MOTOR_PWM_MAX; }

    if (mag > 0 && mag < MOTOR_DEADZONE)
    {
        mag = MOTOR_DEADZONE;       /* 死区补偿 */
    }

    ccr = (uint16_t)(((uint32_t)mag * MOTOR_PWM_ARR) / MOTOR_PWM_MAX);

    if (is_left)
    {
        if (duty > 0)       { GPIO_SetBits(MOTOR_L_PORT, MOTOR_L_IN1); GPIO_ResetBits(MOTOR_L_PORT, MOTOR_L_IN2); }
        else if (duty < 0)  { GPIO_ResetBits(MOTOR_L_PORT, MOTOR_L_IN1); GPIO_SetBits(MOTOR_L_PORT, MOTOR_L_IN2); }
        else                { GPIO_ResetBits(MOTOR_L_PORT, MOTOR_L_IN1 | MOTOR_L_IN2); }
        TIM_SetCompare1(MOTOR_TIM, ccr);
        s_out_l = (duty == 0) ? 0 : duty;
    }
    else
    {
        if (duty > 0)       { GPIO_SetBits(MOTOR_R_PORT, MOTOR_R_IN3); GPIO_ResetBits(MOTOR_R_PORT, MOTOR_R_IN4); }
        else if (duty < 0)  { GPIO_ResetBits(MOTOR_R_PORT, MOTOR_R_IN3); GPIO_SetBits(MOTOR_R_PORT, MOTOR_R_IN4); }
        else                { GPIO_ResetBits(MOTOR_R_PORT, MOTOR_R_IN3 | MOTOR_R_IN4); }
        TIM_SetCompare2(MOTOR_TIM, ccr);
        s_out_r = (duty == 0) ? 0 : duty;
    }
}

static uint8_t s_test_override;     /* 1 = 自检接管，控制环的 motor_set 无效 */

#if APP_BENCH_MODE
/* 桌面调试模式：控制环的输出被丢弃，电机只接受 motor_set_bench() 的指令。
 * 这样没电池/车架空时，控制环算得再离谱也不会让轮子乱转。 */
void motor_set(int16_t left, int16_t right)
{
    (void)left;
    (void)right;
}
#else
void motor_set(int16_t left, int16_t right)
{
    if (s_test_override != 0U) { return; }   /* 自检程序接管电机 */
    s_l.target = left;
    s_r.target = right;
}
#endif

void motor_test_begin(void) { s_test_override = 1; }
void motor_test_end(void)   { s_test_override = 0; }
uint8_t motor_test_active(void) { return s_test_override; }

void motor_set_bench(int16_t left, int16_t right)
{
    if (left > MOTOR_PWM_MAX)   { left = MOTOR_PWM_MAX; }
    if (left < -MOTOR_PWM_MAX)  { left = (int16_t)(-MOTOR_PWM_MAX); }
    if (right > MOTOR_PWM_MAX)  { right = MOTOR_PWM_MAX; }
    if (right < -MOTOR_PWM_MAX) { right = (int16_t)(-MOTOR_PWM_MAX); }

    s_l.target = left;
    s_r.target = right;
}

void motor_update(void)
{
    int16_t dl = (int16_t)(s_l.target - s_l.applied);
    int16_t dr = (int16_t)(s_r.target - s_r.applied);

    if (dl > MOTOR_SLEW_PER_MS)       { dl = MOTOR_SLEW_PER_MS; }
    if (dl < -MOTOR_SLEW_PER_MS)      { dl = (int16_t)(-MOTOR_SLEW_PER_MS); }
    if (dr > MOTOR_SLEW_PER_MS)       { dr = MOTOR_SLEW_PER_MS; }
    if (dr < -MOTOR_SLEW_PER_MS)      { dr = (int16_t)(-MOTOR_SLEW_PER_MS); }

    s_l.applied = (int16_t)(s_l.applied + dl);
    s_r.applied = (int16_t)(s_r.applied + dr);

    motor_apply(1, s_l.applied);
    motor_apply(0, s_r.applied);
}

void motor_stop(void)
{
    s_l.target = s_l.applied = 0;
    s_r.target = s_r.applied = 0;
    motor_apply(1, 0);
    motor_apply(0, 0);
}

void motor_brake(void)
{
    s_l.target = s_l.applied = 0;
    s_r.target = s_r.applied = 0;
    GPIO_SetBits(MOTOR_L_PORT, MOTOR_L_IN1 | MOTOR_L_IN2);
    GPIO_SetBits(MOTOR_R_PORT, MOTOR_R_IN3 | MOTOR_R_IN4);
    TIM_SetCompare1(MOTOR_TIM, MOTOR_PWM_ARR);
    TIM_SetCompare2(MOTOR_TIM, MOTOR_PWM_ARR);
}

int16_t motor_get_left(void)  { return s_out_l; }
int16_t motor_get_right(void) { return s_out_r; }
