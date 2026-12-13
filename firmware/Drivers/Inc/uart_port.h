/**
 * @file    uart_port.h
 * @brief   串口收发的 DMA 环形缓冲（非阻塞），供 ESP8266 与调试口共用
 */
#ifndef __UART_PORT_H
#define __UART_PORT_H

#include "stm32f10x.h"

#define UART_DBG    0
#define UART_ESP    1

void     uart_port_init(void);
/* 把 DMA 里的新字节搬进环形缓冲；主循环每 1~5 ms 调一次 */
void     uart_port_poll(void);
/* 非阻塞读：返回实际读到的字节数 */
uint16_t uart_port_read(uint8_t idx, uint8_t *buf, uint16_t max);
/* 非阻塞写：丢进发送缓冲，主循环里由 uart_port_poll 推给 DMA */
uint16_t uart_port_write(uint8_t idx, const uint8_t *buf, uint16_t len);
uint16_t uart_port_tx_free(uint8_t idx);
void     uart_port_printf(const char *fmt, ...);
/* 等待发送队列真正发完（用于调试时让标记“发完再走”） */
void     uart_port_flush(uint8_t idx, uint32_t timeout_ms);

#endif
