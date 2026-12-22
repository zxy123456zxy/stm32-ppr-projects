#include "oled.h"
#include "i2c2_bus.h"
#include "OLED_Font.h"
#include <stddef.h>

#define OLED_I2C_ADDR     0x78u  /* 7位地址0x3C左移1位 */
#define OLED_CTRL_CMD     0x00u  /* 控制字节：后续为命令 */
#define OLED_CTRL_DATA    0x40u  /* 控制字节：后续为显存数据 */
#define OLED_MAX_LINE     4u
#define OLED_MAX_COL      16u

static uint8_t s_oled_online = 0u;

/* 上电粗略延时，等待OLED内部电路稳定 */
static void oled_power_delay(void)
{
    volatile uint32_t i;
    volatile uint32_t j;

    for (i = 0u; i < 400u; i++) {
        for (j = 0u; j < 1000u; j++) {
        }
    }
}

static uint8_t oled_write_cmd(uint8_t cmd)
{
    if (I2C2_Bus_WriteBytes(OLED_I2C_ADDR, OLED_CTRL_CMD, &cmd, 1u) != I2C2_OK) {
        s_oled_online = 0u;
        return 0u;
    }
    return 1u;
}

static uint8_t oled_write_data(const uint8_t *buf, uint16_t len)
{
    if (I2C2_Bus_WriteBytes(OLED_I2C_ADDR, OLED_CTRL_DATA, buf, len) != I2C2_OK) {
        s_oled_online = 0u;
        return 0u;
    }
    return 1u;
}

/* 设置页地址(page: 0~7)和列像素坐标(x: 0~127) */
static uint8_t oled_set_cursor(uint8_t page, uint8_t x)
{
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

uint8_t OLED_Init(void)
{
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
    static const uint8_t zeros[128] = {0u};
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
    static const uint8_t zeros[128] = {0u};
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
    uint8_t idx;
    uint8_t top_page;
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

    /* 上半部分8字节 */
    if (oled_set_cursor(top_page, x) == 0u || oled_write_data(&OLED_F8x16[idx][0], 8u) == 0u) {
        return 0u;
    }
    /* 下半部分8字节 */
    if (oled_set_cursor((uint8_t)(top_page + 1u), x) == 0u || oled_write_data(&OLED_F8x16[idx][8], 8u) == 0u) {
        return 0u;
    }

    s_oled_online = 1u;
    return 1u;
}

uint8_t OLED_ShowString(uint8_t line, uint8_t col, const char *str)
{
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
    uint8_t line;
    uint8_t col;
    uint8_t ended = (text == NULL) ? 1u : 0u;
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
