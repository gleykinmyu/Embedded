#include "bench.h"
#include "stm32f4xx.h"
static volatile uint32_t ticks;
#ifdef CDC_HOST_TEST
void fake_set_ms(uint32_t value) {
    ticks = value;
}
#endif

void SysTick_Handler(void) {
    ++ticks;
}
uint32_t HAL_GetTick(void) {
    return ticks;
}

// SWD reads deltas of the fields. TIM2 runs at 1 MHz even in shallow sleep.
volatile BenchMetrics bench_metrics;

void OTG_FS_IRQHandler(void) {
    ++bench_metrics.usb_irqs;
    stm32f4_cdc_irq();
}
void bench_poll_count(void) {
    ++bench_metrics.polls;
}

#ifdef SINGLE_LOADER
volatile bool uart_wake;
#endif
#if defined(SINGLE_LOADER) && defined(BENCH_MSC)
// Keep WFI isolated. GCC 14.3 LTO inlining reproduced a post-WFI
// HardFault on the F407 composite loader. Root cause remains open.
__attribute__((noinline))
#endif
void bench_wait(void) {
    // An enabled IRQ becoming pending under PRIMASK wakes WFI. Its handler
    // runs on restore. Never clear the notification in the sleep path.
    uint32_t saved = __get_PRIMASK();
    __disable_irq();
#ifdef SINGLE_LOADER
    if (uart_wake) {
        __set_PRIMASK(saved);
        return;
    }
#endif
    if (!stm32f4_cdc_pending()) {
        uint32_t before = TIM2->CNT;
        __DSB();
        __WFI();
        __ISB();
        bench_metrics.sleep_us += TIM2->CNT - before;
    }
    bench_metrics.elapsed_us = TIM2->CNT;
    __set_PRIMASK(saved);
}
bool bench_irq_start(void) {
    SCB->SCR &= ~(SCB_SCR_SLEEPDEEP_Msk | SCB_SCR_SLEEPONEXIT_Msk);
    __set_BASEPRI(0);
    if (SysTick_Config(96000000u / 1000u) != 0U)
        return false;
    NVIC_SetPriority(SysTick_IRQn, 0);
    __enable_irq();
    return true;
}
