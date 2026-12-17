/**
 * @file    link.h
 * @brief   链路层：串口抽取 -> 协议解析 -> 指令分派；遥测组帧 -> 发送
 */
#ifndef __LINK_H
#define __LINK_H

#include "stm32f10x.h"
#include "protocol.h"

void     link_init(void);
void     link_poll(void);               /* 2~5 ms：搬运串口数据、驱动 ESP AT 状态机 */
void     link_task_20hz(void);          /* 20 Hz：组遥测帧并发送 */
uint32_t link_last_rx_ms(void);         /* 最后一次收到对端帧的时刻 */
uint8_t  link_is_alive(void);           /* 心跳是否在有效期内 */
uint16_t link_send_frame(uint8_t type, const uint8_t *payload, uint8_t plen);
void     link_send_ack(uint8_t ack_type, uint8_t ack_seq, uint8_t status);
/* 帧分派入口：可单独调用做单元测试 */
void     link_on_frame(const proto_frame_t *f);

uint32_t link_hb_lost_count(void);

#endif
