/**
 * @file    i2c2_bus.c
 * @brief   STM32F10x 硬件 I2C2 主机轮询驱动与 9 脉冲防卡死恢复实现。
 * @details
 * - 模块职责：完成 PB10/PB11 引脚配置、100kHz 标准模式 I2C2 初始化、带超时/AF 监测的
 *   主发送流程以及 BUSY/超时场景下的总线恢复。
 * - 硬件资源：GPIOB(APB2) 引脚 PB10(SCL)/PB11(SDA)，常态为 GPIO_Mode_AF_OD(50MHz)，
 *   恢复时临时切为 GPIO_Mode_Out_OD(50MHz)；I2C2(APB1) 速率 100kHz，外部上拉高电平空闲。
 * - 依赖模块：i2c2_bus.h、stddef.h、STM32F10x GPIO/I2C/RCC 标准外设库。
 * - 并发与上下文：无内部静态共享状态，直接操作 I2C2 与 GPIOB 硬件寄存器；
 *   全部函数均为阻塞轮询，禁止在 ISR 中调用，多任务场景下需由单一任务独占访问。
 */

#include "i2c2_bus.h"
#include <stddef.h>

/* I2C2 硬件引脚定义（GPIOB 挂在 APB2，PB10=SCL、PB11=SDA）。 */
#define I2C2_GPIO_PORT       GPIOB
#define I2C2_SCL_PIN         GPIO_Pin_10
#define I2C2_SDA_PIN         GPIO_Pin_11
/* I2C2 通信速率：100kHz 标准模式（单位：Hz）。 */
#define I2C2_SPEED_HZ        100000u
/* 单次状态标志等待上限（单位：轮询循环次数），用于防止总线异常导致死等卡死。 */
#define I2C2_TIMEOUT_LOOPS   20000u

/**
 * @brief 为总线恢复过程中的 SCL 脉冲和 STOP 条件提供短忙等延时（72MHz 下约数微秒）。
 */
static void i2c2_delay_short(void)
{
    /* 空转倒计数变量，初值 120 次，每次循环递减至 0；实际时长取决于主频与编译优化级别。 */
    volatile uint32_t cnt = 120u;
    while (cnt > 0u) {
        cnt--;
    }
}

/**
 * @brief 将 PB10/PB11 配置为复用开漏并按 100kHz 标准模式初始化 I2C2 外设。
 */
static void i2c2_hw_config(void)
{
    /* PB10(SCL) 与 PB11(SDA) 的复用开漏 GPIO 配置结构体。 */
    GPIO_InitTypeDef gpio_init;
    /* I2C2 外设速率、占空比、寻址宽度及应答使能配置结构体。 */
    I2C_InitTypeDef i2c_init;

    /* GPIOB 挂在 APB2，I2C2 挂在 APB1，必须分别开启对应总线的时钟。 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);

    /* PB10(SCL)、PB11(SDA) 必须配置为复用开漏（AF_OD），依赖外部上拉电阻实现总线“线与”。 */
    gpio_init.GPIO_Pin   = I2C2_SCL_PIN | I2C2_SDA_PIN;
    gpio_init.GPIO_Mode  = GPIO_Mode_AF_OD;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C2_GPIO_PORT, &gpio_init);

    I2C_DeInit(I2C2);
    i2c_init.I2C_Mode                = I2C_Mode_I2C;
    i2c_init.I2C_DutyCycle           = I2C_DutyCycle_2;
    i2c_init.I2C_OwnAddress1         = 0x00u;
    i2c_init.I2C_Ack                 = I2C_Ack_Enable;
    i2c_init.I2C_AcknowledgedAddress = I2C_AcknowledgedAddress_7bit;
    i2c_init.I2C_ClockSpeed          = I2C2_SPEED_HZ;
    I2C_Init(I2C2, &i2c_init);

    I2C_Cmd(I2C2, ENABLE);
}

/**
 * @brief 轮询等待指定 I2C2 硬件标志置位，按需同步监测 AF（NACK）与轮询超时。
 * @param flag     标准外设库 I2C_FLAG_* 标志（如 SB/ADDR/TXE/BTF）。
 * @param check_af 非 0 时在等待期间检测 I2C_FLAG_AF，发现后主动清零并返回 NACK；0 时忽略 AF。
 * @retval I2C2_OK          目标标志在超时前成功置位。
 * @retval I2C2_ERR_NACK    检测到 AF 置位且已清除 AF。
 * @retval I2C2_ERR_TIMEOUT 轮询次数耗尽仍未见目标标志置位。
 */
static I2C2_Status i2c2_wait_flag_set(uint32_t flag, uint8_t check_af)
{
    /* 本次标志等待的剩余轮询次数（单位：次），初值 I2C2_TIMEOUT_LOOPS，未就绪时逐轮递减至 0。 */
    uint32_t timeout = I2C2_TIMEOUT_LOOPS;

    while (I2C_GetFlagStatus(I2C2, flag) == RESET) {
        if (check_af != 0u && I2C_GetFlagStatus(I2C2, I2C_FLAG_AF) != RESET) {
            I2C_ClearFlag(I2C2, I2C_FLAG_AF);
            return I2C2_ERR_NACK;
        }
        if (timeout == 0u) {
            return I2C2_ERR_TIMEOUT;
        }
        timeout--;
    }
    return I2C2_OK;
}

void I2C2_Bus_Init(void)
{
    i2c2_hw_config();
}

/*
 * 实现流程：关闭 I2C2 → 切 PB10/PB11 为普通开漏输出 → 输出 9 个 SCL 脉冲让卡死从机释
 * 放 SDA → 在 SCL 高电平时将 SDA 由低拉高模拟 STOP → 对 I2C2 执行软件复位并重新初始化。
 */
void I2C2_Bus_Recover(void)
{
    /* 总线恢复阶段用于把 PB10/PB11 临时切换为普通开漏输出（Out_OD）的配置结构体。 */
    GPIO_InitTypeDef gpio_init;
    /* 9 个恢复时钟脉冲的循环计数，范围 0~8。 */
    uint8_t i;

    /* 1. 先关闭 I2C2 外设，先置位 ODR 再切普通开漏输出，避免引脚出现多余低脉冲。 */
    I2C_Cmd(I2C2, DISABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN | I2C2_SDA_PIN);
    gpio_init.GPIO_Pin   = I2C2_SCL_PIN | I2C2_SDA_PIN;
    gpio_init.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C2_GPIO_PORT, &gpio_init);

    /* 2. 打 9 个 SCL 时钟脉冲，让可能卡在半字节传输中的从机完成时钟移位并释放 SDA。 */
    for (i = 0u; i < 9u; i++) {
        GPIO_ResetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
        i2c2_delay_short();
        GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
        i2c2_delay_short();
    }

    /* 3. 手动模拟一次 STOP 条件（SCL 保持高电平期间，SDA 由低电平跳变为高电平）。 */
    GPIO_ResetBits(I2C2_GPIO_PORT, I2C2_SDA_PIN);
    i2c2_delay_short();
    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
    i2c2_delay_short();
    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SDA_PIN);
    i2c2_delay_short();

    /* 4. 对 I2C2 外设执行一次软件复位（置位再清零 SWRST），随后恢复硬件 I2C2 配置。 */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);
    I2C_SoftwareResetCmd(I2C2, ENABLE);
    I2C_SoftwareResetCmd(I2C2, DISABLE);

    i2c2_hw_config();
}

/*
 * 实现流程（输入：8位写地址、控制字、数据指针与长度 → 输出：I2C2_Status）：
 * 1. 校验参数并轮询 BUSY=0，超时则执行一次 9 脉冲恢复，若仍 BUSY 则返回 I2C2_ERR_BUSY；
 * 2. 清除历史 AF，发 START 并等 SB 置位（超时则恢复返回）；
 * 3. 发 8 位写地址并等 ADDR 置位（监测 AF），成功后按手册规定先读 SR1 再读 SR2 清 ADDR；
 * 4. 依次等 TXE 写入 ctrl_byte 与 data[0..len-1]；
 * 5. 全部字节入 DR 后等一次 BTF 确保最后一字节移位完成，随后发 STOP；
 * 6. 任一阶段 NACK 仅发 STOP 释放总线，TIMEOUT 则额外调用 I2C2_Bus_Recover() 防锁死。
 */
I2C2_Status I2C2_Bus_WriteBytes(uint8_t dev_addr_8bit, uint8_t ctrl_byte, const uint8_t *data, uint16_t len)
{
    /* 等待总线 BUSY 标志清零的剩余轮询次数（单位：次），耗尽时触发一次总线恢复。 */
    uint32_t timeout;
    /* 正文数据发送字节索引，范围 0 ~ len-1。 */
    uint16_t i;
    /* 当前传输阶段的标志等待结果，决定发 STOP、执行恢复或向上返回错误码。 */
    I2C2_Status st;

    if (len > 0u && data == NULL) {
        return I2C2_ERR_PARAM;
    }

    /* 1. 等待总线空闲（BUSY=0）；若超时则尝试 9 脉冲恢复一次，仍忙则放弃本次传输。 */
    timeout = I2C2_TIMEOUT_LOOPS;
    while (I2C_GetFlagStatus(I2C2, I2C_FLAG_BUSY) != RESET) {
        if (timeout == 0u) {
            I2C2_Bus_Recover();
            if (I2C_GetFlagStatus(I2C2, I2C_FLAG_BUSY) != RESET) {
                return I2C2_ERR_BUSY;
            }
            break;
        }
        timeout--;
    }

    I2C_ClearFlag(I2C2, I2C_FLAG_AF);

    /* 2. 发送 START 条件并等待 SB（起始位已发送）置位。 */
    I2C_GenerateSTART(I2C2, ENABLE);
    st = i2c2_wait_flag_set(I2C_FLAG_SB, 0u);
    if (st != I2C2_OK) {
        I2C2_Bus_Recover();
        return st;
    }

    /* 3. 发送 8 位写地址并等待 ADDR 置位；若从机未应答，硬件会立刻置位 AF。 */
    I2C_Send7bitAddress(I2C2, dev_addr_8bit, I2C_Direction_Transmitter);
    st = i2c2_wait_flag_set(I2C_FLAG_ADDR, 1u);
    if (st != I2C2_OK) {
        I2C_GenerateSTOP(I2C2, ENABLE);
        if (st == I2C2_ERR_TIMEOUT) {
            I2C2_Bus_Recover();
        }
        return st;
    }

    /* STM32F10x I2C 硬件规则：必须依次读取 SR1 与 SR2 才能清除 ADDR 标志并继续传输。 */
    (void)I2C2->SR1;
    (void)I2C2->SR2;

    /* 4. 发送控制字节（先等 TXE=1 表示 DR 可写，再写入 DR）。 */
    st = i2c2_wait_flag_set(I2C_FLAG_TXE, 1u);
    if (st != I2C2_OK) {
        I2C_GenerateSTOP(I2C2, ENABLE);
        if (st == I2C2_ERR_TIMEOUT) {
            I2C2_Bus_Recover();
        }
        return st;
    }
    I2C_SendData(I2C2, ctrl_byte);

    /* 5. 逐字节发送正文数据，每字节写入前均等 TXE 置位并监测 AF。 */
    for (i = 0u; i < len; i++) {
        st = i2c2_wait_flag_set(I2C_FLAG_TXE, 1u);
        if (st != I2C2_OK) {
            I2C_GenerateSTOP(I2C2, ENABLE);
            if (st == I2C2_ERR_TIMEOUT) {
                I2C2_Bus_Recover();
            }
            return st;
        }
        I2C_SendData(I2C2, data[i]);
    }

    /* 6. 所有字节写入 DR 后等待 BTF=1，确保最后一个字节从移位寄存器完整发出后再发 STOP。 */
    st = i2c2_wait_flag_set(I2C_FLAG_BTF, 1u);
    I2C_GenerateSTOP(I2C2, ENABLE);
    if (st == I2C2_ERR_TIMEOUT) {
        I2C2_Bus_Recover();
    }

    return st;
}
