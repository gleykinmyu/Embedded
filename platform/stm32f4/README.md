# STM32F4 polling adapter

The application owns GPIO assignments, Cube configuration, SPI initialization
and recovery. The tested build targets STM32F407. Supply a CMake target
`cube` exporting MCU definitions, HAL configuration, CMSIS, GPIO, SPI and
a working HAL time base. With CMake 3.16 or newer use the following layout.

```cmake
add_subdirectory(third_party/Embedded EXCLUDE_FROM_ALL)
target_link_libraries(stm32f4_io PUBLIC cube)
target_link_libraries(controller PRIVATE stm32f4_io w25q16)
```

Example pin assignment for SPI3. Select a clock divisor and SPI mode suitable
for the actual board. Initialize GPIO before enabling transfers. Ensure SWD
is available if the selected lines overlap debug functions.

```cpp
#include <array>
#include <stm32f4/spi.hpp>
namespace gpio = stm32f4::gpio;
constexpr gpio::Pin cs{GPIOA_BASE, 15, gpio::ActiveLow};
constexpr std::array pins{gpio::Pin{GPIOB_BASE, 3}, gpio::Pin{GPIOB_BASE, 4},
                          gpio::Pin{GPIOB_BASE, 5}};
constexpr GPIO_InitTypeDef af{0, GPIO_MODE_AF_PP, GPIO_NOPULL,
                             GPIO_SPEED_FREQ_VERY_HIGH, GPIO_AF6_SPI3};
void configurePins() {
    gpio::output(cs, false, GPIO_SPEED_FREQ_HIGH);
    gpio::init(pins, af);
}
```

Pin uses logical levels. For the inverted pin above, false drives high.
read samples IDR, latch reads ODR and write uses BSRR. Toggle assumes one
writer. init copies the HAL configuration once per call and sets Pin for each
line. The application selects a port and pin actually bonded on its package.

Construct `stm32f4::SpiDevice spi(hspi3, cs);` after HAL_SPI_Init.
Use one owning task, polling master mode, 8-bit full duplex, software NSS,
Motorola format and CRC disabled. Use MSB first for W25Q16. No IRQ or DMA
transfers may share the handle. Each read transmits the selected dummy byte
(default 0xff). CS stays selected through all 32-byte polling chunks and
segment transitions. This backend permits clock gaps. HAL_GetTick must run
throughout a transaction. HAL timeout granularity can extend a wait.

On a blocking HAL error or timeout the adapter deselects the device,
disables SPI and leaves the handle in HAL_SPI_STATE_ERROR. The owner must
restore the peripheral, including clearing stale data and flags, before
reinitializing and probing again. When a budget expires between completed
chunks the handle remains ready. Partial transfers can affect the chip.

The fixture tests/f407.cpp requires an emulator supplying MMIO and the tick
register. It has no startup code and must never be flashed. See TODO.md at
the repository root for the planned DMA backend.
