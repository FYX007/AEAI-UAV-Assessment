/**
 * @file    encoder.h
 * @brief   增量式编码器：定时器编码器接口模式 + M 法测速
 */
#ifndef __ENCODER_H
#define __ENCODER_H

#include "stm32f10x.h"

#define ENC_LEFT    0
#define ENC_RIGHT   1

void    encoder_init(void);
/* 每 ENC_WINDOW_MS（10 ms）调用一次：锁存增量并换算线速度 */
void    encoder_update(void);
int16_t encoder_delta(uint8_t idx);        /* 本窗口脉冲增量（有符号） */
float   encoder_speed_mmps(uint8_t idx);   /* 本窗口线速度 mm/s */
int32_t encoder_total(uint8_t idx);        /* 累计脉冲（航迹推算用） */
void    encoder_reset_total(void);
uint8_t encoder_is_moving(void);           /* 任一编码器有脉冲 */

#endif
