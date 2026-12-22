#include "usart1.h"
#include "m5_exp.h"
#include <stddef.h>

/* 中断逐字节拼接当前行，s_rx_idx指向下一字节的写入位置 */
static char s_rx_buf[USART1_RX_LINE_MAX];
static uint16_t s_rx_idx = 0u;
/* 行过长时置位，丢弃该行剩余字节直到收到'\n' */
static uint8_t s_discarding = 0u;

/* 暂存一条收齐、等待任务取走的命令；下面三个标志由中断和任务共享 */
static char s_ready_buf[USART1_RX_LINE_MAX];
static volatile uint8_t s_line_ready = 0u;
static volatile uint8_t s_overflow_flag = 0u;
static volatile uint8_t s_hw_error_flag = 0u;

/* 绑定后的串口命令任务句柄，中断收齐一行或报错时通过FromISR通知唤醒它 */
static TaskHandle_t s_rx_task_handle = NULL;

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

/* 在中断上下文中唤醒绑定的命令任务；若唤醒了更高优先级任务，退出中断后立刻切换 */
static void usart1_notify_rx_task_from_isr(void)
{
    BaseType_t higher_woken = pdFALSE;

    if (s_rx_task_handle != NULL) {
        vTaskNotifyGiveFromISR(s_rx_task_handle, &higher_woken);
        portYIELD_FROM_ISR(higher_woken);
    }
}

void USART1_Init(uint32_t baudrate)
{
    GPIO_InitTypeDef gpio_init;
    USART_InitTypeDef usart_init;
    NVIC_InitTypeDef nvic_init;

    /* 开启中断前清空软件接收状态，保证第一个字节从缓冲区开头写起 */
    s_rx_idx = 0u;
    s_discarding = 0u;
    s_line_ready = 0u;
    s_overflow_flag = 0u;
    s_hw_error_flag = 0u;
    s_rx_buf[0] = '\0';
    s_ready_buf[0] = '\0';
    s_rx_task_handle = NULL;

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

    /* 抢占优先级6 >= 5(configMAX_SYSCALL_INTERRUPT_PRIORITY)，可安全调用FromISR接口 */
    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    nvic_init.NVIC_IRQChannel                   = USART1_IRQn;
    nvic_init.NVIC_IRQChannelPreemptionPriority = 6;
    nvic_init.NVIC_IRQChannelSubPriority        = 0;
    nvic_init.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic_init);

    USART_Cmd(USART1, ENABLE);
}

void USART1_BindRxTask(TaskHandle_t task_handle)
{
    s_rx_task_handle = task_handle;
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
    char buf[12];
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
    USART1_RxStatus status = USART1_RX_NONE;

    if (dst == NULL || dst_cap == 0u) {
        return USART1_RX_NONE;
    }

    /* 复制完整行、清标志时暂时屏蔽USART1中断，避免接收端同时改动状态 */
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

void USART1_IRQHandler(void)
{
    uint8_t byte;

    /* 先查ORE：新字节到达时旧数据未读走会置位，先读SR再读DR清标志 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
        s_rx_idx = 0u;
        s_discarding = 0u;
        s_hw_error_flag = 1u;
        usart1_notify_rx_task_from_isr();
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
			/* 在串口中断上下文抓拍一次双堆栈快照，供EXP STACK与任务态对照 */
            M5_RecordIsrStackFromISR();
            if (s_discarding != 0u) {
                s_discarding = 0u;
                s_rx_idx = 0u;
                s_overflow_flag = 1u;
                usart1_notify_rx_task_from_isr();
            } else if (s_rx_idx > 0u) {
                s_rx_buf[s_rx_idx] = '\0';
                /* 只暂存一整行；上一行未被取走时，当前行不覆盖它 */
                if (s_line_ready == 0u) {
                    usart1_copy_bounded(s_ready_buf, (uint16_t)USART1_RX_LINE_MAX, s_rx_buf);
                    s_line_ready = 1u;
                    usart1_notify_rx_task_from_isr();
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
