#include "bench.h"
#include <stm32f4/sleep.h>
#include "stm32f4xx_hal.h"
#include <string.h>
extern bool clock_start(void);
extern uint32_t first_bss, last_bss;

__attribute__((used)) void boot(void) {
    memset(&first_bss, 0, (uintptr_t)&last_bss - (uintptr_t)&first_bss);
    // Fail closed: USB must never start with an invalid clock or ineffective IRQ mask.
    if (!clock_start() || !bench_irq_start()) {
        for (;;)
            stm32f4_wfi();
    }
    // PA11/PA12 AF10, preserve SWD pins.
    __HAL_RCC_GPIOA_CLK_ENABLE();
    __HAL_RCC_USB_OTG_FS_CLK_ENABLE();
    GPIOA->AFR[1] = (GPIOA->AFR[1] & ~0xff000u) | 0xaa000u;
    GPIOA->OSPEEDR |= 15 << 22;
    GPIOA->MODER = (GPIOA->MODER & ~(15u << 22)) | (10u << 22);
#ifndef BENCH_MSC
    if (!stm32f4_cdc_start()) {
        for (;;)
            stm32f4_wfi();
    }
#endif
    run();
}
#ifndef BENCH_FLASH
__attribute__((naked, section(".boot"))) void start(void) {
    __asm volatile("cpsid i\nldr sp,=0x20020000\nb reset_handler");
}
#endif
