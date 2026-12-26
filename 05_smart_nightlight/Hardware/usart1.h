#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"

/* 一行缓冲区的总容量（含末尾'\0'结束符），正文最多63字节 */
#define USART1_RX_LINE_MAX  64u

/* USART1_ReadLine()的返回状态：暂无数据、成功、行过长、硬件溢出 */
typedef enum {
    USART1_RX_NONE = 0,
    USART1_RX_OK,
    USART1_RX_OVERFLOW,
    USART1_RX_HW_ERROR
} USART1_RxStatus;

/**
 * @brief 初始化 USART1（PA9 TX、PA10 RX）为 8N1、无流控，启用 RXNE 中断。
 * @param baudrate 波特率，单位 baud。
 * @note 在初始化阶段调用，先设置 NVIC 优先级分组；抢占优先级为 6。
 */
void USART1_Init(uint32_t baudrate);

/**
 * @brief 阻塞发送单个字节(先等TXE=1再写入DR，返回时该字节可能仍在TX线上移位发送)
 * @param byte 要发送的1字节数据
 */
void USART1_SendByte(uint8_t byte);

/**
 * @brief 阻塞发送以'\0'结尾的字符串，发完后等一次TC确认最后一帧停止位发出
 * @param str 字符串首地址(传入NULL则直接返回)
 */
void USART1_SendString(const char *str);

/**
 * @brief 将32位无符号整数转为十进制ASCII字符串并阻塞发送，发完后等TC
 * @param val 要发送的无符号整数
 */
void USART1_SendUint32(uint32_t val);

/**
 * @brief 前台非阻塞取出一条完整行或一项错误。
 * @param[out] dst 接收缓冲；错误时写空字符串，无数据时保持原样。
 * @param dst_cap 缓冲区容量（字节，含终止符）；不足时截断，仍返回 USART1_RX_OK。
 * @retval USART1_RX_OK 已取走一行。ISR 忽略 CR，以 LF 结行，单槽占用时丢弃后续完整行。
 * @retval USART1_RX_HW_ERROR 检测到硬件接收溢出 ORE。
 * @retval USART1_RX_OVERFLOW 已丢弃超过 63 字节的行。
 * @retval USART1_RX_NONE 无待取结果，或 dst 为空、dst_cap 为 0。
 * @note 取行和清标志期间屏蔽 USART1 中断；优先级为完整行、ORE、超长。
 */
USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap);

#endif /* __USART1_H */
