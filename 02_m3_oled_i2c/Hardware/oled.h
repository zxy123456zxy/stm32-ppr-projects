/**
 * @file    oled.h
 * @brief   0.96 寸 SSD1306 I2C OLED 显示驱动公开接口。
 * @details
 * - 模块职责：提供 OLED 上电初始化、在线状态查询、全屏/单行清空以及 8x16 ASCII 字符、
 *   单行字符串与第 2~4 行文本区刷新接口（屏幕分辨率 128x64，按 8x16 字模划分为 4 行 × 16 列）。
 * - 硬件资源：经由硬件 I2C2（PB10 SCL / PB11 SDA，100kHz）访问 SSD1306 从机，
 *   7 位从机地址为 0x3C（8 位写地址 0x78）。
 * - 依赖模块：stm32f10x.h；实现层依赖 i2c2_bus.h 与 OLED_Font.h（8x16 ASCII 字库）。
 * - 上下文限制：所有显示与初始化接口均为同步阻塞 I2C 操作，严禁在中断服务函数中调用；
 *   在裸机模式下由主循环调用，在 FreeRTOS 多任务模式下调度器启动后仅由 OLED 刷新任务独占调用，
 *   其他任务通过消息队列异步请求刷屏（OLED_IsOnline() 为只读单字节标志查询）。
 */

#ifndef __OLED_H
#define __OLED_H

#include "stm32f10x.h"

/**
 * @brief 初始化硬件 I2C2 并按 SSD1306 上电序列启动 0.96 寸 OLED（含开启内部电荷泵与清屏）。
 * @retval 1 OLED 在线且初始化及清屏均成功。
 * @retval 0 I2C 通信失败（如未接屏、NACK 或超时），模块标为离线且不卡死调用方。
 * @note  前置条件：系统时钟已就绪；副作用：包含上电忙等延时、初始化 I2C2 并更新在线标志。
 *        调用上下文：系统初始化阶段（主循环或调度器启动前）调用，禁止在中断中调用。
 */
uint8_t OLED_Init(void);

/**
 * @brief 读取驱动缓存的 OLED 最近一次通信在线状态。
 * @retval 1 OLED 当前标记为在线正常。
 * @retval 0 OLED 尚未初始化、未接屏或最近一次 I2C 写入失败。
 * @note  前置条件：无；无硬件 I2C 访问与副作用；可在主循环或任务中随时查询。
 */
uint8_t OLED_IsOnline(void);

/**
 * @brief 清空 OLED 全屏显存（8 个 Page、4 个字符行全部写 0）。
 * @retval 1 全屏清空成功（同时置在线标志为 1）。
 * @retval 0 I2C 通信失败（同时置在线标志为 0）。
 * @note  前置条件：已调用 OLED_Init()；调用上下文：主循环或独占 OLED 的任务，禁止在中断中调用。
 */
uint8_t OLED_Clear(void);

/**
 * @brief 清空指定字符行的显存内容（8x16 字体，每行占用连续 2 个 Page）。
 * @param line 字符行号，有效范围 1~4（超出范围直接返回 0 且不操作总线）。
 * @retval 1 指定行清空成功。
 * @retval 0 行号参数越界或 I2C 通信失败。
 * @note  前置条件：已调用 OLED_Init()；调用上下文：主循环或独占 OLED 的任务，禁止在中断中调用。
 */
uint8_t OLED_ClearLine(uint8_t line);

/**
 * @brief 在指定字符行列显示单个 8x16 ASCII 字符。
 * @param line 字符行号，有效范围 1~4。
 * @param col  字符列号，有效范围 1~16（每列宽 8 像素）。
 * @param ch   待显示 ASCII 字符；超出可打印范围 ' '(0x20)~'~'(0x7E) 时自动替换为 '?'。
 * @retval 1 字符写入成功。
 * @retval 0 行列参数越界或 I2C 通信失败。
 * @note  前置条件：已调用 OLED_Init()；调用上下文：主循环或独占 OLED 的任务，禁止在中断中调用。
 */
uint8_t OLED_ShowChar(uint8_t line, uint8_t col, char ch);

/**
 * @brief 从指定行列开始在单行内显示以 '\0' 结尾的 ASCII 字符串。
 * @param line 字符行号，有效范围 1~4。
 * @param col  起始字符列号，有效范围 1~16。
 * @param str  以 '\0' 结尾的字符串首地址（传入 NULL 直接返回 0）；超出第 16 列自动截断。
 * @retval 1 字符串写入成功。
 * @retval 0 参数非法（str 为 NULL 或行列越界）或 I2C 通信失败。
 * @note  前置条件：已调用 OLED_Init()；不会自动清除本行字符串末尾之后残留的旧字符。
 *        调用上下文：主循环或独占 OLED 的任务，禁止在中断中调用。
 */
uint8_t OLED_ShowString(uint8_t line, uint8_t col, const char *str);

/**
 * @brief 刷新第 2~4 行正文内容区（共 3 行 × 16 列 = 48 字符，自动换行并用空格覆盖旧字）。
 * @param text 以 '\0' 结尾的正文字符串首地址；传入 NULL 或空串 "" 时整片正文区填满空格清空。
 * @retval 1 全部 48 个字符单元刷新成功。
 * @retval 0 刷新过程中发生 I2C 通信失败。
 * @note  前置条件：已调用 OLED_Init()；超过 48 字符的部分会被忽略，不改动第 1 行状态栏。
 *        调用上下文：主循环或独占 OLED 的任务，禁止在中断中调用。
 */
uint8_t OLED_ShowTextArea(const char *text);

#endif /* __OLED_H */
