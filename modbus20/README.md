# modbus20 v0.1.0 Hardware Preview

Pin Embedded at `modbus20-v0.1.0` to reproduce this preview. The version applies
to the Modbus module. Its API may change as more hardware is tested.
See the [release notes and hardware checklist](RELEASE.md) for measured results
and limits of each target.

Branch addition after v0.1.0 — [experimental WirenBoardBank](examples/wb/README.md).
The published tag retains the original API and examples.

A single RTU slave serves standard requests and optional Wiren Board Fast Modbus
on one serial line. The C++20 model, transport and tests use the existing Embedded
headers. The protocol and arbitration subset also builds with AVR-GCC in C++14.

## Build

From the root of Embedded, run the standalone suite with a C99 and a C++20 compiler.

```sh
cmake -S modbus20 -B build/modbus20
cmake --build build/modbus20 --config Release
ctest --test-dir build/modbus20 -C Release --output-on-failure
```

The root build includes these tests with `EMBEDDED_HOST_TESTS=ON`. Applications
can use `add_subdirectory(Embedded EXCLUDE_FROM_ALL)` and
`target_link_libraries(controller PRIVATE modbus20)`. CMake builds the pinned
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

Use unique addresses and serial numbers. For ordinary RTU, omit the fourth
constructor argument, omit Event annotations to save model memory and call
`slave.begin({.address=17})`. The default NanoBackend is constructed in-place.
The supported standard functions are 01–06, 15 and 16. Broadcast writes at address
zero are applied without a reply. The Fast extension handles event configuration,
polls, retries, ACK, discovery (0x46 and legacy 0x60) and requests by serial number.

[Complete host example](examples/buttons.cpp) · [STM32F407VG](examples/stm32/README.md)
· [ATmega328P](examples/avr/README.md)

## Model contracts

* Bank groups each field across all N items. Addresses are zero-based. Distinct
  areas of one type require a gap of at least one address. A request may only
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

## Verification

The host suite checks typed fields, locking, atomic registration and writes, address
limits, partial TX and deferred RX switching, alternating standard and Fast traffic,
malformed frames, ACK and virtual arbitration among 64 devices. Virtual timing does
not validate electrical behavior or worst-case interrupt latency.
