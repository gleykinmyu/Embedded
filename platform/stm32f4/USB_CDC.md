# STM32F4 USB FS CDC ACM

Use `<stm32f4/usb_cdc.hpp>` and `stm32f4::UsbCdcStream` for new code.
`stm32f4::CdcStream` remains an alias for source compatibility. Rebuild
C++ consumers together with the driver.

[stm32f4::UsbCdcStream](include/stm32f4/usb_cdc.hpp) implements `io::IByteStream`. This driver owns one OTG_FS device, one CDC class and the Cube LL and PCD callbacks. Use one stream object and one foreground owner. No task, console, allocator, DMA or scheduler is required. The integration targets STM32F407 and STM32CubeF4 1.28.3. VBUS sensing is disabled.

## Build

Enable C and C++ before adding Embedded. Supply a target with the device define, HAL configuration, CMSIS and Cube USB Device include paths. For example, if `cube` exports those requirements and provides HAL PCD, PCDEx and LL USB, use the following layout.

```cmake
add_subdirectory(Embedded EXCLUDE_FROM_ALL)
target_link_libraries(stm32f4_usb_cdc PUBLIC cube)
target_sources(stm32f4_usb_cdc PRIVATE
    ${USB}/Core/Src/usbd_core.c
    ${USB}/Core/Src/usbd_ctlreq.c
    ${USB}/Core/Src/usbd_ioreq.c
    ${USB}/Class/CDC/Src/usbd_cdc.c)
target_link_libraries(firmware PRIVATE stm32f4_usb_cdc)
```

Set USB to the Cube STM32_USB_Device_Library directory. Export Core/Inc and Class/CDC/Inc. Enable HAL_PCD_MODULE_ENABLED and use USE_HAL_PCD_REGISTER_CALLBACKS=0. Use the supplied [usbd_conf.h](config/usb_cdc/usbd_conf.h) for all middleware translation units. Exclude duplicate CubeMX USB initialization, class callbacks, USBD_LL functions and allocators. The fixed storage and FIFO layout assume one FS class with bulk EP1, 64-byte packets and interrupt IN EP2.

## Board integration

1. Configure the USB 48 MHz clock, OTG_FS peripheral clock and pins (PA11/PA12 AF10 on the F407 bench). Provide a working HAL tick and delay. Its interrupt must preempt USB and run under BASEPRI 0x80. Keep the USB priority set by the driver and check priority grouping with your RTOS.
2. Define `USBD_DescriptorsTypeDef stm32f4_cdc_descriptors` with C linkage and board-specific identifiers. The [bench descriptors](../../console20/bench/usb_descriptors.c) use demonstration IDs only.
3. Forward OTG_FS_IRQHandler to `stm32f4_cdc_irq()`. Call `stm32f4_cdc_start()` once in thread mode with interrupts enabled. False means priority masking could not be verified. Leave USB disabled in that case. Cube failures latch IoError and request foreground recovery.
4. Run a bounded foreground step regularly. For event-driven use, consume `stm32f4_cdc_take_notification()`, keep stepping during recovery and reschedule unfinished work. Notifications coalesce. Check `stm32f4_cdc_pending()` with interrupts masked before WFI as in the [bench](../../console20/bench/irq.c). The application owns wakeups and sleep policy.

```cpp
#include <stm32f4/usb_cdc.hpp>

extern "C" void OTG_FS_IRQHandler() { stm32f4_cdc_irq(); }

void step(stm32f4::UsbCdcStream& usb) {
    if (stm32f4_cdc_service())
        return; // Call again on subsequent ticks during the 300 ms detach.
    if (usb.updateSession())
        resetProtocol(); // Application discards partial input and unsent output.
    io::IByteStream& link = usb;
    auto state = usb.readiness();
    if (state.readable || (state.writable && haveOutput()))
        transferBounded(link); // Application consumes the transferred prefix.
}
```

The host must assert DTR. A reset, suspend or DTR transition invalidates the session. Bind only between protocol steps. A stale stream returns NotOpen until rebound. Readiness is a snapshot. RX remains usable while TX is busy. The driver keeps one packet per direction, rearms OUT after consumption and copies accepted output before returning. A write larger than 64 bytes can return WouldBlock with 64 bytes accepted. Always advance by the returned count, including on errors. Empty reads and writes succeed. `sync()` reports WouldBlock until IN completes and cannot confirm consumption by the host application.

## Verification

Build the root project with EMBEDDED_HOST_TESTS=ON and run `ctest --test-dir build -R stm32_usb_cdc` for the [driver test](tests/usb_cdc.cpp). The standalone console20 tests also exercise IRQ scheduling and early completion. See the [F407 build and bench procedure](../../console20/bench/README.md) for hardware verification.
