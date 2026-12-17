#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"

/*
 * 功能：初始化USART1(PA9为TX、PA10为RX)，配置为8N1、无流控、轮询收发
 * 参数：baudrate - 波特率，常用115200
 * 返回：无
 */
void USART1_Init(uint32_t baudrate);

/*
 * 功能：阻塞发送单个字节(先等TXE=1再写入DR，返回时该字节可能仍在移位发送)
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
 * 功能：非阻塞尝试读取1个接收字节(顺带清除ORE溢出标志)
 * 参数：out_byte - 输出参数，用于存放读到的字节(传入NULL则直接返回0)
 * 返回：1表示成功读到新字节并写入*out_byte；0表示当前无新数据
 */
uint8_t USART1_TryReadByte(uint8_t *out_byte);

#endif /* __USART1_H */
