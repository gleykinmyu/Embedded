#include "cdc.h"
#include "stm32f4xx.h"

// Only the USB interrupt and the foreground access Cube and CDC slots.
// Keep the higher priority millisecond clock running during Cube operations.
// Use the top priority bit. On the bench only bits 7:5 read back, even
// though the device header declares four bits. A raw 0x10 would unmask USB.
enum { UsbMask = 0x80U, UsbPriority = UsbMask >> (8 - __NVIC_PRIO_BITS) };
uint32_t stm32f4_cdc_lock(void) {
    uint32_t saved = __get_BASEPRI();
    __set_BASEPRI_MAX(UsbMask);
    __DSB();
    __ISB();
    return saved;
}
void stm32f4_cdc_unlock(uint32_t saved) {
    __DMB();
    __set_BASEPRI(saved);
    __ISB();
}

// The latch coalesces notifications. The slot state is the source of truth.
static volatile bool notified;

bool stm32f4_cdc_pending(void) {
    return notified;
}
void stm32f4_cdc_notify(void) {
    notified = true;
}
bool stm32f4_cdc_take_notification(void) {
    uint32_t saved = stm32f4_cdc_lock();
    bool wake = notified;
    notified = false;
    stm32f4_cdc_unlock(saved);
    return wake;
}

void stm32f4_cdc_irq_disable(void) {
    NVIC_DisableIRQ(OTG_FS_IRQn);
    __DSB();
    __ISB();
}
void stm32f4_cdc_irq_clear(void) {
    NVIC_ClearPendingIRQ(OTG_FS_IRQn);
}
void stm32f4_cdc_irq_enable(void) {
    NVIC_EnableIRQ(OTG_FS_IRQn);
}

bool stm32f4_cdc_configure_irq(void) {
    stm32f4_cdc_irq_disable();
    NVIC_SetPriority(OTG_FS_IRQn, UsbPriority);
    const uint32_t saved = stm32f4_cdc_lock();
    const bool masked = __get_BASEPRI() == UsbMask && NVIC_GetPriority(OTG_FS_IRQn) == UsbPriority;
    stm32f4_cdc_unlock(saved);
    return masked;
}
