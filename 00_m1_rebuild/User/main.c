/**
 * @file    main.c
 * @brief   M1 里程碑主程序入口：最小系统重建、PC13 LED 控制与 USART1 轮询双向通信验证。
 * @details
 * - 模块职责：初始化板载 LED 与 115200 bps 轮询串口，打印纯 ASCII 启动横幅，并在主循环中
 *   轮询单字节命令（'1' 开灯、'0' 关灯、't'/'T' 翻转、其余字符原样回显）。
 * - 硬件资源：GPIOC PC13（板载 LED，低电平点亮）、USART1 PA9(TX)/PA10(RX) 115200 8N1。
 * - 依赖模块：stm32f10x.h、led.h、usart1.h。
 * - 并发与上下文：裸机单线程超级循环（super-loop），无中断与 RTOS 调度。
 */

#include "stm32f10x.h"
#include "led.h"
#include "usart1.h"

/**
 * @brief M1 里程碑程序入口。
 * @return 按 C 标准返回 int，正常运行时停留在死循环内不会返回。
 * @note  输入→处理→输出：轮询 USART1_TryReadByte() 获取单字节，根据键值控制 PC13 LED 并
 *        经 USART1 回传 ASCII 结果或原样回显，用于验证时钟、串口收发与 GPIO 控制链路。
 */
int main(void)
{
    /* 最近一次从 USART1 轮询读出的 1 字节原始数据，取值 0x00~0xFF；每次收到新字节时刷新。 */
    uint8_t rx_byte = 0u;

    LED_Init();
    USART1_Init(115200u);

    /* 启动提示采用纯 ASCII，避免源码 UTF-8 与部分串口助手默认 GBK 编码不一致导致乱码。 */
    USART1_SendString("\r\n=== STM32 Terminal M1 Ready ===\r\n");
    USART1_SendString("Send '1'=LED ON, '0'=LED OFF, 't'=TOGGLE, others=Echo\r\n");

    while (1) {
        if (USART1_TryReadByte(&rx_byte)) {
            if (rx_byte == '1') {
                LED_On();
                USART1_SendString("OK: LED ON\r\n");
            } else if (rx_byte == '0') {
                LED_Off();
                USART1_SendString("OK: LED OFF\r\n");
            } else if (rx_byte == 't' || rx_byte == 'T') {
                LED_Toggle();
                USART1_SendString(LED_IsOn() ? "OK: LED ON\r\n" : "OK: LED OFF\r\n");
            } else {
                /* 其他字符原样回显，用于验证上位机与单片机双向串口链路正常。 */
                USART1_SendByte(rx_byte);
            }
        }
    }
}
