/**
 * @file    encoder.c
 * @brief   编码器接口模式 + M 法测速
 *
 * 硬件：左 TIM2_CH1/CH2 = PA0/PA1，右 TIM3_CH1/CH2 = PA6/PA7
 * 模式：TIM_EncoderMode_TI12（双通道双边沿，等效 4 倍频）
 * 测速：M 法，固定 10 ms 窗口读数差 / 窗口长度；低速时窗口可加长（见 TODO）
 */
#include "encoder.h"
#include "app_config.h"

/* 计数方向符号：+1 保持，-1 取反（由 app_config.h 的 ENC_*_INVERT 决定） */
static const int8_t s_sign[2] =
{
    (ENC_LEFT_INVERT  != 0) ? -1 : 1,
    (ENC_RIGHT_INVERT != 0) ? -1 : 1
};

static int16_t s_delta[2];
static int32_t s_total[2];
static int32_t s_last_cnt[2];
static float   s_speed[2];

static void encoder_tim_init(TIM_TypeDef *tim, uint16_t remap)
{
    GPIO_InitTypeDef gpio;
    TIM_TimeBaseInitTypeDef tb;
    TIM_ICInitTypeDef ic;

    if (tim == TIM2) { RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM2, ENABLE); RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE); }
    else             { RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM3, ENABLE); RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE); }

    gpio.GPIO_Mode  = GPIO_Mode_IPU;    /* 编码器多为开漏输出，上拉输入 */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    gpio.GPIO_Pin   = (tim == TIM2) ? (GPIO_Pin_0 | GPIO_Pin_1) : (GPIO_Pin_6 | GPIO_Pin_7);
    GPIO_Init(GPIOA, &gpio);

    tb.TIM_Prescaler     = 0;
    tb.TIM_CounterMode   = TIM_CounterMode_Up;
    tb.TIM_Period        = 0xFFFF;
    tb.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseInit(tim, &tb);

    TIM_ICStructInit(&ic);
    ic.TIM_Channel     = TIM_Channel_1;
    ic.TIM_ICPolarity  = TIM_ICPolarity_Rising;
    ic.TIM_ICSelection = TIM_ICSelection_DirectTI;
    ic.TIM_ICPrescaler = TIM_ICPSC_DIV1;
    ic.TIM_ICFilter    = 6;             /* 6 个采样点滤波，抑制毛刺 */
    TIM_ICInit(tim, &ic);
    ic.TIM_Channel = TIM_Channel_2;
    TIM_ICInit(tim, &ic);

    TIM_EncoderInterfaceConfig(tim, TIM_EncoderMode_TI12,
                               TIM_ICPolarity_Rising, TIM_ICPolarity_Rising);
    TIM_SetCounter(tim, 0);
    TIM_Cmd(tim, ENABLE);
}

void encoder_init(void)
{
    uint8_t i;
    (void)encoder_tim_init;
    encoder_tim_init(ENC_L_TIM, 0);
    encoder_tim_init(ENC_R_TIM, 0);

    for (i = 0; i < 2; i++)
    {
        s_delta[i] = 0;
        s_total[i] = 0;
        s_last_cnt[i] = 0;
        s_speed[i] = 0.0f;
    }
}

void encoder_update(void)
{
    uint8_t i;
    TIM_TypeDef *tims[2];
    tims[0] = ENC_L_TIM;
    tims[1] = ENC_R_TIM;

    for (i = 0; i < 2; i++)
    {
        int32_t now = (int32_t)TIM_GetCounter(tims[i]);
        int32_t d   = now - s_last_cnt[i];

        /* 计数器 16 位，处理回绕 */
        if (d >  32767) { d -= 65536; }
        if (d < -32768) { d += 65536; }
        s_last_cnt[i] = now;
        /* 相序与电机方向相反时用 s_sign[] 统一取反（见 app_config.h） */
        d = (int32_t)s_sign[i] * d;
        s_delta[i] = (int16_t)d;
        s_total[i] += d;
        s_speed[i] = ((float)d * MM_PER_COUNT) * (1000.0f / (float)ENC_WINDOW_MS);
    }
}

int16_t encoder_delta(uint8_t idx)
{
    return (idx < 2) ? s_delta[idx] : 0;
}

float encoder_speed_mmps(uint8_t idx)
{
    return (idx < 2) ? s_speed[idx] : 0.0f;
}

int32_t encoder_total(uint8_t idx)
{
    return (idx < 2) ? s_total[idx] : 0;
}

void encoder_reset_total(void)
{
    s_total[0] = s_total[1] = 0;
}

uint8_t encoder_is_moving(void)
{
    return ((s_delta[0] != 0) || (s_delta[1] != 0)) ? 1U : 0U;
}
