#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t CNT;
} TestTimer;
typedef struct {
    uint32_t SCR;
} TestCore;
extern TestTimer timer;
extern TestCore core;
extern uint32_t primask, basepri, enabled, clears, priority_bits, usb_priority;
void fake_wfi(void);
void fake_restore(uint32_t);
void fake_dispatch(void);
void OTG_FS_IRQHandler(void);
void SysTick_Handler(void);
void fake_set_ms(uint32_t);
#ifdef __cplusplus
}
#endif
#define __NVIC_PRIO_BITS 4
#define TIM2 (&timer)
#define SCB (&core)
#define SCB_SCR_SLEEPDEEP_Msk 4u
#define SCB_SCR_SLEEPONEXIT_Msk 2u
#define __get_BASEPRI() basepri
#define __set_BASEPRI(v) (basepri = (v) & priority_bits)
#define __set_BASEPRI_MAX(v)                                                                       \
    do {                                                                                           \
        const uint32_t next = (v) & priority_bits;                                                 \
        if (next && (!basepri || basepri > next))                                                  \
            basepri = next;                                                                        \
    } while (0)
#define __get_PRIMASK() primask
#define __set_PRIMASK(v) fake_restore(v)
#define __disable_irq() (primask = 1)
#define __enable_irq() (primask = 0)
#define __DMB() ((void)0)
#define __DSB() ((void)0)
#define __ISB() ((void)0)
#define STM32F4_TEST_WFI() fake_wfi()
#define NVIC_DisableIRQ(n) (enabled = 0)
#define NVIC_EnableIRQ(n) (enabled = 1)
#define NVIC_ClearPendingIRQ(n) (++clears)
#define OTG_FS_IRQn 67
#define SysTick_IRQn (-1)
#define NVIC_SetPriority(n, p)                                                                     \
    do {                                                                                           \
        if ((n) == OTG_FS_IRQn)                                                                    \
            usb_priority = ((p) << 4) & priority_bits;                                             \
    } while (0)
#define NVIC_GetPriority(n) (usb_priority >> 4)
#define SysTick_Config(n) 0u
