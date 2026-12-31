# Embedded

Portable C++20 libraries for microcontrollers and desktop applications. Use a C++20 toolchain and CMake 3.16 or newer.

[Run the examples](examples/README.md) · [Быстрый старт на русском](examples/README.ru.md)

[lighting20](lighting20/README.md) provides fixed-capacity DMX routing and merging.

## Integration

After defining your application target, add this repository as a subdirectory.

```cmake
add_subdirectory(third_party/Embedded EXCLUDE_FROM_ALL)
target_link_libraries(controller PRIVATE motion20 Nextion::Nextion)
```

| Target | Use |
| --- | --- |
| cobs20 | [Classic COBS codec and incremental receiver](cobs20/README.md) |
| crc20 | [CRC-32/ISO-HDLC](crc20/README.md) |
| misc20 | Result and time callback types |
| [mem20](mem20/README.md) | RingBuffer, SplitSpan, fixed-capacity containers and storage |
| time20 | Clocks, timestamps and monotonic timers |
| io20, io20_storage | [Synchronous device transactions](io20/TRANSFERS.md), streams, filesystem interfaces and storage implementations |
| config20 | Configuration management |
| job20 | [Job ownership and completion queues](job20/README.md). Set EMBEDDED_ETL_INCLUDE to the directory containing etl/delegate.h |
| task20 | [Queues, events and backend setup](task20/README.md). Select `TASK20_DESKTOP` or `TASK20_FREERTOS`. |
| motion20 | Motion model and fixed-speed calculations |
| boot20 | [Firmware updates, Compact transports, compression and Resume](boot20/README.md) |
| console20 | [Bounded service console](console20/README.md) over io::IByteStream |
| serial20 | Serial ports, buffers and simulator |
| modbus20 | [RTU slave, typed banks, UTF-8 and optional WB Fast Modbus](modbus20/README.md) · [v0.3.0 Hardware Preview](modbus20/RELEASE.md) |
| w25q16 | [Portable W25Q16JV driver](drivers/w25q16/README.md) |
| stm32f4_io | [Optional STM32F4 GPIO and polling SPI](platform/stm32f4/README.md), requires application-supplied Cube HAL |
| stm32f4_usb_cdc | [USB FS CDC ACM byte stream](platform/stm32f4/USB_CDC.md), requires C, C++ and Cube USB Device |
| stm32f4_usb_composite | [CDC + MSC integration, storage ownership and examples](platform/stm32f4/STORAGE.md) |
| stm32f4_sd, stm32f4_sd_dma | [SDIO polling and optional F407 DMA](platform/stm32f4/README.md), DMA requires ETL |
| Nextion::Nextion | UART events, typed requests and transfer services |

See the [Nextion integration guide](Nextion/README.md) for dependencies, configuration and tests.
For the HMI generator run `python3 Nextion/syncHMI/hmi2config.py --help`. Supply your own HMI file. The host tests use simulated peripherals.

See the [io20 migration guide](io20/MIGRATION.md) for the new result fields, filesystem namespaces and include paths.

## Updating an application

1. Pin the Embedded revision in the application and rebuild all modules
   together. Check [io20 migration](io20/MIGRATION.md) for renamed headers
   and result fields. Link `io20_storage` when using FileBrowser or SafeSave.
2. Set the ETL include path before adding Embedded if the application uses
   jobs. Select the same task backend across all translation units.
3. Review timeout limits below. Run the [host examples](examples/README.md)
   and the consuming project's tests. For a first SPI check, compare
   [flash_read](examples/flash_read.cpp) with the board's configured device.
4. On the target, check pin polarity, the HAL tick source and peripheral
   recovery before enabling writes. Keep the SPI handle under one owner.

## Millisecond timeouts

`timing::Timeout` occupies four bytes.
The high bit records whether the timer is armed. Use the same monotonic
clock for start and polling. Both the maximum duration and the maximum
lateness of a poll are `Timeout::kMaxDuration` (0x3fffffff ms, about 12.43 days).
Review longer waits when migrating from the previous 0x7fffffff ms limit.

A default timer is stopped. `Timeout{now, ms}`, `start` and `startOnce` clamp
oversized durations to the limit. Zero expires immediately. A deadline on
tick zero now expires exactly on that tick. Expiry keeps the timer armed,
so `startOnce` only starts it again after `stop()`. Device transactions
and W25Q16 reject oversized budgets with `InvalidArgument`.

## Tests

```sh
cmake -S . -B build/host -DEMBEDDED_HOST_TESTS=ON -DEMBEDDED_ETL_INCLUDE=/absolute/path/to/etl/include
cmake --build build/host
ctest --test-dir build/host --output-on-failure
```

The [CI workflow](.github/workflows/host.yml) runs Linux GCC and Clang,
Windows host tests and examples, and [ARM link checks](tests/arm/README.md).
Windows includes the HostVolume storage and ConfigManager tests when ETL
is enabled. The ARM checks do not run firmware on a board.

For standalone tests configure misc20, mem20, time20, motion20, serial20, console20 or Nextion as the source directory.

## Licensing

No general license has been granted for the original code. Third-party files retain their terms. See the notices in [FatFs](third_party/FatFs/ff.c), [ST's syscall example](third_party/FatFs/option/syscall.c) and [Nextion2Text](Nextion/syncHMI/Nextion2Text.py) ([MPL 2.0](Nextion/syncHMI/MPL-2.0.txt)). Import formatting changes are limited to whitespace.

## C++ formatting

Use clang-format 23.1.6 for reproducible checks. The root style uses four spaces,
a 100-column target, attached braces, `T&` and `T*`. It preserves include order.
The formatting scope excludes Nextion and third-party sources.

Run from the repository root in PowerShell. Replace `--dry-run --Werror` with
`-i` to apply the style.

```powershell
$files = git ls-files -- '*.cpp' '*.hpp' '*.c' '*.h' ':!Nextion' ':!third_party'
clang-format --dry-run --Werror $files
```

On Linux or macOS use the same path filters with null-delimited filenames.

```sh
git ls-files -z -- '*.cpp' '*.hpp' '*.c' '*.h' ':!Nextion' ':!third_party' |
    xargs -0 clang-format --dry-run --Werror
```
