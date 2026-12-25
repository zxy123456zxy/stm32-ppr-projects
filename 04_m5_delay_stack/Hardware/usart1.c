/**
 * @file    usart1.c
 * @brief   M5 里程碑 FreeRTOS 适配版 USART1 中断收行、ISR 双堆栈抓拍与阻塞发送实现。
 * @details
 * - 模块职责：在 USART1 RXNE/ORE 中断中逐字节组行、检测超长与硬件溢出、通过任务通知
 *   （vTaskNotifyGiveFromISR）唤醒 vCmdTask，并在收到行结束符 '\n' 时顺带调用
 *   M5_RecordIsrStackFromISR() 记录中断态 MSP/PSP 快照供 EXP STACK 对照验证。
 * - 硬件资源：APB2 总线 GPIOA 与 USART1；PA9(TX) 为 GPIO_Mode_AF_PP(50MHz)，PA10(RX) 为
 *   GPIO_Mode_IN_FLOATING；8N1 无流控；USART1_IRQn 抢占优先级 6（>= configMAX_SYSCALL_INTERRUPT_PRIORITY=5）。
 * - 依赖模块：usart1.h、m5_exp.h、stddef.h、FreeRTOS task.h、STM32F10x GPIO/USART/RCC/NVIC 标准外设库。
 * - 并发与上下文：单生产者（USART1_IRQHandler）/单消费者（vCmdTask）；任务通知仅用于事件唤醒，
 *   共享槽 s_ready_buf 与三个状态标志由 USART1_ReadLine() 内临时屏蔽 USART1_IRQn 保护。
 */

#include "usart1.h"
#include "m5_exp.h"
#include <stddef.h>

/* ISR 正在拼接的当前接收行缓冲（容量 64 字节含 '\0'）；由 USART1_Init 初始化，仅 ISR 写入。 */
static char s_rx_buf[USART1_RX_LINE_MAX];
/* 当前接收行下一写入下标（单位：字节，范围 0~63）；仅 ISR 递增，初始化/结行/超长/ORE 时归零。 */
static uint16_t s_rx_idx = 0u;
/* 超长行丢弃状态标志（0=正常，1=丢弃至 '\n'）；ISR 超出 63 字节时置 1，遇 '\n' 或 ORE 时清 0。 */
static uint8_t s_discarding = 0u;

/* 已收齐待 vCmdTask 取走的单槽行缓冲（64 字节含 '\0'）；ISR 仅在 s_line_ready==0 时写入，
 * vCmdTask 通过 USART1_ReadLine() 在屏蔽 USART1_IRQn 的临界区内拷贝读取。 */
static char s_ready_buf[USART1_RX_LINE_MAX];
/* 完整行就绪标志（0=槽空，1=有行待取）；ISR 交付完整行时置 1，初始化及 vCmdTask 关中断取走后清 0。 */
static volatile uint8_t s_line_ready = 0u;
/* 超长行错误标志（0=无，1=有超长行被丢弃）；ISR 丢弃至 '\n' 时置 1，初始化及 vCmdTask 关中断取清。 */
static volatile uint8_t s_overflow_flag = 0u;
/* 硬件接收溢出（ORE）标志（0=无，1=发生过 ORE）；ISR 检测到 ORE 时置 1，初始化及 vCmdTask 关中断取清。 */
static volatile uint8_t s_hw_error_flag = 0u;

/* 绑定的串口命令任务句柄（目标为 vCmdTask）；由 USART1_BindRxTask 写入、USART1_Init 清 NULL，
 * ISR 在交付完整行或错误事件时只读该句柄并发出 FromISR 任务通知。 */
static TaskHandle_t s_rx_task_handle = NULL;

/**
 * @brief 有界复制以 '\0' 结尾的字符串并强制末尾补 '\0'。
 * @param[out] dst     目标缓冲区首地址（调用方保证非 NULL）。
 * @param      dst_cap 目标总容量（单位：字节，含 '\0'，调用方保证 >= 1）。
 * @param      src     源字符串首地址。
 */
static void usart1_copy_bounded(char *dst, uint16_t dst_cap, const char *src)
{
    uint16_t i = 0u;

    /* dst_cap 包含末尾 '\0'，最多复制 dst_cap - 1 个正文字符。 */
    while ((i + 1u) < dst_cap && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/**
 * @brief 在中断上下文中向绑定的命令任务发送任务通知，必要时请求中断退出后立刻切换任务。
 * @note  仅允许在抢占优先级数值 >= configMAX_SYSCALL_INTERRUPT_PRIORITY(5) 的 ISR 中调用；
 *        通知生产者为 USART1_IRQHandler，消费者为阻塞在 ulTaskNotifyTake() 的 vCmdTask。
 */
static void usart1_notify_rx_task_from_isr(void)
{
    /* 高优先级任务唤醒标记（初值 pdFALSE）；若本次通知唤醒了更高优先级任务，内核将其置为 pdTRUE。 */
    BaseType_t higher_woken = pdFALSE;

    if (s_rx_task_handle != NULL) {
        vTaskNotifyGiveFromISR(s_rx_task_handle, &higher_woken);
        portYIELD_FROM_ISR(higher_woken);
    }
}

void USART1_Init(uint32_t baudrate)
{
    /* PA9(TX) 与 PA10(RX) 的 GPIO 配置结构体，依次写入 GPIOA。 */
    GPIO_InitTypeDef gpio_init;
    /* USART1 波特率、8N1 帧格式、无流控与收发模式配置结构体。 */
    USART_InitTypeDef usart_init;
    /* USART1_IRQn 中断通道使能与优先级配置结构体。 */
    NVIC_InitTypeDef nvic_init;

    /* 开启中断前复位全部软件接收状态并解绑任务句柄，防止调度器启动前误发通知。 */
    s_rx_idx = 0u;
    s_discarding = 0u;
    s_line_ready = 0u;
    s_overflow_flag = 0u;
    s_hw_error_flag = 0u;
    s_rx_buf[0] = '\0';
    s_ready_buf[0] = '\0';
    s_rx_task_handle = NULL;

    /* GPIOA 与 USART1 均挂载在 APB2 总线上，配置前须先开启时钟。 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_USART1, ENABLE);

    /* PA9(USART1_TX)：复用推挽输出。 */
    gpio_init.GPIO_Pin   = GPIO_Pin_9;
    gpio_init.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* PA10(USART1_RX)：浮空输入，由外部 USB 转 TTL 的 TX 驱动。 */
    gpio_init.GPIO_Pin   = GPIO_Pin_10;
    gpio_init.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* 配置 8 位数据、无校验、1 位停止位、无硬件流控，同时启用收发。 */
    usart_init.USART_BaudRate            = baudrate;
    usart_init.USART_WordLength          = USART_WordLength_8b;
    usart_init.USART_StopBits            = USART_StopBits_1;
    usart_init.USART_Parity              = USART_Parity_No;
    usart_init.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart_init.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_Init(USART1, &usart_init);

    /* 抢占优先级 6 >= 5(configMAX_SYSCALL_INTERRUPT_PRIORITY)，受 FreeRTOS 临界区管理且可安全调用 FromISR 接口。 */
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
    /* TXE=1 表示发送数据寄存器 DR 空、可写下一字节，移位寄存器可能仍在发送上一帧。 */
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

    /* 整串写完后等待一次 TC=1，确保最后一帧的停止位已完整发出。 */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
    }
}

void USART1_SendUint32(uint32_t val)
{
    /* 逆序存放十进制各位 ASCII 字符的临时缓冲（最多 10 位，12 字节留有余量，无需 '\0'）。 */
    char buf[12];
    /* 已拆出的十进制位数（0~10），拆位时递增，倒序发送时递减至 0。 */
    uint8_t idx = 0u;

    if (val == 0u) {
        USART1_SendByte((uint8_t)'0');
        while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET) {
        }
        return;
    }

    /* 连续对 10 取余先得个位再得高位，随后倒序发出恢复高位在前顺序。 */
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

/*
 * 实现流程：校验参数 → 屏蔽 USART1_IRQn 进入临界区 → 按“完整行 > ORE > 超长行”优先级取走
 * 一条事件并清零对应共享标志 → 重新使能 USART1_IRQn → 返回状态码。
 */
USART1_RxStatus USART1_ReadLine(char *dst, uint16_t dst_cap)
{
    /* 本次非阻塞取行结果，默认无数据，在临界区内按优先级匹配后更新。 */
    USART1_RxStatus status = USART1_RX_NONE;

    if (dst == NULL || dst_cap == 0u) {
        return USART1_RX_NONE;
    }

    /* 临界区：屏蔽 USART1 中断，防止拷贝 s_ready_buf 与取清共享标志期间被 ISR 并发改写。 */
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

/**
 * @brief USART1 接收中断服务函数（仅在中断上下文由 NVIC 触发，抢占优先级 6）。
 * @details
 * - 触发源：USART1 接收硬件溢出（ORE）与接收数据寄存器非空（RXNE）。
 * - 允许动作：清硬件标志、逐字节拼装行缓冲、遇 '\n' 时调用 M5_RecordIsrStackFromISR() 抓拍
 *   中断态 MSP/PSP 快照、单槽交付整行、置位共享标志并调用 FromISR 任务通知唤醒 vCmdTask。
 * - 禁止动作：严禁调用任何非 FromISR FreeRTOS API、阻塞串口发送或耗时解析。
 * - 清标志顺序：先查 ORE（先读 SR 再读 DR 清 ORE 并复位当前半行），再查 RXNE（读 DR 自动清 RXNE）。
 * - 共享变量保护：单槽交接遵循“仅在 s_line_ready==0 时写 s_ready_buf 后置 1”，与任务态关中断取清配对。
 */
void USART1_IRQHandler(void)
{
    /* 从 USART1->DR 读出的当前 8 位接收字节，用于判定 '\r'/'\n' 或追加到 s_rx_buf。 */
    uint8_t byte;

    /* 先查 ORE：旧字节未及时读出又来新字节时置位，必须先读 SR 再读 DR 清除并唤醒命令任务报错。 */
    if (USART_GetFlagStatus(USART1, USART_FLAG_ORE) != RESET) {
        (void)USART_ReceiveData(USART1);
        s_rx_idx = 0u;
        s_discarding = 0u;
        s_hw_error_flag = 1u;
        usart1_notify_rx_task_from_isr();
        return;
    }

    /* USART_GetITStatus 同时检查 RXNE 状态位与 RXNEIE 使能位，读 DR 即清除硬件 RXNE 标志。 */
    if (USART_GetITStatus(USART1, USART_IT_RXNE) != RESET) {
        byte = (uint8_t)(USART_ReceiveData(USART1) & 0xFFu);

        /* 忽略回车 '\r'，统一以换行 '\n' 作为结行符，兼容 LF 与 CRLF。 */
        if (byte == (uint8_t)'\r') {
            return;
        }

        if (byte == (uint8_t)'\n') {
			/* M5 双堆栈实验采样点：在 Handler 模式中断上下文内无阻塞抓拍 MSP/PSP，供 EXP STACK 与任务态对照。 */
            M5_RecordIsrStackFromISR();
            if (s_discarding != 0u) {
                s_discarding = 0u;
                s_rx_idx = 0u;
                s_overflow_flag = 1u;
                usart1_notify_rx_task_from_isr();
            } else if (s_rx_idx > 0u) {
                s_rx_buf[s_rx_idx] = '\0';
                /* 单槽保护：上一行尚未被 vCmdTask 取走时丢弃当前行，避免覆写正在交付的命令。 */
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
            /* 丢弃超长行余下字节直至 '\n'，防止行尾残片被误当成一条新命令。 */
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
