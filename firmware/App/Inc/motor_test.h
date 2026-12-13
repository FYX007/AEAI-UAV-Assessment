/**
 * @file    motor_test.h
 * @brief   电机旋转方向 + 编码器功能自检程序（非阻塞，10 ms 节拍驱动）
 *
 * 用法（调试串口 115200，见 docs/电机与编码器自检.md）：
 *    motor test   —— 逐轮正/反转，读编码器增量，判定「方向 + 编码器是否正常」
 *    motor dead   —— 占空比从 60 递增到 420，找出两轮的起转占空比（校准 MOTOR_DEADZONE）
 *    stop         —— 随时中止（也会清掉电机输出）
 *
 * 注意：轮子必须**离地**！程序会先倒计时 3 s 再开始动。
 */
#ifndef __MOTOR_TEST_H
#define __MOTOR_TEST_H

#include "stm32f10x.h"

void    motor_test_start_dir(void);       /* motor test：方向 + 编码器 */
void    motor_test_start_deadzone(void);  /* motor dead：起转占空比扫描 */
void    motor_test_poll(void);            /* 主循环 10 ms 调用 */
void    motor_test_cancel(void);          /* 中止并把电机停到 0 */
uint8_t motor_test_is_running(void);

#endif
