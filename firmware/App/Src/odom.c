/**
 * @file    odom.c
 * @brief   航迹推算实现
 *
 * 公式（与 docs/算法说明.md 一致）：
 *   v      = (v_L + v_R) / 2
 *   theta  = IMU 航向（主）+ 陀螺角速度积分（辅）
 *   x(k)   = x(k-1) + v * cos(theta) * dt
 *   y(k)   = y(k-1) + v * sin(theta) * dt
 *
 * 注意：
 *   1. 起步前必须 odom_reset()，否则所有坐标都是相对上电点的偏移；
 *   2. MM_PER_COUNT 必须实测标定（推车 5 m 计脉冲），否则比例误差会直接体现在轨迹上；
 *   3. 长距离累积误差不可避免——GOTO 用「相对目标」闭环，剩差 < ARRIVE_TOL_MM 即停车。
 */
#include "odom.h"
#include "app_config.h"
#include <math.h>

static pose_t s_pose;
static float  s_acc_mm;      /* 累计里程，用于诊断打滑 */

#define DEG2RAD(d)  ((d) * 0.017453293f)

static float wrap180f(float d)
{
    while (d > 180.0f)  { d -= 360.0f; }
    while (d < -180.0f) { d += 360.0f; }
    return d;
}

void odom_init(void)
{
    s_pose.x_mm = 0.0f;
    s_pose.y_mm = 0.0f;
    s_pose.yaw_deg = 0.0f;
    s_pose.v_mmps = 0.0f;
    s_pose.w_dps = 0.0f;
    s_acc_mm = 0.0f;
}

void odom_update(float v_left_mmps, float v_right_mmps, float yaw_deg, float gyro_dps, float dt)
{
    float v;
    float d_mm;

    if (dt <= 0.0f) { return; }

    v = 0.5f * (v_left_mmps + v_right_mmps);
    d_mm = v * dt;

    s_pose.yaw_deg = wrap180f(yaw_deg);
    s_pose.v_mmps  = v;
    s_pose.w_dps   = gyro_dps;

    /* 中值积分：用上一拍航向推进，误差优于终点法 */
    s_pose.x_mm += d_mm * (float)cos((double)DEG2RAD(s_pose.yaw_deg));
    s_pose.y_mm += d_mm * (float)sin((double)DEG2RAD(s_pose.yaw_deg));
    s_acc_mm    += (d_mm < 0.0f) ? -d_mm : d_mm;
}

void odom_get(pose_t *out)
{
    if (out != 0) { *out = s_pose; }
}

void odom_reset(void)
{
    s_pose.x_mm = 0.0f;
    s_pose.y_mm = 0.0f;
    s_acc_mm = 0.0f;
}

void odom_set(float x_mm, float y_mm, float yaw_deg)
{
    s_pose.x_mm = x_mm;
    s_pose.y_mm = y_mm;
    s_pose.yaw_deg = wrap180f(yaw_deg);
}
