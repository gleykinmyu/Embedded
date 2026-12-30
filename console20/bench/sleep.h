#pragma once
#include "stm32f4xx.h"

// STM32F405/407 ES0182 2.2.5. Debug sleep can execute unintended
// instructions on wake with Flash wait states and prefetch disabled.
// Keep all three NOPs adjacent regardless of inlining and alignment.
static inline void bench_wfi(void) {
#ifdef CDC_HOST_TEST
    __WFI();
#else
    __asm volatile("wfi\n\tnop\n\tnop\n\tnop" ::: "memory");
#endif
}
