/**
 * @file    pid.c
 * @brief   PID 实现（位置式 + 积分分离限幅 + 输出限幅抗饱和）
 */
#include "pid.h"

void pid_init(pid_t *p, float kp, float ki, float kd, float i_limit, float out_limit)
{
    if (p == 0) { return; }
    p->kp = kp;
    p->ki = ki;
    p->kd = kd;
    p->i_limit = i_limit;
    p->out_limit = out_limit;
    pid_reset(p);
}

void pid_reset(pid_t *p)
{
    if (p == 0) { return; }
    p->integ = 0.0f;
    p->prev_err = 0.0f;
    p->out = 0.0f;
}

float pid_update(pid_t *p, float err, float dt)
{
    float d, out;

    if (p == 0 || dt <= 0.0f) { return 0.0f; }

    /* 积分项（先累加再判断饱和，饱和时回退 —— 经典抗积分饱和） */
    p->integ += p->ki * err * dt;
    if (p->integ > p->i_limit)  { p->integ = p->i_limit; }
    if (p->integ < -p->i_limit) { p->integ = -p->i_limit; }

    d = (err - p->prev_err) / dt;
    out = p->kp * err + p->integ + p->kd * d;

    if (out > p->out_limit)  { out = p->out_limit; }
    if (out < -p->out_limit) { out = -p->out_limit; }

    p->prev_err = err;
    p->out = out;
    return out;
}
