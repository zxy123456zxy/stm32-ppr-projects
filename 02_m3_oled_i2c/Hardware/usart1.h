/**
 * @file    usart1.h
 * @brief   M2/M3 里程碑中断行接收 + 阻塞发送 USART1 驱动公开接口。
 * @details
 * - 模块职责：通过 USART1 RXNE 中断按行拼帧（兼容 LF 与 CRLF，支持超长行丢弃与 ORE 检测），
 *   向上层提供非阻塞取行接口以及阻塞单字节/字符串/无符号整数发送接口。
 * - 硬件资源：APB2 总线 GPIOA 与 USART1；PA9(TX) 复用推挽输出（GPIO_Mode_AF_PP，50MHz），
 *   PA10(RX) 浮空输入（GPIO_Mode_IN_FLOATING）；8N1 无流控；USART1_IRQn 抢占优先级 6、子优先级 0。
 * - 依赖模块：stm32f10x.h（STM32F10x 标准外设库）。
 * - 上下文限制：采用“USART1_IRQHandler 生产 + 主循环消费”的单槽并发模型；
 *   USART1_ReadLine() 在拷贝与清标志期间短暂关闭 USART1_IRQn 保护共享状态；
 *   所有发送函数含 TXE/TC 忙等，仅在主循环调用，禁止在中断中调用。
 */

#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"

/* 单行接收缓冲区总容量（单位：字节，含末尾 '\0' 结束符），单行有效正文上限为 63 字节。 */
#define USART1_RX_LINE_MAX  64u

/**
 * @brief USART1_ReadLine() 的非阻塞取行结果状态码。
 */
typedef enum {
    USART1_RX_NONE = 0,   /**< 当前无待取完整行或错误（或调用参数非法）。 */
    USART1_RX_OK,         /**< 成功取出一整行有效文本（不含 '\r'/'\n'）并写入 dst。 */
    USART1_RX_OVERFLOW,   /**< 上一行超过 63 字节，ISR 已丢弃该行余下字节直至 '\n'。 */
    USART1_RX_HW_ERROR    /**< 检测到硬件接收溢出（ORE），当前半行已丢弃复位。 */
} USART1_RxStatus;

/**
 * @brief 初始化 USART1（PA9 TX、PA10 RX）为 8N1、无流控，并开启 RXNE 接收中断。
 * @param baudrate 串口波特率，单位 bps（常用 115200）。
 * @note  前置条件：须先在 main() 开头调用 NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4)。
 *        副作用：清空软件接收缓冲与标志，使能 APB2 时钟、RXNE 中断与 NVIC(抢占优先级 6)。
 *        调用上下文：系统上电初始化阶段调用一次，禁止在中断中调用。
 */
void USART1_Init(uint32_t baudrate);

/**
 * @brief 阻塞发送单个字节（先等 TXE=1 再写入 DR）。
 * @param byte 待发送的 1 字节数据。
 * @note  前置条件：已调用 USART1_Init()；返回时字节已入 DR，但移位寄存器可能仍在 TX 线上移位发送。
 *        调用上下文：主循环调用，禁止在中断中调用。
 */
void USART1_SendByte(uint8_t byte);

/**
 * @brief 阻塞发送以 '\0' 结尾的字符串，并在整串写完后等待一次 TC 确认最后一帧停止位发出。
 * @param str 以 '\0' 结尾的字符串首地址（传入 NULL 则直接返回，无副作用）。
 * @note  前置条件：已调用 USART1_Init()；调用上下文：主循环调用，禁止在中断中调用。
 */
void USART1_SendString(const char *str);

/**
 * @brief 将 32 位无符号整数格式化为十进制 ASCII 字符串并阻塞发送，末尾等待 TC。
 * @param val 待发送的 32 位无符号整数（范围 0 ~ 4294967295）。
 * @note  前置条件：已调用 USART1_Init()；内部仅使用 12 字节栈缓冲，不依赖 printf。
 *        调用上下文：主循环调用，禁止在中断中调用。
 */
void USART1_SendUint32(uint32_t val);

/**
 * @brief 前台非阻塞取出一条已收齐的命令或一项接收错误。
 * @param[out] dst     目标接收缓冲区首地址；返回错误时写入空串 ""，无数据时不改写 dst。
 * @param      dst_cap 目标缓冲区总容量（单位：字节，含末尾 '\0'）；容量不足时安全截断并补 '\0'，仍返回 USART1_RX_OK。
 * @retval USART1_RX_OK       成功取出一整行（已剥离 '\r' 与 '\n'，单槽满时 ISR 会丢弃后续新行以防覆盖）。
 * @retval USART1_RX_HW_ERROR 检测到硬件接收溢出 ORE（优先级高于 OVERFLOW）。
 * @retval USART1_RX_OVERFLOW 检测到超过 63 字节的超长行并已完成行尾丢弃。
 * @retval USART1_RX_NONE     当前无待取事件，或 dst 为 NULL、dst_cap 为 0。
 * @note  前置条件：已调用 USART1_Init()；副作用：拷贝与清标志期间临时关闭/恢复 USART1_IRQn；
 *        状态上报优先级为：完整行(USART1_RX_OK) > 硬件溢出(USART1_RX_HW_ERROR) > 行超长(USART1_RX_OVERFLOW)。
 *        调用上下文：仅在主循环前台调用，禁止在中断中调用。
 */
USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap);

#endif /* __USART1_H */
