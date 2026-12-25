/**
 * @file    cmd_parser.h
 * @brief   M2 里程碑串口命令解析与状态管理模块公开接口。
 * @details
 * - 模块职责：解析并执行串口 ASCII 命令（HELP / LED ON / LED OFF / LED TOGGLE / SHOW / CLEAR / INFO），
 *   维护累计有效命令计数与待显示文本缓冲，并通过 USART1 回传执行结果。
 * - 硬件资源：不直接操作底层寄存器，通过 led 与 usart1 模块间接控制 PC13 LED 与 USART1 串口。
 * - 依赖模块：stm32f10x.h；实现层依赖 led.h、usart1.h。
 * - 上下文限制：内部状态无并发锁保护且执行过程会阻塞发送串口回包，仅限 M2 裸机主循环单线程调用，
 *   禁止在中断服务函数中调用。
 */

#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"

/* 待显示文本缓冲区总容量（单位：字节，含末尾 '\0' 结束符），有效正文上限为 47 字节。 */
#define CMD_TEXT_MAX  48u

/**
 * @brief 初始化命令解析模块状态（命令计数清零、待显示文本置为空串）。
 * @note  前置条件：无；副作用：重置模块内部静态计数与文本缓冲。
 *        调用上下文：系统初始化阶段在进入主循环前调用一次。
 */
void Cmd_Init(void);

/**
 * @brief 解析并执行一条以 '\0' 结尾的串口命令，通过 USART1 回传执行结果。
 * @param line 命令字符串首地址（单行正文通常不超过 63 字节；传入 NULL 或纯空白行时直接返回，不计数、不回包）。
 * @note  前置条件：已调用 LED_Init()、Cmd_Init() 与 USART1_Init()。
 *        副作用：自动裁剪首尾空格/Tab、命令名忽略 ASCII 大小写；有效命令会递增计数、可能改写 PC13 LED
 *        或内部文本缓冲，并经 USART1 阻塞回包（INFO 先计入自身再打印状态）。
 *        调用上下文：仅在 M2 裸机主循环前台调用，禁止在中断中调用。
 */
void Cmd_ExecuteLine(const char *line);

/**
 * @brief 获取自模块初始化以来成功执行的有效命令总数。
 * @return 累计有效命令次数（uint32_t，不含无效/用法错误命令与空白行）。
 * @note  无副作用；可在主循环随时调用。
 */
uint32_t Cmd_GetCount(void);

/**
 * @brief 获取当前保存的待显示文本首地址（由 SHOW 更新、CLEAR 或初始化清空）。
 * @return 指向模块内部只读文本缓冲区的以 '\0' 结尾字符串指针（最大正文 47 字节）。
 * @note  返回指针指向模块静态缓冲，后续调用 SHOW/CLEAR/Cmd_Init 会就地更新其内容；无副作用。
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */
