#include "usart1.h"
#include <stddef.h>

/* 当前接收行，64 字节含终止符；初始化置空，ISR 逐字节写入，并在非空且未超长的行收到 LF 时补空字符。 */
static char s_rx_buf[USART1_RX_LINE_MAX];
/* 当前行的下一写入位置，0～63 字节；初始化、行结束、超长或硬件溢出时归零。 */
static uint16_t s_rx_idx = 0u;
/* 超长丢弃标志，ISR 超出 63 字节时置 1，遇 LF 或 ORE 时清零；初始化为 0。 */
static uint8_t s_discarding = 0u;

/* 完整行的单条暂存区，64 字节含终止符；初始化置空，ISR 仅在槽空时写入。 */
static char s_ready_buf[USART1_RX_LINE_MAX];
/* 完整行待取标志，ISR 交付时置 1，初始化及前台取走时清 0。 */
static volatile uint8_t s_line_ready = 0u;
/* 超长行错误待取标志，ISR 丢弃至 LF 时置 1，初始化及前台报告此错误时清 0。 */
static volatile uint8_t s_overflow_flag = 0u;
/* 硬件溢出待取标志，ISR 发现 ORE 时置 1，初始化及前台报告此错误时清 0。 */
static volatile uint8_t s_hw_error_flag = 0u;

/**
 * @brief 按目标容量复制一行并补终止符。
 * @param[out] dst 目标缓冲区。
 * @param dst_cap 目标容量（字节，含终止符），至少为 1。
 * @param src 以空字符结尾的源行。
 */
static void usart1_copy_bounded(char *dst, uint16_t dst_cap, const char *src)
{
    uint16_t i = 0u;

    /* dst_cap包含末尾结束符，最多复制dst_cap - 1个字节 */
    while ((i + 1u) < dst_cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

void USART1_Init(uint32_t baudrate)
{
    /* PA9 复用输出及 PA10 浮空输入配置，依次写入 GPIOA。 */
    GPIO_InitTypeDef gpio_init;
    /* 串口波特率、8N1、双向收发及无流控配置。 */
    USART_InitTypeDef usart_init;
    /* USART1 接收中断的 NVIC 使能与优先级配置。 */
    NVIC_InitTypeDef nvic_init;

    /* 开启中断前清空软件接收状态，保证第一个字节从缓冲区开头写起 */
    s_rx_idx = 0u;
    s_discarding = 0u;
    s_line_ready = 0u;
    s_overflow_flag = 0u;
    s_hw_error_flag = 0u;
    s_rx_buf[0] = '\0';
    s_ready_buf[0] = '\0';

    /* GPIOA和USART1的时钟都在APB2上，先使能再配置 */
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

    /* 8位数据、无校验、1位停止位，无硬件流控，同时启用收发 */
    usart_init.USART_BaudRate            = baudrate;
    usart_init.USART_WordLength          = USART_WordLength_8b;
    usart_init.USART_StopBits            = USART_StopBits_1;
    usart_init.USART_Parity              = USART_Parity_No;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &usart_init);

    /* 外设开启RXNE中断请求，NVIC放行USART1中断并设抢占优先级为6(兼容后续FreeRTOS) */
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    nvic_init.NVIC_IRQChannel                   = USART1_IRQn;
    nvic_init.NVIC_IRQChannelPreemptionPriority = 6;
    nvic_init.NVIC_IRQChannelSubPriority        = 0;
    nvic_init.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic_init);

    USART_Cmd(USART1, ENABLE);
}

void USART1_SendByte(uint8_t byte)
{
    /* TXE=1表示发送数据寄存器可写入，移位寄存器可能还在发送上一帧 */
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

    /* 整串写完后只等一次TC，确认最后一帧的停止位也已发出 */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
    }
}

void USART1_SendUint32(uint32_t val)
{
    /* 低位在前的十进制数字暂存区，最多用 10 字节，无需终止符。 */
    char buf[12];
    /* 尚待发送的数字位数，拆位时递增，高位先发时递减。 */
    uint8_t idx = 0u;

    if (val == 0u) {
        USART1_SendByte((uint8_t)'0');
        while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
        }
        return;
    }

    /* 对10取余先拿到个位，再依次拿到十位、百位，所以发送时倒序读 */
    while (val > 0u && idx < (uint8_t)sizeof(buf)) {
        buf[idx++] = (char)('0' + (val % 10u));
        val /= 10u;
    }

    while (idx > 0u) {
        idx--;
        USART1_SendByte((uint8_t)buf[idx]);
    }

    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
    }
}

USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap)
{
    /* 本次取行结果，初值为无数据，取到完整行或一项错误后更新。 */
    USART1_RxStatus status = USART1_RX_NONE;

    if (dst == NULL || dst_cap == 0u) {
        return USART1_RX_NONE;
    }

    /* 暂时屏蔽 USART1 中断，保护完整行的复制以及行就绪、错误标志的取清。 */
    NVIC_DisableIRQ(USART1_IRQn);

    if (s_line_ready != 0u) {
        usart1_copy_bounded(dst, dst_cap, s_ready_buf);
        s_line_ready = 0u;
        status = USART1_RX_OK;
    } else if (s_hw_error_flag != 0u) {
        s_hw_error_flag = 0u;
        dst[0] = '\0';
        status = USART1_RX_HW_ERROR;
    } else if (s_overflow_flag != 0u) {
        s_overflow_flag = 0u;
        dst[0] = '\0';
        status = USART1_RX_OVERFLOW;
    }

    NVIC_EnableIRQ(USART1_IRQn);

    return status;
}

/** @brief 优先处理 ORE，再接收 RXNE 字节，遇 LF 时交付完整行或记录超长错误。 */
void USART1_IRQHandler(void)
{
    /* 从 DR 取出的当前 8 位数据，用于识别行尾或追加到接收缓冲。 */
    uint8_t byte;

    /* 先查ORE：新字节到达时旧数据未读走会置位，先读SR再读DR清标志 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
        s_rx_idx = 0u;
        s_discarding = 0u;
        s_hw_error_flag = 1u;
        return;
    }

    /* GetITStatus同时检查RXNE状态位和RXNEIE使能位 */
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        byte = (uint8_t)(USART_ReceiveData(USART1) & 0xFFu);

        /* 忽略回车，遇到换行才交付一行，兼容LF和CRLF */
        if (byte == (uint8_t)'\r') {
            return;
        }

        if (byte == (uint8_t)'\n') {
            if (s_discarding != 0u) {
                s_discarding = 0u;
                s_rx_idx = 0u;
                s_overflow_flag = 1u;
            } else if (s_rx_idx > 0u) {
                s_rx_buf[s_rx_idx] = '\0';
                /* 只暂存一整行；上一行未被取走时，当前行不覆盖它 */
                if (s_line_ready == 0u) {
                    usart1_copy_bounded(s_ready_buf, (uint16_t)USART1_RX_LINE_MAX, s_rx_buf);
                    s_line_ready = 1u;
                }
                s_rx_idx = 0u;
            }
            return;
        }

        if (s_discarding != 0u) {
            /* 丢弃超长行余下的字节，防止行尾被当成一条新命令 */
            return;
        }

        if (s_rx_idx < (USART1_RX_LINE_MAX - 1u)) {
            s_rx_buf[s_rx_idx++] = (char)byte;
        } else {
            s_discarding = 1u;
            s_rx_idx = 0u;
        }
    }
}
