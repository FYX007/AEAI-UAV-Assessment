/**
 * @file    pid.h
 * @brief   通用 PID：位置式（带积分限幅与抗饱和），支持增量式
 */
#ifndef __PID_H
#define __PID_H

typedef struct
{
    float kp, ki, kd;
    float i_limit;      /* 积分项限幅（绝对值） */
    float out_limit;    /* 输出限幅（绝对值） */
    float integ;        /* 积分累加 */
    float prev_err;
    float out;
} pid_t;

void  pid_init(pid_t *p, float kp, float ki, float kd, float i_limit, float out_limit);
void  pid_reset(pid_t *p);
float pid_update(pid_t *p, float err, float dt);

#endif
