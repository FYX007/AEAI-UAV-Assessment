/**
 * @file    odom.h
 * @brief   航迹推算（里程计）：编码器速度 + IMU 航向 -> 世界坐标位姿
 */
#ifndef __ODOM_H
#define __ODOM_H

#include "stm32f10x.h"

typedef struct
{
    float x_mm;
    float y_mm;
    float yaw_deg;      /* [-180, 180] */
    float v_mmps;       /* 车体线速度 */
    float w_dps;        /* 角速度 */
} pose_t;

void  odom_init(void);
/* 每个控制周期调用：dt 单位 s */
void  odom_update(float v_left_mmps, float v_right_mmps, float yaw_deg, float gyro_dps, float dt);
void  odom_get(pose_t *out);
void  odom_reset(void);                     /* 把当前位置清零（起步前调用） */
void  odom_set(float x_mm, float y_mm, float yaw_deg);

#endif
