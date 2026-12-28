#pragma once
#include <stm32f4/usb_cdc.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t elapsed_us, sleep_us, usb_irqs, polls;
} BenchMetrics;
extern volatile BenchMetrics bench_metrics;
bool bench_irq_start(void);
void bench_wait(void);
void bench_poll_count(void);
uint32_t HAL_GetTick(void);
void run(void);

#ifdef __cplusplus
}
#endif
