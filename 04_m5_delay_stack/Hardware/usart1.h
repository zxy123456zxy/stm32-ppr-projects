/**
 * @file    usart1.h
 * @brief   M4/M5 里程碑 FreeRTOS 适配版 USART1 驱动公开接口（中断收行 + 任务通知唤醒）。
 * @details
 * - 模块职责：在 USART1 RXNE 中断中逐字节组行与检测超长/ORE 异常，交付事件时通过
 *   vTaskNotifyGiveFromISR() 唤醒绑定的命令任务，同时提供阻塞发送与非阻塞取行接口。
 * - 硬件资源：APB2 总线 GPIOA 与 USART1；PA9(TX) 复用推挽输出（GPIO_Mode_AF_PP，50MHz），
 *   PA10(RX) 浮空输入（GPIO_Mode_IN_FLOATING）；8N1 无流控；NVIC USART1_IRQn 抢占优先级 6
 *   （数值 >= configMAX_SYSCALL_INTERRUPT_PRIORITY=5，可安全调用 FreeRTOS FromISR API）。
 * - 依赖模块：stm32f10x.h、FreeRTOS.h、task.h。
 * - 上下文限制：采用“USART1_IRQHandler 生产并通知 + 命令任务（vCmdTask）阻塞等待并消费”模型；
 *   USART1_ReadLine() 在拷贝与清标志期间短暂屏蔽 USART1_IRQn 保护共享槽；
 *   发送接口含 TXE/TC 忙等且无内部互斥锁，仅在任务态或调度器启动前调用，严禁在中断中调用。
 */

#ifndef __USART1_H
#define __USART1_H

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"

/* 单行接收缓冲区总容量（单位：字节，含末尾 '\0' 结束符），单行有效正文上限为 63 字节。 */
#define USART1_RX_LINE_MAX  64u

/**
 * @brief USART1_ReadLine() 的非阻塞取行结果状态码。
 */
typedef enum {
    USART1_RX_NONE = 0,   /**< 当前无待取完整行或错误（或调用参数非法）。 */
    USART1_RX_OK,         /**< 成功取出一整行有效文本（不含 '\r'/'\n'）并写入 dst。 */
    USART1_RX_OVERFLOW,   /**< 上一行超过 63 字节，ISR 已丢弃该行余下字节直至 '\n'。 */
    USART1_RX_HW_ERROR    /**< 检测到硬件接收溢出（ORE），当前半行已丢弃复位。 */
} USART1_RxStatus;

/**
 * @brief 初始化 USART1（PA9 TX、PA10 RX）为 8N1、无流控，并开启 RXNE 接收中断（抢占优先级 6）。
 * @param baudrate 串口波特率，单位 bps（常用 115200）。
 * @note  前置条件：须先在 main() 开头设置 NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4)。
 *        副作用：清空软件接收缓冲、错误标志及已绑定的任务句柄，使能 APB2 时钟、RXNE 中断与 NVIC。
 *        调用上下文：系统初始化阶段（vTaskStartScheduler() 之前）调用一次，禁止在中断中调用。
 */
void USART1_Init(uint32_t baudrate);

/**
 * @brief 绑定待唤醒的串口命令任务句柄，供中断在收到完整行或异常时发任务通知。
 * @param task_handle 目标 FreeRTOS 任务句柄（消费者为 vCmdTask；传入 NULL 表示取消绑定、不发通知）。
 * @note  前置条件：在 USART1_Init() 之后且已成功创建目标任务时调用。
 *        副作用：更新模块内部静态句柄 s_rx_task_handle；后续 USART1_IRQHandler 在交付完整行、
 *        超长行或 ORE 时调用 vTaskNotifyGiveFromISR() 唤醒该任务。
 *        调用上下文：启动调度器前或任务初始化阶段调用，禁止在中断中调用。
 */
void USART1_BindRxTask(TaskHandle_t task_handle);

/**
 * @brief 阻塞发送单个字节（先等 TXE=1 再写入 DR）。
 * @param byte 待发送的 1 字节数据。
 * @note  前置条件：已调用 USART1_Init()；返回时仅保证字节进入 DR，移位寄存器可能仍在发送。
 *        调用上下文：调度器启动前或任务态调用，禁止在中断中调用。
 */
void USART1_SendByte(uint8_t byte);

/**
 * @brief 阻塞发送以 '\0' 结尾的字符串，并在整串写完后等待一次 TC 确认最后一帧停止位发出。
 * @param str 以 '\0' 结尾的字符串首地址（传入 NULL 则直接返回，无副作用）。
 * @note  前置条件：已调用 USART1_Init()；多任务并发调用会交错输出，需由上层错峰或统一任务发送。
 *        调用上下文：调度器启动前或任务态调用，禁止在中断中调用。
 */
void USART1_SendString(const char *str);

/**
 * @brief 将 32 位无符号整数格式化为十进制 ASCII 字符串并阻塞发送，末尾等待 TC。
 * @param val 待发送的 32 位无符号整数（范围 0 ~ 4294967295）。
 * @note  前置条件：已调用 USART1_Init()；内部仅用 12 字节栈缓冲，避免 printf 占用大任务栈。
 *        调用上下文：调度器启动前或任务态调用，禁止在中断中调用。
 */
void USART1_SendUint32(uint32_t val);

/**
 * @brief 非阻塞取出一条已收齐的命令或一项接收错误（通常由命令任务收到通知后循环调用至返回 NONE）。
 * @param[out] dst     目标接收缓冲区首地址；返回错误时写入空串 ""，无数据时不改写 dst。
 * @param      dst_cap 目标缓冲区总容量（单位：字节，含末尾 '\0'）；容量不足时安全截断并补 '\0'，仍返回 USART1_RX_OK。
 * @retval USART1_RX_OK       成功取出一整行（已剥离 '\r' 与 '\n'，单槽占用时 ISR 会丢弃后续新行）。
 * @retval USART1_RX_HW_ERROR 检测到硬件接收溢出 ORE（优先级高于 OVERFLOW）。
 * @retval USART1_RX_OVERFLOW 检测到超过 63 字节的超长行并已完成丢弃。
 * @retval USART1_RX_NONE     当前无待取事件，或 dst 为 NULL、dst_cap 为 0。
 * @note  前置条件：已调用 USART1_Init()；副作用：拷贝与清标志期间短暂关闭/恢复 USART1_IRQn；
 *        状态上报优先级为：完整行(USART1_RX_OK) > 硬件溢出(USART1_RX_HW_ERROR) > 行超长(USART1_RX_OVERFLOW)。
 *        调用上下文：仅在消费任务（vCmdTask）中调用，禁止在中断中调用。
 */
USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap);

#endif /* __USART1_H */
