#ifndef __LED_H
#define __LED_H

#include "stm32f10x.h"

/*
 * 功能：初始化板载LED引脚(PC13)，配置为开漏输出(2MHz)，默认熄灭
 * 参数：无
 * 返回：无
 */
void LED_Init(void);

/*
 * 功能：点亮PC13板载LED(拉低引脚电平)
 * 参数：无
 * 返回：无
 */
void LED_On(void);

/*
 * 功能：熄灭PC13板载LED(释放开漏引脚)
 * 参数：无
 * 返回：无
 */
void LED_Off(void);

/*
 * 功能：翻转PC13板载LED当前状态(亮变灭、灭变亮)
 * 参数：无
 * 返回：无
 */
void LED_Toggle(void);

/*
 * 功能：读取软件当前输出的LED状态(读ODR寄存器)
 * 参数：无
 * 返回：1表示LED当前点亮，0表示当前熄灭
 */
uint8_t LED_IsOn(void);

#endif /* __LED_H */
