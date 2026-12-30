# STM32F4 USB FS composite device

Link one USB target per firmware. Choose stm32f4_usb_composite for CDC ACM
and MSC or stm32f4_usb_cdc for CDC alone. Supply the board clock (48 MHz
USB), PA11/PA12, IRQ dispatch, descriptors, Cube HAL and device sources.
Compile Cube core, CDC, MSC and CompositeBuilder with the same public
definitions as the driver. See console20/bench/build.ps1 for CubeF4 1.28.3.

Initialize an io::block::IBlockDevice with 512-byte sectors before calling
stm32f4::UsbComposite::start() once. Keep the disk, composite instance and
optional gate context alive throughout USB operation. Use UsbCdcStream
as io::IByteStream and service USB recovery as in the CDC example.

One LUN is exposed. Block transfers and the write gate run synchronously
in the USB IRQ. Only use bounded IRQ-safe backends with exclusive ownership.
A blocking SD driver waiting for interrupts requires a deferred adapter.
After a successful host eject, check event() in foreground and sync the disk
before consuming it. Discarded indicates a closed gate at eject. Neither
event permits further transfers until restart. Unplugging is not ejecting.

## F407 examples

- Run console20/bench/build.ps1 -Msc for the RAM console and ReadOnlyFat.
  Read README.TXT from EMBEDDED while requesting info over CDC.
- Add -Flash -Single Loader and provide the test key and ECC dependency
  for the SingleSlot example. ExchangeDisk uses sector 11 as scratch and
  reserves a 768 KiB application region. Never use this layout on a board
  with data in the scratch area. See console20/bench/single/composite_test.py.

## Sleep during SWD debugging

See [ST ES0182, section 2.2.5](https://www.st.com/resource/en/errata_sheet/dm00037591.pdf#page=10).
With debug sleep or stop enabled, disabled prefetch, nonzero Flash wait
states and a word-aligned WFI/WFE, wakeup may execute unintended instructions.
The bench uses [bench_wfi](../../console20/bench/sleep.h) for both the idle
loop and startup error paths. Keep the three NOPs in the same assembly
statement. The Flash build checks the linked instructions and binary bytes.
Apply this workaround in application sleep code when integrating the driver.

On F407 with GCC 14.3 LTO the original WFI was at 0x08005EA4. With
FLASH_ACR=3 and DBGMCU_CR=7 the fault frame showed PC=0x08005EAC,
CFSR=0x8200 and BFAR=0x41C10824. The TIM2 counter load used a corrupted
base register. The same image with DBGMCU_CR=0 resumed normally.
The fixed image retains the WFI address and works with DBGMCU_CR=7.

For an extended Windows test, pass --seconds 600 to composite_test.py
with a freshly enumerated F407UPDATE volume. The test writes test data,
compares uncached 4 KiB reads while validating CDC replies, and copies
the package at the end. Eject separately to request installation.

### F407 regression run

GCC 14.3, LTO enabled, 33,536-byte SingleSlot composite loader,
DBGMCU_CR=7. The 600-second read phase used 128,483 uncached reads of
4 KiB each. CDC validated 1,841,756 replies during file operations
(maximum observed host round trip 14.02 ms). A concurrent five-minute
USART1 run validated 113,260 Compact status replies. At the final SWD
sample CFSR and HFSR were zero. Disk eject installed the test application.

Ten further resets with debug sleep enabled passed the disk and CDC test
with --seconds 2 per reset. Eject during an active CDC installation left
ownership with CDC and the installation completed.
