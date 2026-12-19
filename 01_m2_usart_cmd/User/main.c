#include "stm32f10x.h"
#include "led.h"
#include "usart1.h"
#include "cmd_parser.h"

int main(void)
{
    char line_buf[USART1_RX_LINE_MAX];
    USART1_RxStatus rx_status;

    /* 外设初始化前统一设置NVIC分组：4位抢占优先级，不划分子优先级(兼容后续M4 FreeRTOS) */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    /* 先准备板载灯和命令状态，再开启串口接收中断 */
    LED_Init();
    Cmd_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Terminal M2 Ready (RXNE IRQ) ===\r\n");
    USART1_SendString("Enable 'Send Newline' (\\r\\n or \\n). Send HELP for commands.\r\n");

    /* 中断负责逐字节收帧，主循环取出完整的一行，再解析并回复 */
    while (1) {
        rx_status = USART1_ReadLine(line_buf, (uint16_t)sizeof(line_buf));
        if (rx_status == USART1_RX_OK) {
            /* 例如收到LED ON，命令模块会开灯、计数并回传结果 */
            Cmd_ExecuteLine(line_buf);
        } else if (rx_status == USART1_RX_OVERFLOW) {
            USART1_SendString("ERR: LINE TOO LONG (max 63 chars)\r\n");
        } else if (rx_status == USART1_RX_HW_ERROR) {
            USART1_SendString("ERR: UART OVERRUN (ORE)\r\n");
        }
    }
}
