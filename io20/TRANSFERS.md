# Synchronous transactions on configured devices

Link `io20` or add `io20/include`, `misc20/include` and `time20/include`.
The transaction headers are independent of the filesystem, OS and hardware abstraction layer.

## Application code

Pass a configured device into a driver. The adapter owns the bus configuration,
address or chip-select policy. One call describes one transaction.

```cpp
#include <io/spi.hpp>
#include <io/i2c.hpp>

io::Status readFlash(io::ISpiDevice& flash, io::Bytes dst, misc::Millis ms) {
    const std::uint8_t command[]{0x03, 0x12, 0x30, 0x00};
    return flash.transfer({
        io::Transfer::write(command),
        io::Transfer::read(dst)
    }, ms);
}

io::Status readRegister(io::II2cDevice& sensor, std::uint8_t reg,
                        io::Bytes dst, misc::Millis ms) {
    return sensor.writeRead({&reg, 1}, dst, ms);
}
```

The first example sends a three-byte address after the read opcode. CS stays
active during the following read. The second example uses a repeated START
between writing the register index and reading its contents.

Use `io::ITransfer&` when a driver only needs the common contract. Use
`transfer(std::span<const io::Transfer>, ms)` for a reusable array of segments.
Descriptors borrow their buffers. Keep all of them alive until return.
One segment stores two pointers and one byte count (12 bytes on Cortex-M4).

| Segment | Wire operation |
| --- | --- |
| write(src) | Transmit the bytes in src |
| read(dst) | Receive into dst |
| exchange(src, dst) | Simultaneous transmit and receive with equal lengths |

Empty lists, empty segments, length mismatches and partial overlap within an
exchange return InvalidArgument before the adapter runs. In-place exchange is
valid. SPI also provides `exchange(buffer, ms)`. For each byte the adapter
must transmit the original value before overwriting it. I2C rejects any
exchange with Unsupported before starting the transaction.

## Implementing an adapter

- Override the private virtual `doTransfer(Segments, misc::Millis) noexcept`
  for SPI or a generic device. I2C uses `doI2cTransfer` after a final
  validation pass. The common public methods return io::Status.
- Check all hardware limits and direction sequences before sending anything.
  Return Unsupported when the device cannot honor a required operation.
  Keep ownership of the bus through all segments. Each call is independent.
- On SPI, assert CS once, discard incoming data on writes and use the
  configured dummy byte on reads. A segment boundary may pause the clock.
  Configure any stricter timing requirements in the adapter.
- On I2C, continue adjacent same-direction segments without readdressing.
  Change direction with a repeated START. End the transaction with STOP
  under normal operation. Follow controller recovery rules on error.
- The adapter receives one budget for the call. Count lock acquisition,
  setup and all segments against that budget from adapter entry. Do not
  restart it per segment. Zero permits immediate completion only. Return
  Timeout without starting work that needs waiting. The common entry point
  rejects values above `timing::Timeout::kMaxDuration` (0x3fffffff ms),
  including infinite waits. This replaces the former 0x7fffffff ms limit.
  Direct timer starts saturate at the maximum. Transactions reject oversized
  budgets before calling the device.
- Return Ok only on complete success. On any return, release the bus and
  stop all access to descriptors and buffers, including DMA. Safe cleanup
  may exceed the requested duration. A failure after starting can leave
  received data incomplete or the device changed. Check device state before
  retrying an operation with side effects.

The portable tests use deterministic bus models. The hardware driver must
verify timing, electrical behavior and DMA cancellation on the target.
