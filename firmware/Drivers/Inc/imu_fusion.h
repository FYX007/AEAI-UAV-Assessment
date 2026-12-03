/**
 * @file    imu_fusion.h
 * @brief   姿态解算：一阶互补滤波（陀螺积分 + 加速度计回拉）+ 航向角输出
 * @note    无磁力计 → 航向角是「相对上电时刻」的偏航角，会随时间缓慢漂移。
 *          对策：静止零偏标定 + ZUPT（零速修正）+ 编码器差速缓慢回拉（见 odom.c 注释）。
 */
#ifndef __IMU_FUSION_H
#define __IMU_FUSION_H

#include "stm32f10x.h"

void  fusion_init(void);
/* 每个控制周期调用；dt 单位 s */
void  fusion_update(float gx_dps, float gy_dps, float gz_dps,
                    float ax_g, float ay_g, float az_g, float dt);
float fusion_yaw_deg(void);         /* [-180, 180]，逆时针为正 */
float fusion_roll_deg(void);
float fusion_pitch_deg(void);
float fusion_yaw_rate_dps(void);
void  fusion_set_yaw(float deg);    /* 上路前一键置零 */
void  fusion_zupt(uint8_t stationary);  /* 零速修正：静止时把陀螺积分速度吸回 0 */

#endif
