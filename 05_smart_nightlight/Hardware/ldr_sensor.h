/*
 * 模块职责：光敏电阻传感器DO数字口驱动，负责读取PA0电平并做多拍消抖，输出稳定的环境明暗状态
 * 硬件资源：PA0(GPIOA，GPIO_Mode_IPU上拉输入，连接LM393光敏模块DO口；模块VCC接3.3V、GND接GND)
 * 依赖模块：stm32f10x_rcc、stm32f10x_gpio
 * 调用上下文：初始化、消抖更新及稳定状态查询均在前台；原始采样仅读 GPIO 寄存器。
 */
#ifndef __LDR_SENSOR_H
#define __LDR_SENSOR_H

#include "stm32f10x.h"

/*
 * 电平极性约定：LM393光敏模块DO为开漏输出，遮光偏暗时呈高阻态由上拉拉高(Bit_SET)，照光偏亮时导通拉低(Bit_RESET)
 * 若实测手里模块极性相反，仅需将此处改为Bit_RESET即可
 */
#define LDR_DARK_LEVEL      Bit_SET

/* 翻转确认阈值：连续 5 次读到与稳定状态相反的采样，标称 10 ms/拍。 */
#define LDR_DEBOUNCE_COUNT  5u

/**
 * @brief 配置 PA0 上拉输入，采样初始明暗并清零消抖计数。
 * @note 在启动阶段调用。
 */
void Ldr_Init(void);

/**
 * @brief 读取 PA0 原始明暗，用于初始化和极性排查。
 * @return 1 表示暗，0 表示亮。
 * @note 先配置 PA0 为输入。
 */
uint8_t Ldr_ReadRawDark(void);

/**
 * @brief 采样一次 PA0，连续 5 拍与稳定状态相反时确认翻转。
 * @return 1 表示稳定状态翻转，0 表示本拍状态未变。
 * @note 初始化后由主循环约每 10 ms 调用一次。
 */
uint8_t Ldr_Update(void);

/**
 * @brief 读取消抖后的稳定明暗。
 * @return 1 表示暗，0 表示亮。
 * @note 初始化后在前台读取。
 */
uint8_t Ldr_IsDark(void);

#endif /* __LDR_SENSOR_H */
