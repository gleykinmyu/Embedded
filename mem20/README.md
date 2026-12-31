# Fixed-capacity buffers

Link `mem20`. RingBuffer owns all N elements and never allocates. Use
trivial data such as std::uint8_t. Sizes count elements. The index covers
two laps, so N must fit half the range of both size_t and uint32_t.

```cpp
#include <mem/ring_buffer.hpp>

mem::RingBuffer<std::uint8_t, 128, mem::Spsc> rx;
mem::RingBuffer<std::uint8_t, 256, mem::Spsc> tx;

bool send(std::uint8_t tag, std::span<const std::uint8_t> payload) {
    if (payload.size() >= tx.capacity())
        return false;
    auto r = tx.reserve(payload.size() + 1);
    if (!r)
        return false;
    auto dst = r.span();
    dst[0] = tag;
    for (std::size_t i = 0; i < payload.size(); ++i)
        dst[i + 1] = payload[i];
    return r.commit(dst.size());
}
```

## Migration and borrowing

RingBuffer replaces BipBuffer. A single reservation can now cross the end
of the array without leaving a gap. Replace `bytes()` with `span()`.
If a consumer requires contiguous memory, check `contiguous()` before
using `first()`. There is no guarantee of one contiguous allocation.

`mem::SplitSpan<T>` in `<mem/split_span.hpp>` borrows up to two disjoint
spans in logical order. The combined byte count must fit size_t. An empty
first segment is normalized away. Access segments with `first()` and
`second()`, or use indexing and `subspan(offset, count)` with the same
bounds preconditions as std::span. Conversion to const elements is implicit.
A const view object alone does not make mutable elements read-only.

- reserve(n) requires n > 0. One producer lease at a time. A failed lease
  has an empty span() view. commit(k) publishes the first k initialized
  elements. An excessive k fails and keeps the lease active. commit(0),
  cancel() and scope exit discard unpublished changes without erasing them.
  The buffer must outlive the lease. Stop using the writable view on release.
- peek() snapshots all published elements. Limit consume(k) to that
  snapshot and stop using the view on consume/read/pop/clear. consume
  checks the current readable count, which may have grown since peek.
  push/pop transfer one element. write/read return the count transferred.
  Use disjoint caller buffers. reserved() belongs to the producer.
- Local (default) requires serialized access. Spsc (single producer, single consumer) permits one producer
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
