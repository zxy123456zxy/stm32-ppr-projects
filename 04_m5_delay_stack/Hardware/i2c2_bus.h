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

/*
 * 功能：初始化I2C2外设与PB10(SCL)/PB11(SDA)复用开漏引脚，速率100kHz标准模式
 * 参数：无
 * 返回：无
 */
void I2C2_Bus_Init(void);

/*
 * 功能：I2C2总线防卡死恢复(发9个SCL脉冲释放被从机拉低的SDA，再软复位并重配I2C2)
 * 参数：无
 * 返回：无
 */
void I2C2_Bus_Recover(void);

/*
 * 功能：向指定I2C从机连续写入1字节控制字+若干数据字节(适配SSD1306发命令0x00/发数据0x40)
 * 参数：dev_addr_8bit - 8位写地址(7位地址左移1位，如OLED的0x3C对应0x78)
 *       ctrl_byte     - 控制字节(SSD1306中0x00表示后续为命令，0x40表示后续为显存数据)
 *       data          - 待发送数据缓冲区首地址(当len==0时可传NULL)
 *       len           - 待发送数据字节数
 * 返回：I2C2_OK表示发送完成；其他枚举值表示参数错、总线忙、NACK或超时
 */
I2C2_Status I2C2_Bus_WriteBytes(uint8_t dev_addr_8bit, uint8_t ctrl_byte, const uint8_t *data, uint16_t len);

#endif /* __I2C2_BUS_H */
