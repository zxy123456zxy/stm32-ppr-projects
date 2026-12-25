/**
 * @file    m5_exp.c
 * @brief   M5 里程碑 FreeRTOS 延时铁律对照与 Cortex-M3 双堆栈（MSP/PSP）验证实验实现。
 * @details
 * - 模块职责：实现 M5 实验状态管理、反例忙等延时 M5_BusyDelayMs()、Cortex-M3 内核寄存器抓拍
 *   M5_CaptureStackInfo()、中断态抓拍 M5_RecordIsrStackFromISR() 与串口对照报告打印。
 * - 硬件资源：访问 Cortex-M3 核心寄存器（MSP/PSP/CONTROL）与 SCB->ICSR(VECTACTIVE)，经 USART1 输出文本。
 * - 依赖模块：m5_exp.h、usart1.h、stddef.h、CMSIS Cortex-M3 内联接口与 NVIC 驱动。
 * - 并发与上下文：
 *   - s_delay_mode 由 vCmdTask（EXP GOOD/EXP BAD）与 vM5StressTask（进入忙等前自动切回 GOOD）读写；
 *   - s_stress_runs 由 vM5StressTask 单一递增、vCmdTask 只读打印；
 *   - s_isr_stack 与 s_isr_stack_valid 由 USART1_IRQHandler 写入，任务态 M5_PrintStackReport()
 *     在临时屏蔽 USART1_IRQn 的临界区内原子拷贝，防止多字节结构体读取过程中被中断撕裂。
 */

#include "m5_exp.h"
#include "usart1.h"
#include <stddef.h>

/* 72MHz 主频下每毫秒约需的 volatile 空循环次数（单位：次/ms，约 9 周期/次，8000 次约 1ms）。 */
#define M5_BUSY_LOOPS_PER_MS  8000u

/* 延时对照实验模式开关（M5_MODE_GOOD / M5_MODE_BAD_ONCE）；M5_Init 置 GOOD，
 * vCmdTask 响应 EXP GOOD/BAD 写入，vM5StressTask 消费 BAD_ONCE 时立即切回 GOOD 实现单次自动恢复。 */
static volatile M5_DelayMode_t s_delay_mode = M5_MODE_GOOD;
/* 高优实验任务（vM5StressTask）累计调度循环次数；M5_Init 清零，vM5StressTask 每轮递增，报告接口只读。 */
static volatile uint32_t s_stress_runs = 0u;
/* 最近一次在 USART1_IRQHandler 中抓拍的 Handler 态双堆栈快照；ISR 写，任务态关 USART1_IRQn 保护后拷贝。 */
static M5_StackInfo_t s_isr_stack;
/* 中断快照有效标志（0=尚未捕获过中断快照，1=s_isr_stack 有效）；M5_Init 清 0，ISR 抓拍后置 1，关中断下读取。 */
static volatile uint8_t s_isr_stack_valid = 0u;

/**
 * @brief 将 32 位无符号整数格式化为固定 8 位十六进制 "0xXXXXXXXX" 并经 USART1 发送。
 * @param val 待输出的 32 位寄存器或地址值。
 * @note  不引入 printf/snprintf，避免占用大任务栈，便于 128~256 word 小栈任务安全输出地址。
 */
static void m5_send_hex32(uint32_t val)
{
    /* 十六进制大写查找表（只读常量，覆盖半字节值 0x0~0xF）。 */
    static const char hex_digits[] = "0123456789ABCDEF";
    /* 固定 10 字符十六进制输出缓冲（11 字节含 '\0'，格式 "0xXXXXXXXX"）。 */
    char buf[11];
    int i;

    buf[0] = '0';
    buf[1] = 'x';
    for (i = 0; i < 8; i++) {
        buf[2 + i] = hex_digits[(val >> (28 - i * 4)) & 0x0Fu];
    }
    buf[10] = '\0';

    USART1_SendString(buf);
}

/**
 * @brief 按统一对齐格式打印单条双堆栈快照（SP/MSP/PSP/CTRL/VECT），便于任务态与中断态上下对照。
 * @param label 上下文标签（如任务名 "CmdTask" 或 "USART1_ISR"）。
 * @param info  指向待打印快照结构体的只读指针。
 */
static void m5_print_one_snapshot(const char *label, const M5_StackInfo_t *info)
{
    USART1_SendString("  [");
    USART1_SendString(label);
    USART1_SendString("] SP=");
    USART1_SendString(info->using_psp ? "PSP" : "MSP");
    USART1_SendString("  MSP=");
    m5_send_hex32(info->msp);
    USART1_SendString("  PSP=");
    m5_send_hex32(info->psp);
    USART1_SendString("  CTRL=");
    m5_send_hex32(info->control);
    USART1_SendString("  VECT=");
    USART1_SendUint32(info->vect_active);
    USART1_SendString("\r\n");
}

void M5_Init(void)
{
    s_delay_mode = M5_MODE_GOOD;
    s_stress_runs = 0u;
    s_isr_stack_valid = 0u;
}

/*
 * 故意制造的现象：在最高优先级 P4 任务（vM5StressTask）切入 M5_MODE_BAD_ONCE 时调用本函数约 3000ms，
 * 通过纯 CPU 空转死等拒绝让出调度权，使所有低优先级任务（Cmd/OLED/Heartbeat/Idle）完全饥饿，
 * 用以直观反证 FreeRTOS 任务内必须使用 vTaskDelay() 等阻塞延时而非空循环忙等。
 */
void M5_BusyDelayMs(uint32_t ms)
{
    /* 单毫秒内层空转倒计数（单位：循环次数），初值 M5_BUSY_LOOPS_PER_MS(8000)，volatile 防编译器优化消除。 */
    volatile uint32_t inner;

    while (ms > 0u) {
        for (inner = M5_BUSY_LOOPS_PER_MS; inner > 0u; inner--) {
            /* 原地空转消耗 CPU，故意不触发阻塞或任务切换。 */
        }
        ms--;
    }
}

/*
 * 实现流程：瞬时读取 Cortex-M3 的 MSP、PSP、CONTROL 与 SCB->ICSR.VECTACTIVE →
 * 写入快照结构体 → 按 Cortex-M3 硬件规则判定当前实际生效栈（仅线程模式且 CONTROL.SPSEL=1 用 PSP，否则一律用 MSP）。
 */
void M5_CaptureStackInfo(M5_StackInfo_t *out)
{
    /* 当前主堆栈指针寄存器 MSP 快照值。 */
    uint32_t msp;
    /* 当前进程堆栈指针寄存器 PSP 快照值。 */
    uint32_t psp;
    /* 当前 CONTROL 寄存器快照值（bit1 为 SPSEL）。 */
    uint32_t control;
    /* 当前 SCB->ICSR.VECTACTIVE 异常号（0=线程/任务态，非 0=异常/中断 Handler 态）。 */
    uint32_t vect_active;

    if (out == NULL) {
        return;
    }

    msp = __get_MSP();
    psp = __get_PSP();
    control = __get_CONTROL();
    vect_active = (SCB->ICSR & SCB_ICSR_VECTACTIVE_Msk);

    out->msp = msp;
    out->psp = psp;
    out->control = control;
    out->vect_active = vect_active;

    /* Cortex-M3 架构规则：仅线程模式（vect_active==0）且 CONTROL.SPSEL(bit1)==1 时使用 PSP；
     * 一旦进入任意异常/中断 Handler 模式（vect_active!=0），硬件无条件切换为 MSP。 */
    if (vect_active == 0u && (control & 0x02u) != 0u) {
        out->using_psp = 1u;
    } else {
        out->using_psp = 0u;
    }
}

void M5_SetMode(M5_DelayMode_t mode)
{
    s_delay_mode = mode;
}

M5_DelayMode_t M5_GetMode(void)
{
    return s_delay_mode;
}

void M5_IncStressRuns(void)
{
    s_stress_runs++;
}

uint32_t M5_GetStressRuns(void)
{
    return s_stress_runs;
}

void M5_RecordIsrStackFromISR(void)
{
    M5_CaptureStackInfo(&s_isr_stack);
    s_isr_stack_valid = 1u;
}

/*
 * 实现流程（输入：当前任务名标签 → 输出：经 USART1 打印的任务态 vs 中断态双堆栈对照报告）：
 * 1. 在当前任务态调用 M5_CaptureStackInfo() 抓拍 task_info；
 * 2. 短暂屏蔽 USART1_IRQn 进入临界区，安全拷贝 s_isr_stack_valid 与 s_isr_stack 至本地副本；
 * 3. 打印实验运行轮数、当前模式以及上下对齐的两条快照（任务态预期 SP=PSP/VECT=0，中断态预期 SP=MSP/VECT!=0）。
 */
void M5_PrintStackReport(const char *task_tag)
{
    /* 当前任务态线程模式下现场抓拍的双堆栈快照。 */
    M5_StackInfo_t task_info;
    /* 从共享静态区 s_isr_stack 关中断原子拷贝得到的最近一次中断态快照本地副本。 */
    M5_StackInfo_t isr_copy;
    /* 临界区内读出的中断快照有效标志副本（1=已捕获有效中断快照，0=尚未捕获）。 */
    uint8_t has_isr;
    /* 打印任务行使用的标签字符串，入参为 NULL 时回退为默认 "TASK"。 */
    const char *tag = (task_tag != NULL) ? task_tag : "TASK";

    /* 1. 先在当前任务态（线程模式）抓拍一次双堆栈与 CONTROL/VECTACTIVE 快照。 */
    M5_CaptureStackInfo(&task_info);

    /* 2. 临界区：短暂屏蔽 USART1_IRQn，保护多字结构体 s_isr_stack 拷贝，避免与中断写入交错撕裂。 */
    NVIC_DisableIRQ(USART1_IRQn);
    has_isr = s_isr_stack_valid;
    if (has_isr != 0u) {
        isr_copy = s_isr_stack;
    }
    NVIC_EnableIRQ(USART1_IRQn);

    USART1_SendString("M5 STACK REPORT (runs=");
    USART1_SendUint32(s_stress_runs);
    USART1_SendString(", mode=");
    USART1_SendString((s_delay_mode == M5_MODE_GOOD) ? "GOOD" : "BAD_ONCE");
    USART1_SendString("):\r\n");

    m5_print_one_snapshot(tag, &task_info);
    if (has_isr != 0u) {
        m5_print_one_snapshot("USART1_ISR", &isr_copy);
    } else {
        USART1_SendString("  [USART1_ISR] (no ISR snapshot yet)\r\n");
    }
}
