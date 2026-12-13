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
    while ((s_millis - start) < ms)
    {
        /* 喂硬件独立看门狗（IWDG）。
         * 若芯片 Option Bytes 里 "Hardware watchdog" 被使能，IWDG 会在复位后立即运行，
         * 而本工程从不主动启用它 —— 于是一段长等待（如 imu_init 的 3 s 标定）就会被
         * 看门狗复位，表现正好是"横幅反复打印、永远到不了 init done"。
         * IWDG 未启用时写 KR 无副作用，所以这里无条件喂一次是安全的。 */
        IWDG->KR = 0x0000AAAAU;
    }
}

/* 微秒级忙等：用于软件 I2C 的时序控制（不需要精确，量级正确即可） */
void delay_us(uint32_t us)
{
    uint32_t n = us * (SystemCoreClock / 8000000U);
    while (n--) { __NOP(); }
}
