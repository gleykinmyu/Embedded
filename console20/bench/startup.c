#include "stm32f4xx.h"
#include <string.h>
extern uint32_t stack_top;
extern void boot(void);
extern void SysTick_Handler(void);
extern void OTG_FS_IRQHandler(void);
#ifdef SINGLE_LOADER
extern void USART1_IRQHandler(void);
#endif
extern const uintptr_t vectors[];

static void trap(void) {
    for (;;)
        __NOP();
}
__attribute__((used)) void reset_handler(void) {
    __disable_irq();
    SCB->VTOR = (uintptr_t)vectors;
    __DSB();
    __ISB();
#ifdef BENCH_FLASH
    extern uint32_t first_data, last_data, init_data;
    memcpy(&first_data, &init_data, (uintptr_t)&last_data - (uintptr_t)&first_data);
#endif
    boot();
    trap();
}

enum { UsbVector = 16 + OTG_FS_IRQn, LastVector = 16 + FPU_IRQn };
__attribute__((section(".vectors"), used))
const uintptr_t vectors[LastVector + 1] = {(uintptr_t)&stack_top,
                                           (uintptr_t)reset_handler,
                                           [2 ... 14] = (uintptr_t)trap,
                                           [15] = (uintptr_t)SysTick_Handler,
#ifdef SINGLE_LOADER
                                           [16 ... 15 + USART1_IRQn] = (uintptr_t)trap,
                                           [16 + USART1_IRQn] = (uintptr_t)USART1_IRQHandler,
                                           [17 + USART1_IRQn ... UsbVector - 1] = (uintptr_t)trap,
#else
                                           [16 ... UsbVector - 1] = (uintptr_t)trap,
#endif
                                           [UsbVector] = (uintptr_t)OTG_FS_IRQHandler,
                                           [UsbVector + 1 ... LastVector] = (uintptr_t)trap};
