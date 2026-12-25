/**
 * @file    main.c
 * @brief   M2 里程碑主程序入口：RXNE 中断按行接收 + 串口命令解析终端。
 * @details
 * - 模块职责：配置 NVIC 分组，初始化 LED、命令解析器与 115200 bps 中断式 USART1，
 *   并在主循环中非阻塞轮询取出完整命令行或接收错误，交由命令模块解析执行并回传结果。
 * - 硬件资源：GPIOC PC13（板载 LED，低电平点亮）、USART1 PA9(TX)/PA10(RX) 115200 8N1，
 *   NVIC 分组为 NVIC_PriorityGroup_4，USART1_IRQn 抢占优先级 6。
 * - 依赖模块：stm32f10x.h、led.h、usart1.h、cmd_parser.h。
 * - 并发与上下文：采用“USART1_IRQHandler 中断收字节组行 + main 主循环前台解析执行”的前后台模型；
 *   所有阻塞串口发包与 LED/命令状态更新均在主循环完成，避免在中断内耗时。
 */

#include "stm32f10x.h"
#include "led.h"
#include "usart1.h"
#include "cmd_parser.h"

/**
 * @brief M2 里程碑程序入口。
 * @return 按 C 标准返回 int，正常运行时停留在死循环内不会返回。
 * @note  输入→处理→输出：先配 NVIC_PriorityGroup_4 与外设，再在主循环中循环调用
 *        USART1_ReadLine() 消费中断交付的完整行（调用 Cmd_ExecuteLine）或上报超长/ORE 错误。
 */
int main(void)
{
    /* 主循环承接单条完整命令行的局部缓冲（容量 64 字节含 '\0'，最多 63 字节正文）。 */
    char line_buf[USART1_RX_LINE_MAX];
    /* 最近一次调用 USART1_ReadLine() 返回的非阻塞取行状态码（OK/NONE/OVERFLOW/HW_ERROR）。 */
    USART1_RxStatus rx_status;

    /* 外设初始化前统一配置 NVIC 分组为 4 位抢占优先级、0 位子优先级，与后续 FreeRTOS 保持一致。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* 先初始化板载 LED 与命令模块状态，再开启 USART1 接收中断，避免中断到来时状态未就绪。 */
    LED_Init();
    Cmd_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Terminal M2 Ready (RXNE IRQ) ===\r\n");
    USART1_SendString("Enable 'Send Newline' (\\r\\n or \\n). Send HELP for commands.\r\n");

    /* 中断负责逐字节收帧与行尾判定，主循环消费完整行并执行命令或上报接收异常。 */
    while (1) {
        rx_status = USART1_ReadLine(line_buf, (uint16_t)sizeof(line_buf));
        if (rx_status == USART1_RX_OK) {
            /* 取到完整一行（如 LED ON）后交由命令解析模块执行并经 USART1 回包。 */
            Cmd_ExecuteLine(line_buf);
        } else if (rx_status == USART1_RX_OVERFLOW) {
            USART1_SendString("ERR: LINE TOO LONG (max 63 chars)\r\n");
        } else if (rx_status == USART1_RX_HW_ERROR) {
            USART1_SendString("ERR: UART OVERRUN (ORE)\r\n");
        }
    }
}
