/**
 * @file    scheduler.h
 * @brief   协作式时间片调度器（非阻塞主循环）
 */
#ifndef __SCHEDULER_H
#define __SCHEDULER_H

#include "stm32f10x.h"

#define SCHED_MAX_TASKS     8U

typedef void (*sched_fn_t)(void);

void sched_init(void);
uint8_t sched_add(sched_fn_t fn, uint16_t period_ms);
void sched_run(void);           /* 主循环里反复调用，永不阻塞 */

#endif
