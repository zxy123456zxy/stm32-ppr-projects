#ifndef __M5_EXP_H
#define __M5_EXP_H

#include "stm32f10x.h"

/* 延时铁律对照实验模式 */
typedef enum {
    M5_MODE_GOOD = 0,    /* 正常模式：高优任务使用vTaskDelay()阻塞让出CPU */
    M5_MODE_BAD_ONCE     /* 单次忙等模式：高优任务忙等占满CPU约3秒，随后自动切回GOOD */
} M5_DelayMode_t;

/* Cortex-M3双堆栈快照：记录抓拍瞬间的MSP/PSP、控制寄存器、异常号及当前生效栈指针 */
typedef struct {
    uint32_t msp;          /* 主堆栈指针MSP当前值(中断与异常固定使用) */
    uint32_t psp;          /* 进程堆栈指针PSP当前值(FreeRTOS任务态使用) */
    uint32_t control;      /* CONTROL寄存器值(bit1为1表示线程模式选择PSP) */
    uint32_t vect_active;  /* 当前激活异常号(0=线程/任务态，非0=中断/异常态，与IPSR等价) */
    uint8_t using_psp;     /* 当前实际生效的堆栈：1=PSP，0=MSP */
} M5_StackInfo_t;

/*
 * 功能：初始化M5实验模块状态(默认进入GOOD模式，清零运行计数与中断快照标志)
 * 参数：无
 * 返回：无
 */
void M5_Init(void);

/*
 * 功能：纯CPU空转忙等延时(近似毫秒级)，执行期间不会触发任务切换，用于与vTaskDelay()做反面对照
 * 参数：ms - 要死等占满CPU的近似毫秒数
 * 返回：无
 */
void M5_BusyDelayMs(uint32_t ms);

/*
 * 功能：抓拍调用瞬间的Cortex-M3双堆栈与运行态寄存器(MSP、PSP、CONTROL、VECTACTIVE)
 * 参数：out - 输出快照结构体指针(传入NULL则直接返回)
 * 返回：无
 */
void M5_CaptureStackInfo(M5_StackInfo_t *out);

/*
 * 功能：设置高优实验任务的延时模式(GOOD或BAD_ONCE)
 * 参数：mode - 目标实验模式(M5_DelayMode_t)
 * 返回：无
 */
void M5_SetMode(M5_DelayMode_t mode);

/*
 * 功能：获取当前延时实验模式
 * 参数：无
 * 返回：当前模式枚举值(M5_DelayMode_t)
 */
M5_DelayMode_t M5_GetMode(void);

/*
 * 功能：高优实验任务每完成一轮调度循环时调用，将运行轮数加1
 * 参数：无
 * 返回：无
 */
void M5_IncStressRuns(void);

/*
 * 功能：获取高优实验任务累计完成的调度循环次数
 * 参数：无
 * 返回：累计循环次数(uint32_t)
 */
uint32_t M5_GetStressRuns(void);

/*
 * 功能：在USART1中断服务函数中调用，抓拍并保存最近一次中断上下文的堆栈快照(中断安全)
 * 参数：无
 * 返回：无
 */
void M5_RecordIsrStackFromISR(void);

/*
 * 功能：现场抓拍当前任务态堆栈快照，并通过USART1并排打印任务态与最近一次中断态的MSP/PSP对照报告
 * 参数：task_tag - 当前任务名称标签(传入NULL则默认显示"TASK")
 * 返回：无
 */
void M5_PrintStackReport(const char *task_tag);

#endif /* __M5_EXP_H */
