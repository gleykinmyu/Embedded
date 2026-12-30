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

The GCC 14.3 LTO loader showed a reproducible HardFault at the TIM2 read
following WFI when bench_wait was inlined. Keeping it out of line passed
five reset and concurrent I/O cycles. Retest after toolchain or layout
changes. The fault mechanism remains unresolved.
