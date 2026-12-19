#include "cmd_parser.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include <stddef.h>

/* 模块私有状态：记录有效命令数，以及上次SHOW保存的待显示文本 */
static uint32_t s_cmd_count = 0u;
static char s_display_text[CMD_TEXT_MAX];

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

/* 拼出16列固定宽度的顶部状态栏："LED:ON  CNT:3   "，末尾补空格覆盖旧字符 */
static void cmd_format_status_line(char out[17])
{
    uint8_t i;
    uint32_t cnt = s_cmd_count;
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
    if (LED_IsOn() != 0u) {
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

/* 只刷新第1行状态栏，LED切换或计数变化时调用 */
static void cmd_refresh_status_bar(void)
{
    char status_line[17];

    if (OLED_IsOnline() == 0u) {
        return;
    }

    cmd_format_status_line(status_line);
    (void)OLED_ShowString(1u, 1u, status_line);
}

static void cmd_send_help(void)
{
    USART1_SendString("Commands (end with \\r\\n or \\n):\r\n");
    USART1_SendString("  HELP        - Show this help\r\n");
    USART1_SendString("  LED ON      - Turn PC13 LED on\r\n");
    USART1_SendString("  LED OFF     - Turn PC13 LED off\r\n");
    USART1_SendString("  LED TOGGLE  - Toggle PC13 LED\r\n");
    USART1_SendString("  SHOW <text> - Display text on OLED (max 47 chars)\r\n");
    USART1_SendString("  CLEAR       - Clear OLED text area\r\n");
    USART1_SendString("  INFO        - Print LED, OLED, command count, text\r\n");
}

void Cmd_Init(void)
{
    s_cmd_count = 0u;
    s_display_text[0] = '\0';
}

void Cmd_RefreshOled(void)
{
    if (OLED_IsOnline() == 0u) {
        return;
    }

    cmd_refresh_status_bar();
    (void)OLED_ShowTextArea(s_display_text);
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
        cmd_refresh_status_bar();
        cmd_send_help();
    } else if (cmd_str_eq_ci(trimmed, "LED ON") != 0u) {
        LED_On();
        s_cmd_count++;
        cmd_refresh_status_bar();
        USART1_SendString("OK: LED ON\r\n");
    } else if (cmd_str_eq_ci(trimmed, "LED OFF") != 0u) {
        LED_Off();
        s_cmd_count++;
        cmd_refresh_status_bar();
        USART1_SendString("OK: LED OFF\r\n");
    } else if (cmd_str_eq_ci(trimmed, "LED TOGGLE") != 0u) {
        LED_Toggle();
        s_cmd_count++;
        cmd_refresh_status_bar();
        USART1_SendString(LED_IsOn() ? "OK: LED ON\r\n" : "OK: LED OFF\r\n");
    } else if (cmd_str_eq_ci(trimmed, "CLEAR") != 0u) {
        /* 首字节写入空字符，后面的旧字节就不会作为字符串读出来 */
        s_display_text[0] = '\0';
        s_cmd_count++;
        Cmd_RefreshOled();
        USART1_SendString("OK: CLEAR\r\n");
    } else if (cmd_str_eq_ci(trimmed, "INFO") != 0u) {
        s_cmd_count++;
        cmd_refresh_status_bar();
        /* INFO先计入本次查询，再报告当前灯状态、OLED在线状态、计数和保存的文字 */
        USART1_SendString("INFO: LED=");
        USART1_SendString(LED_IsOn() ? "ON" : "OFF");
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
        /* 跳过5个字符组成的前缀"SHOW "，再跳过正文前多余的空白 */
        const char *payload = trimmed + 5;
        while (*payload != '\0' && cmd_is_space(*payload) != 0u) {
            payload++;
        }
        if (*payload == '\0') {
            USART1_SendString("ERR: USAGE SHOW <text>\r\n");
        } else {
            /* 保存一份正文并刷新OLED，下次串口收命令覆盖接收缓冲区也不影响它 */
            cmd_copy_bounded(s_display_text, (uint16_t)CMD_TEXT_MAX, payload, (uint16_t)(CMD_TEXT_MAX - 1u));
            s_cmd_count++;
            Cmd_RefreshOled();
            USART1_SendString("OK: SHOW ");
            USART1_SendString(s_display_text);
            USART1_SendString("\r\n");
        }
    } else {
        USART1_SendString("ERR: UNKNOWN CMD (send HELP)\r\n");
    }
}

uint32_t Cmd_GetCount(void)
{
    return s_cmd_count;
}

const char *Cmd_GetDisplayText(void)
{
    return s_display_text;
}
