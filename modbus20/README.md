# modbus20 v0.3.0 Hardware Preview

Pin Embedded at `modbus20-v0.3.0` to reproduce this preview. The version applies
to the Modbus module. Its API may change as more hardware is tested.
See the [release notes and hardware checklist](RELEASE.md) for measured results
and limits of each target.

A single RTU slave serves standard requests and optional Wiren Board Fast Modbus
on one serial line. The C++20 model, transport and tests use the existing Embedded
headers. The protocol and arbitration subset also builds with AVR-GCC in C++14.

The optional [WirenBoardBank](examples/wb/README.md) adds a device identity,
uptime and staged serial settings. It requires a completion step on the bus
owner after each request that stages a change. When upgrading from v0.2.0,
review the [WB migration notes](RELEASE.md#migration-from-v020) before
installing firmware or templates. Service text now uses WB `string`.
Application labels still use `string8`.

## UTF-8 fields

```cpp
#include <modbus/bank.hpp>
struct Caption : modbus::Utf8String<32> {};
modbus::Bank<6, modbus::Holding<Caption>> buttons;
bool ok = buttons.set<Caption>(0, "Кнопка 1");
auto snapshot = buttons.get<Caption>(0);
// snapshot.c_str() is valid for the lifetime of snapshot.
```

Capacity is in bytes. A field takes ceil(bytes / 2) words per item, high byte
first. Input and Holding support text. Text cannot be an event source.
Use `char` arrays, null-terminated strings or `std::string_view`. Arrays may
fill the entire field and may have trailing zero padding. Use a view when
the source pointer refers to a buffer with a known length and no terminator.
The caller owns locking as for other fields. `set` and `set_and_mark` return
false for malformed UTF-8, embedded NUL or excess length and preserve the old
value. An incoming write must start at the first word of one item. A short
write replaces it and clears the remaining words. Invalid UTF-8 or nonzero
bytes after padding return exception 03. Crossing fields or starting in the
middle returns 02. Use an all-zero word to clear a string.

[Standalone example](examples/utf8_small.cpp) uses only the C++11 field
header on AVR. Bank integration requires C++20. Encoding and validation use
constant scratch space. A decoded snapshot owns capacity + 1 bytes.

## Build

From the root of Embedded, run the standalone suite with a C99 and a C++20 compiler.

```sh
cmake -S modbus20 -B build/modbus20
cmake --build build/modbus20 --config Release
ctest --test-dir build/modbus20 -C Release --output-on-failure
```

The root build includes these tests with `EMBEDDED_HOST_TESTS=ON`. To use the
module from an application with an existing `controller` target, check out the
tagged repository under `Embedded/` and add the following to CMakeLists.txt.

```cmake
add_subdirectory(Embedded EXCLUDE_FROM_ALL)
target_link_libraries(controller PRIVATE modbus20)
```

CMake builds the pinned
[upstream nanoMODBUS](https://github.com/debevv/nanoMODBUS/tree/91b5ebcfd83b66b2c9ee4f228aba6c8e77f56103)
sources in [third_party](../third_party/nanoMODBUS) with the client disabled.
Keep the same preprocessor switches for C and C++ translation units.

## Define the model

```cpp
#include <modbus/slave.hpp>
using namespace modbus;
struct Count : U16 {};
struct Pressed : Bit {};
struct Color : U16 {};
using Buttons = Bank<6, Holding<Color>, Input<Event<Count>>, Discrete<Event<Pressed>>>;
Buttons buttons;
StaticMap<Buttons> map;
Workspace<> frames;
static_assert(decltype(map)::eventCount == 12);
```

With a board-owned stream, frame receiver, monotonic microsecond function and
arbitration adapter that outlive the slave, create the remaining objects.

```cpp
RtuTransport transport{uart, micros, &receiver};
FastModbus fastBus(line, 115200, 11, 12);
Slave slave(transport, map, frames, fastBus);

bool start() {
    return map.add(buttons, {.holding=0, .input=100, .discrete=0}) &&
           slave.begin({.address=17, .serialNumber=0x0d000011});
}
void pressed(size_t i) {
    map.update([&] {
        buttons.set<Pressed>(i, true);
        buttons.set<Count>(i, uint16_t(buttons.get<Count>(i) + 1));
    });
}
```

Use a unique address for each slave. For Fast Modbus, `Slave::begin` requires
`serialNumber < 0xF0000000`. Discovery reserves the upper range for devices
already found. On one bus, the low 28 bits of each serial number must also
be unique. Check this when assigning identities, since a slave cannot detect
other devices' keys at startup. Direct users of `fast::Device` must enforce
both rules themselves.

Ordinary RTU has no serial-number constraint. Omit the fourth
constructor argument, omit Event annotations to save model memory and call
`slave.begin({.address=17})`. The default NanoBackend is constructed in-place.
The supported standard functions are 01–06, 15 and 16. Broadcast writes at address
zero are applied without a reply. The Fast extension handles event configuration,
polls, retries, ACK, discovery (0x46 and legacy 0x60) and requests by serial number.

[Complete host example](examples/buttons.cpp) · [STM32F407VG](examples/stm32/README.md)
· [ATmega328P](examples/avr/README.md)

## Register layouts

`StaticMap<Buttons>` and `RegisterMap` default to separate Holding and Input
spaces. To let WB read either area with FC03 or FC04, replace the map in the
example with `UnifiedMap<Buttons> map;`. The example already leaves a gap
between its Holding and Input areas. For explicit storage limits use
`UnifiedRegisterMap<Areas<8>, Events<16>, 2>`. At the lower level, pass
`RegisterLayout::Unified` as the fourth argument to `RegisterAccess`.

Only Holding accepts FC06 and FC16. Coils and Discrete Inputs stay independent.
The layout does not change Fast Modbus event types or source addresses.

An Input area can compute words on demand through `AreaSpec::readWords`.
Leave `mem` and `sink` null. The callback receives `ctx`, the offset relative
to the area, a word count and the destination. Fill the requested words and
return `Result::Ok` on success. The callback runs under the map lock. Avoid
blocking work and recursive access to the map. See the
[service bank](include/modbus/wirenboard.hpp) for a Flash-backed provider.

## Model contracts

* Bank groups each field across all N items. Addresses are zero-based. Distinct
  areas in one space require a gap of at least one address. In a unified map
  this also applies between Holding and Input areas. A request may only
  access one area. 65535 is valid, omitted areas use Addresses::none.
* U16, I16, U32<>, I32<>, F32<>, Registers<N>, BlockField<N> and Bit store native
  words or packed bits. Specify WordOrder::LowFirst for low-word-first pairs.
  Use a distinct derived type for every field, even for equal representations.
* StaticMap computes storage capacities from the specified banks. RegisterMap
  accepts explicit limits, e.g. `RegisterMap<Areas<8>, Events<16>, 2>` for at
  most two banks with events. Check each add. begin freezes registration.
  Keep storage, banks, ports and hooks alive and at stable addresses.
* The default lock is empty for single-owner firmware. For concurrent application
  access construct the map with `LockRef::from(mutex)`. Wrap direct bank reads and
  writes in map.lock() or map.update(). RegisterAccess locks internally. Calling
  its methods inside update can recursively lock the same mutex. Write hooks run
  after releasing the lock. The bus task owns the slave and statistics.
* Event<F> observes changes on one-word per-item inputs and discrete bits.
  Event<F,Manual> needs touch<F>(index). Event<F,Deadband<5>> compares against
  the value at registration or last drain. WB controls enablement and priority.
  Changes coalesce by field. Use a counter for short pulses. A retransmission
  retains its snapshot until ACK, even when the live value has changed.
  A shorter retry request that cannot fit the snapshot gets no partial response.
  Dirty flags for application refresh are independent of bus events.

## Driving the bus

Call slave.poll() regularly from one owner. The optional IFrameReceiver fills the
provided RX buffer and reports FrameInfo including the end of the last stop bit.
Alternatively, when idle, fill frames.rx directly and call slave.submit({size,end}).
Do not modify either buffer while busy. Continue poll through WouldBlock, including
the transition back to RX. Check terminal statuses and recover the UART on errors.
Applications that use nextDeadline() to wake for arbitration must keep polling
during TX and direction changes. The method only describes the arbitration and
turnaround deadlines. Poll before tick comparisons exceed their half range.

The board adapter detects frame boundaries, rejects inter-character violations,
and discards damaged RX through the next known gap. FrameReceiver helps accumulate
bounded chunks. RtuLink handles partial results and waits for physical TX completion
via sync(). For software DE, pass IDirectionControl as the fourth transport field.
On timeout, cancel queued driver data and recover the line before another exchange.
If RX direction cannot be restored, poll retries the transition without retransmitting.
A permanent hardware fault requires driver intervention.

FC46 uses the measured WB-MR6C 1.28.1 slot widths of 13, 16, 16, 16 and
20 bit periods at 9600, 19200, 38400, 57600 and 115200. The corresponding
8N2 first slots are 3670, 1840, 1339, 1172 and 1005 us after request end.
For 8E1 and 8O1 pass 1 as the final stop count argument of FastModbus
(11 bits otherwise defaults to 8N2). Reconfiguration uses the UART settings.
The winner waits approximately one WB character after the last slot.
Other rates retain the protocol minimum. FC60 retains legacy timing.

Event priority markers are 8 (high), 9 (normal) and 15 (empty).
Enable Config::wbDiscovery on a bus with unique 28-bit serial numbers to
use marker 6 on first discovery. This leaves the reported serial unchanged.
The default discovery mode keeps the full unscanned serial key.

The arbitration adapter supplies begin, activity, dominant and end. Capture completed
peer symbols without own echo. Control direction for each dominant 0xff and release
the bus before the next listening slot. The ordinary direction adapter only controls
response frames. The configured tolerance is a board-specific budget. The reported
maxLatenessUs measures software scheduling, excluding timestamp and physical TX errors.
Verify timing, transceiver direction and competing slaves on the physical bus.

## Memory and diagnostics

Workspace<Rx,Tx> owns two fixed byte arrays (default 256 each). Choose smaller
buffers only if the full range of required requests and replies fits. Fast mode needs
at least 11 RX and 14 TX bytes. Device reserves one boot event plus up to 126 model
sources. The common RTU backend borrows PDU buffers during synchronous processing.
Include the upstream parser's internal buffer, stack and driver storage in RAM budgets.
Slave::statistics() and resetStatistics() expose transport and arbitration counters.
Use NoDiagnostics as the fourth Slave template parameter to omit the generic counters.
After begin succeeds, protocol() exposes the backend counters.

### Optional link diagnostics bank

`LinkDiagnosticsBank` in [link_diagnostics.hpp](include/modbus/link_diagnostics.hpp)
adds one read-only input area with no event slots. It works independently of
`WirenBoardBank`. Use `StaticMap` for FC04 or `UnifiedMap` for FC04 and FC03.
Construct the slave with the map, then bind the bank before `slave.begin()`.

```cpp
// Keep both objects alive for the entire time the map is in use.
modbus::LinkRxCounters rx;
modbus::LinkDiagnosticsBank diagnostics;
// During initialization, after constructing the slave with this map:
if (!diagnostics.init(slave.statistics(), rx) || !map.add(diagnostics, {}))
    return false;
```

Use `map.add(diagnostics, {.input = 900})` to relocate the whole block.
The driver updates `rx.bytes` and `rx.errors` in the polling task. For an ISR
driver, transfer consistent counters to that task first. The map reads the
live slave statistics and driver fields once per request under its lock.
The default area has 30 words, each pair a uint32 with the high word first.

| Offset | Default address | Value |
|---:|---:|---|
| 0 | 750 | RX bytes |
| 2 | 752 | RX errors |
| 4 | 754 | CRC errors |
| 6 | 756 | Frame errors |
| 8 | 758 | I/O errors |
| 10 | 760 | Requests, including this read |
| 12 | 762 | Completed responses |
| 14 | 764 | Event polls |
| 16 | 766 | Event packets sent, including retries |
| 18 | 768 | Accepted ACKs retiring a sent snapshot |
| 20 | 770 | Arbitration wins |
| 22 | 772 | Arbitration losses |
| 24 | 774 | Missed slots |
| 26 | 776 | Maximum slot lateness in microseconds |
| 28 | 778 | Last CRC failure, frame length then first two bytes |

Counter deltas wrap at 32 bits. Read both halves in the same request.
`resetStatistics()` resets the slave fields only. The driver owns the first
two counters. Changing the counters produces no Fast Modbus traffic.

## Optional event history

[EventHistoryBank<N>](include/modbus/event_history.hpp) retains the latest N
transitions in RAM. Each slot costs 8 bytes. Choose a power of two from 1 to
32768 that fits your target. The bank uses two areas and zero Fast Modbus
subscriptions. Only applications that instantiate it allocate the buffer.

```cpp
#include <modbus/event_history.hpp>
#include <modbus/register_map.hpp>

using History = modbus::EventHistoryBank<32>;
History history;
modbus::StaticMap<History> map;

bool setupHistory(uint32_t bootId) {
    return history.init(bootId) && map.add(history, {}) && map.freeze();
}

void onTransition(uint32_t ms, uint16_t channel, uint16_t value) {
    map.update([&] { history.push(ms, channel, value); });
}
```

Supply a different boot ID on each restart. Call push for each transition
before coalescing changes for Fast Modbus. When sharing the map, configure
a LockRef and update the live field and history in the same map.update call.

Write a physical slot to holding register 800 (FC06), then read 12 input
words at 802 (FC04). UnifiedMap also supports FC03 reads. The snapshot
survives ring overwrite until the next successful selection. Serialize
selection and reading across clients. See the [register table and reader
algorithm (Russian)](examples/event_history/README.md).

## Verification

The host suite checks separate and unified reads, read-only identity words,
UTF-8 validation and replacement, staged UART and address
changes, typed fields, locking, atomic registration and writes, address
limits, partial TX and deferred RX switching, alternating standard and Fast traffic,
malformed frames, ACK and virtual arbitration among 64 devices. Virtual timing does
not validate electrical behavior or worst-case interrupt latency.

## Shared-line slave reception

Include `<modbus/transport/shared_rtu.hpp>` for the optional byte-at-a-time
`modbus::SharedRtuReceiver`. Configure it with baud (1200–115200), symbol
width (10–12 bits) and the hardware RX-complete lead in microseconds.
Pass a stable RX workspace and local address to `push` on each byte and
`idle` between bytes. Use the same wrapping microsecond clock as the slave.
Forward UART errors to `push` and `IFrameReceiver::arbitrationLost` to
`SharedRtuReceiver::arbitrationLost`. The slave sends this notification on event and
discovery arbitration loss or late withdrawal even when statistics are disabled.
Late withdrawal still returns Timeout and increments only arbitrationLate.
For receivers that need extra CPU time at 115200, the optional fourth argument
of `SharedRtuReceiver::configure` selects a two-character quiet interval for a
9-byte FC46 event poll. The default remains 300 us at that rate. The slave
owner may call `stageEvents()` while idle to move changed fields into Fast
Modbus slots ahead of the next request. It returns false before initialization
and while busy. Dispatch still drains any later changes. Each field represents
its latest state, so multiple changes before delivery may coalesce.
Call `reset` when flushing the port. The receiver owns no UART or storage
for a second frame. Valid traffic addressed to other stations is counted by
`foreignFrames()` separately from the requests delivered to the slave.
Keep transceiver control, physical startup synchronization, and device
write policy in the application.

## Optional RTU and Fast Modbus master

Set `-DMODBUS20_MASTER=ON` when configuring CMake. This builds both sides
of nanoMODBUS consistently for the whole target. The default remains
slave-only. Include `<modbus/master/master.hpp>` for the transaction engine,
`embedded_link.hpp` from the same directory for an RtuTransport adapter,
`controller.hpp` for scheduling and discovery inventory, or `remote_bank.hpp`
for typed access. All master APIs live in `modbus::master`.

One task owns a link and runs one transaction at a time. Call submit with
a wrapping microsecond clock, then poll until terminal. The link supplies
complete ADUs without arbitration symbols. Its transmit, release and receive
operations must be nonblocking. Each poll performs at most one link operation.
The client encodes an ADU through nanoMODBUS callbacks and decodes the reply
by replaying the same request in memory. Replay never transmits a second copy.
Read results are valid until the next accepted request.

Supported operations include FC01–06, FC15/16, discovery, serial-number
reads, subscriptions and event polling for coils, discrete inputs and
input registers. Controller uses slots of up to 16 items. Split 24 coils
into two ranges. The controller invalidates snapshots on events and refreshes
them by reading. Inventory detects address and serial conflicts. Inbox
commits an ACK only after synchronous acceptance, and suppresses immediate
repeats of its last accepted packet. This does not guarantee exactly-once
delivery across resets or different senders.

Before the first transaction, configureLine(baud, bits, marginUs) on Master or
Controller enables a timing floor. Include start, parity and stop bits in bits.
The floor accounts for transmission, the largest possible reply, arbitration
and frame detection. The default processing margin is 10 ms. Explicit timeouts
and gaps are lower bounds when this option is enabled. Without configuration
the existing defaults remain 100 ms and 1750 us. Link framing and recovery
delays are still the port owner's responsibility.

A read timeout invalidates all ranges of that address and postpones them
for one retry interval. A protocol exception affects only its range. Range
lastRead, lastProbe, readFailures and probeFailures describe actual operations
on that range. Check fresh() before use. A rejected event batch invalidates
the old snapshot but does not advance the ACK.

The optional fifth Controller template argument enables a fixed FIFO of
single FC05/06 writes. Zero disables it. Call enqueue({id, fc, reg, value})
from the polling owner. A write can precede the next scheduled transaction
without interrupting an in-flight frame. With work due, a scheduled transaction
separates consecutive writes. A result blocks further writes until takeWrite(out)
collects it. Use takeWrite(out, true) to discard queued commands as well.
An uncertain result requires checking the device before another command.
Pending entries have no expiry. Session limits, interlocks and command
authorization belong to the application.

After a fault, release TX, restore RX and drain stale responses before
rearm. Check uncertainWrite() before deciding how to recover. There are no
automatic retries of explicit writes. A broadcast only reports SentUnconfirmed.
The generic master does not grant permission to operate actuators or implement
a PUMS session. See tests/master.cpp and tests/fleet.cpp for complete examples.
