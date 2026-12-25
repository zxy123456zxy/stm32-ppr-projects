/**
 * @file    main.c
 * @brief   M5 里程碑主程序入口：FreeRTOS 四任务终端 + 延时铁律对照与双堆栈（MSP/PSP）实验。
 * @details
 * - 模块职责：在 M4 三任务并发终端基础上新增全场最高优先级 P4 实验任务 vM5StressTask，
 *   配合串口命令 EXP GOOD / EXP BAD / EXP STACK 现场演示“vTaskDelay 阻塞让权 vs 忙等饿死低优任务”
 *   以及“任务态 PSP vs 中断态 MSP”双堆栈切换现象。
 * - 硬件资源：GPIOC PC13（LED，低电平点亮）、USART1 PA9(TX)/PA10(RX) 115200 8N1（抢占优先级 6）、
 *   I2C2 PB10(SCL)/PB11(SDA) 100kHz 连接 0x3C OLED；NVIC 统一为 NVIC_PriorityGroup_4。
 * - 依赖模块：stm32f10x.h、FreeRTOS.h、task.h、queue.h、led.h、usart1.h、oled.h、cmd_parser.h、m5_exp.h。
 * - FreeRTOS 四任务并发架构（栈深度单位均为 word = 4 字节，总堆占用约 4.4KB < 10KB 上限）：
 *   - vM5StressTask（优先级 4，栈 128 word = 512 B）：每 100ms 周期唤醒，承接 GOOD/BAD_ONCE 延时对照实验；
 *   - vCmdTask      （优先级 3，栈 256 word = 1024 B）：阻塞等待 USART1_IRQHandler 任务通知，解析执行命令；
 *   - vOledTask     （优先级 2，栈 256 word = 1024 B）：阻塞等待 s_oled_queue（深度 4，OledMsg_t），独占 I2C2；
 *   - vHeartbeatTask（优先级 1，栈 128 word = 512 B）：每 500ms 唤醒，翻转 PC13 LED 并投递状态栏刷新快照。
 */

#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "cmd_parser.h"
#include "m5_exp.h"

/* OLED 刷新消息队列句柄（深度 4，元素类型 OledMsg_t）；main() 创建并绑定，
 * 生产者为 vCmdTask/vHeartbeatTask（满时超时 0 丢弃），唯一消费者为 vOledTask（空时永久阻塞）。 */
static QueueHandle_t s_oled_queue = NULL;
/* 串口命令任务句柄（指向 vCmdTask）；main() 创建后经 USART1_BindRxTask() 交给中断发送 FromISR 通知。 */
static TaskHandle_t s_cmd_task_handle = NULL;

/**
 * @brief M5 延时铁律对照实验任务入口（全场最高优先级 P4）。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：4（高于 Cmd/OLED/Heartbeat/Idle）；栈大小：128 word（512 字节）。
 * - 阻塞点：每轮末尾调用 vTaskDelay(pdMS_TO_TICKS(100u)) 阻塞 100ms 让出 CPU。
 * - 唤醒源：FreeRTOS SysTick 节拍定时器到期唤醒。
 * - 实验开关与故意制造的现象：
 *   - GOOD 模式（串口 EXP GOOD）：仅计数并立即 vTaskDelay(100ms)，低优任务心跳与串口命令完全正常；
 *   - BAD_ONCE 模式（串口 EXP BAD）：故意调用 M5_BusyDelayMs(3000u) 死占 CPU 约 3 秒，制造
 *     P3 命令延迟、P2 刷屏停滞、P1 心跳停摆的“高优忙等饿死低优任务”现象；
 *   - 自动恢复方式：进入忙等前先调用 M5_SetMode(M5_MODE_GOOD) 防止无限饿死，3 秒忙等结束后
 *     经串口打印恢复日志并执行 vTaskDelay(100ms)，系统自动恢复正常并发调度。
 */
static void vM5StressTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;) {
        M5_IncStressRuns();

        if (M5_GetMode() == M5_MODE_BAD_ONCE) {
            /* 自动恢复保障：先立刻切回 GOOD 避免下一轮重复饿死，再故意忙等占满 CPU 约 3 秒。 */
            M5_SetMode(M5_MODE_GOOD);
            M5_BusyDelayMs(3000u);
            USART1_SendString("[M5] BAD busy-delay 3s done -> back to GOOD\r\n");
        }

        /* 正常阻塞让出 CPU 100ms，给优先级 3/2/1 任务与 Idle 留出充分调度时间。 */
        vTaskDelay(pdMS_TO_TICKS(100u));
    }
}

/**
 * @brief 串口命令解析任务入口。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：3；栈大小：256 word（1024 字节）。
 * - 阻塞点：ulTaskNotifyTake(pdTRUE, portMAX_DELAY) 永久挂起等待新行或错误事件。
 * - 唤醒源：USART1_IRQHandler 发出的 vTaskNotifyGiveFromISR() 任务通知。
 * - 执行流程：醒来后循环调用 USART1_ReadLine() 排空全部已就绪命令或错误，再回到阻塞态。
 */
static void vCmdTask(void *pvParameters)
{
    /* 任务栈上承接单条完整命令行的局部缓冲（容量 64 字节含 '\0'，最多 63 字节正文）。 */
    char line_buf[USART1_RX_LINE_MAX];
    /* 最近一次调用 USART1_ReadLine() 返回的非阻塞取行状态码。 */
    USART1_RxStatus rx_status;

    (void)pvParameters;

    for (;;) {
        /* 阻塞点：清零计数式通知并永久挂起，不占用 CPU，直到 USART1_IRQHandler 发来 FromISR 通知。 */
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        /* 一次唤醒后把当前已就绪的完整行或错误标志全部取完，再返回阻塞态。 */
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
 * - 优先级：2；栈大小：256 word（1024 字节）。
 * - 阻塞点：xQueueReceive(s_oled_queue, &msg, portMAX_DELAY)，队列空时永久挂起。
 * - 唤醒源：vCmdTask（Cmd_PostOledRefresh）或 vHeartbeatTask（Cmd_HeartbeatStep）投递的 OledMsg_t 快照。
 */
static void vOledTask(void *pvParameters)
{
    /* 从 s_oled_queue 取出的单次刷屏状态快照（值拷贝）。 */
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
 * @brief 板载 LED 心跳闪烁任务入口（在 EXP BAD 期间可直观观察其被高优忙等饿死约 3 秒）。
 * @param pvParameters FreeRTOS 任务入参（未使用）。
 * @details
 * - 优先级：1（最低业务优先级）；栈大小：128 word（512 字节）。
 * - 阻塞点：vTaskDelay(pdMS_TO_TICKS(500u)) 周期阻塞 500ms。
 * - 唤醒源：FreeRTOS SysTick 节拍定时器到期唤醒。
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
 * @brief M5 里程碑程序入口：初始化硬件与实验模块、创建队列与四项并发任务并启动调度器。
 * @return 按 C 标准返回 int；正常启动调度器后永不返回，仅当堆内存不足创建失败时落入死循环。
 */
int main(void)
{
    /* 创建 vM5StressTask(P4) 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_stress;
    /* 创建 vCmdTask(P3) 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_cmd;
    /* 创建 vOledTask(P2) 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_oled;
    /* 创建 vHeartbeatTask(P1) 的返回结果（pdPASS 表示成功）。 */
    BaseType_t ret_hb;

    /* 外设与 RTOS 启动前统一设置 4 位抢占优先级、0 位子优先级（FreeRTOS 在 Cortex-M3 上的硬性要求）。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    LED_Init();
    Cmd_Init();
    M5_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Terminal M5 Ready (Delay & Stack Exp) ===\r\n");

    if (OLED_Init() != 0u) {
        USART1_SendString("OLED: ONLINE (I2C2 PB10/PB11)\r\n");
    } else {
        USART1_SendString("OLED: OFFLINE (check PB10/PB11)\r\n");
    }
    USART1_SendString("Tasks: Stress(P4) + Cmd(P3) + OLED(P2) + Heartbeat(P1). Send HELP.\r\n");

    /* 创建深度为 4 的 OLED 刷新队列（每项 sizeof(OledMsg_t) 字节），并绑定给命令模块。 */
    s_oled_queue = xQueueCreate(4u, sizeof(OledMsg_t));
    Cmd_BindOledQueue(s_oled_queue);

    /* 创建四项并发任务：栈深度单位为 word（4 字节），总堆占用约 4.4KB（低于 10KB 堆上限）。 */
    ret_stress = xTaskCreate(vM5StressTask, "M5Stress", 128u, NULL, 4u, NULL);
    ret_cmd = xTaskCreate(vCmdTask, "CmdTask", 256u, NULL, 3u, &s_cmd_task_handle);
    ret_oled = xTaskCreate(vOledTask, "OledTask", 256u, NULL, 2u, NULL);
    ret_hb = xTaskCreate(vHeartbeatTask, "HbTask", 128u, NULL, 1u, NULL);

    if (s_oled_queue != NULL &&
        ret_stress == pdPASS &&
        ret_cmd == pdPASS &&
        ret_oled == pdPASS &&
        ret_hb == pdPASS) {
        /* 绑定 USART1 中断要唤醒的命令任务句柄，并预先投递一帧开机初始画面。 */
        USART1_BindRxTask(s_cmd_task_handle);
        Cmd_PostOledRefresh(1u);

        /* 启动 FreeRTOS 调度器，此后 CPU 切入多任务调度，正常情况下永不返回。 */
        vTaskStartScheduler();
    }

    USART1_SendString("ERR: RTOS INIT FAILED (check heap)\r\n");
    while (1) {
    }
}
