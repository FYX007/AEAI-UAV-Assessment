/**
 * @file    imu_fusion.c
 * @brief   一阶互补滤波姿态解算
 *
 * 思路（考核最硬指标是「5 m 直行横向偏移 < 87 mm」，等效航向误差 < 1°）：
 *   1. 航向角 theta 主要由陀螺 Z 轴积分得到（短时精度高）；
 *   2. 静止检测成立时做 ZUPT：把角速度残差往 0 拉，抑制零漂累积；
 *   3. roll/pitch 由加速度计重力分量 + 陀螺积分互补融合（时间常数 ~0.5 s）。
 *   4. 无磁力计时航向角只保证「相对稳定」，绝对方向不保证；GOTO 用相对位移闭环。
 */
#include "imu_fusion.h"
#include "app_config.h"
#include <math.h>

#define ALPHA_LEVEL     0.98f       /* 加速度计/陀螺权重（越大越信陀螺） */
#define ZUPT_RATE       0.95f       /* 静止时角速度残差衰减系数 */

static float s_yaw;         /* deg */
static float s_roll;
static float s_pitch;
static float s_yaw_rate;    /* dps，已去零偏 */
static uint8_t s_zupt;

static float wrap180(float d)
{
    while (d > 180.0f)   { d -= 360.0f; }
    while (d < -180.0f)  { d += 360.0f; }
    return d;
}

void fusion_init(void)
{
    s_yaw = 0.0f;
    s_roll = 0.0f;
    s_pitch = 0.0f;
    s_yaw_rate = 0.0f;
    s_zupt = 0;
}

void fusion_update(float gx_dps, float gy_dps, float gz_dps,
                   float ax_g, float ay_g, float az_g, float dt)
{
    float acc_roll, acc_pitch;

    if (s_zupt)
    {
        /* 静止：斜率衰减，代替直接置零，避免突变 */
        gx_dps *= (1.0f - ZUPT_RATE);
        gy_dps *= (1.0f - ZUPT_RATE);
        gz_dps *= (1.0f - ZUPT_RATE);
    }

    /* 加速度计给出的姿态角 */
    acc_roll  = 57.29578f * (float)atan2((double)ay_g, (double)az_g);
    acc_pitch = 57.29578f * (float)atan2((double)(-ax_g),
                                         (double)sqrt((double)(ay_g * ay_g + az_g * az_g)));

    /* 互补滤波：陀螺积分 + 加速度计慢回拉 */
    s_roll  = ALPHA_LEVEL * (s_roll  + gx_dps * dt) + (1.0f - ALPHA_LEVEL) * acc_roll;
    s_pitch = ALPHA_LEVEL * (s_pitch + gy_dps * dt) + (1.0f - ALPHA_LEVEL) * acc_pitch;

    /* 航向：纯陀螺积分（水平放置时 Z 轴即偏航轴） */
    s_yaw_rate = gz_dps;
    s_yaw = wrap180(s_yaw + gz_dps * dt);
}

float fusion_yaw_deg(void)      { return s_yaw; }
float fusion_roll_deg(void)     { return s_roll; }
float fusion_pitch_deg(void)    { return s_pitch; }
float fusion_yaw_rate_dps(void) { return s_yaw_rate; }

void fusion_set_yaw(float deg)
{
    s_yaw = wrap180(deg);
}

void fusion_zupt(uint8_t stationary)
{
    s_zupt = stationary ? 1U : 0U;
}
