/**
 * @file    main.c
 * @brief   M3 里程碑主程序入口：RXNE 中断串口终端 + 硬件 I2C2 驱动 0.96 寸 OLED。
 * @details
 * - 模块职责：配置 NVIC 分组，初始化板载 LED、命令解析器、115200 bps 中断式 USART1 以及
 *   硬件 I2C2 OLED（带无屏离线降级，不卡死启动），并在主循环中消费串口命令行同步刷新 OLED。
 * - 硬件资源：GPIOC PC13（LED，低电平点亮）、USART1 PA9(TX)/PA10(RX) 115200 8N1（抢占优先级 6）、
 *   I2C2 PB10(SCL)/PB11(SDA) 100kHz 连接 0x3C SSD1306 OLED。
 * - 依赖模块：stm32f10x.h、led.h、usart1.h、oled.h、cmd_parser.h。
 * - 并发与上下文：采用“USART1_IRQHandler 中断组行 + main 主循环消费并同步刷屏”的前后台模型；
 *   所有 I2C 刷屏与串口发送均在主循环串行执行，禁止中断直接访问 I2C2。
 */

#include "stm32f10x.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "cmd_parser.h"

/**
 * @brief M3 里程碑程序入口。
 * @return 按 C 标准返回 int，正常运行时停留在死循环内不会返回。
 * @note  输入→处理→输出：先配 NVIC_PriorityGroup_4、LED、命令模块与 USART1，再尝试初始化
 *        OLED（在线则刷初始画面，离线则串口提示并降级），最后在主循环持续消费命令行与错误状态。
 */
int main(void)
{
    /* 主循环承接单条完整命令行的局部缓冲（容量 64 字节含 '\0'，最多 63 字节正文）。 */
    char line_buf[USART1_RX_LINE_MAX];
    /* 最近一次调用 USART1_ReadLine() 返回的非阻塞取行状态码（OK/NONE/OVERFLOW/HW_ERROR）。 */
    USART1_RxStatus rx_status;

    /* 外设初始化前统一设置 NVIC 分组为 4 位抢占优先级、0 位子优先级，与后续 FreeRTOS 一致。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* 先准备板载灯和命令模块状态，再开启串口接收中断。 */
    LED_Init();
    Cmd_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Terminal M3 Ready (I2C2 OLED) ===\r\n");

    /* 初始化硬件 I2C2 与 OLED；未接屏或 NACK/超时时仅串口报告离线不卡死，串口命令仍可独立工作。 */
    if (OLED_Init() != 0u) {
        Cmd_RefreshOled();
        USART1_SendString("OLED: ONLINE (I2C2 PB10/PB11)\r\n");
    } else {
        USART1_SendString("OLED: OFFLINE (check PB10/PB11)\r\n");
    }
    USART1_SendString("Enable 'Send Newline' (\\r\\n or \\n). Send HELP for commands.\r\n");

    /* 中断负责逐字节收帧与行尾判定，主循环消费完整行并同步执行命令、刷新 OLED 与回包。 */
    while (1) {
        rx_status = USART1_ReadLine(line_buf, (uint16_t)sizeof(line_buf));
        if (rx_status == USART1_RX_OK) {
            Cmd_ExecuteLine(line_buf);
        } else if (rx_status == USART1_RX_OVERFLOW) {
            USART1_SendString("ERR: LINE TOO LONG (max 63 chars)\r\n");
        } else if (rx_status == USART1_RX_HW_ERROR) {
            USART1_SendString("ERR: UART OVERRUN (ORE)\r\n");
        }
    }
}
