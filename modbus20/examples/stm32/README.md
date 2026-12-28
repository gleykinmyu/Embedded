# STM32F407VG Discovery bare-metal slave

This standalone C++20 example links `Bank`, `StaticMap`, `Slave`, `NanoBackend` and
`FastModbus` with the CMSIS startup and system sources supplied by STM32CubeF4.
The code uses a single foreground owner with no RTOS, UART interrupt or DMA.

## Build

Use PowerShell 7.3 or newer in this directory. The defaults select the PlatformIO
packages `toolchain-gccarmnoneeabi` and `framework-stm32cubef4` under
`C:\.platformio\packages`. Override the paths as needed.

```powershell
./check.ps1
./check.ps1 -ToolDir 'C:\ArmGCC\bin' -CubeDir 'C:\STM32CubeF4' -OutputDir './build'
```

The script links `slave.elf`, prints the section sizes and creates `slave.bin`,
`slave.map` and per-function stack reports in the temporary directory
`modbus20-stm32` by default. It never flashes the board. Use GCC 12.3 and binutils
with the GNU ld READONLY output section attribute. The linker script targets the
F407VG flash base at 0x08000000, 1 MiB of flash and 128 KiB of contiguous SRAM.
It reserves at least 4 KiB of address space for the stack and leaves CCM unused.

For the CI build, put the Arm GNU tools on PATH and set `CMSIS_CORE` to
the CMSIS Core include directory and `CMSIS_DEVICE` to the STM32F4 device
repository root. Run `bash .github/scripts/modbus-cross.sh stm32` from the
Embedded root. It links the slave and compiles the UTF-8 bank test separately.
The outputs are under `build/modbus-cross/stm32`.

## Hardware and data

Use a cold reset with VDD 3.3 V. The example assumes the HSI clock at reset, sets
PLL to 84 MHz, APB1 to 42 MHz and TIM2 to 1 MHz. TIM2 is a wrapping 32-bit
counter. USART2 runs at 115200 baud with 8 data bits, no parity and 2 stop bits.

| Pin | Use |
| --- | --- |
| PA2 AF7 | USART2 TX to DI of a 3.3 V RS-485 transceiver |
| PA3 AF7 | USART2 RX from RO |
| PA1 | Transceiver DE and active-low /RE tied together, high for TX |
| PA0 | Active-high Discovery user button, 20 ms debounce |

Slave address 17 and example serial number `0x0d000012` must be unique on the bus.
For Fast discovery, keep serial numbers below `0xF0000000` and assign unique
low 28 bits per device.
Discrete Input 0 holds the current button state. Input Register 100 counts debounced
presses modulo 65536. Both support ordinary reads and WB Fast Modbus subscriptions.

## Timing limits

The driver observes RXNE in a tight loop and reports a timestamp from TIM2.
It rejects receive errors, overflow and long in-frame pauses. Ordinary RTU frames
use 1750 µs of silence. The fixed-size WB discovery and event requests use a
240 µs preparation gap to meet the early arbitration deadlines. This assumes
continuous transmission of those requests. The engine permits 25 µs of step
lateness. For a dominant symbol the adapter waits at most 120 µs for TC before
releasing DE. Ordinary responses progress through nonblocking TXE and TC checks.

The linked image was checked with the cross compiler. Verify bus direction, oscillator
accuracy, real RX timing and arbitration with a second device on the target hardware.
Long blocking application work, other USART readers and debugger pauses can miss
receive bytes or arbitration slots. The input is sampled only while the slave is idle.
