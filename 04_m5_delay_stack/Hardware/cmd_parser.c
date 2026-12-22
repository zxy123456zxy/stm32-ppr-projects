#include "cmd_parser.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include "task.h"
#include <stddef.h>
#include "m5_exp.h"

/* 模块私有状态：有效命令数、上次SHOW保存的文本、心跳开关、OLED刷新队列句柄 */
static uint32_t s_cmd_count = 0u;
static char s_display_text[CMD_TEXT_MAX];
static volatile uint8_t s_heartbeat_en = 1u;
static QueueHandle_t s_oled_queue = NULL;

static char cmd_to_upper(char ch)
{
    if (ch >= 'a' && ch <= 'z') {
        return (char)(ch - ('a' - 'A'));
    }
    return ch;
}

static uint8_t cmd_is_space(char ch)
{
    return (ch == ' ' || ch == '\t') ? 1u : 0u;
}

/* 按源长度和目标容量共同限制复制长度，始终给'\0'结束符留一个位置 */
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

/* 忽略英文大小写比较整条命令；两个字符串都到结尾才算相等 */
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

/* 只比较前缀，用来识别后面还跟着正文的SHOW命令 */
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

void Cmd_PostOledRefresh(uint8_t update_text)
{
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

    /* 非阻塞投递，避免OLED队列满时拖慢串口命令任务 */
    (void)xQueueSend(s_oled_queue, &msg, 0u);
}


void Cmd_FormatStatusLine(char out[17], uint8_t led_on, uint32_t cmd_count)
{
    uint8_t i;
    uint32_t cnt = cmd_count;
    char digits[12];
    uint8_t d_len = 0u;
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

void Cmd_HeartbeatStep(void)
{
    OledMsg_t msg;
    uint8_t should_send = 0u;

    /* 临界区仅保护检查开关、翻灯与拍快照，绝不在临界区内调用队列API */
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

void Cmd_ExecuteLine(const char *line)
{
    char trimmed[USART1_RX_LINE_MAX];
    const char *start;
    const char *end;
    uint16_t len;

    if (line == NULL) {
        return;
    }

    /* 用start和end找到去掉首尾空格、Tab后的区间，再复制到临时数组 */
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
        M5_SetMode(M5_MODE_GOOD);
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        USART1_SendString("OK: EXP GOOD (vTaskDelay)\r\n");
    } else if (cmd_str_eq_ci(trimmed, "EXP BAD") != 0u) {
        s_cmd_count++;
        Cmd_PostOledRefresh(0u);
        /* 先把串口提示发完，再切BAD_ONCE，避免与P4高优任务抢串口 */
        USART1_SendString("OK: EXP BAD (busy-delay 3s starting...)\r\n");
        M5_SetMode(M5_MODE_BAD_ONCE);
    } else if (cmd_str_eq_ci(trimmed, "EXP STACK") != 0u) {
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
