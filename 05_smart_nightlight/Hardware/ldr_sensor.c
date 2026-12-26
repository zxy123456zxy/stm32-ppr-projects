/*
 * 模块职责：实现PA0光敏传感器DO口读取与连续多拍消抖过滤
 * 硬件资源：PA0(GPIO_Mode_IPU上拉输入，避免DO高阻态时引脚悬空乱跳)
 * 并发模型：模块私有状态仅由主循环单上下文更新，不存在中断竞态
 */
#include "ldr_sensor.h"

/* 稳定明暗，1 为暗、0 为亮；初始化直接采样，主循环在连续 5 拍读到相反状态后翻转。 */
static uint8_t s_stable_dark = 0u;
/* 连续异于稳定状态的采样拍数；主循环逐拍累加，读回原状态、确认翻转及初始化时清零。 */
static uint8_t s_debounce_cnt = 0u;

void Ldr_Init(void)
{
    /* PA0 光敏数字输出的上拉输入配置。 */
    GPIO_InitTypeDef gpio_init;

    /* PA0挂在APB2总线GPIOA上，先使能时钟再配置引脚 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA, ENABLE);

    /* 上拉输入保证模块DO输出高阻态时引脚稳定为高电平，不被空间噪声干扰 */
    gpio_init.GPIO_Pin   = GPIO_Pin_0;
    gpio_init.GPIO_Mode  = GPIO_Mode_IPU;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* 上电同步一次实际光线状态，避免开机首次轮询误报光线跳变事件 */
    s_stable_dark = Ldr_ReadRawDark();
    s_debounce_cnt = 0u;
}

uint8_t Ldr_ReadRawDark(void)
{
    return (GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_0) == LDR_DARK_LEVEL) ? 1u : 0u;
}

/*
 * 消抖更新流程：
 * 输入：PA0实时采样明暗值raw_dark
 * 步骤：若与当前稳定状态一致则清零计数 -> 若不一致则累加计数 -> 连续达到LDR_DEBOUNCE_COUNT拍才翻转稳定状态
 * 输出：稳定状态刚发生翻转返回1，否则返回0
 */
uint8_t Ldr_Update(void)
{
    /* 本拍从 PA0 读到的明暗，1 为暗、0 为亮，用于与稳定状态比较。 */
    uint8_t raw_dark = Ldr_ReadRawDark();

    if (raw_dark == s_stable_dark) {
        s_debounce_cnt = 0u;
        return 0u;
    }

    s_debounce_cnt++;
    if (s_debounce_cnt >= LDR_DEBOUNCE_COUNT) {
        s_stable_dark = raw_dark;
        s_debounce_cnt = 0u;
        return 1u;
    }

    return 0u;
}

uint8_t Ldr_IsDark(void)
{
    return s_stable_dark;
}
