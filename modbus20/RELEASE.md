# modbus20 v0.3.0 Hardware Preview

Pin Embedded at `modbus20-v0.3.0` for this RTU slave preview. Link the
`modbus20` CMake target as described in the
[integration guide](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.3.0/modbus20/README.md).
The [six-button example](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.3.0/modbus20/examples/buttons.cpp)
uses a simulated serial port. Hardware acceptance is still in progress.

## Changes since v0.2.0

- `UnifiedMap<Banks...>` and `UnifiedRegisterMap<A, E, Sources>` let FC03
  and FC04 read the same words. FC06 and FC16 can still write only Holding
  registers. Coil and discrete input spaces stay independent.
- Input providers can implement `AreaSpec::readWords` under the map lock.
  [WirenBoardBank](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.3.0/modbus20/examples/wb/README.md)
  uses computed registers for device identity. On AVR, `MODBUS_WB_FLASH`
  lets the bank read literals directly from near Flash.

## Migration from v0.2.0

1. Choose a layout. `StaticMap` and `RegisterMap` retain separate spaces by
   default. When switching to unified reads, leave at least one unused word
   between all areas, including Input and Holding. Check each registration.
2. Update WB service strings to `string` (one ASCII character per low byte).
   Model, build and firmware signature now accept up to 20, 25 and 12 printable
   characters. `WbText` borrows these strings for the bank's entire lifetime.
   Keep the storage stable. Generated firmware text must fit 16 characters.
3. In the Teaching r6 example, move button settings from HR0–11 to HR20–31.
   The map version remains 5. Check model `LVGLPanelTeaching-r6` and firmware
   signature `p20-teach6` before writing. Counters remain at IR500–505 and
   UTF-8 labels at HR1000–1095 still use `string8`. Replace the template and
   firmware together. The WB template generator remains a separate project.

## Included

- One RTU slave serves ordinary Modbus requests and optional Wiren Board Fast
  Modbus events, discovery and serial-number addressing on one bus.
- Typed banks declare events with `Event<F>`. The map derives source addresses
  and capacities. The master controls subscriptions and priority. Changes coalesce
  to the latest value. Use counters when every press matters.
- The standard backend uses unmodified nanoMODBUS v1.24.1. A fixed workspace,
  per-map locking and optional diagnostics support embedded applications.
- The arbitration engine shares the existing time20 timer implementations.
  Millisecond names remain available along with `TimeoutUs`, `StopwatchUs`
  and `PeriodicTimerUs`. Rebuild all consumers together.

## Evidence and limits

| Target | Checked | Still pending |
| --- | --- | --- |
| Host | Unified and separate reads, identity write protection, UTF-8 writes, WB configuration and virtual arbitration with 64 slaves | Physical timing and transceiver behavior |
| ESP32-S3 Dropdown-v11 | WB enabled 6 Fast event sources. Baud changed from 115200 to 57600 and back | Physical arbitration under contention |
| ATmega2560 DO24 Universal | WB enabled 26 Fast event sources at 115200 8N2. Identity literals read from Flash | Stack margin and baud switching on this device |
| [STM32F407VG](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.3.0/modbus20/examples/stm32/README.md) | Full C++20 slave linked | On-board UART, direction control and timing |
| [ATmega328P](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.3.0/modbus20/examples/avr/README.md) | C++14 protocol subset and separate C++11 UTF-8 example linked | On-board testing, stack margin and full C++20 model support |

The ESP32-S3 and ATmega2560 applications are external fixtures on separate
RS-485 ports of one Wiren Board controller. FC03 and FC04 responses matched
for 110–112, 200–219, 250–265, 270–271 and 290–301 on both devices (20 requests).
WB displayed 115200 for both. During the panel speed change, `device/LoadConfig`
timed out until the controller port used the new speed. DO24 static SRAM
(`.data` + `.bss`) fell from 2708 to 2577 bytes across the two application
builds. These measurements exclude stack usage. The bench images predate
the final validation changes. Both applications were rebuilt with the release
headers. The DO24 HEX file matched the bench build byte for byte. Host tests
cover the firmware suffix length guard and bounded reads of character arrays
with and without a terminating zero.

## Earlier panel measurements

On the previous r6 map, six labels written through MQTT matched all 96 registers read back over
RS-485. Four invalid writes returned the expected exceptions and preserved
all six values. Earlier r5 bench tests covered all eight rates from 1200 to
115200 baud, 8E1, 8O1, address changes and the panel's persistence and rollback
policy.

These r5 measurements cover full request-to-response time on WB at 115200
8N2, including Linux scheduling. Each row covers 100 successful exchanges.

| Request | Median (µs) | p95 (µs) |
| --- | ---: | ---: |
| FC04 | 2037 | 2132 |
| Event poll with no pending events | 4454 | 4566 |
| Discovery 0x46 | 7559 | 7684 |
| Discovery 0x60 | 7552 | 7714 |

## Hardware acceptance checklist

1. Bench-test the F407 and ATmega328P examples. Measure stack headroom, the end-of-frame
   timestamp, DE release and the first response bit under load.
2. Assign distinct addresses and unique low 28 serial-number bits before connecting multiple
   devices. Trigger simultaneous events at both priorities. Verify one winner,
   a later response from the loser and correct retry behavior after a missing ACK.
3. Run a long-duration mixed-traffic test and record CRC errors, missed slots,
   driver errors and recovery after disconnection and restart.
