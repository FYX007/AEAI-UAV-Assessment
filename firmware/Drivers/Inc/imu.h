/**
 * @file    imu.h
 * @brief   MPU6050 驱动（原始六轴数据 + 静止零偏标定）
 */
#ifndef __IMU_H
#define __IMU_H

#include "stm32f10x.h"

typedef struct
{
    float gyro_dps[3];      /* 角速度 deg/s：0=X 1=Y 2=Z(航向轴) */
    float acc_g[3];         /* 加速度 g：0=X 1=Y 2=Z */
    int16_t gyro_raw[3];
    int16_t acc_raw[3];
} imu_data_t;

uint8_t imu_init(void);                 /* 0 = 成功；内部完成静止零偏标定 */
uint8_t imu_read(imu_data_t *out);      /* 0 = 成功 */
uint8_t imu_is_ok(void);
void    imu_recalibrate(void);          /* 需要重新做零偏标定（如静止 2 s） */

#endif
