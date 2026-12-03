/**
 * @file    delay.h
 * @brief   SysTick 1 ms 时基：毫秒节拍、延时、微秒忙等
 */
#ifndef __DELAY_H
#define __DELAY_H

#include "stm32f10x.h"

void     delay_init(void);
void     delay_ms(uint32_t ms);
void     delay_us(uint32_t us);
uint32_t millis(void);
void     tick_inc(void);            /* SysTick_Handler 中调用 */

#endif
