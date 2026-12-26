/*
 * 模块职责：智能光控夜灯与状态机监控器主控入口，提供10ms硬件节拍并串联光敏消抖、按键EXTI消抖、FSM决策、OLED监控刷新与串口事件日志
 * 硬件资源：PA0(光敏DO)、PA1(外接夜灯)、PA4(按键EXTI4)、PC13(板载运行心跳灯)、PA9/PA10(USART1)、PB10/PB11(I2C2 OLED)、SysTick(10ms节拍)
 * 依赖模块：stm32f10x、led、night_led、ldr_sensor、key_exti、nightlight_fsm、usart1、oled
 * 上下文限制：全文件函数仅在主循环/启动上下文执行；SysTick采用轮询COUNTFLAG方式，不开启SysTick中断，避免与stm32f10x_it.c冲突
 */
#include "stm32f10x.h"
#include "led.h"
#include "night_led.h"
#include "ldr_sensor.h"
#include "key_exti.h"
#include "nightlight_fsm.h"
#include "usart1.h"
#include "oled.h"

/* 72MHz主频下10ms对应的SysTick重装载值(24位计数器上限16777215，719999在合法范围内) */
#define SYSTICK_LOAD_10MS   ((72000000u / 100u) - 1u)
/* 50拍 * 10ms = 500ms，用于驱动板载PC13运行心跳灯 */
#define HEARTBEAT_TICKS     50u

/** @brief 以 AHB 为时钟配置 10 ms SysTick，保持 TICKINT 关闭。 */
static void systick_init_10ms(void)
{
    SysTick->CTRL = 0u;
    SysTick->LOAD = SYSTICK_LOAD_10MS;
    SysTick->VAL  = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
}

/**
 * @brief 读取并由硬件清除 SysTick 的 COUNTFLAG。
 * @return 1 表示自上次读取后至少到达一个 10 ms 节拍，0 表示尚未到达。
 * @note COUNTFLAG 只有一位，主循环被阻塞时可能合并多个节拍。
 */
static uint8_t systick_poll_10ms(void)
{
    return ((SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0u) ? 1u : 0u;
}

/**
 * @brief 以空格覆盖 OLED 行，消除较短文本留下的旧字符。
 * @param[out] line 17 字节，前 16 字节填空格，最后补 '\0'。
 */
static void oled_line_clear(char line[17])
{
    uint8_t i;

    for (i = 0u; i < 16u; i++) {
        line[i] = ' ';
    }
    line[16] = '\0';
}

/**
 * @brief 将 ASCII 文本写入已清空的 OLED 行，写满 16 列时截断。
 * @param[in,out] line 17 字节行缓冲，末尾终止符保持原值。
 * @param col 起始列，从 0 开始，达到 16 则停止写入。
 * @param str 以空字符结尾的 ASCII 文本。
 * @return 下一列下标，写满时为 16。
 */
static uint8_t oled_line_put_str(char line[17], uint8_t col, const char *str)
{
    while (col < 16u && *str != '\0') {
        line[col++] = *str++;
    }
    return col;
}

/**
 * @brief 从最高位写入十进制数，写满 16 列时截去剩余低位。
 * @param[in,out] line 17 字节行缓冲，末尾终止符保持原值。
 * @param col 起始列，从 0 开始，达到 16 则停止写入。
 * @param val 待显示的无符号整数。
 * @return 下一列下标，写满时为 16。
 */
static uint8_t oled_line_put_uint(char line[17], uint8_t col, uint32_t val)
{
    /* 十进制数字暂存区，低位先入，最多使用 10 字节，无需字符串终止符。 */
    char digits[12];
    /* 暂存区内未写出的位数，拆位时递增，按高位到低位输出时递减。 */
    uint8_t len = 0u;

    if (val == 0u) {
        if (col < 16u) {
            line[col++] = '0';
        }
        return col;
    }

    while (val > 0u && len < (uint8_t)sizeof(digits)) {
        digits[len++] = (char)('0' + (val % 10u));
        val /= 10u;
    }

    while (len > 0u && col < 16u) {
        len--;
        line[col++] = digits[len];
    }
    return col;
}

/**
 * @brief 刷新 OLED 的四行监控面板。
 * 输入：状态机当前模式、光线、夜灯开关、切换/翻转计数及EXTI4硬件中断计数
 * 步骤：OLED离线直接跳过 -> 按固定16列拼装4行字符串 -> 依次写入第1~4行
 * @note 已标记离线时跳过刷新；在线写入为同步 I2C 操作，等待标志有轮询上限。
 */
static void monitor_refresh_oled(void)
{
    /* 四行共用缓冲：每次拼装前重填 16 列空格及末尾空字符。 */
    char line[17];

    if (OLED_IsOnline() == 0u) {
        return;
    }

    /* 第1行：当前工作模式 */
    oled_line_clear(line);
    (void)oled_line_put_str(line, 0u, "MODE:");
    (void)oled_line_put_str(line, 5u, NightLightFsm_GetModeName(NightLightFsm_GetMode()));
    (void)OLED_ShowString(1u, 1u, line);

    /* 第2行：消抖后的环境光线 */
    oled_line_clear(line);
    (void)oled_line_put_str(line, 0u, "LIGHT:");
    (void)oled_line_put_str(line, 6u, NightLightFsm_IsDark() ? "DARK" : "BRIGHT");
    (void)OLED_ShowString(2u, 1u, line);

    /* 第3行：夜灯开关与按键切模式次数 */
    oled_line_clear(line);
    (void)oled_line_put_str(line, 0u, "LAMP:");
    (void)oled_line_put_str(line, 5u, NightLightFsm_IsLampOn() ? "ON" : "OFF");
    (void)oled_line_put_str(line, 9u, "SW:");
    (void)oled_line_put_uint(line, 12u, NightLightFsm_GetModeSwitchCount());
    (void)OLED_ShowString(3u, 1u, line);

    /* 第4行：夜灯翻转次数与EXTI4硬件中断次数(用于观察按键抖动) */
    oled_line_clear(line);
    (void)oled_line_put_str(line, 0u, "TOG:");
    (void)oled_line_put_uint(line, 4u, NightLightFsm_GetLampToggleCount());
    (void)oled_line_put_str(line, 8u, "IRQ:");
    (void)oled_line_put_uint(line, 12u, KeyExti_GetIrqCount());
    (void)OLED_ShowString(4u, 1u, line);
}

/**
 * @brief 通过 USART1 打印一行状态日志。
 * @param evt_tag 以空字符结尾的事件标签，取 BOOT、KEY 或 LIGHT。
 */
static void monitor_log_state(const char *evt_tag)
{
    USART1_SendString("[EVT:");
    USART1_SendString(evt_tag);
    USART1_SendString("] MODE=");
    USART1_SendString(NightLightFsm_GetModeName(NightLightFsm_GetMode()));
    USART1_SendString(" LIGHT=");
    USART1_SendString(NightLightFsm_IsDark() ? "DARK" : "BRIGHT");
    USART1_SendString(" LAMP=");
    USART1_SendString(NightLightFsm_IsLampOn() ? "ON" : "OFF");
    USART1_SendString(" SW=");
    USART1_SendUint32(NightLightFsm_GetModeSwitchCount());
    USART1_SendString(" TOG=");
    USART1_SendUint32(NightLightFsm_GetLampToggleCount());
    USART1_SendString(" IRQ=");
    USART1_SendUint32(KeyExti_GetIrqCount());
    USART1_SendString("\r\n");
}

/**
 * @brief 初始化夜灯工程并轮询处理按键和光敏事件。
 * 初始化顺序：NVIC分组 -> 外设与传感器 -> 串口/OLED -> 状态机同步初始光线 -> 10ms硬件节拍
 * @note 每个已观测节拍先推进心跳和按键，再采样光敏。状态变化时刷新 OLED 并输出日志。
 */
int main(void)
{
    /* 心跳累计拍数（标称 10 ms/拍）：主循环每拍加 1，到 50 拍清零并翻转 PC13。 */
    uint8_t hb_ticks = 0u;

    /* 所有中断配置前统一设置NVIC优先级分组：4位抢占优先级，0位子优先级 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

    LED_Init();
    NightLed_Init();
    Ldr_Init();
    KeyExti_Init();
    USART1_Init(115200u);

    USART1_SendString("\r\n=== STM32 Smart Nightlight FSM Ready ===\r\n");
    if (OLED_Init() != 0u) {
        USART1_SendString("OLED: ONLINE (I2C2 PB10/PB11)\r\n");
    } else {
        USART1_SendString("OLED: OFFLINE (check PB10/PB11)\r\n");
    }
    USART1_SendString("Pins: LDR=PA0, LAMP=PA1, KEY=PA4(EXTI4), HB=PC13\r\n");

    NightLightFsm_Init(Ldr_IsDark());
    monitor_refresh_oled();
    monitor_log_state("BOOT");

    systick_init_10ms();

    while (1) {
        if (systick_poll_10ms() == 0u) {
            continue;
        }

        /* 每500ms翻转一次PC13板载灯，指示裸机前后台主循环正常运行 */
        hb_ticks++;
        if (hb_ticks >= HEARTBEAT_TICKS) {
            hb_ticks = 0u;
            LED_Toggle();
        }

        /* 1.优先响应按键事件：切换工作模式(AUTO -> ON -> OFF -> AUTO) */
        if (KeyExti_PollPressed() != 0u) {
            if (NightLightFsm_HandleEvent(NL_EVT_KEY_PRESS, Ldr_IsDark()) != 0u) {
                monitor_refresh_oled();
                monitor_log_state("KEY");
            }
        }

        /* 2.响应光敏消抖后的明暗翻转：AUTO模式下联动开关PA1夜灯 */
        if (Ldr_Update() != 0u) {
            if (NightLightFsm_HandleEvent(NL_EVT_LIGHT_CHANGE, Ldr_IsDark()) != 0u) {
                monitor_refresh_oled();
                monitor_log_state("LIGHT");
            }
        }
    }
}
