/**
 * @file    esp8266.h
 * @brief   ESP8266 AT 指令状态机（WiFi-TCP Client），非阻塞
 */
#ifndef __ESP8266_H
#define __ESP8266_H

#include "stm32f10x.h"
#include "protocol.h"

typedef enum
{
    ESP_ST_RESET = 0,       /* 拉低 RST 复位 */
    ESP_ST_WAIT_READY,      /* 等 "ready" */
    ESP_ST_ATE0,            /* 关回显 */
    ESP_ST_GMR,
    ESP_ST_CWSAP,
    ESP_ST_CWMODE,          /* STA 模式 */
    ESP_ST_CWJAP,           /* 连 WiFi */
    ESP_ST_CIPMUX,          /* 单连接 */
    ESP_ST_CIPSTART,        /* 连 TCP Server */
    ESP_ST_CIPMODE,          /* 设透传：AT+CIPMODE=1 */
    ESP_ST_CIPSEND_ENTER,    /* AT+CIPSEND 等 '>' 进透传 */
    ESP_ST_READY,           /* 数据透传就绪 */
    ESP_ST_ERROR            /* 失败，等重试 */
} esp_state_t;

/* 收到的 TCP 载荷回调（一般是 protocol 解析入口） */
typedef void (*esp_rx_cb_t)(const uint8_t *data, uint16_t len);

void     esp_init(void);
void     esp_set_rx_callback(esp_rx_cb_t cb);
void     esp_poll(uint32_t now_ms);
void     esp_feed_rx(const uint8_t *data, uint16_t len);   /* 主循环把串口字节喂进来 */
uint8_t  esp_is_ready(void);
uint8_t  esp_get_state(void);
/* 发送应用层数据（内部封装成 AT+CIPSEND 流程或直接透传） */
uint16_t esp_send(const uint8_t *data, uint16_t len);
uint32_t esp_rx_frame_count(void);      /* 从 ESP 收到的字节数，用于链路诊断 */

void esp_dump_status(void);

void esp_set_server_ip(const char *ip);

#endif
