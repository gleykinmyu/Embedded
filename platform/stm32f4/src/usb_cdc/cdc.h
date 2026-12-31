#pragma once
#include <stm32f4/usb_cdc.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One foreground owner. Guard all CDC access with stm32f4_cdc_lock outside OTG_FS IRQ.
typedef enum { CDC_READY, CDC_BUSY, CDC_OFFLINE, CDC_ERROR } CdcStatus;
CdcStatus stm32f4_cdc_status(void);
size_t stm32f4_cdc_read(uint8_t* dst, size_t capacity);
size_t stm32f4_cdc_write(const uint8_t* src, size_t length);
uint32_t stm32f4_cdc_epoch(void);
#ifndef USE_USBD_COMPOSITE
bool stm32f4_cdc_has_input(void);
#endif

void stm32f4_cdc_reset(void);
void stm32f4_cdc_suspend(void);
void stm32f4_cdc_resume(void);
void stm32f4_cdc_fail(void);
bool stm32f4_cdc_configure_irq(void);

uint32_t stm32f4_cdc_lock(void);
void stm32f4_cdc_unlock(uint32_t saved);
void stm32f4_cdc_irq_clear(void);
void stm32f4_cdc_irq_enable(void);
void stm32f4_cdc_irq_disable(void);
uint32_t HAL_GetTick(void);
#ifdef __cplusplus
}
#endif
