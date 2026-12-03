/**
 * @file    scheduler.c
 * @brief   协作式时间片调度（基于 millis 时基，无阻塞）
 *
 * 用「到期时间戳」而不是「上一拍时间」作为判据，避免单个任务超时后
 * 整体节拍漂移；同时允许错过的节拍丢掉而不是补跑（防止任务堆积）。
 */
#include "scheduler.h"
#include "delay.h"

typedef struct
{
    sched_fn_t fn;
    uint16_t   period_ms;
    uint32_t   next_ms;
} sched_task_t;

static sched_task_t s_tasks[SCHED_MAX_TASKS];
static uint8_t      s_count;

void sched_init(void)
{
    s_count = 0;
}

uint8_t sched_add(sched_fn_t fn, uint16_t period_ms)
{
    if (s_count >= SCHED_MAX_TASKS || fn == 0) { return 0; }

    s_tasks[s_count].fn        = fn;
    s_tasks[s_count].period_ms = period_ms;
    s_tasks[s_count].next_ms   = millis() + period_ms;
    s_count++;
    return 1;
}

void sched_run(void)
{
    uint8_t  i;
    uint32_t now = millis();

    for (i = 0; i < s_count; i++)
    {
        if ((int32_t)(now - s_tasks[i].next_ms) >= 0)
        {
            s_tasks[i].next_ms = now + s_tasks[i].period_ms;
            s_tasks[i].fn();
        }
    }
}
