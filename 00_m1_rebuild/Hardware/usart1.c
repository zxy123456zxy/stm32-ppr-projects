#include "usart1.h"
#include <stddef.h>

void USART1_Init(uint32_t baudrate)
{
    GPIO_InitTypeDef gpio_init;
    USART_InitTypeDef usart_init;

    /* GPIOA和USART1都在APB2总线上 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

    /* PA9(USART1_TX)：复用推挽输出 */
    gpio_init.GPIO_Pin   = GPIO_Pin_9;
    gpio_init.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* PA10(USART1_RX)：浮空输入，由外部USB转TTL的TX驱动 */
    gpio_init.GPIO_Pin   = GPIO_Pin_10;
    gpio_init.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* 8N1、无硬件流控、同时开启发送和接收 */
    usart_init.USART_BaudRate            = baudrate;
    usart_init.USART_WordLength          = USART_WordLength_8b;
    usart_init.USART_StopBits            = USART_StopBits_1;
    usart_init.USART_Parity              = USART_Parity_No;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &usart_init);

    USART_Cmd(USART1, ENABLE);
}

void USART1_SendByte(uint8_t byte)
{
    /* TXE=1表示发送数据寄存器空，可以写入下一个字节 */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TXE) == RESET) {
    }
    USART_SendData(USART1, (uint16_t)byte);
}

void USART1_SendString(const char *str)
{
    if (str == NULL) {
        return;
    }

    while (*str != '\0') {
        USART1_SendByte((uint8_t)(*str));
        str++;
    }

    /* 整串写完后等一次TC，确认最后一帧的停止位也已发出 */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
    }
}

uint8_t USART1_TryReadByte(uint8_t *out_byte)
{
    if (out_byte == NULL) {
        return 0u;
    }

    /* 如果发生溢出错误(ORE)：先读SR(GetFlagStatus)再读DR清除标志 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
    }

    /* RXNE=1表示收到新字节，读出并返回1；没数据就返回0不死等 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_RXNE) != RESET) {
        *out_byte = (uint8_t)(USART_ReceiveData(USART1) & 0xFFu);
        return 1u;
    }

    return 0u;
}
