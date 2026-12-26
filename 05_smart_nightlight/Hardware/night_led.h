#ifndef __NIGHT_LED_H
#define __NIGHT_LED_H

#include "stm32f10x.h"

/**
 * @brief 初始化外接夜灯引脚(PA1)，配置为推挽输出(50MHz)，默认输出低电平熄灭
 */
void NightLed_Init(void);

/**
 * @brief 点亮PA1外接夜灯(输出高电平)
 */
void NightLed_On(void);

/**
 * @brief 熄灭PA1外接夜灯(输出低电平)
 */
void NightLed_Off(void);

/**
 * @brief 按开关值统一设置PA1外接夜灯状态，供状态机调用
 * @param on 非0表示点亮夜灯，0表示熄灭夜灯
 */
void NightLed_Set(uint8_t on);

/**
 * @brief 读取当前软件输出的夜灯开关状态(读PA1输出数据寄存器ODR)
 * @return 1表示当前点亮，0表示当前熄灭
 */
uint8_t NightLed_IsOn(void);

#endif /* __NIGHT_LED_H */
