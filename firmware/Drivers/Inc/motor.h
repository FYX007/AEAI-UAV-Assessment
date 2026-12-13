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
/* 左/右轮占空比，范围 -1000 ~ +1000；超出自动限幅
 * 注意：APP_BENCH_MODE=1 时本函数被屏蔽（控制环不下发），
 *       桌面调试请用 motor_set_bench()（由调试串口 pwm 指令调用）。 */
void motor_set(int16_t left, int16_t right);
/* 桌面调试专用：无论 APP_BENCH_MODE 取值都会生效，仅供命令行使用 */
void motor_set_bench(int16_t left, int16_t right);
void motor_stop(void);          /* 滑行停车：PWM=0 */
void motor_brake(void);         /* 短路制动：IN1=IN2=1，配合 PWM=满 */
void motor_update(void);        /* 在主循环调用：执行斜坡限幅并写寄存器 */
int16_t motor_get_left(void);
int16_t motor_get_right(void);

/* ---- 自检接管（电机/编码器自检程序用） ----
 * motor_test_begin() 之后，控制环的 motor_set() 被忽略，
 * 只有 motor_set_bench() 能驱动电机，避免自检时被控制环覆盖。 */
void    motor_test_begin(void);
void    motor_test_end(void);
uint8_t motor_test_active(void);

#endif
