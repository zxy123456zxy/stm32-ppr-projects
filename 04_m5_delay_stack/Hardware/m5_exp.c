#include "m5_exp.h"
#include "usart1.h"
#include <stddef.h>

/* 72MHz下volatile空循环1次约9个时钟周期，8000次约等于1ms */
#define M5_BUSY_LOOPS_PER_MS  8000u

/* 实验模式、高优任务运行轮数、以及最近一次在USART1中断里拍下的堆栈快照 */
static volatile M5_DelayMode_t s_delay_mode = M5_MODE_GOOD;
static volatile uint32_t s_stress_runs = 0u;
static M5_StackInfo_t s_isr_stack;
static volatile uint8_t s_isr_stack_valid = 0u;

/* 将32位无符号整数按"0xXXXXXXXX"格式通过串口输出，避免引入printf占用大栈 */
static void m5_send_hex32(uint32_t val)
{
    static const char hex_digits[] = "0123456789ABCDEF";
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

/* 打印单条堆栈快照行，便于任务态与中断态上下直接对比 */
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

void M5_BusyDelayMs(uint32_t ms)
{
    volatile uint32_t inner;

    while (ms > 0u) {
        for (inner = M5_BUSY_LOOPS_PER_MS; inner > 0u; inner--) {
            /* 原地空转消耗CPU，故意不让出调度权 */
        }
        ms--;
    }
}

void M5_CaptureStackInfo(M5_StackInfo_t *out)
{
    uint32_t msp;
    uint32_t psp;
    uint32_t control;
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

    /* 仅当处于线程模式(vect_active==0)且CONTROL.SPSEL(bit1)==1时，CPU才使用PSP */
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

void M5_PrintStackReport(const char *task_tag)
{
    M5_StackInfo_t task_info;
    M5_StackInfo_t isr_copy;
    uint8_t has_isr;
    const char *tag = (task_tag != NULL) ? task_tag : "TASK";

    /* 1.先在当前任务态抓拍一次 */
    M5_CaptureStackInfo(&task_info);

    /* 2.短暂屏蔽USART1中断，安全拷贝最近一次中断态快照，防拷贝到一半被改写 */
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
