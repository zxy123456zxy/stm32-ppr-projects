#ifndef __I2C2_BUS_H
#define __I2C2_BUS_H

#include "stm32f10x.h"

/* 硬件I2C2操作返回状态 */
typedef enum {
    I2C2_OK = 0,         /* 通信成功 */
    I2C2_ERR_PARAM,      /* 参数非法(如len>0但data为NULL) */
    I2C2_ERR_BUSY,       /* 总线忙且恢复后仍未空闲 */
    I2C2_ERR_NACK,       /* 从机无应答(AF置位，常见于未接OLED或地址错误) */
    I2C2_ERR_TIMEOUT     /* 等待SB/ADDR/TXE/BTF超时 */
} I2C2_Status;

/**
 * @brief 初始化I2C2外设与PB10(SCL)/PB11(SDA)复用开漏引脚，速率100kHz标准模式
 */
void I2C2_Bus_Init(void);

/**
 * @brief I2C2总线防卡死恢复(发9个SCL脉冲释放被从机拉低的SDA，再软复位并重配I2C2)
 */
void I2C2_Bus_Recover(void);

/**
 * @brief 同步向从机发送一个控制字节及后续数据。
 * @param dev_addr_8bit 7 位地址左移 1 位，例如 0x3C 对应 0x78。
 * @param ctrl_byte 控制字节，SSD1306 使用 0x00 表示命令、0x40 表示显存数据。
 * @param data 待发送缓冲区，至少可读 len 字节，len 为 0 时可为空。
 * @param len 数据字节数。
 * @return I2C2_OK 或参数、总线忙、NACK、超时错误。
 * @note 初始化 I2C2 后在前台调用，超时路径可重新配置总线。
 */
I2C2_Status I2C2_Bus_WriteBytes(uint8_t dev_addr_8bit, uint8_t ctrl_byte, const uint8_t *data, uint16_t len);

#endif /* __I2C2_BUS_H */
