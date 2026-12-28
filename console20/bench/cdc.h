#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// One foreground owner. Guard all CDC access with usb_lock outside OTG_FS IRQ.
typedef enum { CDC_READY, CDC_BUSY, CDC_OFFLINE, CDC_ERROR } CdcStatus;
CdcStatus cdc_status(void);
size_t cdc_read(uint8_t* dst, size_t capacity);
size_t cdc_write(const uint8_t* src, size_t length);
uint32_t cdc_epoch(void);
bool cdc_has_input(void);

void cdc_reset(void);
void cdc_suspend(void);
void cdc_resume(void);
void cdc_fail(void);
void usb_start(void);
void usb_handle_irq(void);
bool usb_service(void);
uint32_t usb_lock(void);
void usb_unlock(uint32_t saved);
void usb_irq_clear(void);
void usb_irq_enable(void);
void usb_irq_disable(void);
typedef struct {
    uint32_t elapsed_us, sleep_us, usb_irqs, polls;
} BenchMetrics;
extern volatile BenchMetrics bench_metrics;
bool bench_irq_start(void);
void bench_wait(void);
void bench_poll_count(void);
void usb_notify(void);
bool usb_take_notification(void);
uint32_t HAL_GetTick(void);
void run(void);

#ifdef __cplusplus
}
#endif
