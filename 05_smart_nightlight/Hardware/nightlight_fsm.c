/*
 * 模块职责：实现智能光控夜灯3态有限状态机(AUTO/FORCE_ON/FORCE_OFF)及夜灯输出同步
 * 硬件资源：无直接寄存器操作，通过NightLed_Set()驱动PA1夜灯
 * 并发模型：所有模块私有状态仅由主循环单上下文读写，不存在中断竞态
 */
#include "nightlight_fsm.h"
#include "night_led.h"

/* 当前模式：初始化为 AUTO，主循环处理有效按键时循环切换。 */
static NightLightMode_t s_mode = NL_MODE_AUTO;
/* 最近记录的稳定明暗，1 为暗、0 为亮；初始化及主循环处理按键、光线事件时更新。 */
static uint8_t s_is_dark = 0u;
/* 已同步给 PA1 的目标灯态，1 为亮、0 为灭；由初始化及主循环事件处理更新。 */
static uint8_t s_lamp_on = 0u;
/* 模式切换次数：初始化清零，主循环每处理一次有效按键加 1，溢出回绕。 */
static uint32_t s_mode_switch_cnt = 0u;
/* 灯态翻转次数：初始化清零，主循环事件处理使灯态改变时加 1，溢出回绕。 */
static uint32_t s_lamp_toggle_cnt = 0u;

/**
 * @brief 根据模式和光线计算灯态，自动模式随光线变化。
 * @param mode 夜灯工作模式。
 * @param is_dark 非 0 表示环境暗，0 表示亮。
 * @return 1 表示开灯，0 表示关灯。
 */
static uint8_t fsm_calc_lamp_target(NightLightMode_t mode, uint8_t is_dark)
{
    if (mode == NL_MODE_FORCE_ON) {
        return 1u;
    }
    if (mode == NL_MODE_FORCE_OFF) {
        return 0u;
    }
    return (is_dark != 0u) ? 1u : 0u;
}

/**
 * @brief 按当前状态同步 PA1 输出。
 * @param count_toggle 非 0 时统计灯态翻转，0 时仅同步。
 * @return 1 表示灯态翻转，0 表示保持原状。
 */
static uint8_t fsm_apply_output(uint8_t count_toggle)
{
    /* 本次计算的目标灯态，1 为亮、0 为灭，用于判断输出是否翻转。 */
    uint8_t target = fsm_calc_lamp_target(s_mode, s_is_dark);

    if (target != s_lamp_on) {
        s_lamp_on = target;
        NightLed_Set(s_lamp_on);
        if (count_toggle != 0u) {
            s_lamp_toggle_cnt++;
        }
        return 1u;
    }

    NightLed_Set(s_lamp_on);
    return 0u;
}

void NightLightFsm_Init(uint8_t init_dark)
{
    s_mode = NL_MODE_AUTO;
    s_is_dark = (init_dark != 0u) ? 1u : 0u;
    s_mode_switch_cnt = 0u;
    s_lamp_toggle_cnt = 0u;

    /* 初始化阶段按当前光线设置夜灯电平，不计入后续亮灭翻转次数 */
    s_lamp_on = fsm_calc_lamp_target(s_mode, s_is_dark);
    NightLed_Set(s_lamp_on);
}

/*
 * 状态迁移规则：
 * - 输入：evt(按键按下或光线变化) + is_dark(最新稳定光线)
 * - 迁移：
 *   1) NL_EVT_KEY_PRESS：AUTO -> FORCE_ON -> FORCE_OFF -> AUTO，累加模式切换计数并重算夜灯输出
 *   2) NL_EVT_LIGHT_CHANGE：更新s_is_dark；仅在AUTO模式下会改变夜灯输出，手动模式只记录光线变化
 *   3) NL_EVT_NONE/非法事件：忽略并返回0
 * - 输出：任一可见状态(模式、光线、夜灯输出)发生变化返回1，否则返回0
 */
uint8_t NightLightFsm_HandleEvent(NightLightEvent_t evt, uint8_t is_dark)
{
    /* 将事件携带的稳定明暗归一为 1（暗）或 0（亮）。 */
    uint8_t dark_norm = (is_dark != 0u) ? 1u : 0u;
    /* 本次事件的可见变化标志，从 0 开始，模式、光线记录或灯态改变时置 1。 */
    uint8_t changed = 0u;

    switch (evt) {
    case NL_EVT_KEY_PRESS:
        if (s_mode == NL_MODE_AUTO) {
            s_mode = NL_MODE_FORCE_ON;
        } else if (s_mode == NL_MODE_FORCE_ON) {
            s_mode = NL_MODE_FORCE_OFF;
        } else {
            s_mode = NL_MODE_AUTO;
        }
        s_is_dark = dark_norm;
        s_mode_switch_cnt++;
        changed = 1u;
        (void)fsm_apply_output(1u);
        break;

    case NL_EVT_LIGHT_CHANGE:
        if (s_is_dark != dark_norm) {
            s_is_dark = dark_norm;
            changed = 1u;
        }
        if (fsm_apply_output(1u) != 0u) {
            changed = 1u;
        }
        break;

    case NL_EVT_NONE:
    default:
        break;
    }

    return changed;
}

NightLightMode_t NightLightFsm_GetMode(void)
{
    return s_mode;
}

const char *NightLightFsm_GetModeName(NightLightMode_t mode)
{
    switch (mode) {
    case NL_MODE_AUTO:
        return "AUTO";
    case NL_MODE_FORCE_ON:
        return "ON";
    case NL_MODE_FORCE_OFF:
        return "OFF";
    default:
        return "UNKNOWN";
    }
}

uint8_t NightLightFsm_IsDark(void)
{
    return s_is_dark;
}

uint8_t NightLightFsm_IsLampOn(void)
{
    return s_lamp_on;
}

uint32_t NightLightFsm_GetModeSwitchCount(void)
{
    return s_mode_switch_cnt;
}

uint32_t NightLightFsm_GetLampToggleCount(void)
{
    return s_lamp_toggle_cnt;
}
