/**
 * @file    main.c
 * @brief   M4 里程碑主程序入口：FreeRTOS 三任务并发串口/OLED/心跳终端。
 * @details
 * - 模块职责：初始化外设与 FreeRTOS 内核对象（队列与三项并发任务），绑定中断任务通知与
 *   OLED 消息队列，启动调度器实现事件驱动串口解析、单任务独占 OLED 刷屏与周期心跳闪烁。
 * - 硬件资源：GPIOC PC13（板载 LED，低电平点亮）、USART1 PA9(TX)/PA10(RX) 115200 8N1（抢占优先级 6）、
 *   I2C2 PB10(SCL)/PB11(SDA) 100kHz 连接 0x3C OLED；NVIC 统一为 NVIC_PriorityGroup_4。
 * - 依赖模块：stm32f10x.h、FreeRTOS.h、task.h、queue.h、led.h、usart1.h、oled.h、cmd_parser.h。
 * - FreeRTOS 并发架构：
 *   - vCmdTask（优先级 3，栈 256 word = 1024 B）：阻塞等待 USART1_IRQHandler 任务通知，消费命令行；
 *   - vOledTask（优先级 2，栈 256 word = 1024 B）：阻塞等待 s_oled_queue（深度 4，元素 OledMsg_t），独占 I2C2；
 *   - vHeartbeatTask（优先级 1，栈 128 word = 512 B）：每 500ms 由 SysTick 唤醒一次，翻转 LED 并投递状态栏快照。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "cmd_parser.h"

/* OLED 刷新消息队列句柄（深度 4，元素类型 OledMsg_t）；main() 创建并绑定，
 * 生产者为 vCmdTask/vHeartbeatTask（满时丢弃），唯一消费者为 vOledTask（空时永久阻塞）。 */
static QueueHandle_t s_oled_queue = NULL;
/* 串口命令任务句柄（指向 vCmdTask）；main() 创建后经 USART1_BindRxTask() 交给中断发送 FromISR 通知。 */
static TaskHandle_t s_cmd_task_handle = NULL;

/**
 * @brief 串口命令解析任务入口。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：3（高优先保证串口响应与单槽及时取走）；栈大小：256 word（1024 字节）。
 * - 阻塞点：ulTaskNotifyTake(pdTRUE, portMAX_DELAY) 永久挂起，不空转占 CPU。
 * - 唤醒源：USART1_IRQHandler 收齐完整行或检测到超长/ORE 异常时发出的 vTaskNotifyGiveFromISR()。
 * - 执行流程：唤醒后循环调用 USART1_ReadLine() 直至返回 NONE，逐一执行有效命令或上报错误。
 */
static void vCmdTask(void *pvParameters)
{
    /* 任务栈上承接单条完整命令行的局部缓冲（容量 64 字节含 '\0'，最多 63 字节正文）。 */
    char line_buf[USART1_RX_LINE_MAX];
    /* 最近一次调用 USART1_ReadLine() 返回的非阻塞取行状态码。 */
    USART1_RxStatus rx_status;

    (void)pvParameters;

    for (;;) {
        /* 阻塞点：清零计数式通知并永久挂起，直到 USART1_IRQHandler 发来 FromISR 任务通知。 */
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        /* 一次唤醒后把当前已就绪的完整行或错误标志全部排空，再返回阻塞态。 */
        for (;;) {
            rx_status = USART1_ReadLine(line_buf, (uint16_t)sizeof(line_buf));
            if (rx_status == USART1_RX_OK) {
                Cmd_ExecuteLine(line_buf);
            } else if (rx_status == USART1_RX_OVERFLOW) {
                USART1_SendString("ERR: LINE TOO LONG (max 63 chars)\r\n");
            } else if (rx_status == USART1_RX_HW_ERROR) {
                USART1_SendString("ERR: UART OVERRUN (ORE)\r\n");
            } else {
                break;
            }
        }
    }
}

/**
 * @brief OLED 串行刷新任务入口（调度器启动后唯一允许访问 I2C2/OLED 的任务）。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：2（低于命令任务、高于心跳任务）；栈大小：256 word（1024 字节）。
 * - 阻塞点：xQueueReceive(s_oled_queue, &msg, portMAX_DELAY)，队列空时永久挂起。
 * - 唤醒源：vCmdTask（Cmd_PostOledRefresh）或 vHeartbeatTask（Cmd_HeartbeatStep）入队 OledMsg_t 快照。
 * - 执行流程：收到快照后若 OLED 在线，则依据快照刷新第 1 行状态栏，并在 update_text!=0 时刷新第 2~4 行正文。
 */
static void vOledTask(void *pvParameters)
{
    /* 从 s_oled_queue 取出的单次刷屏状态快照（值拷贝，避免跨任务共享读写冲突）。 */
    OledMsg_t msg;
    /* 格式化后的第 1 行 16 列状态栏缓冲（17 字节含 '\0'）。 */
    char status_line[17];

    (void)pvParameters;

    for (;;) {
        if (xQueueReceive(s_oled_queue, &msg, portMAX_DELAY) == pdPASS) {
            if (OLED_IsOnline() == 0u) {
                continue;
            }

            Cmd_FormatStatusLine(status_line, msg.led_on, msg.cmd_count);
            (void)OLED_ShowString(1u, 1u, status_line);

            if (msg.update_text != 0u) {
                (void)OLED_ShowTextArea(msg.text);
            }
        }
    }
}

/**
 * @brief 板载 LED 心跳闪烁任务入口。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：1（最低业务优先级）；栈大小：128 word（512 字节）。
 * - 阻塞点：vTaskDelay(pdMS_TO_TICKS(500u)) 周期阻塞 500ms，主动让出 CPU。
 * - 唤醒源：FreeRTOS SysTick 节拍定时器到期唤醒。
 * - 执行流程：每 500ms 调用 Cmd_HeartbeatStep()，若心跳开启则在临界区内翻灯并投递状态栏快照。
 */
static void vHeartbeatTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500u));
        Cmd_HeartbeatStep();
    }
}

/**
 * @brief M4 里程碑程序入口：完成硬件初始化、创建队列与三项任务并启动 FreeRTOS 调度器。
 * @return 按 C 标准返回 int；正常启动调度器后永不返回，仅当堆内存不足创建失败时落入故障死循环。
 */
int main(void)
{
    /* 创建 vCmdTask 的返回结果（pdPASS 表示成功，errCOULD_NOT_ALLOCATE_REQUIRED_MEMORY 表示堆不足）。 */
    BaseType_t ret_cmd;
    /* 创建 vOledTask 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_oled;
    /* 创建 vHeartbeatTask 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_hb;

    /* 外设与 RTOS 启动前统一设置 4 位抢占优先级、0 位子优先级（FreeRTOS 在 Cortex-M3 上的硬性要求）。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    LED_Init();
    Cmd_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Terminal M4 Ready (FreeRTOS) ===\r\n");

    if (OLED_Init() != 0u) {
        USART1_SendString("OLED: ONLINE (I2C2 PB10/PB11)\r\n");
    } else {
        USART1_SendString("OLED: OFFLINE (check PB10/PB11)\r\n");
    }
    USART1_SendString("Tasks: Cmd(P3) + OLED(P2) + Heartbeat(P1). Send HELP.\r\n");

    /* 创建深度为 4 的 OLED 刷新队列（每项 sizeof(OledMsg_t) 字节），并绑定给命令模块。 */
    s_oled_queue = xQueueCreate(4u, sizeof(OledMsg_t));
    Cmd_BindOledQueue(s_oled_queue);

    /* 创建三项并发任务：xTaskCreate 栈深度单位为 word（4 字节），256 word = 1024 B，128 word = 512 B。 */
    ret_cmd = xTaskCreate(vCmdTask, "CmdTask", 256u, NULL, 3u, &s_cmd_task_handle);
    ret_oled = xTaskCreate(vOledTask, "OledTask", 256u, NULL, 2u, NULL);
    ret_hb = xTaskCreate(vHeartbeatTask, "HbTask", 128u, NULL, 1u, NULL);

    if (s_oled_queue != NULL && ret_cmd == pdPASS && ret_oled == pdPASS && ret_hb == pdPASS) {
        /* 绑定 USART1 中断要唤醒的命令任务句柄，并预先向队列投递一帧开机初始画面。 */
        USART1_BindRxTask(s_cmd_task_handle);
        Cmd_PostOledRefresh(1u);

        /* 启动 FreeRTOS 调度器，此后 CPU 切入多任务调度，正常情况下永不返回。 */
        vTaskStartScheduler();
    }

    USART1_SendString("ERR: RTOS INIT FAILED (check heap)\r\n");
    while (1) {
    }
}
