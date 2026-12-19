#ifndef __OLED_H
#define __OLED_H

#include "stm32f10x.h"

/*
 * 功能：初始化I2C2并按SSD1306流程启动0.96寸OLED(含开启电荷泵与清屏)
 * 参数：无
 * 返回：1表示OLED在线且初始化成功；0表示通信失败(未接屏/NACK/超时)，不卡死程序
 */
uint8_t OLED_Init(void);

/*
 * 功能：查询最近一次OLED通信状态
 * 参数：无
 * 返回：1表示OLED在线正常；0表示离线或通信异常
 */
uint8_t OLED_IsOnline(void);

/*
 * 功能：清空OLED全屏(4行全部写0)
 * 参数：无
 * 返回：1表示成功；0表示I2C通信失败
 */
uint8_t OLED_Clear(void);

/*
 * 功能：清空指定显示行(8x16字体，占2个Page)
 * 参数：line - 行号，范围1~4
 * 返回：1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ClearLine(uint8_t line);

/*
 * 功能：在指定行列显示单个8x16 ASCII字符(不可打印字符自动替换为'?')
 * 参数：line - 行号，范围1~4
 *       col  - 列号，范围1~16
 *       ch   - ASCII字符
 * 返回：1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ShowChar(uint8_t line, uint8_t col, char ch);

/*
 * 功能：从指定行列开始显示一行ASCII字符串，超出第16列自动截断
 * 参数：line - 行号，范围1~4
 *       col  - 起始列号，范围1~16
 *       str  - 以'\0'结尾的字符串首地址(传入NULL直接返回0)
 * 返回：1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ShowString(uint8_t line, uint8_t col, const char *str);

/*
 * 功能：刷新第2~4行文本内容区(最多48字符自动换行，剩余位置自动补空格清除旧字)
 * 参数：text - 待显示文本首地址(传入NULL或""表示清空内容区)
 * 返回：1表示成功；0表示I2C通信失败
 */
uint8_t OLED_ShowTextArea(const char *text);

#endif /* __OLED_H */
