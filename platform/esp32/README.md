# ESP-IDF USB Serial/JTAG stream

Use `<esp32/usb_cdc.hpp>` and `esp32::UsbCdcStream` for new code.
`esp32::UsbSerialJtagStream` remains an alias for source compatibility. Rebuild
C++ consumers together with the driver.

Add `platform/esp32/include` and `io20/include` to a C++20 target with
`esp_driver_usb_serial_jtag`. The target must have a hardware USB Serial/JTAG
controller. This is independent of TinyUSB and STM32Cube CDC.

Install the driver once on the owning task, for example with a 512-byte
TX ring and a 1024-byte RX ring. Keep it installed throughout polling.
If the ESP-IDF secondary console shares the port, switch it to
`usb_serial_jtag_vfs_use_driver()` after installation. Prefer dedicated
binary traffic. Do not read the same port from the console.

Include `<esp32/usb_cdc.hpp>` and pass an `esp32::UsbCdcStream` to `boot::CompactChannel` with its
own owner ID. Poll all channels of one manager from the same task.
Reads and writes never wait. Consume the reported prefix even on
`WouldBlock`. Writes enqueue up to 64 bytes per operation. Poll `sync()`
before rebooting. A disconnected host may never drain the TX ring,
so bound the handoff wait as in `CompactChannel::handoffExpired`.

The controller does not expose the STM32 CDC open/close epoch through
this adapter. Use protocol timeouts to discard incomplete frames and
expire abandoned transfers. Host port numbers may change after reset.
