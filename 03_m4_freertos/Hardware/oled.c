/**
 * @file    oled.c
 * @brief   0.96 寸 SSD1306 I2C OLED 显示驱动实现。
 * @details
 * - 模块职责：封装 SSD1306 初始化指令序列、页/列显存寻址、在线状态跟踪以及 8x16 ASCII
 *   字模渲染（4 行 × 16 列，共 8 Page × 128 像素列）。
 * - 硬件资源：基于 i2c2_bus 模块使用硬件 I2C2（PB10 SCL / PB11 SDA，100kHz），
 *   SSD1306 7 位地址 0x3C 左移 1 位得 8 位写地址 0x78，控制字 0x00=命令、0x40=显存数据。
 * - 依赖模块：oled.h、i2c2_bus.h、OLED_Font.h（OLED_F8x16 字模表）、stddef.h。
 * - 并发与上下文：模块仅维护一个在线标志 s_oled_online，写操作全部阻塞在 I2C2 传输上；
 *   禁止在中断中调用；FreeRTOS 环境下由 OLED 刷新任务单一写访问，其余任务只读 OLED_IsOnline()。
 */

#include "oled.h"
#include "i2c2_bus.h"
#include "OLED_Font.h"
#include <stddef.h>

/* SSD1306 8 位 I2C 写地址（7 位地址 0x3C 左移 1 位）。 */
#define OLED_I2C_ADDR     0x78u
/* SSD1306 控制字节：0x00 表示后续负载为控制命令，0x40 表示后续负载为显存数据。 */
#define OLED_CTRL_CMD     0x00u
#define OLED_CTRL_DATA    0x40u
/* 8x16 字体下的最大字符行数（4 行 = 64 像素高）与最大字符列数（16 列 = 128 像素宽）。 */
#define OLED_MAX_LINE     4u
#define OLED_MAX_COL      16u

/* OLED 在线状态缓存：取值 0（离线/未就绪）或 1（在线）；I2C 写失败时清 0，
 * 初始化命令序列发完、清屏、清行或画字成功时置 1；单写者（主循环或 OLED 任务），多方只读。 */
static uint8_t s_oled_online = 0u;

/**
 * @brief 上电粗略忙等延时，等待 OLED 模组内部电源与复位电路稳定。
 */
static void oled_power_delay(void)
{
    /* 外层忙等循环计数（0~399），控制总延时轮次。 */
    volatile uint32_t i;
    /* 内层忙等循环计数（0~999），每轮外层循环重新计数。 */
    volatile uint32_t j;

    for (i = 0u; i < 400u; i++) {
        for (j = 0u; j < 1000u; j++) {
        }
    }
}

/**
 * @brief 向 SSD1306 发送单个命令或命令参数字节，I2C 失败时同步标为离线。
 * @param cmd 待发送的 1 字节命令码或参数。
 * @retval 1 I2C 发送成功。
 * @retval 0 I2C 失败，已将 s_oled_online 清 0。
 */
static uint8_t oled_write_cmd(uint8_t cmd)
{
    if (I2C2_Bus_WriteBytes(OLED_I2C_ADDR, OLED_CTRL_CMD, &cmd, 1u) != I2C2_OK) {
        s_oled_online = 0u;
        return 0u;
    }
    return 1u;
}

/**
 * @brief 向 SSD1306 当前光标位置连续写入显存字节，I2C 失败时同步标为离线。
 * @param buf 显存数据缓冲区首地址，至少可读 len 字节。
 * @param len 写入字节数（单位：字节）。
 * @retval 1 I2C 发送成功。
 * @retval 0 I2C 失败，已将 s_oled_online 清 0。
 */
static uint8_t oled_write_data(const uint8_t *buf, uint16_t len)
{
    if (I2C2_Bus_WriteBytes(OLED_I2C_ADDR, OLED_CTRL_DATA, buf, len) != I2C2_OK) {
        s_oled_online = 0u;
        return 0u;
    }
    return 1u;
}

/**
 * @brief 设置 SSD1306 显存写入光标（页地址 + 像素列地址），失败时标为离线。
 * @param page 页号（0~7，每页高 8 像素）。
 * @param x    起始像素列号（0~127）。
 * @retval 1 光标设置成功。
 * @retval 0 I2C 失败，已将 s_oled_online 清 0。
 */
static uint8_t oled_set_cursor(uint8_t page, uint8_t x)
{
    /* 连续发送的 3 字节寻址命令：[0]=页地址(0xB0|page)，[1]=列高 4 位，[2]=列低 4 位。 */
    uint8_t cmds[3];

    cmds[0] = (uint8_t)(0xB0u | (page & 0x07u));
    cmds[1] = (uint8_t)(0x10u | ((x & 0xF0u) >> 4));
    cmds[2] = (uint8_t)(0x00u | (x & 0x0Fu));

    if (I2C2_Bus_WriteBytes(OLED_I2C_ADDR, OLED_CTRL_CMD, cmds, 3u) != I2C2_OK) {
        s_oled_online = 0u;
        return 0u;
    }
    return 1u;
}

/*
 * 实现流程：上电延时 → 初始化 I2C2 → 按顺序发送 SSD1306 配置序列（含开启电荷泵 0x8D 0x14）
 * → 任一命令失败立即返回 0（标离线），全部成功后置在线并清屏。
 */
uint8_t OLED_Init(void)
{
    /* SSD1306 上电初始化命令与参数表（只读常量，按顺序逐字节写入）。 */
    static const uint8_t init_seq[] = {
        0xAEu,        /* 关闭显示 */
        0xD5u, 0x80u, /* 显示时钟分频比/振荡器频率 */
        0xA8u, 0x3Fu, /* 多路复用率(64行) */
        0xD3u, 0x00u, /* 显示偏移为0 */
        0x40u,        /* 显示起始行为0 */
        0xA1u,        /* 左右方向正常 */
        0xC8u,        /* 上下方向正常 */
        0xDAu, 0x12u, /* COM引脚硬件配置 */
        0x81u, 0xCFu, /* 对比度设置 */
        0xD9u, 0xF1u, /* 预充电周期 */
        0xDBu, 0x30u, /* VCOMH取消选择级别 */
        0xA4u,        /* 按显存内容显示 */
        0xA6u,        /* 正常显示(非反色) */
        0x8Du, 0x14u, /* 开启内部电荷泵(不开启屏幕不亮) */
        0xAFu         /* 开启显示 */
    };
    uint16_t i;

    oled_power_delay();
    I2C2_Bus_Init();

    for (i = 0u; i < (uint16_t)sizeof(init_seq); i++) {
        if (oled_write_cmd(init_seq[i]) == 0u) {
            return 0u;
        }
    }

    s_oled_online = 1u;
    return OLED_Clear();
}

uint8_t OLED_IsOnline(void)
{
    return s_oled_online;
}

uint8_t OLED_Clear(void)
{
    /* 128 字节全零显存页缓冲（只读），用于一次刷清整页（128 像素宽 × 8 像素高）。 */
    static const uint8_t zeros[128] = {0u};
    /* 当前正在清零的显存页号，顺序遍历 0~7 页。 */
    uint8_t page;

    for (page = 0u; page < 8u; page++) {
        if (oled_set_cursor(page, 0u) == 0u) {
            return 0u;
        }
        if (oled_write_data(zeros, 128u) == 0u) {
            return 0u;
        }
    }

    s_oled_online = 1u;
    return 1u;
}

uint8_t OLED_ClearLine(uint8_t line)
{
    /* 128 字节全零显存页缓冲（只读），用于清零单行的上、下两个 Page。 */
    static const uint8_t zeros[128] = {0u};
    /* 该字符行对应的上半显存页号（(line-1)*2，取值 0/2/4/6）；top_page+1 为下半页。 */
    uint8_t top_page;

    if (line < 1u || line > OLED_MAX_LINE) {
        return 0u;
    }

    top_page = (uint8_t)((line - 1u) * 2u);
    if (oled_set_cursor(top_page, 0u) == 0u || oled_write_data(zeros, 128u) == 0u) {
        return 0u;
    }
    if (oled_set_cursor((uint8_t)(top_page + 1u), 0u) == 0u || oled_write_data(zeros, 128u) == 0u) {
        return 0u;
    }

    s_oled_online = 1u;
    return 1u;
}

uint8_t OLED_ShowChar(uint8_t line, uint8_t col, char ch)
{
    /* 可打印 ASCII 字符相对空格(0x20)的字模表下标，有效范围 0~94。 */
    uint8_t idx;
    /* 当前字符行的上半显存页号（0/2/4/6），下半部分位于 top_page+1。 */
    uint8_t top_page;
    /* 字符左边缘对应的像素列坐标（(col-1)*8，范围 0~120，单位像素）。 */
    uint8_t x;

    if (line < 1u || line > OLED_MAX_LINE || col < 1u || col > OLED_MAX_COL) {
        return 0u;
    }

    if (ch < ' ' || ch > '~') {
        ch = '?';
    }
    idx = (uint8_t)(ch - ' ');
    top_page = (uint8_t)((line - 1u) * 2u);
    x = (uint8_t)((col - 1u) * 8u);

    /* 写入 8x16 字模上半部分 8 字节（占 top_page 对应 8 行像素）。 */
    if (oled_set_cursor(top_page, x) == 0u || oled_write_data(&OLED_F8x16[idx][0], 8u) == 0u) {
        return 0u;
    }
    /* 写入 8x16 字模下半部分 8 字节（占 top_page+1 对应 8 行像素）。 */
    if (oled_set_cursor((uint8_t)(top_page + 1u), x) == 0u || oled_write_data(&OLED_F8x16[idx][8], 8u) == 0u) {
        return 0u;
    }

    s_oled_online = 1u;
    return 1u;
}

uint8_t OLED_ShowString(uint8_t line, uint8_t col, const char *str)
{
    /* 本行下一待写入的字符列号，从 col 起逐字递增，最多写到第 16 列。 */
    uint8_t cur_col = col;

    if (str == NULL || line < 1u || line > OLED_MAX_LINE || col < 1u || col > OLED_MAX_COL) {
        return 0u;
    }

    while (*str != '\0' && cur_col <= OLED_MAX_COL) {
        if (OLED_ShowChar(line, cur_col, *str) == 0u) {
            return 0u;
        }
        cur_col++;
        str++;
    }

    return 1u;
}

uint8_t OLED_ShowTextArea(const char *text)
{
    /* 正文区当前字符行号，固定遍历第 2~4 行。 */
    uint8_t line;
    /* 当前行内的字符列号，每行遍历 1~16 列。 */
    uint8_t col;
    /* 正文到达结尾标志：text 为 NULL 或读到 '\0' 后置 1，后续单元格统一填空格覆盖旧字。 */
    uint8_t ended = (text == NULL) ? 1u : 0u;
    /* 当前单元格要显示的字符（正文字符或填充空格）。 */
    char ch;

    for (line = 2u; line <= OLED_MAX_LINE; line++) {
        for (col = 1u; col <= OLED_MAX_COL; col++) {
            if (ended == 0u && *text != '\0') {
                ch = *text;
                text++;
            } else {
                ended = 1u;
                ch = ' ';
            }
            if (OLED_ShowChar(line, col, ch) == 0u) {
                return 0u;
            }
        }
    }

    return 1u;
}
