#ifndef __OLED_H
#define __OLED_H

#include "stm32f10x.h"

/**
 * @brief 初始化I2C2并按SSD1306流程启动0.96寸OLED(含开启电荷泵与清屏)
 * @return 1表示OLED在线且初始化成功；0表示通信失败(未接屏/NACK/超时)，不卡死程序
 */
uint8_t OLED_Init(void);

/**
 * @brief 读取驱动缓存的在线标志。
 * @return 1 表示已标为在线，0 表示尚未就绪或写入失败。
 */
uint8_t OLED_IsOnline(void);

/**
 * @brief 清空OLED全屏(4行全部写0)
 * @return 1表示成功；0表示I2C通信失败
 */
uint8_t OLED_Clear(void);

/**
 * @brief 清空指定显示行(8x16字体，占2个Page)
 * @param line 行号，范围1~4
 * @return 1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ClearLine(uint8_t line);

/**
 * @brief 在指定行列显示单个8x16 ASCII字符(不可打印字符自动替换为'?')
 * @param line 行号，范围1~4
 * @param col 列号，范围1~16
 * @param ch ASCII字符
 * @return 1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ShowChar(uint8_t line, uint8_t col, char ch);

/**
 * @brief 从指定行列开始显示一行ASCII字符串，超出第16列自动截断
 * @param line 行号，范围1~4
 * @param col 起始列号，范围1~16
 * @param str 以'\0'结尾的字符串首地址(传入NULL直接返回0)
 * @return 1表示成功；0表示参数非法或I2C通信失败
 */
uint8_t OLED_ShowString(uint8_t line, uint8_t col, const char *str);

/**
 * @brief 刷新第2~4行文本内容区(最多48字符自动换行，剩余位置自动补空格清除旧字)
 * @param text 以空字符结尾的正文；空指针或空串清空内容区。
 * @return 1表示成功；0表示I2C通信失败
 */
uint8_t OLED_ShowTextArea(const char *text);

#endif /* __OLED_H */
