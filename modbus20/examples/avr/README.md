# ATmega328P minimal RTU and Fast Modbus slave

This standalone AVR-GCC example uses the same `modbus::NanoCore`, `modbus::fast::Device`,
`ArbitrationEngine` and `timing::TimeoutUs` as the host tests. It targets C++14 with
avr-libc and binds a single register directly to nanoMODBUS. The C++20 model, serial
driver and generic slave façade are outside this profile.
For Fast discovery, assign serial numbers below `0xF0000000` with distinct
low 28 bits on this bus. This example uses the low-level device directly.

## Build and inspect

Run from this directory with PowerShell 7.3 or newer.

```powershell
./check.ps1
./check.ps1 -ToolDir 'C:\my-avr-toolchain\bin' -OutputDir './build'
```

The first command defaults to the PlatformIO AVR tools under `C:\.platformio\packages`
and writes to `modbus20-avr` in the temporary directory. The second shows how to override
both paths. The script builds the upstream C library and C++ application with matching
feature macros, links `slave.elf`, prints `avr-size`, and produces `slave.hex`,
`slave.map` and per-function stack usage files. It does not flash hardware.

With `avr-gcc`, `avr-g++` and `avr-size` on PATH, run
`bash .github/scripts/modbus-cross.sh avr` from the repository root to
link both the slave and a separate [C++11 UTF-8 example](../utf8_small.cpp).
The two ELF files are under `build/modbus-cross/avr`.

## Board profile

* 16 MHz ATmega328P with USART0 on PD0/PD1 at 19200 baud, 8N2. The external RS-485
  transceiver must automatically release the bus and suppress local echo.
* Slave 17, example serial number `0x0d000011`. Assign unique values for each board.
* Read Input Register 100 with FC04. PB0 has a pull-up and reads as 1 when grounded.
  The same level generates Fast Modbus events after subscription. The boot event uses
  the other slot. RX and TX each accept 64 bytes. Larger requests are discarded.
* Timer1 is a free-running counter clocked at 2 MHz. The loop extends it to a wrapping
  microsecond counter. Keep the polling interval below 32.768 ms. This example owns
  USART0 and Timer1 exclusively and uses no interrupts or Arduino runtime.

The input is sampled between exchanges. Short pulses can be missed. The code estimates
the end of the second stop bit from RXC and starts preparing event and discovery responses
after 1500 µs of silence. All other frames wait 3.5 characters. Bench-check the timing of
the transceiver, arbitration slots and response start on the actual board. Static memory
from `avr-size` excludes the runtime stack, including the upstream FC04 register array.
