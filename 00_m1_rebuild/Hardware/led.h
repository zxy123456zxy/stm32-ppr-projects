/**
 * @file    led.h
 * @brief   板载 PC13 LED 驱动公开接口。
 * @details
 * - 模块职责：封装板载状态指示灯的初始化、点亮、熄灭、翻转与状态查询。
 * - 硬件资源：GPIOC Pin 13（位于备份域，按数据手册限速 2MHz，开漏输出 GPIO_Mode_Out_OD）；
 *   电平极性为低电平点亮、高电平释放熄灭。
 * - 依赖模块：stm32f10x.h（STM32F10x 标准外设库）。
 * - 上下文限制：LED_Init() 仅在系统初始化阶段调用；LED_On()/LED_Off()/LED_IsOn() 无阻塞，
 *   可在主循环、任务或临界区内调用；LED_Toggle() 内部执行“读 ODR 再写 BSRR/BRR”，
 *   多任务并发控制同一 LED 时需由调用方使用临界区或互斥手段保护。
 */

#ifndef __LED_H
#define __LED_H

#include "stm32f10x.h"

/**
 * @brief 初始化板载 LED 引脚（PC13）为 2MHz 开漏输出，默认熄灭。
 * @note  前置条件：无；副作用：开启 APB2 上 GPIOC 时钟并先置位 PC13 ODR，避免切输出瞬间闪灯。
 *        调用上下文：系统上电初始化阶段（调度器启动前）调用一次。
 */
void LED_Init(void);

/**
 * @brief 点亮 PC13 板载 LED（写 BRR 拉低引脚电平）。
 * @note  前置条件：已调用 LED_Init()；副作用：将 PC13 拉低至低电平。
 *        调用上下文：主循环、任务或临界区内调用（非阻塞）。
 */
void LED_On(void);

/**
 * @brief 熄灭 PC13 板载 LED（写 BSRR 释放开漏引脚）。
 * @note  前置条件：已调用 LED_Init()；副作用：释放 PC13 开漏输出使其熄灭。
 *        调用上下文：主循环、任务或临界区内调用（非阻塞）。
 */
void LED_Off(void);

/**
 * @brief 翻转 PC13 板载 LED 当前状态（亮变灭、灭变亮）。
 * @note  前置条件：已调用 LED_Init()；副作用：翻转 PC13 输出电平。
 *        调用上下文：主循环或任务中调用；因其内部先读 ODR 再写寄存器，多任务并发翻转时需外部加临界区保护。
 */
void LED_Toggle(void);

/**
 * @brief 读取软件当前输出的 LED 状态（读 GPIOC ODR 寄存器）。
 * @retval 1 LED 当前处于点亮状态（PC13 ODR 为低电平 0）。
 * @retval 0 LED 当前处于熄灭状态（PC13 ODR 为高电平 1）。
 * @note  前置条件：已调用 LED_Init()；无硬件状态修改副作用；可在主循环、任务或临界区内调用。
 */
uint8_t LED_IsOn(void);

#endif /* __LED_H */
