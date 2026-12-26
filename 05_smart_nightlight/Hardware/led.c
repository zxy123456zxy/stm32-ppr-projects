#include "led.h"

#define LED_GPIO_PORT    GPIOC
#define LED_GPIO_PIN     GPIO_Pin_13
#define LED_GPIO_CLK     RCC_APB2Periph_GPIOC

void LED_Init(void)
{
    /* PC13 板载灯的普通开漏输出配置，初始化时写入 GPIOC。 */
    GPIO_InitTypeDef gpio_init;

    RCC_APB2PeriphClockCmd(LED_GPIO_CLK, ENABLE);

    /* 先写高电平，切为开漏输出时引脚释放，避免上电瞬间闪灯 */
    GPIO_SetBits(LED_GPIO_PORT, LED_GPIO_PIN);

    /* PC13在备份域，按手册限速2MHz，开漏输出拉低点亮LED */
    gpio_init.GPIO_Pin   = LED_GPIO_PIN;
    gpio_init.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio_init.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(LED_GPIO_PORT, &gpio_init);
}

void LED_On(void)
{
    /* 板载PC13低电平点亮 */
    GPIO_ResetBits(LED_GPIO_PORT, LED_GPIO_PIN);
}

void LED_Off(void)
{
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
    /* 读输出寄存器ODR：0表示当前在拉低点亮 */
    return (GPIO_ReadOutputDataBit(LED_GPIO_PORT, LED_GPIO_PIN) == Bit_RESET) ? 1u : 0u;
}
