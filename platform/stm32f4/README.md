# STM32F4 adapters

[USB FS CDC ACM over io::IByteStream](USB_CDC.md) is available as a separate target.
For CDC and storage together see the [integration guide](STORAGE.md),
[USB configuration](USB_COMPOSITE.md) and [hardware results](STORAGE_TESTS.md).

## GPIO and SPI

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

## SDIO block device (polling)

Link the optional `stm32f4_sd` target to the Cube target with
`target_link_libraries(stm32f4_sd PUBLIC cube)`. Include the HAL SD and
LL SDMMC C sources, enable HAL_SD_MODULE_ENABLED and provide a running
millisecond HAL tick. No SPI dependency. The application provides the bus
pins, clock, power settling, card detect and HAL MSP hooks. Pass a fresh
handle before calling HAL_SD_Init. The device calls it itself.

```cpp
#include <stm32f4/sd.hpp>

SD_HandleTypeDef handle{};
stm32f4::sd::Device card{handle};

io::Status startCard() {
    handle.Instance = SDIO;
    handle.Init.ClockEdge = SDIO_CLOCK_EDGE_RISING;
    handle.Init.ClockBypass = SDIO_CLOCK_BYPASS_DISABLE;
    handle.Init.ClockPowerSave = SDIO_CLOCK_POWER_SAVE_DISABLE;
    handle.Init.BusWide = SDIO_BUS_WIDE_1B;
    handle.Init.HardwareFlowControl = SDIO_HARDWARE_FLOW_CONTROL_DISABLE;
    handle.Init.ClockDiv = 0; // 48 MHz / (0 + 2) = 24 MHz
    return card.initialize(2000);
}
```

Use one owner. Check the return status before mounting. Keep the handle
alive and exclusive through deinitialize(). The passive FatFs adapter is
described in [io20](../../io20/MIGRATION.md). Each transfer accepts byte
alignment and 1..65535 sectors of 512 bytes. Cube polling copies bytes
directly. Successful writes wait for CMD13 transfer state and READY_FOR_DATA.
No automatic retries. Zero timeout starts no bus transaction.

Initialization starts in one bit. The default Configured policy honors Init.BusWide and fails closed. On transport failure
the driver snapshots lastFailure(), resets the SDIO peripheral and rejects
new operations until explicit teardown. Flags are sampled after Cube
returns and may already be cleared. A controller reset leaves card power
untouched. Never replay a failed write automatically.

### Limit the Cube power-up loop

The original F4 SD_PowerON loop can issue 65535 CMD55/ACMD41 pairs before
returning HAL_SD_ERROR_INVALID_VOLTRANGE. A 2 s caller timeout alone cannot
interrupt HAL_SD_Init. In the CMake directory defining the Cube target, after
adding Embedded, apply the source-specific integration used by tests/arm.

```cmake
stm32f4_sd_bound_init("${HAL}/Src/stm32f4xx_hal_sd.c")
target_link_libraries(stm32f4_sd PUBLIC cube)
```

For other build systems compile **only stm32f4xx_hal_sd.c** with
`-DSDMMC_CmdAppCommand=embedded_sd_cmd55`. Keep the LL module and C++ driver
unchanged. The helper checks the original initialization budget before each
CMD55, including during fallback. It calls the regular LL function outside
initialization. This requires exclusive access to SDIO and a running 1 ms tick.
A prebuilt unmodified Cube library retains the original retry limit.

This bounds retries, not an individual command already in progress. Cube
also has independent waits for SCR and data transfers. Test worst-case
latency separately before setting watchdog limits.

See the [read-only F407 test and results](../../tests/arm/sd-readonly/README.md).
### Optional F407 SDIO DMA

Link `stm32f4_sd_dma` and supply ETL headers, HAL SD, DMA and LL SDMMC.
Use the same bounded CMD55 integration as polling. The polling target alone
does not need ETL. The synchronous IBlockDevice API and single owner stay
the same. `card.usesDma()` reports the selected transport. Initialization
and bus-width probes still use polling to avoid mixing DMA with SCR reads.

```cpp
#include <stm32f4/sd_dma.hpp>
#include <task/events.hpp>
using namespace stm32f4::sd;
enum class Done : uint32_t { Transfer = 1 };
using Events = task::Events<Done, 1>;
static Events done;
alignas(16) static uint8_t buffer[4096]; // place in SRAM1/2
static auto dma = Dma::bind<Done::Transfer>(buffer, done);
static Device card(hsd, WidthPolicy::Automatic, dma);
```

The factory borrows the event receiver. The constructor taking two ETL
delegates remains available to projects with a different scheduler.
The driver has no GPIO or card-detect dependency. A board using removable
media must invalidate its media generation on removal, debounce insertion
and request a remount from task context.

Set configTASK_NOTIFICATION_ARRAY_ENTRIES >= 2 across the complete kernel
and application. Bind done to the owning task before enabling interrupts.
Index 0 stays available for that task's normal work. For bare metal use
`Dma dma(buffer);` with IRQs and a running clock. The owner spins until the
same callbacks update the transfer state. Supply both delegates or neither.

The board initializes dedicated DMA2 streams 3 and 6, channel 4 (one each for RX and TX),
word alignment, memory increment, fixed peripheral, PFCTRL, full FIFO,
INC4 bursts and very high priority. Link both handles before calling the
device. Forward SDIO and both stream IRQs to HAL. Forward SD RX/TX complete
to readCompleteFromISR/writeCompleteFromISR and error/abort to errorFromISR.
Use the same syscall-safe preemption priority on all three vectors. See the
[bare-metal wiring](../../tests/arm/sd-readonly/dma.hpp). The driver controls
these IRQ enables during recovery. Do not share the streams or their IRQs.

Reserve a dedicated, 16-byte aligned, whole-sector workspace in F407
0x20000000..0x2001ffff for the entire peripheral lifetime. By default all transfers
use staging, including aligned buffers. A 4096-byte workspace batches up
to eight sectors per command. Caller buffers may be in CCM or unaligned.
The workspace must never overlap them. No automatic write retry. A failed
multi-command operation may have committed a prefix. A late wake alone
cannot complete a request. A fault requires teardown and initialization.
If the stream cannot be stopped, leave its memory reserved and recover the
peripheral at board level. HAL setup, IRQ handling and abort can exceed the
nominal wait budget.

Direct transfers are opt-in. Before initialization call `dma.enableDirect(onStuck)`
with a non-returning board fault handler. It is called only if a direct
transfer cannot be stopped, and must enter a safe state without recycling
any DMA memory or resuming the caller. If this policy is unavailable, keep
staging enabled. The direct path requires the entire user span inside
internal F407 SRAM1/2, 16-byte alignment and exclusive use during the call.
It bypasses the staging capacity. CCM, external memory and misaligned data
still use the workspace. On failure the receive buffer may already have
changed. A normal timeout return requires that the stream is disabled.

Optional `dma.setReadyPause(pause)` calls a nonthrowing function after
three busy CMD13 responses on DMA writes, then after each further busy
response while more than 1 ms remains. Keep this pause short. The caller
must tolerate scheduling overshoot. Default is continuous polling. These
settings are exclusive to the owner and must stay fixed during a transfer.

### Automatic bus width

Use this policy on a slot where the board configures all four data pins.

```cpp
using namespace stm32f4::sd;
Device card{handle, WidthPolicy::Automatic};
if (card.initialize(2000) == io::Status::Ok) {
    const BusWidth width = card.busWidth(); // One or Four
}
```

The board controls the clock divider. Before mounting, the driver reads
sector zero in one bit, requests four bits and compares three reads against
that reference. Allow an extra 1024 bytes on the initialization stack for
two temporary sectors plus normal call frames. If the switch or verification
fails and time remains, the driver restarts once in one bit. It checks CID,
capacity and sector zero before reporting success. Inspect lastFailure()
for the last failed attempt. Use busWidth() for the negotiated mode.
Init.BusWide is configuration only. Uninitialized and faulted devices report
Inactive. No width changes or write retries occur on a mounted volume.
The probes cannot detect every intermittent wiring fault.

When a four-bit verification read reports STBITERR, leave CK running before
resetting SDIO. The wait covers one sector plus framing at the current
divider (48 MHz source), with a tested minimum HAL_Delay argument of 2 ms
and a one-tick allowance. A short remaining budget limits the wait and rules
out another initialization once expired. This recovery applies only to the
pre-mount width probe. It cannot restore power to an already wedged card.
