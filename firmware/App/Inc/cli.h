/**
 * @file    cli.h
 * @brief   调试串口命令行（USART1，115200）：桌面联调与标定用
 * @note    只做只读查询和少量危险操作的最小集合，命令表见 cli.c 的 s_cmd_tbl；
 *          接上「串口助手 / 任意终端」即可用，不需要地面站。
 */
#ifndef __CLI_H
#define __CLI_H

#include "stm32f10x.h"

void cli_init(void);
/* 把调试串口收到的字节喂进来（link_poll 里调用） */
void cli_feed(const uint8_t *data, uint16_t len);
/* 100 ms 周期调用：桌面模式下 pwm 指令 5 s 无更新自动停车（防忘关） */
void cli_watchdog(void);

#endif
