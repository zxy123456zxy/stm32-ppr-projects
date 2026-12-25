/**
 * @file    cmd_parser.c
 * @brief   M5 里程碑 FreeRTOS 命令解析、心跳步进、OLED 队列投递与 M5 实验命令分派实现。
 * @details
 * - 模块职责：在 M4 多任务命令与心跳框架基础上，新增 M5 教学实验串口控制命令：
 *   - EXP GOOD  ：切回正常模式（M5_MODE_GOOD），高优 P4 任务按 vTaskDelay(100ms) 让出 CPU；
 *   - EXP BAD   ：触发单次反例模式（M5_MODE_BAD_ONCE），故意让 P4 任务忙等约 3 秒饿死低优任务，随后自动恢复；
 *   - EXP STACK ：打印当前任务态（CmdTask，预期 SP=PSP/VECT=0）与最近一次 USART1_ISR（预期 SP=MSP/VECT!=0）的双堆栈对照报告。
 * - 硬件资源：间接通过 led（PC13）、usart1（PA9/PA10）与 m5_exp（Cortex-M3 堆栈寄存器）交互；
 *   不直接访问 I2C2，全部刷屏经 s_oled_queue 异步交由 vOledTask 独占执行。
 * - 依赖模块：cmd_parser.h、led.h、usart1.h、oled.h、m5_exp.h、FreeRTOS task.h、stddef.h。
 * - 并发与上下文：
 *   - s_cmd_count 与 s_display_text 由 vCmdTask 单一写入；vHeartbeatTask 在 Cmd_HeartbeatStep()
 *     临界区内只读 s_cmd_count 与 s_heartbeat_en、翻转 LED 并拍快照，退出临界区后非阻塞入队；
 *   - EXP BAD 分支先发完串口提示再置位 M5_MODE_BAD_ONCE，防止 P4 任务抢占后并发写串口造成回包交错。
 */

#include "cmd_parser.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "task.h"
#include <stddef.h>
#include "m5_exp.h"

/* 累计成功执行的有效命令次数（含 INFO 与 EXP*）；Cmd_Init 清零，vCmdTask 递增，vHeartbeatTask 在临界区内只读拍快照。 */
static uint32_t s_cmd_count = 0u;
/* OLED 正文内容缓存（容量 48 字节含 '\0'，有效正文最多 47 字节）；仅 vCmdTask 写（SHOW/CLEAR），入队时值拷贝。 */
static char s_display_text[CMD_TEXT_MAX];
/* 心跳闪烁总开关（1=开启自动闪烁，0=暂停手动控灯）；Cmd_Init 置 1，vCmdTask 写（LED/HB 命令），
 * vHeartbeatTask 在 taskENTER_CRITICAL() 临界区内读取判定，防与手动控灯交错。 */
static volatile uint8_t s_heartbeat_en = 1u;
/* OLED 刷新消息队列句柄（元素类型 OledMsg_t）；初始化时由 Cmd_BindOledQueue 绑定，生产者仅读该句柄入队。 */
static QueueHandle_t s_oled_queue = NULL;

/**
 * @brief 将 ASCII 小写字母（'a'~'z'）转换为大写字母，其余字符原样返回。
 * @param ch 待转换的单个字符。
 * @return 转换后的字符。
 */
static char cmd_to_upper(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        return (char)(ch - ('a' - 'A'));
    }
    return ch;
}

/**
 * @brief 判断字符是否为空白分隔符（空格或水平制表符 Tab）。
 * @param ch 待检测字符。
 * @retval 1 为空格 ' ' 或 '\t'。
 * @retval 0 其他字符。
 */
static uint8_t cmd_is_space(char ch)
{
    return (ch == ' ' || ch == '\t') ? 1u : 0u;
}

/**
 * @brief 按目标容量与源长度双重上界复制字符串，并始终在末尾补 '\0'。
 * @param[out] dst     目标缓冲区首地址（为 NULL 时直接返回）。
 * @param      dst_cap 目标总容量（单位：字节，含 '\0'；为 0 时直接返回）。
 * @param      src     源数据首地址（遇 '\0' 提前结束）。
 * @param      src_len 最多从 src 读取的字节数。
 */
static void cmd_copy_bounded(char *dst, uint16_t dst_cap, const char *src, uint16_t src_len)
{
    uint16_t i = 0u;

    if (dst == NULL || dst_cap == 0u) {
        return;
    }

    while ((i + 1u) < dst_cap && i < src_len && src[i] != '\0') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

/**
 * @brief 忽略 ASCII 大小写比较两个以 '\0' 结尾的字符串是否完全相等。
 * @param a 字符串 A 首地址。
 * @param b 字符串 B 首地址。
 * @retval 1 两字符串等长且逐字节忽略大小写一致。
 * @retval 0 不相等。
 */
static uint8_t cmd_str_eq_ci(const char *a, const char *b)
{
    while (*a != '\0' && *b != '\0') {
        if (cmd_to_upper(*a) != cmd_to_upper(*b)) {
            return 0u;
        }
        a++;
        b++;
    }
    return (*a == '\0' && *b == '\0') ? 1u : 0u;
}

/**
 * @brief 忽略 ASCII 大小写检查 str 是否以 prefix 作为前缀。
 * @param str    待检查的完整字符串。
 * @param prefix 期望匹配的前缀字符串。
 * @retval 1 str 完整匹配 prefix 前缀。
 * @retval 0 前缀不匹配或 str 长度不足。
 */
static uint8_t cmd_starts_with_ci(const char *str, const char *prefix)
{
    while (*prefix != '\0') {
        if (*str == '\0' || cmd_to_upper(*str) != cmd_to_upper(*prefix)) {
            return 0u;
        }
        str++;
        prefix++;
    }
    return 1u;
}

/**
 * @brief 经 USART1 发送 M5 支持的完整命令清单（含 HB 与 EXP GOOD/BAD/STACK 实验命令）。
 */
static void cmd_send_help(void)
{
    USART1_SendString("Commands (end with \\r\\n or \\n):\r\n");
    USART1_SendString("  HELP        - Show this help\r\n");
    USART1_SendString("  LED ON      - Turn PC13 LED on (pause heartbeat)\r\n");
    USART1_SendString("  LED OFF     - Turn PC13 LED off (pause heartbeat)\r\n");
    USART1_SendString("  LED TOGGLE  - Toggle PC13 LED (pause heartbeat)\r\n");
    USART1_SendString("  HB ON       - Resume LED heartbeat blink\r\n");
    USART1_SendString("  HB OFF      - Pause LED heartbeat blink\r\n");
    USART1_SendString("  SHOW <text> - Display text on OLED (max 47 chars)\r\n");
    USART1_SendString("  CLEAR       - Clear OLED text area\r\n");
    USART1_SendString("  INFO        - Print LED, HB, OLED, count, text\r\n");
	
	USART1_SendString("  EXP GOOD    - M5: high-prio task uses vTaskDelay\r\n");
    USART1_SendString("  EXP BAD     - M5: high-prio task busy-delays 3s\r\n");
    USART1_SendString("  EXP STACK   - M5: print Task(PSP) vs ISR(MSP) stack\r\n");
}

void Cmd_Init(void)
{
    s_cmd_count = 0u;
    s_display_text[0] = '\0';
    s_heartbeat_en = 1u;
    s_oled_queue = NULL;
}

void Cmd_BindOledQueue(QueueHandle_t oled_queue)
{
    s_oled_queue = oled_queue;
}

/*
 * 队列投递流程（生产者：vCmdTask / 初始化入口 → 消费者：vOledTask）：
 * 将当前 LED 状态、命令计数与按需拷贝的正文打包为值拷贝快照 msg，以 0 tick 超时入队；
 * 队列未绑定或队列满时直接放弃，不阻塞命令处理。
 */
void Cmd_PostOledRefresh(uint8_t update_text)
{
    /* 待入队的 OLED 状态快照结构体，按值拷贝进入 s_oled_queue。 */
    OledMsg_t msg;

    if (s_oled_queue == NULL) {
        return;
    }

    msg.update_text = (update_text != 0u) ? 1u : 0u;
    msg.led_on = LED_IsOn();
    msg.cmd_count = s_cmd_count;
    if (msg.update_text != 0u) {
        cmd_copy_bounded(msg.text, (uint16_t)CMD_TEXT_MAX, s_display_text, (uint16_t)(CMD_TEXT_MAX - 1u));
    } else {
        msg.text[0] = '\0';
    }

    /* 非阻塞投递（ticksToWait=0），队列满时丢弃本帧，避免 I2C 刷屏慢反压串口命令任务。 */
    (void)xQueueSend(s_oled_queue, &msg, 0u);
}


void Cmd_FormatStatusLine(char out[17], uint8_t led_on, uint32_t cmd_count)
{
    uint8_t i;
    /* 待格式化的命令计数工作副本，拆位过程中逐次除以 10。 */
    uint32_t cnt = cmd_count;
    /* 低位在前的十进制数字暂存区（最多 10 位，12 字节留有余量，无需 '\0'）。 */
    char digits[12];
    /* 已拆出的十进制位数（0~10），拆位时递增，写入 out 时递减。 */
    uint8_t d_len = 0u;
    /* 计数字段在状态栏中的下一写入列下标（从列下标 12 开始，最多写至下标 15 共 4 位）。 */
    uint8_t pos;

    for (i = 0u; i < 16u; i++) {
        out[i] = ' ';
    }
    out[16] = '\0';

    out[0] = 'L';
    out[1] = 'E';
    out[2] = 'D';
    out[3] = ':';
    if (led_on != 0u) {
        out[4] = 'O';
        out[5] = 'N';
    } else {
        out[4] = 'O';
        out[5] = 'F';
        out[6] = 'F';
    }

    out[8]  = 'C';
    out[9]  = 'N';
    out[10] = 'T';
    out[11] = ':';

    if (cnt == 0u) {
        digits[d_len++] = '0';
    } else {
        while (cnt > 0u && d_len < (uint8_t)sizeof(digits)) {
            digits[d_len++] = (char)('0' + (cnt % 10u));
            cnt /= 10u;
        }
    }

    pos = 12u;
    while (d_len > 0u && pos < 16u) {
        d_len--;
        out[pos++] = digits[d_len];
    }
}

/*
 * 心跳步进流程（生产者：vHeartbeatTask → 消费者：vOledTask）：
 * 1. 进入临界区，原子完成“检查 s_heartbeat_en → 翻转 PC13 → 拍摄 OledMsg_t 快照”；
 * 2. 退出临界区后，仅当本步确实翻转了 LED 且队列有效时，非阻塞投递状态栏刷新快照。
 */
void Cmd_HeartbeatStep(void)
{
    /* 心跳翻转后拍下的状态栏刷新快照（仅刷第 1 行，update_text=0）。 */
    OledMsg_t msg;
    /* 本次步进是否需要入队标志（0=心跳已暂停不发送，1=已完成翻转需投递 msg）。 */
    uint8_t should_send = 0u;

    /* 临界区仅保护检查 s_heartbeat_en、非原子 LED_Toggle() 与拍快照，严禁在临界区内调用队列/阻塞 API。 */
    taskENTER_CRITICAL();
    if (s_heartbeat_en != 0u) {
        LED_Toggle();
        msg.update_text = 0u;
        msg.led_on = LED_IsOn();
        msg.cmd_count = s_cmd_count;
        msg.text[0] = '\0';
        should_send = 1u;
    }
    taskEXIT_CRITICAL();

    if (should_send != 0u && s_oled_queue != NULL) {
        (void)xQueueSend(s_oled_queue, &msg, 0u);
    }
}

/*
 * 实现流程（输入：原始命令行 line → 输出：状态更新、OLED 队列快照投递、M5 实验切换与 USART1 回包）：
 * 1. 过滤 NULL 与纯空白行，剥离首尾空格/Tab 后有界拷贝到 trimmed；
 * 2. 大小写无关分派 HELP / LED / HB / EXP GOOD|BAD|STACK / CLEAR / INFO / SHOW <text>；
 * 3. EXP BAD 分支先发串口提示再置位 BAD_ONCE，避免与高优 P4 任务抢占串口造成输出交错；
 * 4. 命中有效命令后递增 s_cmd_count 并投递快照，无效或用法错误命令回 ERR 且不计数。
 */
void Cmd_ExecuteLine(const char *line)
{
    /* 去除首尾空格与 Tab 后的命令行本地副本（容量 64 字节含 '\0'）。 */
    char trimmed[USART1_RX_LINE_MAX];
    /* 跳过前导空白后指向首个有效字符的指针。 */
    const char *start;
    /* 指向有效文本末尾之后的开区间指针，用于回退剔除尾部空白。 */
    const char *end;
    /* 裁剪后有效命令的字节长度（不含 '\0'）。 */
    uint16_t len;

    if (line == NULL) {
        return;
    }

    /* 定位去除首尾空格与 Tab 后的 [start, end) 有效区间，再有界拷贝到 trimmed。 */
    start = line;
    while (*start != '\0' && cmd_is_space(*start) != 0u) {
        start++;
    }
    if (*start == '\0') {
        return;
    }

    end = start;
    while (*end != '\0') {
        end++;
    }
    while (end > start && cmd_is_space(*(end - 1)) != 0u) {
        end--;
    }

    len = (uint16_t)(end - start);
    cmd_copy_bounded(trimmed, (uint16_t)sizeof(trimmed), start, len);

    if (cmd_str_eq_ci(trimmed, "HELP") != 0u) {
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        cmd_send_help();
    } else if (cmd_str_eq_ci(trimmed, "LED ON") != 0u) {
        s_heartbeat_en = 0u;
        LED_On();
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: LED ON (HB PAUSED)\r\n");
    } else if (cmd_str_eq_ci(trimmed, "LED OFF") != 0u) {
        s_heartbeat_en = 0u;
        LED_Off();
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: LED OFF (HB PAUSED)\r\n");
    } else if (cmd_str_eq_ci(trimmed, "LED TOGGLE") != 0u) {
        s_heartbeat_en = 0u;
        LED_Toggle();
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString(LED_IsOn() ? "OK: LED ON (HB PAUSED)\r\n" : "OK: LED OFF (HB PAUSED)\r\n");
    } else if (cmd_str_eq_ci(trimmed, "HB ON") != 0u) {
        s_heartbeat_en = 1u;
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: HB ON\r\n");
    } else if (cmd_str_eq_ci(trimmed, "HB OFF") != 0u) {
        s_heartbeat_en = 0u;
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: HB OFF\r\n");
		    } else if (cmd_str_eq_ci(trimmed, "EXP GOOD") != 0u) {
        /* M5 实验开关：恢复正常模式，高优 P4 任务使用 vTaskDelay() 让出 CPU。 */
        M5_SetMode(M5_MODE_GOOD);
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: EXP GOOD (vTaskDelay)\r\n");
    } else if (cmd_str_eq_ci(trimmed, "EXP BAD") != 0u) {
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        /* M5 实验开关：先发完提示再切 M5_MODE_BAD_ONCE，防止 P4 任务唤醒后与本任务并发写串口。 */
        USART1_SendString("OK: EXP BAD (busy-delay 3s starting...)\r\n");
        M5_SetMode(M5_MODE_BAD_ONCE);
    } else if (cmd_str_eq_ci(trimmed, "EXP STACK") != 0u) {
        /* M5 双堆栈对照触发命令：并排打印 CmdTask(PSP) 与 USART1_ISR(MSP) 寄存器快照。 */
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        M5_PrintStackReport("CmdTask");
    } 
	else if (cmd_str_eq_ci(trimmed, "CLEAR") != 0u) {
        s_display_text[0] = '\0';
        s_cmd_count++;
        Cmd_PostOledRefresh(1u);
        USART1_SendString("OK: CLEAR\r\n");
    } else if (cmd_str_eq_ci(trimmed, "INFO") != 0u) {
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("INFO: LED=");
        USART1_SendString(LED_IsOn() ? "ON" : "OFF");
        USART1_SendString(", HB=");
        USART1_SendString(s_heartbeat_en ? "ON" : "OFF");
        USART1_SendString(", OLED=");
        USART1_SendString(OLED_IsOnline() ? "ON" : "OFF");
        USART1_SendString(", CMD_CNT=");
        USART1_SendUint32(s_cmd_count);
        USART1_SendString(", TEXT=\"");
        USART1_SendString(s_display_text);
        USART1_SendString("\"\r\n");
    } else if (cmd_str_eq_ci(trimmed, "SHOW") != 0u) {
        USART1_SendString("ERR: USAGE SHOW <text>\r\n");
    } else if (cmd_starts_with_ci(trimmed, "SHOW ") != 0u) {
        /* SHOW 命令的正文游标，跳过 5 字节 "SHOW " 前缀及多余空白后指向待显示正文首字节。 */
        const char *payload = trimmed + 5;
        while (*payload != '\0' && cmd_is_space(*payload) != 0u) {
            payload++;
        }
        if (*payload == '\0') {
            USART1_SendString("ERR: USAGE SHOW <text>\r\n");
        } else {
            cmd_copy_bounded(s_display_text, (uint16_t)CMD_TEXT_MAX, payload, (uint16_t)(CMD_TEXT_MAX - 1u));
            s_cmd_count++;
            Cmd_PostOledRefresh(1u);
            USART1_SendString("OK: SHOW ");
            USART1_SendString(s_display_text);
            USART1_SendString("\r\n");
        }
    } else {
        USART1_SendString("ERR: UNKNOWN CMD (send HELP)\r\n");
    }
}

uint8_t Cmd_IsHeartbeatEnabled(void)
{
    return s_heartbeat_en;
}

uint32_t Cmd_GetCount(void)
{
    return s_cmd_count;
}

const char *Cmd_GetDisplayText(void)
{
    return s_display_text;
}
