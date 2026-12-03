/**
 * @file    stm32f10x_conf.h
 * @brief   标准外设库头文件裁剪：只包含本工程用到的外设
 * @note    新增外设时在此加上对应 #include，并把对应 .c 加进 Keil 工程的 SPL 分组。
 *          （原始模板依赖 RTE_Components.h，本工程不使用 RTE，改为直接包含）
 */
#ifndef __STM32F10x_CONF_H
#define __STM32F10x_CONF_H

#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_tim.h"
#include "stm32f10x_usart.h"
#include "stm32f10x_dma.h"
#include "stm32f10x_i2c.h"
#include "stm32f10x_spi.h"
#include "stm32f10x_exti.h"
#include "stm32f10x_flash.h"
#include "misc.h"

/* 断言：调试期可打开（会占用少量代码空间与 Flash） */
/* #define USE_FULL_ASSERT    1 */

#ifdef  USE_FULL_ASSERT
  #define assert_param(expr) ((expr) ? (void)0 : assert_failed((uint8_t *)__FILE__, __LINE__))
  void assert_failed(uint8_t* file, uint32_t line);
#else
  #define assert_param(expr) ((void)0)
#endif

#endif /* __STM32F10x_CONF_H */
