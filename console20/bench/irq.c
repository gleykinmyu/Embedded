#include "cdc.h"
#include "stm32f4xx.h"

// Only the USB interrupt and the foreground access Cube and CDC slots.
// Keep the higher priority millisecond clock running during Cube operations.
// Use the top priority bit. On the bench only bits 7:5 read back, even
// though the device header declares four bits. A raw 0x10 would unmask USB.
enum { UsbMask = 0x80U, UsbPriority = UsbMask >> (8 - __NVIC_PRIO_BITS) };
uint32_t usb_lock(void) {
    uint32_t saved = __get_BASEPRI();
    __set_BASEPRI_MAX(UsbMask);
    __DSB();
    __ISB();
    return saved;
}
void usb_unlock(uint32_t saved) {
    __DMB();
    __set_BASEPRI(saved);
    __ISB();
}

// The latch coalesces notifications. The slot state is the source of truth.
static volatile bool notified;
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

void usb_notify(void) {
    notified = true;
}
bool usb_take_notification(void) {
    uint32_t saved = usb_lock();
    bool wake = notified;
    notified = false;
    usb_unlock(saved);
    return wake;
}

// SWD reads deltas of the fields. TIM2 runs at 1 MHz even in shallow sleep.
volatile BenchMetrics bench_metrics;

void OTG_FS_IRQHandler(void) {
    ++bench_metrics.usb_irqs;
    usb_handle_irq();
    usb_notify();
}
void bench_poll_count(void) {
    ++bench_metrics.polls;
}

void bench_wait(void) {
    // An enabled IRQ becoming pending under PRIMASK wakes WFI. Its handler
    // runs on restore. Never clear the notification in the sleep path.
    uint32_t saved = __get_PRIMASK();
    __disable_irq();
    if (!notified) {
        uint32_t before = TIM2->CNT;
        __DSB();
        __WFI();
        __ISB();
        bench_metrics.sleep_us += TIM2->CNT - before;
    }
    bench_metrics.elapsed_us = TIM2->CNT;
    __set_PRIMASK(saved);
}
void usb_irq_disable(void) {
    NVIC_DisableIRQ(OTG_FS_IRQn);
    __DSB();
    __ISB();
}
void usb_irq_clear(void) {
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);
}
void usb_irq_enable(void) {
    NVIC_EnableIRQ(OTG_FS_IRQn);
}
bool bench_irq_start(void) {
    usb_irq_disable();
    SCB->SCR &= ~(SCB_SCR_SLEEPDEEP_Msk | SCB_SCR_SLEEPONEXIT_Msk);
    __set_BASEPRI(0);
    NVIC_SetPriority(OTG_FS_IRQn, UsbPriority);
    const uint32_t saved = usb_lock();
    const bool masked = __get_BASEPRI() == UsbMask && NVIC_GetPriority(OTG_FS_IRQn) == UsbPriority;
    usb_unlock(saved);
    if (!masked || SysTick_Config(96000000u / 1000u) != 0U)
        return false;
    NVIC_SetPriority(SysTick_IRQn, 0);
    __enable_irq();
    return true;
}
