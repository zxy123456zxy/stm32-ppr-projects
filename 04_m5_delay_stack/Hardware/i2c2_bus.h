/**
 * @file    i2c2_bus.h
 * @brief   STM32F10x 硬件 I2C2 主机阻塞传输与防卡死恢复接口。
 * @details
 * - 模块职责：封装硬件 I2C2 初始化、总线异常 9 脉冲恢复以及“控制字节 + 数据负载”主发送事务。
 * - 硬件资源：APB1 总线 I2C2 外设（标准模式 100kHz，7 位寻址）；APB2 总线 GPIOB 引脚
 *   PB10(I2C2_SCL) 与 PB11(I2C2_SDA)，配置为复用开漏输出（GPIO_Mode_AF_OD，50MHz），
 *   依赖外部上拉电阻实现开漏“线与”。
 * - 依赖模块：stm32f10x.h（STM32F10x 标准外设库）。
 * - 上下文限制：全部接口均为同步轮询实现且包含忙等超时与总线复位，严禁在中断服务函数中调用；
 *   在裸机主循环中前台串行调用，在 FreeRTOS 多任务环境中须由单一任务（如 OLED 任务）独占调用，
 *   或在外部加互斥锁串行化。
 */

#ifndef __I2C2_BUS_H
#define __I2C2_BUS_H

#include "stm32f10x.h"

/**
 * @brief 硬件 I2C2 传输事务返回状态码。
 */
typedef enum {
    I2C2_OK = 0,         /**< 通信成功，已完成 BTF 等待并发送 STOP 条件。 */
    I2C2_ERR_PARAM,      /**< 参数非法（如 len > 0 但 data 为 NULL）。 */
    I2C2_ERR_BUSY,       /**< 总线持续处于 BUSY 状态，且执行 9 脉冲恢复后仍未空闲。 */
    I2C2_ERR_NACK,       /**< 从机无应答（AF 应答失败标志置位，常见于未接 OLED 或地址错误）。 */
    I2C2_ERR_TIMEOUT     /**< 等待 SB/ADDR/TXE/BTF 标志超过最大轮询次数，已尝试恢复总线。 */
} I2C2_Status;

/**
 * @brief 初始化硬件 I2C2 外设与 PB10(SCL)/PB11(SDA) 复用开漏引脚。
 * @note  前置条件：系统时钟已就绪；配置速率为 100kHz 标准模式（DutyCycle_2）、7 位寻址、使能 ACK。
 *        副作用：开启 GPIOB(APB2) 与 I2C2(APB1) 时钟，并复位重配 I2C2 寄存器。
 *        调用上下文：系统初始化阶段（主循环或调度器启动前）调用，禁止在中断中调用。
 */
void I2C2_Bus_Init(void);

/**
 * @brief 执行 I2C2 总线防卡死恢复序列并重新初始化外设。
 * @note  恢复流程：关闭 I2C2 → 将 PB10/PB11 临时切为普通开漏输出（GPIO_Mode_Out_OD）→
 *        发送 9 个 SCL 时钟脉冲促使卡在半字节的从机释放 SDA → 手动模拟一次 STOP 条件 →
 *        对 I2C2 执行软件复位（SWRST）并重配为 100kHz 硬件 I2C2。
 *        副作用：会短暂接管 PB10/PB11 GPIO 模式并复位 I2C2 外设。
 *        调用上下文：仅在主循环或独占 I2C2 的任务中调用，禁止在中断中调用。
 */
void I2C2_Bus_Recover(void);

/**
 * @brief 同步向指定 I2C 从机写入 1 字节控制字及后续数据缓冲区。
 * @param dev_addr_8bit 8 位写地址（7 位从机地址左移 1 位且最低位为 0，例如 OLED 0x3C 对应 0x78）。
 * @param ctrl_byte     紧跟地址后发送的 1 字节控制字（SSD1306 中 0x00 表示命令流，0x40 表示显存数据流）。
 * @param data          待发送数据缓冲区首地址，至少可读 len 字节；当 len == 0 时允许为 NULL。
 * @param len           待发送数据字节数，单位字节（0~65535）。
 * @retval I2C2_OK          整帧（START + 地址 + 控制字 + len 字节数据 + STOP）发送完成。
 * @retval I2C2_ERR_PARAM   len > 0 且 data == NULL。
 * @retval I2C2_ERR_BUSY    等待 BUSY 清零超时且总线恢复后仍忙。
 * @retval I2C2_ERR_NACK    地址或数据阶段收到 NACK（AF 置位），函数已清 AF 并发 STOP。
 * @retval I2C2_ERR_TIMEOUT 等待 SB/ADDR/TXE/BTF 超时，函数已触发 I2C2_Bus_Recover() 防锁死。
 * @note  前置条件：已调用 I2C2_Bus_Init()；副作用：超时路径会执行 9 脉冲恢复并重配 I2C2。
 *        调用上下文：主循环或独占 I2C2 的任务，禁止在中断中调用。
 */
I2C2_Status I2C2_Bus_WriteBytes(uint8_t dev_addr_8bit, uint8_t ctrl_byte, const uint8_t *data, uint16_t len);

#endif /* __I2C2_BUS_H */
