/*
 * 模块职责：轻触按键外部中断驱动，负责捕获PA4下降沿并由后台消抖输出单次按下事件
 * 硬件资源：PA4(GPIOA，GPIO_Mode_IPU上拉输入，常态高电平、按下接地为低电平)、AFIO、EXTI_Line4、EXTI4_IRQn
 * 依赖模块：stm32f10x_rcc、stm32f10x_gpio、stm32f10x_exti、misc(NVIC)
 * 上下文限制：KeyExti_Init()/KeyExti_PollPressed()仅在主循环/任务上下文调用；EXTI4_IRQHandler由硬件中断触发
 */
#ifndef __KEY_EXTI_H
#define __KEY_EXTI_H

#include "stm32f10x.h"

/**
 * @brief 配置 PA4 上拉输入和 EXTI4 下降沿中断，并清除按键状态与累计计数。
 * @note 启动阶段先设置 NVIC 优先级分组 4；抢占优先级为 5。
 */
void KeyExti_Init(void);

/**
 * @brief 推进按键确认和冷却，确认时复查 PA4 是否仍为低电平。
 * @return 1 表示确认一次按下，0 表示本拍无有效按下。
 * @note 初始化后在主循环约每 10 ms 调用；确认延后 2 拍，成功后冷却 20 拍。
 * @note 屏蔽 EXTI4 中断后取走并清除边沿标志，再恢复该中断。
 */
uint8_t KeyExti_PollPressed(void);

/**
 * @brief 读取自初始化起 EXTI4 ISR 确认挂起的次数，用于观察机械抖动。
 * @return 原始中断次数，溢出回绕，读取时保留计数。
 */
uint32_t KeyExti_GetIrqCount(void);

#endif /* __KEY_EXTI_H */
