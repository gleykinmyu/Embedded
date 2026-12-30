#pragma once

// Drop-in WFI for Cortex-M4. The caller owns sleep mode, barriers and IRQ masking.
// STM32F405/407 ES0182 2.2.5. Debug sleep can execute unintended
// instructions on wake with Flash wait states and prefetch disabled.
// Keep all three NOPs adjacent regardless of inlining and alignment.
static inline void stm32f4_wfi(void) {
#ifdef STM32F4_TEST_WFI
    STM32F4_TEST_WFI();
#else
    __asm volatile("wfi\n\tnop\n\tnop\n\tnop" ::: "memory");
#endif
}
