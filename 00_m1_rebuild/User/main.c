#include "stm32f10x.h"
#include "led.h"
#include "usart1.h"

int main(void)
{
    uint8_t rx_byte = 0u;

    LED_Init();
    USART1_Init(115200u);

    /* 启动提示用纯ASCII，避免源码UTF-8和串口助手GBK编码不一致导致乱码 */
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
                /* 其他字符原样回显，用来验证双向收发正常 */
                USART1_SendString(rx_byte);
            }
        }
    }
}
