/**
 * @file    control.h
 * @brief   三层串级控制：位置环(GOTO) -> 航向环 -> 速度环 -> PWM
 */
#ifndef __CONTROL_H
#define __CONTROL_H

#include "stm32f10x.h"

void  control_init(void);
/* 50 Hz 控制节拍：读传感器 -> 三层控制 -> 写电机目标 */
void  control_tick(float dt);
void  control_set_target(float x_mm, float y_mm, float v_max_mmps);
void  control_set_manual(float v_mmps, float w_dps);
void  control_stop(void);
void  control_set_param(uint8_t id, int32_t value);
float control_target_x(void);
float control_target_y(void);
uint8_t control_is_arrived(void);

#endif
