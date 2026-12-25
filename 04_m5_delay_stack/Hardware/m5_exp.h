/**
 * @file    m5_exp.h
 * @brief   M5 里程碑 FreeRTOS 延时铁律对照实验与 Cortex-M3 双堆栈（MSP/PSP）观测模块公开接口。
 * @details
 * - 模块职责：提供两项教学/验证实验的共享状态、忙等反例延时、Cortex-M3 堆栈寄存器抓拍及对照报告输出：
 *   1. **延时铁律对照实验**（配合最高优先级 P4 任务 vM5StressTask）：
 *      - 实验开关：M5_DelayMode_t（串口命令 EXP GOOD / EXP BAD 控制）；
 *      - 故意制造的现象：切入 M5_MODE_BAD_ONCE 时，P4 任务故意调用 M5_BusyDelayMs(3000u) 死占 CPU 约 3 秒，
 *        令 P3 命令任务、P2 OLED 任务、P1 心跳任务与 Idle 全部饥饿；
 *      - 预期结果：GOOD 模式下心跳按 500ms 闪烁、命令即时响应；BAD_ONCE 下约 3 秒内心跳停摆、串口命令延迟响应；
 *      - 自动恢复方式：vM5StressTask 检测到 BAD_ONCE 后先立刻切回 M5_MODE_GOOD，3 秒忙等结束打印恢复提示并调用 vTaskDelay() 自动恢复正常调度。
 *   2. **双堆栈（MSP vs PSP）验证实验**（串口命令 EXP STACK）：
 *      - 在 USART1_IRQHandler 中通过 M5_RecordIsrStackFromISR() 抓拍中断态快照，在任务态通过 M5_PrintStackReport()
 *        现场抓拍任务态快照并并排打印，验证任务态使用 PSP（VECT=0, CTRL bit1=1）而中断态强制使用 MSP（VECT!=0）。
 * - 硬件资源：读取 Cortex-M3 内核寄存器 MSP、PSP、CONTROL 与 SCB->ICSR(VECTACTIVE)，经 usart1 输出报告。
 * - 依赖模块：stm32f10x.h；实现层依赖 usart1.h 与 CMSIS 内核内联函数。
 * - 上下文限制：M5_RecordIsrStackFromISR() 专供 USART1_IRQHandler 中断上下文调用；M5_CaptureStackInfo()
 *   任务与中断均可调用；M5_PrintStackReport() 含阻塞串口发送并短暂屏蔽 USART1_IRQn 拷贝中断快照，仅限任务态调用。
 */

#ifndef __M5_EXP_H
#define __M5_EXP_H

#include "stm32f10x.h"

/**
 * @brief M5 延时铁律对照实验的运行模式开关。
 */
typedef enum {
    M5_MODE_GOOD = 0,    /**< 正常模式：高优 P4 任务调用 vTaskDelay() 主动阻塞让出 CPU，低优任务正常运行。 */
    M5_MODE_BAD_ONCE     /**< 单次忙等反例模式：故意令 P4 任务忙等占满 CPU 约 3 秒制造低优任务饥饿，随后自动切回 GOOD 恢复。 */
} M5_DelayMode_t;

/**
 * @brief Cortex-M3 双堆栈与当前执行态寄存器快照结构体。
 */
typedef struct {
    uint32_t msp;          /**< 主堆栈指针 MSP 当前地址值（系统启动、异常与中断 Handler 模式固定使用）。 */
    uint32_t psp;          /**< 进程堆栈指针 PSP 当前地址值（FreeRTOS 任务态线程模式使用）。 */
    uint32_t control;      /**< CONTROL 特殊功能寄存器值（bit1=SPSEL，线程模式下为 1 表示选择 PSP）。 */
    uint32_t vect_active;  /**< SCB->ICSR.VECTACTIVE 当前激活异常号（0=线程/任务态，非 0=中断/异常 Handler 态，等价于 IPSR）。 */
    uint8_t using_psp;     /**< 当前 CPU 实际生效的堆栈指针：1=PSP（仅当 vect_active==0 且 SPSEL==1），0=MSP。 */
} M5_StackInfo_t;

/**
 * @brief 初始化 M5 实验模块状态（默认进入 M5_MODE_GOOD，清零高优任务循环计数与中断快照有效标志）。
 * @note  前置条件：无；副作用：重置模块静态实验状态。
 *        调用上下文：系统初始化阶段（vTaskStartScheduler() 前）调用一次。
 */
void M5_Init(void);

/**
 * @brief 纯 CPU 空转忙等延时（近似毫秒级，72MHz 下按每毫秒 8000 次 volatile 空循环估算）。
 * @param ms 故意死等占满 CPU 的近似时长，单位 ms。
 * @note  故意制造的现象：执行期间完全不让出 CPU 调度权，在最高优先级 P4 任务中调用会饿死一切低优先级任务，
 *        专门作为 FreeRTOS 禁止在任务中写忙等延时的反面对照。
 *        调用上下文：仅在 M5 实验任务（vM5StressTask）的 BAD_ONCE 分支调用，禁止用于正常业务延时。
 */
void M5_BusyDelayMs(uint32_t ms);

/**
 * @brief 抓拍调用瞬间的 Cortex-M3 双堆栈指针（MSP/PSP）、CONTROL 及当前激活异常号。
 * @param[out] out 输出快照结构体指针（传入 NULL 直接返回，无副作用）。
 * @note  前置条件：无；无阻塞、无临界区操作；可在任务态（线程模式）或中断态（Handler 模式）安全调用。
 */
void M5_CaptureStackInfo(M5_StackInfo_t *out);

/**
 * @brief 设置 M5 延时对照实验的运行模式开关。
 * @param mode 目标模式（M5_MODE_GOOD 或 M5_MODE_BAD_ONCE）。
 * @note  前置条件：已调用 M5_Init()；由 vCmdTask（EXP GOOD/EXP BAD 命令）或 vM5StressTask（自动恢复 GOOD）写入。
 *        调用上下文：任务态调用。
 */
void M5_SetMode(M5_DelayMode_t mode);

/**
 * @brief 读取当前 M5 延时对照实验模式。
 * @return 当前模式枚举值（M5_MODE_GOOD 或 M5_MODE_BAD_ONCE）。
 * @note  无副作用；可在任务态随时查询。
 */
M5_DelayMode_t M5_GetMode(void);

/**
 * @brief 高优实验任务每完成一轮循环时调用，将累计调度轮数加 1。
 * @note  副作用：递增模块静态 volatile 计数器 s_stress_runs；仅由 vM5StressTask 单一写入。
 */
void M5_IncStressRuns(void);

/**
 * @brief 获取高优实验任务（vM5StressTask）累计完成的调度循环次数。
 * @return 累计循环次数（uint32_t）。
 * @note  无副作用；可在任务态查询。
 */
uint32_t M5_GetStressRuns(void);

/**
 * @brief 在 USART1 中断上下文中抓拍并保存最近一次中断态的双堆栈快照（中断安全）。
 * @note  前置条件：仅在 USART1_IRQHandler 中调用（当前在收到 '\n' 时调用）；
 *        副作用：覆写模块静态快照 s_isr_stack 并置 s_isr_stack_valid=1；无阻塞、无串口发送。
 *        与任务态 M5_PrintStackReport() 通过临时开关 USART1_IRQn 互斥保护快照一致性。
 */
void M5_RecordIsrStackFromISR(void);

/**
 * @brief 现场抓拍当前任务态堆栈快照，并经 USART1 并排打印任务态与最近一次中断态的 MSP/PSP 对照报告。
 * @param task_tag 当前任务名称标签字符串（传入 NULL 时默认显示 "TASK"）。
 * @note  前置条件：已初始化 USART1 与 M5 模块；
 *        副作用：拷贝中断快照期间短暂关闭/恢复 USART1_IRQn 防撕裂，随后经 USART1 阻塞打印对照报告。
 *        预期输出：任务态行显示 SP=PSP、VECT=0；USART1_ISR 行显示 SP=MSP、VECT!=0。
 *        调用上下文：仅在任务态（如 vCmdTask 执行 EXP STACK 命令时）调用，严禁在中断中调用。
 */
void M5_PrintStackReport(const char *task_tag);

#endif /* __M5_EXP_H */
