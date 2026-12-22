#include "stm32f10x.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "cmd_parser.h"
#include "m5_exp.h"

/* FreeRTOS内核对象句柄：OLED刷新队列与串口命令任务句柄 */
static QueueHandle_t s_oled_queue = NULL;
static TaskHandle_t s_cmd_task_handle = NULL;

/*
 * M5延时对照实验任务(优先级4，全场最高)：
 * - GOOD模式：调vTaskDelay(100ms)主动阻塞让出CPU，低优先级任务正常运行
 * - BAD_ONCE模式：调M5_BusyDelayMs(3000ms)死占CPU约3秒饿死低优任务，随后自动恢复GOOD
 */
static void vM5StressTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;) {
        M5_IncStressRuns();

        if (M5_GetMode() == M5_MODE_BAD_ONCE) {
            /* 先切回GOOD避免无限饿死，再故意用忙等占满CPU约3秒 */
            M5_SetMode(M5_MODE_GOOD);
            M5_BusyDelayMs(3000u);
            USART1_SendString("[M5] BAD busy-delay 3s done -> back to GOOD\r\n");
        }

        /* 正常阻塞让出CPU，给优先级3/2/1的任务和Idle留出运行时间 */
        vTaskDelay(pdMS_TO_TICKS(100u));
    }
}

/*
 * 串口命令任务(优先级3)：平时阻塞等USART1中断的任务通知，醒来后取出整行并解析执行
 */
static void vCmdTask(void *pvParameters)
{
    char line_buf[USART1_RX_LINE_MAX];
    USART1_RxStatus rx_status;

    (void)pvParameters;

    for (;;) {
        /* 彻底阻塞挂起，不占用CPU，直到USART1_IRQHandler发来FromISR通知 */
        (void)ulTaskNotifyTake(pdTRUE, portMAX_DELAY);

        /* 醒来后把当前已就绪的行或错误全部取完，再回去睡觉 */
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

/*
 * OLED刷新任务(优先级2)：调度器启动后唯一访问I2C2的任务，阻塞等队列消息并串行刷屏
 */
static void vOledTask(void *pvParameters)
{
    OledMsg_t msg;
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

/*
 * 心跳灯任务(优先级1)：每500ms唤醒一次，若心跳开启则翻转PC13 LED并通知OLED更新状态栏
 */
static void vHeartbeatTask(void *pvParameters)
{
    (void)pvParameters;

    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(500u));
        Cmd_HeartbeatStep();
    }
}

int main(void)
{
    BaseType_t ret_stress;
    BaseType_t ret_cmd;
    BaseType_t ret_oled;
    BaseType_t ret_hb;

    /* 外设与RTOS启动前统一设4位抢占优先级，不划分子优先级 */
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

    /* 创建深度为4的OLED刷新队列，并绑定给命令模块 */
    s_oled_queue = xQueueCreate(4u, sizeof(OledMsg_t));
    Cmd_BindOledQueue(s_oled_queue);

    /* 创建四个并发任务：栈单位为word(4字节)，总堆占用约4.4KB(小于10KB上限) */
    ret_stress = xTaskCreate(vM5StressTask, "M5Stress", 128u, NULL, 4u, NULL);
    ret_cmd = xTaskCreate(vCmdTask, "CmdTask", 256u, NULL, 3u, &s_cmd_task_handle);
    ret_oled = xTaskCreate(vOledTask, "OledTask", 256u, NULL, 2u, NULL);
    ret_hb = xTaskCreate(vHeartbeatTask, "HbTask", 128u, NULL, 1u, NULL);

    if (s_oled_queue != NULL &&
        ret_stress == pdPASS &&
        ret_cmd == pdPASS &&
        ret_oled == pdPASS &&
        ret_hb == pdPASS) {
        /* 绑定串口接收中断要唤醒的任务句柄，并投递一帧开机初始画面 */
        USART1_BindRxTask(s_cmd_task_handle);
        Cmd_PostOledRefresh(1u);

        /* 启动FreeRTOS调度器，正常情况下不会返回 */
        vTaskStartScheduler();
    }

    USART1_SendString("ERR: RTOS INIT FAILED (check heap)\r\n");
    while (1) {
    }
}
