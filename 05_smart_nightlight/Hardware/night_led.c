#include "night_led.h"

void NightLed_Init(void)
{
    /* PA1 夜灯的推挽输出配置，初始化时一次写入 GPIOA。 */
    GPIO_InitTypeDef gpio_init;

    /* PA1挂在APB2总线的GPIOA上，先开时钟再配置 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* 配置输出前先预设低电平，避免上电瞬间误点亮 */
    GPIO_ResetBits(GPIOA, GPIO_Pin_1);

    gpio_init.GPIO_Pin   = GPIO_Pin_1;
    gpio_init.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);
}

void NightLed_On(void)
{
    GPIO_SetBits(GPIOA, GPIO_Pin_1);
}

void NightLed_Off(void)
{
    GPIO_ResetBits(GPIOA, GPIO_Pin_1);
}

void NightLed_Set(uint8_t on)
{
    if (on != 0u) {
        NightLed_On();
    } else {
        NightLed_Off();
    }
}

uint8_t NightLed_IsOn(void)
{
    return (GPIO_ReadOutputDataBit(GPIOA, GPIO_Pin_1) == Bit_SET) ? 1u : 0u;
}
