/**
 * @file    main.h
 * @brief   应用入口与全局对象声明
 */
#ifndef __MAIN_H
#define __MAIN_H

#include "stm32f10x.h"
#include "app_config.h"

/* 板载 LED（PC13，低电平点亮）：mode 0=自动心跳 1=强制亮 2=强制灭 */
void    board_led_set(uint8_t mode);
void    board_led_poll(void);
uint8_t board_led_get(void);

#endif /* __MAIN_H */
