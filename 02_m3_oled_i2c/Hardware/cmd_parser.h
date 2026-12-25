/**
 * @file    cmd_parser.h
 * @brief   M3 里程碑串口命令解析与 OLED 同步刷新模块公开接口。
 * @details
 * - 模块职责：解析并执行串口 ASCII 命令（HELP / LED ON / LED OFF / LED TOGGLE / SHOW / CLEAR / INFO），
 *   维护累计有效命令计数与待显示正文缓存，并在 OLED 在线时同步刷新第 1 行状态栏与第 2~4 行正文区。
 * - 硬件资源：不直接访问底层外设寄存器，通过 led、usart1 与 oled 模块间接控制 PC13 LED、USART1 与 I2C2 OLED。
 * - 依赖模块：stm32f10x.h；实现层依赖 led.h、usart1.h、oled.h。
 * - 上下文限制：内部包含阻塞串口发包与阻塞 I2C2 刷屏，无并发锁保护；仅限 M3 裸机主循环单线程调用，
 *   严禁在中断服务函数中调用。
 */

#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"

/* 待显示文本缓冲区总容量（单位：字节，含末尾 '\0' 结束符），有效正文上限为 47 字节。 */
#define CMD_TEXT_MAX  48u

/**
 * @brief 初始化命令解析模块状态（累计有效命令数清零、待显示文本置为空串）。
 * @note  前置条件：无；副作用：重置模块静态计数与文本缓冲。
 *        调用上下文：系统初始化阶段在主循环前调用一次。
 */
void Cmd_Init(void);

/**
 * @brief 解析并执行一条以 '\0' 结尾的串口命令，同步更新状态、刷新 OLED 并经 USART1 回包。
 * @param line 命令字符串首地址（单行正文通常不超过 63 字节；传入 NULL 或纯空白行直接返回，不计数、不回包）。
 * @note  前置条件：已调用 LED_Init()、Cmd_Init()、USART1_Init()（OLED 离线时自动降级跳过刷屏）。
 *        副作用：自动裁剪首尾空格/Tab、命令名忽略大小写；有效命令会递增计数、可能改写 LED/正文缓存、
 *        刷新 OLED 并经 USART1 阻塞回传应答（INFO 先计入自身再打印状态）。
 *        调用上下文：仅限 M3 裸机主循环调用，禁止在中断中调用。
 */
void Cmd_ExecuteLine(const char *line);

/**
 * @brief 在 OLED 在线时全量刷新第 1 行状态栏（LED 状态 + 命令计数）与第 2~4 行正文内容区。
 * @note  前置条件：已调用 LED_Init()、Cmd_Init() 与 OLED_Init()。
 *        副作用：经 I2C2 阻塞写屏；若 OLED 离线或 I2C 通信失败则自动降级返回，不卡死串口主流程。
 *        调用上下文：仅限 M3 裸机主循环调用，禁止在中断中调用。
 */
void Cmd_RefreshOled(void);

/**
 * @brief 获取自初始化以来成功执行的有效命令总数。
 * @return 累计有效命令次数（uint32_t，不含无效/用法错误命令与空白行）。
 * @note  无副作用；可在主循环随时调用。
 */
uint32_t Cmd_GetCount(void);

/**
 * @brief 获取当前保存的待显示文本首地址（由 SHOW 更新、CLEAR 或初始化清空）。
 * @return 指向模块内部只读文本缓冲区的以 '\0' 结尾字符串指针（最大正文 47 字节）。
 * @note  返回指针指向模块静态缓冲，后续 SHOW/CLEAR/Cmd_Init 会就地更新其内容；无副作用。
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */


/* 以下为历史遗留的重复头文件保护块；因上方已定义 __CMD_PARSER_H，预处理阶段整体跳过，为保持非注释源码一致予以保留。 */
#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"

/* 待显示文本缓冲区总容量（单位：字节，含末尾 '\0' 结束符），正文最多保存 47 字节。 */
#define CMD_TEXT_MAX  48u

/** @brief 跳过块：Cmd_Init 声明（已被上方有效保护块覆盖）。 */
void Cmd_Init(void);

/** @brief 跳过块：Cmd_ExecuteLine 声明（已被上方有效保护块覆盖）。 */
void Cmd_ExecuteLine(const char *line);

/** @brief 跳过块：Cmd_GetCount 声明（已被上方有效保护块覆盖）。 */
uint32_t Cmd_GetCount(void);

/** @brief 跳过块：Cmd_GetDisplayText 声明（已被上方有效保护块覆盖）。 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */
