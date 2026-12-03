/**
 * @file    delay.c
 * @brief   SysTick 1 ms 时基实现
 * @note    SysTick 中断里只做 ms 计数，业务全部在主循环时间片里跑（非阻塞）
 */
#include "delay.h"
#include "app_config.h"

static volatile uint32_t s_millis = 0;

void delay_init(void)
{
    /* 1 ms 中断：72 MHz / 1000 = 72000 个 HCLK（< 2^24，合法） */
    if (SysTick_Config(SystemCoreClock / TICK_HZ) != 0U)
    {
        while (1) { }               /* 配置失败：停在这里便于定位 */
    }
    NVIC_SetPriority(SysTick_IRQn, 0x03);   /* 不抢串口/关键中断 */
}

void tick_inc(void)
{
    s_millis++;
}

uint32_t millis(void)
{
    return s_millis;
}

void delay_ms(uint32_t ms)
{
    uint32_t start = s_millis;
    while ((s_millis - start) < ms) { }
}

/* 微秒级忙等：用于软件 I2C 的时序控制（不需要精确，量级正确即可） */
void delay_us(uint32_t us)
{
    uint32_t n = us * (SystemCoreClock / 8000000U);
    while (n--) { __NOP(); }
}
