/**
 * @file    usart1.h
 * @brief   M1 里程碑轮询式 USART1 串口驱动公开接口。
 * @details
 * - 模块职责：提供 USART1 基础初始化、阻塞单字节/字符串发送以及非阻塞单字节轮询接收。
 * - 硬件资源：APB2 总线 GPIOA 与 USART1；PA9(USART1_TX) 复用推挽输出（GPIO_Mode_AF_PP，50MHz），
 *   PA10(USART1_RX) 浮空输入（GPIO_Mode_IN_FLOATING）；帧格式 8N1、无硬件流控、轮询收发（未开中断）。
 * - 依赖模块：stm32f10x.h（STM32F10x 标准外设库）。
 * - 上下文限制：适用于 M1 裸机单线程主循环，不支持并发重入；发送接口包含 TXE/TC 忙等，
 *   禁止在中断服务函数中调用。
 */

#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"

/**
 * @brief 初始化 USART1（PA9 TX、PA10 RX）为 8N1、无流控、轮询收发模式。
 * @param baudrate 串口波特率，单位 bps（常用 115200）。
 * @note  前置条件：系统时钟已就绪；副作用：使能 APB2 上 GPIOA/USART1 时钟并启动 USART1 收发。
 *        调用上下文：系统上电初始化阶段在主循环前调用一次。
 */
void USART1_Init(uint32_t baudrate);

/**
 * @brief 阻塞发送单个字节（先等 TXE=1 再写入 DR）。
 * @param byte 待发送的 1 字节原始数据。
 * @note  前置条件：已调用 USART1_Init()；返回时仅保证数据已写入 DR，移位寄存器可能仍在 TX 线上发送。
 *        调用上下文：主循环调用，禁止在中断中调用。
 */
void USART1_SendByte(uint8_t byte);

/**
 * @brief 阻塞发送以 '\0' 结尾的字符串，并在末尾等待一次 TC 确认最后一帧停止位发出。
 * @param str 以 '\0' 结尾的字符串首地址（传入 NULL 时直接返回，无副作用）。
 * @note  前置条件：已调用 USART1_Init()；阻塞时长与字符串长度和波特率成正比。
 *        调用上下文：主循环调用，禁止在中断中调用。
 */
void USART1_SendString(const char *str);

/**
 * @brief 非阻塞轮询尝试读取 1 个接收字节，并顺带清除硬件溢出标志 ORE。
 * @param[out] out_byte 输出缓冲区指针，成功读到字节时写入 *out_byte（传入 NULL 直接返回 0）。
 * @retval 1 RXNE=1 且成功读出 1 字节写入 *out_byte。
 * @retval 0 当前无新字节可读或 out_byte 为 NULL。
 * @note  前置条件：已调用 USART1_Init()；副作用：检测到 ORE 时按“先读 SR 再读 DR”规则清零
 *        （会丢弃导致溢出的旧字节），读出 RXNE 字节同时清除硬件 RXNE 标志。
 *        调用上下文：M1 裸机主循环周期性轮询调用。
 */
uint8_t USART1_TryReadByte(uint8_t *out_byte);

#endif /* __USART1_H */
