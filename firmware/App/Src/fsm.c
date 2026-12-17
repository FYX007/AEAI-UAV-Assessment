/**
 * @file    fsm.c
 * @brief   应用状态机
 *
 * 迁移表：
 *   IDLE      --TARGET-->       GOTO
 *   GOTO      --到点------>     IDLE
 *   GOTO      --STOP------>     IDLE
 *   任意      --链路超时-->     EMERGENCY
 *   EMERGENCY --链路恢复-->     IDLE
 */
#include "fsm.h"
#include "app_config.h"

static uint8_t s_mode;
static uint8_t s_debug;       /* 1 = 调试模式 */
static uint8_t s_pre_emergency;  /* 进 EMERGENCY 前的模式（恢复用） */

void fsm_init(void)
{
    s_mode  = FSM_IDLE;
    s_debug = (DEBUG_MODE_DEFAULT != 0) ? 1U : 0U;
    s_pre_emergency = FSM_IDLE;
}

uint8_t debug_mode_is_on(void) { return s_debug; }

void debug_mode_set(uint8_t on)
{
    s_debug = (on != 0U) ? 1U : 0U;
}

uint8_t fsm_mode(void)
{
    return s_mode;
}

uint8_t fsm_is(uint8_t mode)
{
    return (s_mode == mode) ? 1U : 0U;
}

uint8_t fsm_set(uint8_t mode)
{
    if (mode > FSM_EMERGENCY) { return 0; }

    /* 急停只能由链路恢复退出，防止误指令把车「唤醒」 */
    if (s_mode == FSM_EMERGENCY && mode != FSM_EMERGENCY) { return 0; }

    s_mode = mode;
    return 1;
}

void fsm_on_arrived(void)
{
    if (s_mode == FSM_GOTO) { s_mode = FSM_IDLE; }
}

void fsm_on_link_lost(void)
{
    if (s_mode != FSM_EMERGENCY) { s_pre_emergency = s_mode; }
    s_mode = FSM_EMERGENCY;
}

void fsm_on_link_ok(void)
{
    if (s_mode != FSM_EMERGENCY) { return; }

#if LINK_RESUME_MODE
    /* 恢复急停前的模式：跑 GOTO 途中被链路抖动打断的，自动接着跑 */
    if (s_pre_emergency == FSM_GOTO) { s_mode = FSM_GOTO; return; }
#endif
    s_mode = FSM_IDLE;
}
