# Buffered UART

Link serial20, cobs20 and crc20 for this example. The extra methods belong
to BufferedPort. IPort and ordinary read/write clients remain unchanged.
Use one application owner and one UART ISR. Configure eight data bits for
binary TX. Seven-bit mode supports ordinary write only.

```cpp
#include <serial/buffered_port.hpp>
#include <cobs/codec.hpp>
#include <crc/iso_hdlc.hpp>

template<class Port>
bool send(Port& port, cobs::Input payload) {
    if (payload.size() > SIZE_MAX - 4)
        return false;
    auto bound = cobs::maxFrameSize(payload.size() + 4);
    if (!bound)
        return false;
    auto slot = port.reserve(bound.value);
    if (!slot)
        return false;
    cobs::Encoder tx(slot.span());
    if (tx.write(payload) != cobs::Status::Ok)
        return false;
    auto crc32 = crc::crc32IsoHdlc(payload);
    for (unsigned i = 0; i < 4; ++i)
        if (tx.write(std::uint8_t(crc32 >> (8 * i))) != cobs::Status::Ok)
            return false;
    auto frame = tx.finish();
    return frame && slot.commit(frame.value);
}

template<class Port, class Handler>
void receive(Port& port, cobs::Decoder& rx, Handler handle) {
    for (;;) {
        auto bytes = port.peek();
        if (bytes.empty())
            return;
        auto event = rx.feed(bytes);
        if (!port.consume(event.consumed))
            return;
        if (event.status != cobs::Status::NeedMore)
            handle(event);
    }
}
```

TX writes directly into the ring, including across wrap. reserve(n) is
all-or-nothing. A live lease blocks competing writes, close, discardTx and
reconfiguration. commit(k) publishes the initialized prefix and enables TX
interrupts for k > 0. Excessive k leaves the lease active. Scope exit or
cancel discards unpublished bytes. Publication does not imply wire completion.
Do not retain spans after release. The port must outlive its lease.

RX borrows the ring until consume. The decoder owns no storage. Keep its
external payload buffer alive and handle events before the next feed/reset.
Validate the four-byte little-endian trailer before accepting a Frame.
The example assumes a healthy line. peek does not report or clear faults.
Check status()/takeErrors() in the owner. On known loss discard suspect
queued input with discardRx(), call rx.discardUntilDelimiter() and wait
for a fresh boundary. See [loopback](../cobs20/tests/split.cpp).
