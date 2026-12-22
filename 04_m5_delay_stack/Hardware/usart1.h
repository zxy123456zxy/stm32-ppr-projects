#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"

/* 一行缓冲区的总容量（含末尾'\0'结束符），正文最多63字节 */
#define USART1_RX_LINE_MAX  64u

/* USART1_ReadLine()的返回状态：暂无数据、成功、行过长、硬件溢出 */
typedef enum {
    USART1_RX_NONE = 0,
    USART1_RX_OK,
    USART1_RX_OVERFLOW,
    USART1_RX_HW_ERROR
} USART1_RxStatus;

/*
 * 功能：初始化USART1(PA9为TX、PA10为RX)，配置为8N1、无流控，并开启RXNE接收中断(抢占优先级6)
 * 参数：baudrate - 波特率，常用115200
 * 返回：无
 * 说明：调用前需在main()开头先设置NVIC优先级分组为NVIC_PriorityGroup_4
 */
void USART1_Init(uint32_t baudrate);

/*
 * 功能：绑定待唤醒的串口接收任务句柄；绑定后，中断收齐一行或发生异常时自动发任务通知唤醒该任务
 * 参数：task_handle - FreeRTOS任务句柄(传入NULL表示取消绑定)
 * 返回：无
 */
void USART1_BindRxTask(TaskHandle_t task_handle);

/*
 * 功能：阻塞发送单个字节(先等TXE=1再写入DR，返回时该字节可能仍在TX线上移位发送)
 * 参数：byte - 要发送的1字节数据
 * 返回：无
 */
void USART1_SendByte(uint8_t byte);

/*
 * 功能：阻塞发送以'\0'结尾的字符串，发完后等一次TC确认最后一帧停止位发出
 * 参数：str - 字符串首地址(传入NULL则直接返回)
 * 返回：无
 */
void USART1_SendString(const char *str);

/*
 * 功能：将32位无符号整数转为十进制ASCII字符串并阻塞发送，发完后等TC
 * 参数：val - 要发送的无符号整数
 * 返回：无
 */
void USART1_SendUint32(uint32_t val);

/*
 * 功能：非阻塞地取出一条已收齐的命令(不含'\r'和'\n')，或读出/清除最近一次接收错误
 * 参数：dst - 目标缓冲区首地址(传入NULL则直接返回USART1_RX_NONE)
 *       dst_cap - 目标缓冲区容量，包含末尾'\0'空间(传入0则直接返回USART1_RX_NONE)
 * 返回：USART1_RX_OK       - 成功取出一行并写入dst
 *       USART1_RX_NONE     - 当前没有完整的新行
 *       USART1_RX_OVERFLOW - 上一行超过63字节已被丢弃
 *       USART1_RX_HW_ERROR - 发生硬件接收溢出(ORE)
 */
USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap);

#endif /* __USART1_H */
