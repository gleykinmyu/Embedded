# ESP32-S3 CDC and MSC

This optional ESP-IDF 5.5 adapter uses the internal OTG PHY and upstream
TinyUSB 0.18.0. Select it at boot in place of the USB Serial/JTAG console
and driver. Preserve an independent recovery path. Tested at full speed.

## Integration

* Stage `tinyusb` as an ESP-IDF component. Copy upstream TinyUSB's `src`
  and LICENSE alongside its CMakeLists.txt. Disable the secondary
  USB Serial/JTAG console with `CONFIG_ESP_CONSOLE_SECONDARY_NONE=y`.
* Add `src/usb_disk.cpp` to the application, require the component and
  expose the include directories of io20, misc20, time20 and platform/esp32.
* Initialize a persistent `io::block::IBlockDevice` in ReadOnly state.
  It must serve immediate 512-byte reads without waiting on the USB task.
  Supply persistent ASCII strings and your VID/PID to `esp32::startUsbDisk`
  once, from a pinned task. Select a unique serial. On startup failure use
  another transport until reboot. One instance, no live driver switching.
* Use `esp32::TinyUsbCdcStream` from one application task. It accepts
  up to 64 bytes per write and signals WouldBlock while IN is in flight.
  Honor partial results. Poll sync and bound the wait before reset.
  terminalReady reports DTR. It is optional for binary transfers.
* TinyUSB configuration uses a 512-byte MSC buffer. Read10 supports
  subranges of one sector. LUN 0 rejects writes and supports eject.
* Optionally pass a second ready block device with immediate 512-byte
  reads and writes. Supply a discard callback for volatile media. A new
  mount discards dirty, unejected sessions. Only SCSI eject completion
  freezes a written volume for import. See [Boot20 files](../../boot20/FILE_UPDATE.md).
  On failure remount only after resetting the frozen buffer.

## Snapshot helpers

`io::block::ReadOnlyFat` in io20 is independent of the USB driver.
It synthesizes a FAT16 superfloppy with two FATs, 8192 sectors and at
most 15 nonempty files. Use trusted, unique padded DOS 8.3 names and,
optionally, one ASCII long-name entry of at most 13 characters per file.
Keep all source spans valid and immutable until the device stops.
Unused sectors and file tails return zeros. No full disk buffer is allocated.

`esp32::runningImage()` maps the active application for the lifetime
of the boot. It exposes the application bytes, including any constants
compiled into them. Never enable export on devices with embedded secrets.
`esp32::inflateSnapshot()` expands a zlib stream into bounded PSRAM.
The caller owns the allocation and must retain it while the volume is live.
Do not expose arbitrary partitions or credentials.
