/**
 * @file    fsm.h
 * @brief   应用状态机：IDLE / MANUAL / GOTO / EMERGENCY
 */
#ifndef __FSM_H
#define __FSM_H

#include "stm32f10x.h"

/* 与 protocol.h 的 MODE_xxx 取值保持一致 */
#define FSM_IDLE        0U
#define FSM_MANUAL      1U
#define FSM_GOTO        2U
#define FSM_EMERGENCY   3U

void    fsm_init(void);
uint8_t fsm_mode(void);
uint8_t fsm_set(uint8_t mode);          /* 返回 1 = 切换成功 */
uint8_t fsm_is(uint8_t mode);
void    fsm_on_arrived(void);           /* 到点：GOTO -> IDLE */
void    fsm_on_link_lost(void);         /* 心跳超时：任意 -> EMERGENCY */
void    fsm_on_link_ok(void);           /* 链路恢复：EMERGENCY -> IDLE */

/* 调试模式：1 = 不跑闭环、忽略心跳超时；0 = 正常 */
uint8_t debug_mode_is_on(void);
void    debug_mode_set(uint8_t on);

#endif
