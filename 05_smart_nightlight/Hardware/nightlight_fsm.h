/*
 * 模块职责：智能光控夜灯有限状态机(FSM)，根据按键事件与环境明暗状态决策PA1夜灯开关并统计切换次数
 * 硬件资源：间接通过night_led模块控制PA1外接夜灯，不直接操作寄存器、OLED或串口
 * 依赖模块：stm32f10x、night_led
 * 上下文限制：所有接口仅在主循环/单任务上下文调用，禁止在中断服务函数中调用
 */
#ifndef __NIGHTLIGHT_FSM_H
#define __NIGHTLIGHT_FSM_H

#include "stm32f10x.h"

/* 夜灯工作模式枚举：按AUTO -> FORCE_ON -> FORCE_OFF -> AUTO顺序循环切换 */
typedef enum {
    NL_MODE_AUTO = 0,       /* 自动光控：环境偏暗开灯，环境偏亮关灯 */
    NL_MODE_FORCE_ON,       /* 手动常亮：忽略光线状态，强制保持开灯 */
    NL_MODE_FORCE_OFF       /* 手动常灭：忽略光线状态，强制保持关灯 */
} NightLightMode_t;

/* 状态机输入事件枚举：由主循环汇总按键消抖与光敏消抖结果后投递 */
typedef enum {
    NL_EVT_NONE = 0,        /* 无事件：仅保持当前状态，不触发迁移 */
    NL_EVT_KEY_PRESS,       /* 有效按键按下：切换到下一个工作模式 */
    NL_EVT_LIGHT_CHANGE     /* 光敏稳定明暗翻转：更新光线状态，AUTO模式下联动夜灯 */
} NightLightEvent_t;

/**
 * @brief 初始化夜灯状态机，默认进入NL_MODE_AUTO模式，并根据上电光线立即同步一次PA1夜灯输出
 * @param init_dark 上电初始稳定光线状态(非0表示DARK偏暗，0表示BRIGHT偏亮)
 * @note 主循环/初始化阶段(禁止在中断中调用)
 * @note 重置当前模式、光线记录、夜灯状态及切换计数；调用NightLed_Set()更新PA1电平
 * @note 调用前须先完成NightLed_Init()与Ldr_Init()
 */
void NightLightFsm_Init(uint8_t init_dark);

/**
 * @brief 向状态机投递一个事件并执行状态迁移、夜灯输出更新与次数统计
 * @param evt 输入事件(NightLightEvent_t)
 * @param is_dark 当前稳定光线状态(非0表示DARK，0表示BRIGHT)
 * @return 1表示模式、光线记录或夜灯输出发生变化(调用方应刷新OLED/日志)，0表示无变化
 * @note 主循环/单任务上下文(禁止在中断中调用)
 * @note 可能切换工作模式、调用NightLed_Set()改变PA1电平并累加模式/开关计数
 * @note 已调用NightLightFsm_Init()
 */
uint8_t NightLightFsm_HandleEvent(NightLightEvent_t evt, uint8_t is_dark);

/**
 * @brief 获取当前夜灯工作模式
 * @return 当前模式枚举值(NightLightMode_t)
 * @note 主循环/任务上下文
 * @note 已调用NightLightFsm_Init()
 */
NightLightMode_t NightLightFsm_GetMode(void);

/**
 * @brief 将工作模式枚举转为固定简短的ASCII名称，供OLED与串口日志显示
 * @param mode 目标工作模式(NightLightMode_t)
 * @return 指向静态常量字符串的指针("AUTO" / "ON" / "OFF" / "UNKNOWN")
 * @note 任意上下文可调用，按枚举返回静态字符串。
 */
const char *NightLightFsm_GetModeName(NightLightMode_t mode);

/**
 * @brief 获取状态机当前记录的稳定光线状态
 * @return 1表示DARK(偏暗)，0表示BRIGHT(偏亮)
 * @note 主循环/任务上下文
 * @note 已调用NightLightFsm_Init()
 */
uint8_t NightLightFsm_IsDark(void);

/**
 * @brief 获取状态机当前决策的夜灯开关状态
 * @return 1表示夜灯点亮，0表示夜灯熄灭
 * @note 主循环/任务上下文
 * @note 已调用NightLightFsm_Init()
 */
uint8_t NightLightFsm_IsLampOn(void);

/**
 * @brief 获取自初始化以来按键触发的模式切换累计次数
 * @return 累计模式切换次数(uint32_t)
 * @note 主循环/任务上下文
 * @note 已调用NightLightFsm_Init()
 */
uint32_t NightLightFsm_GetModeSwitchCount(void);

/**
 * @brief 获取自初始化以来夜灯实际发生亮灭翻转的累计次数(不含初始化首次设定)
 * @return 累计夜灯开关翻转次数(uint32_t)
 * @note 主循环/任务上下文
 * @note 已调用NightLightFsm_Init()
 */
uint32_t NightLightFsm_GetLampToggleCount(void);

#endif /* __NIGHTLIGHT_FSM_H */
