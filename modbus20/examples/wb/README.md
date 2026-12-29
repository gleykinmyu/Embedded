# WirenBoardBank

[Panel layout](panel.hpp) · [Service bank](../../include/modbus/wirenboard.hpp) · [RTU integration test](../../tests/wirenboard.cpp)

Use `UnifiedMap<Banks...>` or `UnifiedRegisterMap<A, E, Sources>` for WB
with modbus20 v0.3.0.
Both FC03 and FC04 read the same words. Only Holding areas accept writes.
Leave at least one unused address between areas, including Input and Holding
ranges. Overlapping or adjacent areas fail registration. Bit areas remain separate.
`StaticMap` retains separate address spaces by default.

The bank follows the [WB common register table](https://wiki.wirenboard.com/wiki/Common_Modbus_Registers)
and [version encoding](https://wiki.wirenboard.com/wiki/Modbus-hardware-version).
Use the actual identity, build string, firmware version and unique serial of your device.
Values in the panel example are fixtures. For Fast discovery, assign serial
numbers below `0xF0000000` with unique low 28 bits across the bus.

| Range | Access | Representation |
|---|---|---|
| HR110–112 | RW | Baud divided by 100, parity (0 none, 1 odd, 2 even), stop bits (1 or 2) |
| HR128 | RW | Address 1–247 |
| IR104–105 | RO | Uptime in seconds, supplied with setUptime |
| IR200–219, IR220–244 | RO | Model and build, one ASCII character in each low byte (WB `string`) |
| IR250–265, IR266–269, IR270–271 | RO | Firmware text, extended serial, serial |
| IR290–301 | RO | Firmware signature |
| IR320–323 | RO | Major, minor, patch and signed suffix |
| IR324–325, IR326–327 | RO | Packed version, low word first then high word first |

All service text uses one printable ASCII character per word in the low
byte (WB `string`), with zero padding. Model and signature are required.
Model, optional build and signature accept up to 20, 25 and 12 characters
respectively. Their `WbText` views borrow storage. Keep it alive and unchanged
throughout the bank's lifetime. The bank computes these words on read.
Firmware text including the suffix must fit 16 characters.

No reboot, update, LED, response-delay, gap-read or analogue control is emulated.
The bank reserves seven disjoint areas in one registration. The example moves
press counters to IR500–505 and text to HR1000–1095. Each label occupies 16
registers (32 UTF-8 bytes, high byte first, WB `string8`). The six start addresses
are 1000, 1016, 1032, 1048, 1064 and 1080. For the external r6 panel fixture,
verify IR0 equals 5, IR200–219 contains `LVGLPanelTeaching-r6` and IR290–301
contains `p20-teach6` before writes. Button settings moved from HR0–11 to HR20–31.
Replace the template and firmware together.
Earlier maps can alias a label with HR110 or use a different label stride.
The bank replaces a complete `Utf8String` on each aligned write and clears
unused words. Numeric fields retain ordinary partial register writes.

```cpp
#include <modbus/wirenboard.hpp>
using namespace modbus;
WirenBoardBank service;
UnifiedMap<WirenBoardBank> map;
bool setupService() {
    return service.init({MODBUS_WB_FLASH("Lab panel"), MODBUS_WB_FLASH("Lab-panel-v1"),
                         0x0d000011, {1,2,3,-1}},
                        {.baud=1152, .parity=0, .stops=2, .address=17})
        && map.add(service, {});
}
```

Use `MODBUS_WB_FLASH` on string literals inside a function. On AVR it uses
`PSTR` and `pgm_read_byte`. Verify that the entire literal is in the first
64 KiB of Flash on larger devices. Other platforms use the ordinary literal.

Open the UART with service.settings().config(). Use the same baud and
service.settings().bits() for FastModbus. Pass the address and service.serialNumber()
to Slave::begin. Size the TX timeout for the slowest supported rate. A full
256-byte frame at 1200 baud and 12 bits per character takes 2.56 seconds.
The accepted HR110 codes are 12, 24, 48, 96, 192, 384, 576 and 1152.
HR128 accepts addresses 1 through 247. Supply elapsed seconds through
`service.setUptime(seconds)` before dispatching a request.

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
settings. Update the controller port speed too. A direct request with an
explicit baud rate can succeed while WB `device/LoadConfig` still times out
at the old port speed. Recalculate board-specific RX gaps and timers. Use serial::IPort
drivers with transactional configure semantics. Persistence, automatic link
recovery, physical timing and multi-device tests are left to the hardware integration.
Do not broadcast HR128 writes on a shared bus.
