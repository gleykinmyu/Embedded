# Fixed-capacity buffers

Include `<mem/ring_buffer.hpp>` or `<mem/bip_buffer.hpp>` and link the
`mem20` CMake target. Both buffers own an array of N elements and never
allocate. Use trivial, default-constructible data such as std::uint8_t.
Sizes count elements. Zero capacity is rejected.

```cpp
#include <mem/bip_buffer.hpp>
#include <mem/ring_buffer.hpp>

mem::RingBuffer<std::uint8_t, 128, mem::Spsc> rx;
mem::BipBuffer<std::uint8_t, 256, mem::Spsc> tx;

bool send(std::uint8_t tag, std::span<const std::uint8_t> payload) {
    if (payload.size() >= tx.capacity())
        return false;
    auto r = tx.reserve(payload.size() + 1);
    if (!r)
        return false;
    auto dst = r.bytes();
    dst[0] = tag;
    for (std::size_t i = 0; i < payload.size(); ++i)
        dst[i + 1] = payload[i];
    return r.commit(dst.size());
}
```

- RingBuffer reserves only a contiguous suffix at the write cursor. Even an
  empty ring may need two writes. BipBuffer can leave a gap and restart at
  zero when the prefix fits. An empty BipBuffer can reserve all N elements.
  Neither buffer records message boundaries. An unused gap does not count in
  size(), so capacity() - size() need not fit in one reservation.
- reserve(n) requires n > 0. One producer lease at a time. A failed lease
  has an empty bytes() view. commit(k) publishes the first k initialized
  elements. An excessive k fails and keeps the lease active. commit(0),
  cancel() and scope exit discard unpublished changes without erasing them.
  The buffer must outlive the lease. Stop using the writable view on release.
- peek() returns the first contiguous readable span. Process it before
  consume(k), which accepts at most this span and invalidates the view.
  Repeat at wrap. push/pop transfer one element, write/read return the
  number transferred and may cross the boundary. Use disjoint caller buffers.
- Local (default) requires serialized access. Spsc permits one producer
  (reserve/commit/cancel/push/write) and one consumer (peek/consume/pop/read).
  size() and empty() are snapshots for either endpoint. No third observer.
  clear() requires both endpoints quiescent and fails during a reservation.
  No DMA coherency or multi-writer synchronization is provided.

## AVR C++20

Use [modern-avr GCC 14.2](https://github.com/modern-avr/toolchain/releases/tag/v14.2.0)
with its freestanding libstdc++ and -std=gnu++20. For PlatformIO use
[modern-avr/platform](https://github.com/modern-avr/platform) with the
board's default C++ standard flag removed. If Arduino.h comes first,
undefine min, max, abs and round macros before the C++ headers.

On classic 8-bit AVR, Spsc supports a single main/ISR pair. One-byte
indices (Ring up to 128, Bip up to 127) use volatile accesses with compiler
barriers. Wider indices use avr-libc ATOMIC_RESTORESTATE only around a
single load/store. No application critical-section callbacks are needed.
Other tested targets use lock-free C++ atomics with acquire/release.
Local buffers do not mask interrupts.

The avr20 job in [host.yml](../.github/workflows/host.yml) contains the
exact build and simulator commands. It exercises both widths, SREG restore,
COBS, CRC and serial::BufferedPort with simulated registers. A freestanding
application using virtual destructors must supply its C++ delete runtime.
The bare-metal test traps unexpected deletion. Arduino supplies the runtime.
This requirement does not apply to the standalone buffers.
