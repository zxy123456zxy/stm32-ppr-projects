/*
 * 模块职责：实现PA4外部中断捕获与后台非阻塞消抖状态机
 * 硬件资源：PA4(GPIO_Mode_IPU，按键另一端接GND，按下拉低产生下降沿)、AFIO、EXTI_Line4、EXTI4_IRQn(抢占优先级5)
 * 并发模型：EXTI4_IRQHandler写s_irq_pending/s_irq_count，主循环KeyExti_PollPressed()读清s_irq_pending
 */
#include "key_exti.h"

/* 消抖时序参数(单位：KeyExti_PollPressed()调用拍数，按10ms/拍计：确认20ms，冷却200ms) */
#define KEY_CONFIRM_TICKS   2u
#define KEY_COOLDOWN_TICKS  20u

/* 待处理边沿标志：EXTI4 中断置 1，多次置位可合并；初始化及主循环屏蔽 EXTI4 取走标志时清 0。 */
static volatile uint8_t s_irq_pending = 0u;
/* 原始中断累计次数：每次 ISR 确认 EXTI4 挂起时加 1，含机械抖动；初始化清零，读数不清零，溢出回绕。 */
static volatile uint32_t s_irq_count = 0u;

/* 按下确认剩余拍数（约 10 ms/拍）：初始化为 0，主循环收到边沿后置 2，减至 0 时复查 PA4。 */
static uint8_t s_confirm_ticks = 0u;
/* 冷却剩余拍数（约 10 ms/拍）：初始化为 0；主循环确认按下后置 20，冷却期间丢弃边沿并逐拍减至 0。 */
static uint8_t s_cooldown_ticks = 0u;

void KeyExti_Init(void)
{
    /* PA4 上拉输入配置，初始化时交给 GPIO_Init。 */
    GPIO_InitTypeDef gpio_init;
    /* EXTI4 的中断模式及下降沿触发配置。 */
    EXTI_InitTypeDef exti_init;
    /* EXTI4 的 NVIC 通道使能和优先级配置。 */
    NVIC_InitTypeDef nvic_init;

    s_irq_pending = 0u;
    s_irq_count = 0u;
    s_confirm_ticks = 0u;
    s_cooldown_ticks = 0u;

    /* EXTI引脚选择寄存器位于AFIO，漏开AFIO时钟会导致PA4映射静默失效 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOA | RCC_APB2Periph_AFIO, ENABLE);

    /* 上拉输入保证松手时稳定为高电平，按下接地时产生干净下降沿 */
    gpio_init.GPIO_Pin   = GPIO_Pin_4;
    gpio_init.GPIO_Mode  = GPIO_Mode_IPU;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(GPIOA, &gpio_init);

    /* 将PA4绑定到EXTI_Line4(独立中断线，不与EXTI9_5共用入口) */
    GPIO_EXTILineConfig(GPIO_PortSourceGPIOA, GPIO_PinSource4);

    /* 使能前先清EXTI_PR残留挂起位，避免上电或切映射时误进一次中断 */
    EXTI_ClearITPendingBit(EXTI_Line4);
    exti_init.EXTI_Line    = EXTI_Line4;
    exti_init.EXTI_Mode    = EXTI_Mode_Interrupt;
    exti_init.EXTI_Trigger = EXTI_Trigger_Falling;
    exti_init.EXTI_LineCmd = ENABLE;
    EXTI_Init(&exti_init);

    /* 打开NVIC对应通道；仅配EXTI而不配NVIC_Init()时CPU不会响应中断 */
    nvic_init.NVIC_IRQChannel                   = EXTI4_IRQn;
    nvic_init.NVIC_IRQChannelPreemptionPriority = 5;
    nvic_init.NVIC_IRQChannelSubPriority        = 0;
    nvic_init.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic_init);
}

/* 确认期间收到的新边沿不会重启倒计时；到期时以 PA4 当前电平为准。 */
uint8_t KeyExti_PollPressed(void)
{
    /* 本拍取出的边沿标志，1 表示至少收到一次中断；取走后用于消抖判断。 */
    uint8_t pending;

    /* 读-清之间屏蔽EXTI4_IRQn，防止刚读完旧值时新中断到达被随后的清零吞掉 */
    NVIC_DisableIRQ(EXTI4_IRQn);
    pending = s_irq_pending;
    s_irq_pending = 0u;
    NVIC_EnableIRQ(EXTI4_IRQn);

    if (s_cooldown_ticks > 0u) {
        s_cooldown_ticks--;
        return 0u;
    }

    if (pending != 0u && s_confirm_ticks == 0u) {
        s_confirm_ticks = KEY_CONFIRM_TICKS;
        return 0u;
    }

    if (s_confirm_ticks > 0u) {
        s_confirm_ticks--;
        if (s_confirm_ticks == 0u) {
            if (GPIO_ReadInputDataBit(GPIOA, GPIO_Pin_4) == Bit_RESET) {
                s_cooldown_ticks = KEY_COOLDOWN_TICKS;
                return 1u;
            }
        }
    }

    return 0u;
}

uint32_t KeyExti_GetIrqCount(void)
{
    return s_irq_count;
}

/**
 * @brief 响应 PA4 下降沿触发的 EXTI4 中断，入口名对应启动文件的向量表。
 * 允许动作：查挂起状态、累加中断计数、置位s_irq_pending、清除EXTI_Line4挂起位
 * 禁止动作：禁止延时消抖、串口阻塞发送、I2C/OLED操作等耗时调用
 * 共享变量保护：仅写volatile标志与计数，主循环取清s_irq_pending时通过关EXTI4_IRQn互斥
 */
void EXTI4_IRQHandler(void)
{
    if (EXTI_GetITStatus(EXTI_Line4) != RESET) {
        s_irq_count++;
        s_irq_pending = 1u;
        /* EXTI_PR挂起位为写1清零；不清除会导致退出中断后立刻重复重入卡死系统 */
        EXTI_ClearITPendingBit(EXTI_Line4);
    }
}
