/**
 * @file    cmd_parser.c
 * @brief   M3 里程碑串口命令解析与 OLED 同步刷新实现。
 * @details
 * - 模块职责：解析并执行串口命令（HELP/LED/SHOW/CLEAR/INFO），维护命令计数与正文缓存，
 *   格式化 16 列顶部状态栏，并在 OLED 在线时同步刷新状态栏或全屏内容，同时经 USART1 回包。
 * - 硬件资源：不直接访问外设寄存器，通过 led、usart1、oled 间接访问 PC13、USART1 与 I2C2 OLED。
 * - 依赖模块：cmd_parser.h、led.h、usart1.h、oled.h、stddef.h。
 * - 并发与上下文：静态状态 s_cmd_count 与 s_display_text 仅在 M3 主循环单线程读写；
 *   含阻塞串口发送与阻塞 I2C 刷屏，严禁在中断中调用。
 */

#include "cmd_parser.h"
#include "led.h"
#include "usart1.h"
#include "oled.h"
#include <stddef.h>

/* 累计成功执行的有效命令次数（含 INFO 本次查询）；Cmd_Init 清零，Cmd_ExecuteLine 命中有效命令时递增。 */
static uint32_t s_cmd_count = 0u;
/* OLED 正文内容缓存（容量 48 字节含 '\0'，有效正文最多 47 字节）；SHOW 写入，CLEAR/Cmd_Init 置空。 */
static char s_display_text[CMD_TEXT_MAX];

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
 * @brief 生成 16 列固定宽度的顶部状态栏字符串（形如 "LED:ON  CNT:3   "），未用列补空格以覆盖旧字。
 * @param[out] out 17 字节输出缓冲区（前 16 字节为显示列，out[16] 固定写入 '\0'）。
 */
static void cmd_format_status_line(char out[17])
{
    uint8_t i;
    /* 当前有效命令数的本地副本，格式化过程中逐次除以 10 拆位，不改写 s_cmd_count。 */
    uint32_t cnt = s_cmd_count;
    /* 低位在前的十进制数字暂存区（最多 10 位，12 字节留有余量，无需 '\0'）。 */
    char digits[12];
    /* 拆位得到的数字位数（0~10），拆位时递增，向状态栏输出时递减。 */
    uint8_t d_len = 0u;
    /* 状态栏计数字段的下一写入列下标（从列下标 12 开始，最多写至下标 15 共 4 位）。 */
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

/**
 * @brief 在 OLED 在线时仅刷新第 1 行状态栏（LED 状态与命令计数），离线时静默跳过。
 */
static void cmd_refresh_status_bar(void)
{
    /* 本次刷屏用的 16 列状态栏缓冲（17 字节含 '\0'），由 cmd_format_status_line 填充。 */
    char status_line[17];

    if (OLED_IsOnline() == 0u) {
        return;
    }

    cmd_format_status_line(status_line);
    (void)OLED_ShowString(1u, 1u, status_line);
}

/**
 * @brief 经 USART1 发送 M3 支持的完整命令清单及换行符说明。
 */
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

/*
 * 实现流程（输入：原始命令行 line → 输出：状态更新、OLED 刷新与 USART1 回包）：
 * 1. 过滤 NULL 与纯空白行，剥离首尾空格/Tab 后拷贝到定长缓冲 trimmed；
 * 2. 按大小写无关方式分派 HELP / LED ON / LED OFF / LED TOGGLE / CLEAR / INFO / SHOW <text>；
 * 3. 状态变化类命令仅刷第 1 行状态栏，CLEAR 与 SHOW 全量刷新状态栏+正文区，随后经 USART1 回包；
 * 4. SHOW 缺正文或未知命令回 ERR 且不递增计数、不刷屏。
 */
void Cmd_ExecuteLine(const char *line)
{
    /* 去除首尾空格与 Tab 后的命令行本地副本（容量 64 字节含 '\0'）。 */
    char trimmed[USART1_RX_LINE_MAX];
    /* 跳过前导空白后指向首个有效字符的指针。 */
    const char *start;
    /* 指向有效文本末尾之后的开区间指针，用于剔除尾部空白。 */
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
        /* 仅将首字节置 '\0' 即视为空串，随后全量刷新 OLED 清空第 2~4 行。 */
        s_display_text[0] = '\0';
        s_cmd_count++;
        Cmd_RefreshOled();
        USART1_SendString("OK: CLEAR\r\n");
    } else if (cmd_str_eq_ci(trimmed, "INFO") != 0u) {
        s_cmd_count++;
        cmd_refresh_status_bar();
        /* INFO 先将本次查询计入 s_cmd_count 并同步状态栏，再报告 LED/OLED/计数/正文。 */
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
        /* SHOW 命令的正文游标，跳过 5 字节 "SHOW " 前缀及多余空白后指向待显示正文首字节。 */
        const char *payload = trimmed + 5;
        while (*payload != '\0' && cmd_is_space(*payload) != 0u) {
            payload++;
        }
        if (*payload == '\0') {
            USART1_SendString("ERR: USAGE SHOW <text>\r\n");
        } else {
            /* 独立拷贝正文到模块缓存（上限 47 字节）并刷屏，防止后续串口接收覆盖原行缓冲。 */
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
