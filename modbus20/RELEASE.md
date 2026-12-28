# modbus20 v0.2.0 Hardware Preview

Pin Embedded at `modbus20-v0.2.0` for this RTU slave preview. Link the
`modbus20` CMake target as described in the
[integration guide](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.2.0/modbus20/README.md).
The [six-button example](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.2.0/modbus20/examples/buttons.cpp)
uses a simulated serial port. Hardware acceptance is still in progress.

## Changes since v0.1.0

- `Utf8String<N>` stores up to N UTF-8 bytes in ceil(N / 2) registers. A short
  write replaces one aligned value and clears trailing words. Invalid input
  leaves the previous value intact. The field also builds independently with C++11.
- [WirenBoardBank](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.2.0/modbus20/examples/wb/README.md)
  adds optional identity, firmware, uptime and serial configuration registers.
  Call `service.finish` after completing a staged request, including broadcasts.
  A successful serial change updates both Fast Modbus arbitration schedules.
  Applications handle persistence and recovery.
- For Fast Modbus discovery, assign serial numbers below `0xF0000000` with
  distinct low 28 bits on the same bus. `Slave::begin` checks the reserved
  range in Fast mode. Ordinary RTU has no such restriction.
- Existing numeric fields retain their layout. When migrating text from one
  byte per register, update every address and client format affected by the
  new stride. The service bank example uses map 5 with press counters at
  IR500–505 and six WB `string8` labels at HR1000–1095. Verify the map before
  writing settings. The WB template generator remains a separate project.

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
| Host | 61,785 mixed frames, 70,332 boundary and malformed cases, UTF-8 writes, WB configuration and virtual arbitration with 64 slaves | Physical timing and transceiver behavior |
| ESP32-S3 and Wiren Board | One r6 panel at 115200 8N2, 419 functional exchanges and 12 event subscriptions | Manual UI check and physical multi-slave contention |
| [STM32F407VG](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.2.0/modbus20/examples/stm32/README.md) | Full C++20 slave linked. A separate Cortex-M3 build compiled the UTF-8 bank test | On-board UART, direction control and timing |
| [ATmega328P](https://github.com/gleykinmyu/Embedded/blob/modbus20-v0.2.0/modbus20/examples/avr/README.md) | C++14 protocol subset and separate C++11 UTF-8 example linked | On-board testing, stack margin and full C++20 model support |

Local cross-build sizes exclude stack usage. With Arm GCC 12.3.1 the F407
slave uses 14,228 bytes of Flash and 1,472 bytes of static RAM. With AVR GCC
7.3.0 the ATmega328P slave uses 9,478 bytes of Flash and 551 bytes of static
SRAM. The AVR example exposes one FC04 input and Fast events with 64-byte buffers.
The ESP32 panel application is an external test fixture. This release contains
the portable library and source examples.

On r6, six labels written through MQTT matched all 96 registers read back over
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

1. Bench-test both linked examples. Measure stack headroom, the end-of-frame
   timestamp, DE release and the first response bit under load.
2. Assign distinct addresses and unique low 28 serial-number bits before connecting multiple
   devices. Trigger simultaneous events at both priorities. Verify one winner,
   a later response from the loser and correct retry behavior after a missing ACK.
3. Run a long-duration mixed-traffic test and record CRC errors, missed slots,
   driver errors and recovery after disconnection and restart.
