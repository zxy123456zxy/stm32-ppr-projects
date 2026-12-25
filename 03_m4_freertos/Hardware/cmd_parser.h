/**
 * @file    cmd_parser.h
 * @brief   M4/M5 里程碑 FreeRTOS 多任务命令解析、心跳协作与 OLED 队列投递公开接口。
 * @details
 * - 模块职责：解析并执行串口命令、维护有效命令计数/显示正文/心跳使能状态，并通过 FreeRTOS
 *   消息队列向 OLED 刷新任务投递状态快照（OledMsg_t），解耦命令解析、心跳闪烁与 I2C 刷屏。
 * - 硬件资源：不直接访问 I2C2；通过 led 与 usart1 间接访问 PC13 LED（低电平点亮）与 USART1；
 *   I2C2/OLED 在调度器启动后完全交由 vOledTask 单一任务独占访问。
 * - 依赖模块：stm32f10x.h、FreeRTOS.h、queue.h；实现层依赖 led.h、usart1.h、oled.h、task.h（M5 额外依赖 m5_exp.h）。
 * - 上下文限制：
 *   - 队列生产者为 vCmdTask（Cmd_PostOledRefresh）与 vHeartbeatTask（Cmd_HeartbeatStep），
 *     消费者为 vOledTask；队列满时采用超时 0 非阻塞丢弃，避免反向阻塞串口或心跳任务。
 *   - 心跳步进 Cmd_HeartbeatStep() 使用 taskENTER_CRITICAL()/taskEXIT_CRITICAL() 保护“查开关+翻灯+拍快照”
 *     的原子性，退出临界区后再调用 xQueueSend()（严禁在临界区内调用队列/阻塞 API）。
 *   - 全部接口均设计用于任务态或调度器启动前，禁止在中断服务函数中调用。
 */

#ifndef __CMD_PARSER_H
#define __CMD_PARSER_H

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "queue.h"

/* 待显示文本缓冲区总容量（单位：字节，含末尾 '\0' 结束符），有效正文上限为 47 字节。 */
#define CMD_TEXT_MAX  48u

/**
 * @brief 投递给 OLED 刷新任务（vOledTask）的队列消息结构体（值拷贝快照语义）。
 * @details 生产者在入队瞬间把 LED 状态、命令计数与正文打包成独立快照，消费者按快照刷屏，
 *          避免消费者跨任务直接读取 s_display_text/s_cmd_count 导致数据撕裂或竞态。
 */
typedef struct {
    uint8_t update_text;          /**< 刷屏范围标志：0=仅刷新第 1 行状态栏，1=同时刷新第 1 行状态栏与第 2~4 行正文区。 */
    uint8_t led_on;               /**< 拍快照瞬间的 PC13 LED 状态：1=点亮，0=熄灭。 */
    uint32_t cmd_count;           /**< 拍快照瞬间的累计有效命令次数。 */
    char text[CMD_TEXT_MAX];      /**< 正文快照缓冲（48 字节含 '\0'，仅当 update_text!=0 时携带有效正文）。 */
} OledMsg_t;

/**
 * @brief 初始化命令模块状态（命令计数清零、正文置空、默认开启心跳闪烁、解绑 OLED 队列）。
 * @note  前置条件：无；副作用：重置模块全部静态状态。
 *        调用上下文：系统初始化阶段（vTaskStartScheduler() 前）调用一次。
 */
void Cmd_Init(void);

/**
 * @brief 绑定 OLED 刷新消息队列句柄。
 * @param oled_queue 元素类型为 OledMsg_t 的 FreeRTOS 队列句柄（传入 NULL 表示解绑，后续投递直接忽略）。
 * @note  前置条件：已通过 xQueueCreate(..., sizeof(OledMsg_t)) 创建有效队列。
 *        副作用：绑定后命令模块不再直接操作 I2C2，全部刷屏请求经该队列异步交由 vOledTask 执行。
 *        调用上下文：调度器启动前的初始化阶段调用，禁止在中断中调用。
 */
void Cmd_BindOledQueue(QueueHandle_t oled_queue);

/**
 * @brief 抓取当前状态快照并向 OLED 队列非阻塞投递一次刷屏请求。
 * @param update_text 0 表示仅刷新第 1 行状态栏；非 0 表示同时刷新状态栏与第 2~4 行正文区。
 * @note  前置条件：已调用 Cmd_BindOledQueue()（若队列未绑定则静默返回）。
 *        满队列处理：调用 xQueueSend(..., 0u) 非阻塞入队，队列满时自动丢弃本帧，不卡死调用任务。
 *        调用上下文：任务态（如 vCmdTask）或调度器启动前投递初始画面时调用，禁止在中断中调用。
 */
void Cmd_PostOledRefresh(uint8_t update_text);

/**
 * @brief 解析并执行一条以 '\0' 结尾的串口命令，通过 USART1 回包并向 OLED 队列投递刷新快照。
 * @param line 命令字符串首地址（单行正文不超过 63 字节；传入 NULL 或纯空白行时直接返回，不计数、不回包）。
 * @note  前置条件：已初始化 LED/USART1/Cmd 并绑定 OLED 队列。
 *        副作用：自动裁剪首尾空白、命令名忽略大小写；手动控灯命令（LED ON/OFF/TOGGLE）会顺带暂停心跳
 *        （s_heartbeat_en=0），HB ON/OFF 控制心跳开关；M5 版本额外支持 EXP GOOD/BAD/STACK 实验命令。
 *        调用上下文：仅由串口命令任务（vCmdTask）调用，禁止在中断中调用。
 */
void Cmd_ExecuteLine(const char *line);

/**
 * @brief 执行一次心跳步进：若心跳开启则翻转 PC13 LED 并向 OLED 队列投递状态栏刷新快照。
 * @note  临界区保护：使用 taskENTER_CRITICAL()/taskEXIT_CRITICAL() 原子保护“读取 s_heartbeat_en +
 *        LED_Toggle() + 拍摄 OledMsg_t 快照”，防止与 vCmdTask 手动控灯/暂停心跳交错；
 *        退出临界区后再调用 xQueueSend(..., 0u)（队列满时静默丢弃），严禁在临界区内调用队列 API。
 *        调用上下文：仅由心跳任务（vHeartbeatTask）周期性调用，禁止在中断中调用。
 */
void Cmd_HeartbeatStep(void);

/**
 * @brief 按给定快照将 LED 状态与命令计数格式化为 16 列固定宽度的第 1 行状态栏字符串。
 * @param[out] out       输出缓冲区（容量至少 17 字节，前 16 字节以空格补齐覆盖旧字，out[16] 写 '\0'）。
 * @param      led_on    LED 状态快照（非 0 显示 "ON"，0 显示 "OFF"）。
 * @param      cmd_count 累计有效命令数快照（最多显示 4 位十进制数字至第 16 列）。
 * @note  纯数据格式化函数，不访问任何硬件或模块静态共享状态，可安全在 vOledTask 中调用。
 */
void Cmd_FormatStatusLine(char out[17], uint8_t led_on, uint32_t cmd_count);

/**
 * @brief 查询当前心跳闪烁开关状态。
 * @retval 1 心跳任务处于开启状态（允许自动翻转 PC13 LED）。
 * @retval 0 心跳任务处于暂停状态（手动控灯模式或已执行 HB OFF）。
 * @note  只读查询 volatile 单字节标志，无副作用；可在任务态调用。
 */
uint8_t Cmd_IsHeartbeatEnabled(void);

/**
 * @brief 获取自初始化以来成功执行的有效命令总数。
 * @return 累计有效命令次数（uint32_t）。
 * @note  无副作用；可在任务态调用。
 */
uint32_t Cmd_GetCount(void);

/**
 * @brief 获取当前保存的待显示正文首地址（由 SHOW 更新、CLEAR 或初始化清空）。
 * @return 指向模块内部只读文本缓冲区的以 '\0' 结尾字符串指针（最大正文 47 字节）。
 * @note  返回指针指向模块静态缓冲，跨任务刷屏应改用 OledMsg_t 队列快照而非直接读取该指针。
 */
const char *Cmd_GetDisplayText(void);

#endif /* __CMD_PARSER_H */
