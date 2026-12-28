# modbus20 v0.1.0 Hardware Preview

This first preview targets bench testing. Pin the Embedded repository at
`modbus20-v0.1.0`. See the [integration guide](README.md) and the
[six-button example](examples/buttons.cpp) for the complete API.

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
| Host | 7 module tests, including 61,785 mixed frames, 70,332 boundary and malformed cases, and virtual arbitration with 64 slaves | Physical timing and transceiver behavior |
| ESP32-S3 and Wiren Board | One six-button panel at 115200 8N2, 419 functional exchanges and 400 timing samples, 12 event subscriptions | Final manual UI check and physical multi-slave contention |
| [STM32F407VG](examples/stm32/README.md) | Full C++20 slave linked, 14,180 bytes Flash and 1,464 bytes static RAM | On-board UART, direction control and timing |
| [ATmega328P](examples/avr/README.md) | C++14 protocol subset linked, 9,478 bytes Flash and 551 bytes static SRAM | On-board testing, stack margin and full C++20 model support |

Memory figures describe the supplied examples and exclude runtime stack usage.
The AVR example exposes one FC04 input and Fast events with 64-byte buffers.
The ESP32 panel application is an external test fixture. This release contains
the portable library and source examples.

The WB host measured full request-to-response times including Linux scheduling.
Each row covers 100 successful exchanges on one panel.

| Request | Median (µs) | p95 (µs) |
| --- | ---: | ---: |
| FC04 | 2031 | 2188 |
| Event poll with no pending events | 4459 | 4610 |
| Discovery 0x46 | 7558 | 7804 |
| Discovery 0x60 | 7572 | 7761 |

## Hardware acceptance checklist

1. Bench-test both linked examples. Measure stack headroom, the end-of-frame
   timestamp, DE release and the first response bit under load.
2. Assign distinct addresses and serial numbers before connecting multiple
   devices. Trigger simultaneous events at both priorities. Verify one winner,
   a later response from the loser and correct retry behavior after a missing ACK.
3. Run a long-duration mixed-traffic test and record CRC errors, missed slots,
   driver errors and recovery after disconnection and restart.
