/**
 * @file    stm32f10x_it.c
 * @brief   中断服务程序：本项目只用到 SysTick（1 ms 时基）
 * @note    串口收发全部走 DMA + 主循环轮询，不进中断，避免中断风暴；
 *          其余外设中断若日后启用，在此文件追加对应 IRQHandler 即可。
 */
#include "stm32f10x_it.h"
#include "app_config.h"

/* ---- Cortex-M3 异常 ---- */
void NMI_Handler(void)
{
}

void HardFault_Handler(void)
{
    /* 死在这里便于用调试器看栈回溯（LR/PC） */
    while (1) { }
}

void MemManage_Handler(void)
{
    while (1) { }
}

void BusFault_Handler(void)
{
    while (1) { }
}

void UsageFault_Handler(void)
{
    while (1) { }
}

void SVC_Handler(void)
{
}

void DebugMon_Handler(void)
{
}

void PendSV_Handler(void)
{
}

/* ---- 1 ms 系统节拍：只做计数，业务在主循环 ---- */
void SysTick_Handler(void)
{
    extern void tick_inc(void);
    tick_inc();
}
