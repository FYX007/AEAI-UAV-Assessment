/**
 * @file    motor.h
 * @brief   L298N 差速驱动：PWM 调速 + 方向控制 + 死区补偿 + 斜坡限幅
 */
#ifndef __MOTOR_H
#define __MOTOR_H

#include "stm32f10x.h"

typedef struct
{
    int16_t target;     /* 目标占空比 -1000 ~ +1000（千分比，正=前进） */
    int16_t applied;    /* 实际输出（经斜坡限幅） */
} motor_chan_t;

void motor_init(void);
/* 左/右轮占空比，范围 -1000 ~ +1000；超出自动限幅 */
void motor_set(int16_t left, int16_t right);
void motor_stop(void);          /* 滑行停车：PWM=0 */
void motor_brake(void);         /* 短路制动：IN1=IN2=1，配合 PWM=满 */
void motor_update(void);        /* 在主循环调用：执行斜坡限幅并写寄存器 */
int16_t motor_get_left(void);
int16_t motor_get_right(void);

#endif
