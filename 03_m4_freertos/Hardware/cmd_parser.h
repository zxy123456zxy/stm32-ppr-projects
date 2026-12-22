#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "queue.h"

/* 待显示文本缓冲区的总容量（含末尾'\0'结束符），正文最多保存47字节 */
#define CMD_TEXT_MAX  48u

/* 投递给OLED刷新任务的队列消息，打包一次刷屏所需的完整状态快照 */
typedef struct {
    uint8_t update_text;          /* 0=仅刷第1行状态栏，1=同时刷第1行状态栏与第2~4行文本区 */
    uint8_t led_on;               /* 当前LED状态：1表示点亮，0表示熄灭 */
    uint32_t cmd_count;           /* 当前累计有效命令数 */
    char text[CMD_TEXT_MAX];      /* 待显示文本快照(update_text为1时有效) */
} OledMsg_t;

/*
 * 功能：初始化命令模块状态，将命令计数清零、待显示文本清空、默认开启心跳闪烁
 * 参数：无
 * 返回：无
 */
void Cmd_Init(void);

/*
 * 功能：绑定OLED刷新消息队列句柄；绑定后命令模块不再直接操作I2C，而是发消息交由OLED任务刷屏
 * 参数：oled_queue - FreeRTOS队列句柄(元素类型为OledMsg_t，传入NULL表示解绑)
 * 返回：无
 */
void Cmd_BindOledQueue(QueueHandle_t oled_queue);

/*
 * 功能：向OLED队列投递一次刷屏请求(非阻塞，队列满时自动丢弃不卡死调用方)
 * 参数：update_text - 0表示只刷第1行状态栏，非0表示全屏刷新状态栏和文本区
 * 返回：无
 */
void Cmd_PostOledRefresh(uint8_t update_text);

/*
 * 功能：解析并执行一条以'\0'结尾的命令（去首尾空白、命令名忽略大小写），通过串口回传结果并投递OLED刷新消息
 * 参数：line - 命令字符串首地址(传入NULL或纯空白行则直接返回，不计数)
 * 返回：无
 */
void Cmd_ExecuteLine(const char *line);

/*
 * 功能：执行一次心跳步进；若心跳开关处于开启状态，则翻转PC13 LED并投递状态栏刷新消息
 * 参数：无
 * 返回：无
 */
void Cmd_HeartbeatStep(void);

/*
 * 功能：将LED状态和命令计数格式化为16列固定宽度的OLED第1行状态栏字符串("LED:ON  CNT:3   ")
 * 参数：out       - 输出缓冲区(长度至少17字节，含末尾'\0')
 *       led_on    - LED状态(非0为ON，0为OFF)
 *       cmd_count - 累计有效命令数
 * 返回：无
 */
void Cmd_FormatStatusLine(char out[17], uint8_t led_on, uint32_t cmd_count);

/*
 * 功能：查询当前心跳任务是否处于开启状态
 * 参数：无
 * 返回：1表示开启，0表示已暂停(手动控灯模式)
 */
uint8_t Cmd_IsHeartbeatEnabled(void);

/*
 * 功能：获取自初始化以来成功执行的有效命令总数
 * 参数：无
 * 返回：累计有效命令数(uint32_t)
 */
uint32_t Cmd_GetCount(void);

/*
 * 功能：获取当前保存的待显示文本(由SHOW更新、CLEAR清空)
 * 参数：无
 * 返回：指向模块内部文本缓冲区的只读字符串指针
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */
