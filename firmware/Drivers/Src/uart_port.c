/**
 * @file    uart_port.c
 * @brief   串口 DMA 环形缓冲实现（接收 DMA 循环模式 + 主循环抽取；发送 DMA 单次 + 环形队列）
 *
 * 为什么不用「空闲中断 + HAL_UART_Receive」：
 *   1. 空闲中断方案需要每个字节都进中断，高频数据下有中断风暴风险；
 *   2. 接收用 DMA 循环模式，主循环按 DMA 计数器推算写指针，**零中断**即可拿到全部字节，
 *      对 20 Hz 遥测 + AT 响应这种低带宽场景完全够用，且不会丢字节。
 *   3. 发送用环形队列 + DMA 单次，保证主循环不会被 UART 拖住（禁止阻塞式发送）。
 *
 * DMA 映射（STM32F103，固定通道）：
 *   USART1_TX = DMA1_Channel4   USART1_RX = DMA1_Channel5
 *   USART2_TX = DMA1_Channel7   USART2_RX = DMA1_Channel6
 */
#include "uart_port.h"
#include "app_config.h"
#include "delay.h"
#include <stdio.h>
#include <stdarg.h>

#define UART_NUM            2U
#define UART_DMA_BUF        128U

typedef struct
{
    USART_TypeDef        *usart;
    DMA_Channel_TypeDef  *dma_rx;
    DMA_Channel_TypeDef  *dma_tx;
    uint8_t               rx_dma_buf[UART_DMA_BUF];
    uint16_t              rx_dma_last;
    uint8_t               rx_ring[UART_RING_SIZE];
    uint16_t              rx_head;
    uint16_t              rx_tail;
    uint8_t               tx_ring[UART_RING_SIZE];
    uint16_t              tx_head;
    uint16_t              tx_tail;
    uint8_t               tx_busy;
} uart_ctx_t;

static uart_ctx_t s_uart[UART_NUM];

/* ---------- 内部工具 ---------- */

static uint16_t ring_used(uint16_t head, uint16_t tail)
{
    return (uint16_t)((head + UART_RING_SIZE - tail) % UART_RING_SIZE);
}

static uint16_t ring_free(uint16_t head, uint16_t tail)
{
    return (uint16_t)(UART_RING_SIZE - 1U - ring_used(head, tail));
}

static void uart_hw_init(uart_ctx_t *c, uint32_t baud)
{
    USART_InitTypeDef us;
    GPIO_InitTypeDef  gpio;

    if (c->usart == USART1)
    {
        RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1 | RCC_APB2Periph_GPIOA, ENABLE);

        gpio.GPIO_Pin   = GPIO_Pin_9;               /* TX */
        gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
        gpio.GPIO_Speed = GPIO_Speed_50MHz;
        GPIO_Init(GPIOA, &gpio);

        gpio.GPIO_Pin  = GPIO_Pin_10;               /* RX */
        gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
        GPIO_Init(GPIOA, &gpio);
    }
    else
    {
        RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);
        RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);

        gpio.GPIO_Pin   = GPIO_Pin_2;               /* TX */
        gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
        gpio.GPIO_Speed = GPIO_Speed_50MHz;
        GPIO_Init(GPIOA, &gpio);

        gpio.GPIO_Pin  = GPIO_Pin_3;                /* RX */
        gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
        GPIO_Init(GPIOA, &gpio);
    }

    us.USART_BaudRate            = baud;
    us.USART_WordLength          = USART_WordLength_8b;
    us.USART_StopBits            = USART_StopBits_1;
    us.USART_Parity              = USART_Parity_No;
    us.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    us.USART_Mode                = USART_Mode_Rx | USART_Mode_Tx;
    USART_Init(c->usart, &us);

    /* 接收：DMA 循环模式，直接往内存里灌 */
    {
        DMA_InitTypeDef d;
        RCC_AHBPeriphClockCmd(RCC_AHBPeriph_DMA1, ENABLE);

        DMA_DeInit(c->dma_rx);
        d.DMA_PeripheralBaseAddr = (uint32_t)&(c->usart->DR);
        d.DMA_MemoryBaseAddr     = (uint32_t)c->rx_dma_buf;
        d.DMA_DIR                = DMA_DIR_PeripheralSRC;
        d.DMA_BufferSize         = UART_DMA_BUF;
        d.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
        d.DMA_MemoryInc          = DMA_MemoryInc_Enable;
        d.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
        d.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;
        d.DMA_Mode               = DMA_Mode_Circular;
        d.DMA_Priority           = DMA_Priority_Medium;
        d.DMA_M2M                = DMA_M2M_Disable;
        DMA_Init(c->dma_rx, &d);

        USART_DMACmd(c->usart, USART_DMAReq_Rx, ENABLE);
        DMA_Cmd(c->dma_rx, ENABLE);
    }

    USART_Cmd(c->usart, ENABLE);
}

/* ---------- 对外接口 ---------- */

void uart_port_init(void)
{
    uint8_t i;

    for (i = 0; i < UART_NUM; i++)
    {
        s_uart[i].rx_dma_last = 0;
        s_uart[i].rx_head = 0;
        s_uart[i].rx_tail = 0;
        s_uart[i].tx_head = 0;
        s_uart[i].tx_tail = 0;
        s_uart[i].tx_busy = 0;
    }

    s_uart[UART_DBG].usart  = DBG_UART;
    s_uart[UART_DBG].dma_rx = DMA1_Channel5;
    s_uart[UART_DBG].dma_tx = DMA1_Channel4;

    s_uart[UART_ESP].usart  = ESP_UART;
    s_uart[UART_ESP].dma_rx = DMA1_Channel6;
    s_uart[UART_ESP].dma_tx = DMA1_Channel7;

    uart_hw_init(&s_uart[UART_DBG], DBG_BAUDRATE);
    uart_hw_init(&s_uart[UART_ESP], ESP_BAUDRATE);
}

void uart_port_poll(void)
{
    uint8_t i;

    for (i = 0; i < UART_NUM; i++)
    {
        uart_ctx_t *c = &s_uart[i];

        /* 1) 接收：按 DMA 剩余计数推算新字节 */
        {
            uint16_t pos = (uint16_t)(UART_DMA_BUF - DMA_GetCurrDataCounter(c->dma_rx));
            while (c->rx_dma_last != pos)
            {
                uint8_t  b = c->rx_dma_buf[c->rx_dma_last];
                uint16_t next = (uint16_t)((c->rx_head + 1U) % UART_RING_SIZE);
                if (next != c->rx_tail)
                {
                    c->rx_ring[c->rx_head] = b;
                    c->rx_head = next;
                }
                c->rx_dma_last = (uint16_t)((c->rx_dma_last + 1U) % UART_DMA_BUF);
            }
        }

        /* 2) 发送：上一笔 DMA 完成后继续推队列 */
        if (c->tx_busy == 0U && c->tx_head != c->tx_tail)
        {
            uint16_t len;
            DMA_InitTypeDef d;

            if (c->tx_head > c->tx_tail) { len = (uint16_t)(c->tx_head - c->tx_tail); }
            else                         { len = (uint16_t)(UART_RING_SIZE - c->tx_tail); }

            DMA_DeInit(c->dma_tx);
            d.DMA_PeripheralBaseAddr = (uint32_t)&(c->usart->DR);
            d.DMA_MemoryBaseAddr     = (uint32_t)&c->tx_ring[c->tx_tail];
            d.DMA_DIR                = DMA_DIR_PeripheralDST;
            d.DMA_BufferSize         = len;
            d.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
            d.DMA_MemoryInc          = DMA_MemoryInc_Enable;
            d.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
            d.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;
            d.DMA_Mode               = DMA_Mode_Normal;
            d.DMA_Priority           = DMA_Priority_Medium;
            d.DMA_M2M                = DMA_M2M_Disable;
            DMA_Init(c->dma_tx, &d);

            USART_DMACmd(c->usart, USART_DMAReq_Tx, ENABLE);
            DMA_Cmd(c->dma_tx, ENABLE);
            c->tx_busy = 1;
        }
        else if (c->tx_busy != 0U)
        {
            if (DMA_GetFlagStatus((c->usart == USART1) ? DMA1_FLAG_TC4 : DMA1_FLAG_TC7) != RESET)
            {
                /* 清除标志 + 收尾，推进 tail */
                uint16_t len;
                if (c->usart == USART1) { DMA_ClearFlag(DMA1_FLAG_TC4 | DMA1_FLAG_GL4); }
                else                    { DMA_ClearFlag(DMA1_FLAG_TC7 | DMA1_FLAG_GL7); }

                DMA_Cmd(c->dma_tx, DISABLE);
                USART_DMACmd(c->usart, USART_DMAReq_Tx, DISABLE);

                if (c->tx_head > c->tx_tail) { len = (uint16_t)(c->tx_head - c->tx_tail); }
                else                         { len = (uint16_t)(UART_RING_SIZE - c->tx_tail); }
                c->tx_tail = (uint16_t)((c->tx_tail + len) % UART_RING_SIZE);
                c->tx_busy = 0;
            }
        }
    }
}

uint16_t uart_port_read(uint8_t idx, uint8_t *buf, uint16_t max)
{
    uint16_t n = 0;
    uart_ctx_t *c;

    if (idx >= UART_NUM || buf == 0) { return 0; }
    c = &s_uart[idx];

    while (n < max && c->rx_head != c->rx_tail)
    {
        buf[n++] = c->rx_ring[c->rx_tail];
        c->rx_tail = (uint16_t)((c->rx_tail + 1U) % UART_RING_SIZE);
    }
    return n;
}

uint16_t uart_port_write(uint8_t idx, const uint8_t *buf, uint16_t len)
{
    uint16_t n = 0;
    uart_ctx_t *c;

    if (idx >= UART_NUM || buf == 0) { return 0; }
    c = &s_uart[idx];

    while (n < len && ring_free(c->tx_head, c->tx_tail) > 0U)
    {
        c->tx_ring[c->tx_head] = buf[n++];
        c->tx_head = (uint16_t)((c->tx_head + 1U) % UART_RING_SIZE);
    }
    return n;
}

uint16_t uart_port_tx_free(uint8_t idx)
{
    if (idx >= UART_NUM) { return 0; }
    return ring_free(s_uart[idx].tx_head, s_uart[idx].tx_tail);
}

void uart_port_printf(const char *fmt, ...)
{
    char    buf[128];
    int     n;
    va_list ap;

    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (n > 0)
    {
        if (n > (int)sizeof(buf) - 1) { n = (int)sizeof(buf) - 1; }
        (void)uart_port_write(UART_DBG, (const uint8_t *)buf, (uint16_t)n);
    }
}

void uart_port_flush(uint8_t idx, uint32_t timeout_ms)
{
    uint32_t start;
    uart_ctx_t *c;

    if (idx >= UART_NUM) { return; }
    c = &s_uart[idx];
    start = millis();

    while (((c->tx_head != c->tx_tail) || (c->tx_busy != 0U)) &&
           ((millis() - start) < timeout_ms))
    {
        uart_port_poll();
    }
}
