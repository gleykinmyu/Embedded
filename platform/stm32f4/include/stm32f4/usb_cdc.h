#pragma once
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
// Configure clocks, pins and a running HAL tick first. Call once in thread mode.
// False means unsafe IRQ masking. Cube failures are handled by service.
bool stm32f4_cdc_start(void);
// Forward OTG_FS_IRQHandler here. No other USB stack may own OTG_FS.
void stm32f4_cdc_irq(void);
// Composite also requires service on every USB notification, even without CDC traffic.
// Keep calling in thread mode while recovery is in progress (true).
bool stm32f4_cdc_service(void);
#ifdef USE_USBD_COMPOSITE
// Foreground queries. Only an outstanding storage request needs tick service.
// Session changes must still be processed before consuming input or output.
bool stm32f4_msc_inflight(void);
bool stm32f4_cdc_has_input(void);
#endif
bool stm32f4_cdc_take_notification(void);
bool stm32f4_cdc_pending(void);
void stm32f4_cdc_notify(void);
#ifdef __cplusplus
}
#endif
