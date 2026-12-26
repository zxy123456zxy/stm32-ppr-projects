#include "i2c2_bus.h"
#include <stddef.h>

#define I2C2_GPIO_PORT       GPIOB
#define I2C2_SCL_PIN         GPIO_Pin_10
#define I2C2_SDA_PIN         GPIO_Pin_11
#define I2C2_SPEED_HZ        100000u
/* 单次等待上限，以轮询次数为单位。 */
#define I2C2_TIMEOUT_LOOPS   20000u

/** @brief 为恢复总线时的 SCL 脉冲和 STOP 条件提供短延时。 */
static void i2c2_delay_short(void)
{
    /* 剩余空转次数，由本函数逐次减至 0；实际时长取决于主频及编译设置。 */
    volatile uint32_t cnt = 120u;
    while (cnt > 0u) {
        cnt--;
    }
}

/** @brief 将 PB10/PB11 配为复用开漏并初始化 100 kHz I2C2。 */
static void i2c2_hw_config(void)
{
    /* PB10/PB11 的 I2C2 复用开漏配置。 */
    GPIO_InitTypeDef gpio_init;
    /* I2C2 的速率、寻址模式和应答配置。 */
    I2C_InitTypeDef i2c_init;

    /* GPIOB挂在APB2，I2C2挂在APB1，注意不要开错总线 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);

    /* PB10(SCL)、PB11(SDA)必须配成复用开漏，靠外部上拉实现线与 */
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
 * @brief 轮询 I2C2 标志，按需监测并清除应答失败。
 * @param flag 标准外设库 I2C_FLAG_* 标志。
 * @param check_af 非 0 时检测 AF，0 时只等待目标标志。
 * @return I2C2_OK、I2C2_ERR_NACK 或 I2C2_ERR_TIMEOUT。
 */
static I2C2_Status i2c2_wait_flag_set(uint32_t flag, uint8_t check_af)
{
    /* 本次标志等待的剩余轮询次数，目标未到达时逐轮递减。 */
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

void I2C2_Bus_Recover(void)
{
    /* 总线恢复时 PB10/PB11 的临时普通开漏配置。 */
    GPIO_InitTypeDef gpio_init;
    uint8_t i;

    /* 1.先关闭I2C2外设，把PB10/PB11临时切为普通开漏输出 */
    I2C_Cmd(I2C2, DISABLE);
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);

    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN | I2C2_SDA_PIN);
    gpio_init.GPIO_Pin   = I2C2_SCL_PIN | I2C2_SDA_PIN;
    gpio_init.GPIO_Mode  = GPIO_Mode_Out_OD;
    gpio_init.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(I2C2_GPIO_PORT, &gpio_init);

    /* 2.打9个SCL脉冲，让可能卡在半字节的从机释放SDA */
    for (i = 0u; i < 9u; i++) {
        GPIO_ResetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
        i2c2_delay_short();
        GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
        i2c2_delay_short();
    }

    /* 3.手动模拟一次STOP条件(SCL高电平时SDA由低拉高) */
    GPIO_ResetBits(I2C2_GPIO_PORT, I2C2_SDA_PIN);
    i2c2_delay_short();
    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SCL_PIN);
    i2c2_delay_short();
    GPIO_SetBits(I2C2_GPIO_PORT, I2C2_SDA_PIN);
    i2c2_delay_short();

    /* 4.对I2C2外设做一次软复位，再重新初始化 */
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_I2C2, ENABLE);
    I2C_SoftwareResetCmd(I2C2, ENABLE);
    I2C_SoftwareResetCmd(I2C2, DISABLE);

    i2c2_hw_config();
}

I2C2_Status I2C2_Bus_WriteBytes(uint8_t dev_addr_8bit, uint8_t ctrl_byte, const uint8_t *data, uint16_t len)
{
    /* 等待 BUSY 清除的剩余轮询次数，耗尽时尝试一次总线恢复。 */
    uint32_t timeout;
    uint16_t i;
    /* 当前传输阶段的等待结果，用于选择 STOP、总线恢复或返回错误。 */
    I2C2_Status st;

    if (len > 0u && data == NULL) {
        return I2C2_ERR_PARAM;
    }

    /* 1.等待总线空闲(BUSY=0)；若超时则尝试总线恢复一次 */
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

    /* 2.发START并等SB置位 */
    I2C_GenerateSTART(I2C2, ENABLE);
    st = i2c2_wait_flag_set(I2C_FLAG_SB, 0u);
    if (st != I2C2_OK) {
        I2C2_Bus_Recover();
        return st;
    }

    /* 3.发8位写地址并等ADDR置位(若从机无应答，AF会立刻置位) */
    I2C_Send7bitAddress(I2C2, dev_addr_8bit, I2C_Direction_Transmitter);
    st = i2c2_wait_flag_set(I2C_FLAG_ADDR, 1u);
    if (st != I2C2_OK) {
        I2C_GenerateSTOP(I2C2, ENABLE);
        if (st == I2C2_ERR_TIMEOUT) {
            I2C2_Bus_Recover();
        }
        return st;
    }

    /* 硬件规定：先读SR1再读SR2清除ADDR标志 */
    (void)I2C2->SR1;
    (void)I2C2->SR2;

    /* 4.发控制字节(先等TXE再写DR) */
    st = i2c2_wait_flag_set(I2C_FLAG_TXE, 1u);
    if (st != I2C2_OK) {
        I2C_GenerateSTOP(I2C2, ENABLE);
        if (st == I2C2_ERR_TIMEOUT) {
            I2C2_Bus_Recover();
        }
        return st;
    }
    I2C_SendData(I2C2, ctrl_byte);

    /* 5.逐字节发正文数据 */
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

    /* 6.所有字节写完后等一次BTF，确认最后一字节移位发完再发STOP */
    st = i2c2_wait_flag_set(I2C_FLAG_BTF, 1u);
    I2C_GenerateSTOP(I2C2, ENABLE);
    if (st == I2C2_ERR_TIMEOUT) {
        I2C2_Bus_Recover();
    }

    return st;
}
