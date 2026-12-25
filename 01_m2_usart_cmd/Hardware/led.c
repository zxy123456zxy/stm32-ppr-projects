/**
 * @file    led.c
 * @brief   板载 PC13 LED 驱动实现。
 * @details
 * - 模块职责：实现 PC13 开漏输出配置、亮灭控制、翻转及 ODR 输出状态读取。
 * - 硬件资源：APB2 总线 GPIOC，引脚 PC13（备份域引脚，限速 2MHz，GPIO_Mode_Out_OD）；
 *   电平极性：拉低点亮，释放熄灭。
 * - 依赖模块：led.h、STM32F10x GPIO/RCC 标准外设库。
 * - 并发与上下文：无内部静态共享变量；LED_On/Off 使用 BSRR/BRR 原子写寄存器，
 *   LED_Toggle 为读-改-写序列，在 FreeRTOS 多任务环境中应由上层临界区保护。
 */

#include "led.h"

/* 板载指示灯所在的 GPIO 端口、引脚与 APB2 时钟掩码（PC13，低电平点亮）。 */
#define LED_GPIO_PORT    GPIOC
#define LED_GPIO_PIN     GPIO_Pin_13
#define LED_GPIO_CLK     RCC_APB2Periph_GPIOC

void LED_Init(void)
{
    /* PC13 的 GPIO 初始化配置结构体，仅在本函数内填充并写入 GPIOC 寄存器。 */
    GPIO_InitTypeDef gpio_init;

    RCC_APB2PeriphClockCmd(LED_GPIO_CLK, ENABLE);

    /* 先置位 ODR 为高电平，切为开漏输出时引脚处于释放态，避免上电瞬间闪灯。 */
    GPIO_SetBits(LED_GPIO_PORT, LED_GPIO_PIN);

    /* PC13 位于备份域，按 STM32F10x 手册限速 2MHz，开漏输出拉低点亮 LED。 */
    gpio_init.GPIO_Pin   = LED_GPIO_PIN;
    gpio_init.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio_init.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(LED_GPIO_PORT, &gpio_init);
}

void LED_On(void)
{
    /* 板载 PC13 低电平点亮，通过 BRR 原子清零对应位。 */
    GPIO_ResetBits(LED_GPIO_PORT, LED_GPIO_PIN);
}

void LED_Off(void)
{
    /* 开漏模式下写 BSRR 置位对应 ODR 位以释放引脚，熄灭 LED。 */
    GPIO_SetBits(LED_GPIO_PORT, LED_GPIO_PIN);
}

void LED_Toggle(void)
{
    if (LED_IsOn()) {
        LED_Off();
    } else {
        LED_On();
    }
}

uint8_t LED_IsOn(void)
{
    /* 读取输出数据寄存器 ODR：Bit_RESET(0) 表示当前拉低点亮，返回 1；否则返回 0。 */
    return (GPIO_ReadOutputDataBit(LED_GPIO_PORT, LED_GPIO_PIN) == Bit_RESET) ? 1u : 0u;
}
