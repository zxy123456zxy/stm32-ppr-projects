/**
 * @file    usart1.c
 * @brief   M1 里程碑轮询式 USART1 串口驱动实现。
 * @details
 * - 模块职责：配置 GPIOA/USART1 硬件寄存器，实现基于 TXE/TC 的阻塞发送与基于 ORE/RXNE 的非阻塞轮询接收。
 * - 硬件资源：APB2 总线 GPIOA 与 USART1；PA9(TX) 为 GPIO_Mode_AF_PP(50MHz)，PA10(RX) 为
 *   GPIO_Mode_IN_FLOATING；8N1 无流控，未开启 NVIC 中断。
 * - 依赖模块：usart1.h、stddef.h、STM32F10x GPIO/USART/RCC 标准外设库。
 * - 并发与上下文：无内部静态变量，纯轮询操作 USART1 硬件寄存器；仅限 M1 裸机单线程主循环调用。
 */

#include "usart1.h"
#include <stddef.h>

void USART1_Init(uint32_t baudrate)
{
    /* PA9(TX 复用推挽) 与 PA10(RX 浮空输入) 的 GPIO 配置结构体，依次写入 GPIOA。 */
    GPIO_InitTypeDef gpio_init;
    /* USART1 波特率、8N1 帧格式、无流控与收发模式配置结构体。 */
    USART_InitTypeDef usart_init;

    /* GPIOA 与 USART1 均挂载在 APB2 总线上，配置前须先开启时钟。 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

    /* PA9(USART1_TX)：复用推挽输出，由 USART1 外设接管输出驱动。 */
    gpio_init.GPIO_Pin   = GPIO_Pin_9;
    gpio_init.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* PA10(USART1_RX)：浮空输入，电平由外部 USB 转 TTL 模块的 TX 引脚驱动。 */
    gpio_init.GPIO_Pin   = GPIO_Pin_10;
    gpio_init.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* 配置 8 位数据、无校验、1 位停止位、无硬件流控，同时使能发送与接收。 */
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
    /* 等待 TXE=1（发送数据寄存器空），此时可写入下一字节；移位寄存器可能仍在发送上一帧。 */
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

    /* 整串字节写完后等待一次 TC=1，确保最后一帧的停止位已从 TX 移位寄存器完整发出。 */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
    }
}

/*
 * 实现流程：先检 ORE（按手册规则先读 SR 再读 DR 清除溢出状态），再检 RXNE；
 * 若有新字节则读 DR（同时硬件自动清 RXNE）写入 *out_byte 并返回 1，否则立即返回 0。
 */
uint8_t USART1_TryReadByte(uint8_t *out_byte)
{
    if (out_byte == NULL) {
        return 0u;
    }

    /* 硬件溢出（ORE）清除规则：先读 SR（GetFlagStatus），再读 DR（ReceiveData）。 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
    }

    /* RXNE=1 表示接收数据寄存器有新字节，读取 DR 自动清除 RXNE；无数据则非阻塞返回 0。 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_RXNE) != RESET) {
        *out_byte = (uint8_t)(USART_ReceiveData(USART1) & 0xFFu);
        return 1u;
    }

    return 0u;
}
