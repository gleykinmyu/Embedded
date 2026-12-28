# Experimental WirenBoardBank

[Panel layout](panel.hpp) · [Service bank](../../include/modbus/wirenboard.hpp) · [RTU integration test](../../tests/wirenboard.cpp)

This optional C++20 component extends the Hardware Preview in a separate branch.
It follows the [WB common register table](https://wiki.wirenboard.com/wiki/Common_Modbus_Registers)
and [version encoding](https://wiki.wirenboard.com/wiki/Modbus-hardware-version).
Use the actual identity, build string, firmware version and unique serial of your device.
Values in the panel example are fixtures.

| Range | Access | Representation |
|---|---|---|
| HR110–112 | RW | Baud divided by 100, parity (0 none, 1 odd, 2 even), stop bits (1 or 2) |
| HR128 | RW | Address 1–247 |
| IR104–105 | RO | Uptime in seconds, supplied with setUptime |
| IR200–219, IR220–244 | RO | Model and build, two bytes per register |
| IR250–265, IR266–269, IR270–271 | RO | Firmware text, extended serial, serial |
| IR290–301 | RO | Firmware signature |
| IR320–323 | RO | Major, minor, patch and signed suffix |
| IR324–325, IR326–327 | RO | Packed version, low word first then high word first |

No reboot, update, LED, response-delay, gap-read or analogue control is emulated.
The bank reserves seven disjoint areas in one registration. The example moves
press counters to IR500–505 and text to HR1000–1191. Do not use a map 2 or 3
template with this layout. Verify IR0 equals 4 before any writes.

```cpp
#include <modbus/wirenboard.hpp>
using namespace modbus;
WirenBoardBank service;
StaticMap<WirenBoardBank> map;
bool setupService() {
    return service.init({"Lab panel", "Panel-r5", 0x0d000011, {1,2,3,-1}},
                        {.baud=1152, .parity=0, .stops=2, .address=17})
        && map.add(service, {});
}
```

Open the UART with service.settings().config(). Use the same baud and
service.settings().bits() for FastModbus. Pass the address and service.serialNumber()
to Slave::begin. Size the TX timeout for the slowest supported rate. A full
256-byte frame at 1200 baud and 12 bits per character takes 2.56 seconds.

Keep all service operations on the bus owner. FC06 and FC16 validate the entire
write and stage it. Reads continue to show the applied configuration. After the
ADU completes, including broadcast writes without replies, pass the final status
to service.finish(slave, uart, fastBus, status). Wait for idle and retain the
first terminal error even if driver recovery takes more polls. On WouldBlock
retry finish with the original completion status before accepting another ADU.
After cancellation supply an error. Enforce a bounded retry deadline.

Successful reconfiguration updates both arbitration schedules while preserving
the protocol device. A driver error discards the staged change. The master may
already have received an acknowledgement, so verify by reading back on the new
settings. Recalculate board-specific RX gaps and timers. Use serial::IPort
drivers with transactional configure semantics. Persistence, automatic link
recovery, physical timing and multi-device tests are left to the hardware integration.
Do not broadcast HR128 writes on a shared bus.
