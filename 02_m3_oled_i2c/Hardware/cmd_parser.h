#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"

/* 待显示文本缓冲区的总容量（含末尾'\0'结束符），正文最多保存47字节 */
#define CMD_TEXT_MAX  48u

/*
 * 功能：初始化命令模块状态，将已执行命令计数清零、待显示文本设为空串
 * 参数：无
 * 返回：无
 */
void Cmd_Init(void);

/*
 * 功能：解析并执行一条以'\0'结尾的命令（自动去首尾空白、命令名忽略大小写），并通过USART1回传结果、同步刷新OLED
 * 参数：line - 命令字符串首地址(传入NULL或纯空白行则直接返回，不计数)
 * 返回：无
 */
void Cmd_ExecuteLine(const char *line);

/*
 * 功能：根据当前LED状态、命令计数和待显示文本刷新OLED(第1行状态栏 + 第2~4行文本区)
 * 参数：无
 * 返回：无(若OLED离线或I2C通信失败则自动降级，不卡死串口)
 */
void Cmd_RefreshOled(void);

/*
 * 功能：获取自初始化以来成功执行的有效命令总数
 * 参数：无
 * 返回：累计有效命令数(uint32_t)
 */
uint32_t Cmd_GetCount(void);

/*
 * 功能：获取当前保存的待显示文本(由SHOW更新、CLEAR清空，供INFO查询和OLED显示使用)
 * 参数：无
 * 返回：指向模块内部文本缓冲区的只读字符串指针
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */


#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"

/* 待显示文本缓冲区的总容量（含末尾'\0'结束符），正文最多保存47字节 */
#define CMD_TEXT_MAX  48u

/*
 * 功能：初始化命令模块状态，将已执行命令计数清零、待显示文本设为空串
 * 参数：无
 * 返回：无
 */
void Cmd_Init(void);

/*
 * 功能：解析并执行一条以'\0'结尾的命令（自动去首尾空白、命令名忽略大小写），并通过USART1回传结果
 * 参数：line - 命令字符串首地址(传入NULL或纯空白行则直接返回，不计数)
 * 返回：无
 */
void Cmd_ExecuteLine(const char *line);

/*
 * 功能：获取自初始化以来成功执行的有效命令总数
 * 参数：无
 * 返回：累计有效命令数(uint32_t)
 */
uint32_t Cmd_GetCount(void);

/*
 * 功能：获取当前保存的待显示文本(由SHOW更新、CLEAR清空，供INFO查询及后续M3接OLED使用)
 * 参数：无
 * 返回：指向模块内部文本缓冲区的只读字符串指针
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */
