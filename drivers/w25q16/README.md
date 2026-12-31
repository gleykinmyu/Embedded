# W25Q16JV

Link `w25q16` and include `<w25q16/w25q16.hpp>`. Supply a configured
8-bit SPI device and two non-null callbacks. One task owns the flash for
the whole operation. The memory driver does not include HAL or RTOS headers.

```cpp
#include <w25q16/w25q16.hpp>

io::Status inspect(io::ISpiDevice& spi, misc::TimeFunctions time, io::Bytes header) {
    w25q16::Flash flash(spi, time);
    const auto status = flash.probe(100);
    if (status != io::Status::Ok) return status;
    return flash.read(0, header, 50);
}
```

Run [flash_read](../../examples/flash_read.cpp) with the [host examples](../../examples/README.md)
to exercise this sequence without a board. For STM32F407 see the
[GPIO and SPI setup](../../platform/stm32f4/README.md).

Keep a single instance for normal use. Call probe after power-up, replacement
or bus recovery. It waits for readiness and checks JEDEC EF 40 15. Failed
probes invalidate the previous identification. The driver assumes ordinary
three-byte SPI mode, a 2 MiB device and nonempty buffers.

- read accepts any range within the device.
- programPage accepts up to 256 bytes within one page. The caller must
  ensure the data can be programmed without changing zeros back to ones.
- eraseSector requires a 4096-byte aligned byte address.
- Check application permission separately before every page or sector.
  The driver does not erase automatically, retry a mutation or unprotect
  the device. It neither selects a partition nor manages the journal.

Every operation takes a finite millisecond budget including initial readiness.
Zero returns Timeout for a valid ready device without SPI traffic. Polls release
CS before delayMs. The clock must advance while waiting. Deadlines are exact across tick
zero. Budgets above `io::ITransfer::kMaxTimeout` (0x3fffffff ms) return
`InvalidArgument` before SPI traffic. Scheduling and safe bus cleanup can
delay return.

Program and erase check WEL, wait for WIP to clear and verify the entire
requested range in 64-byte reads. Include verification in the budget. A
mismatch returns DataError. A failure after Write Enable can leave WEL set,
and a timeout can leave the chip busy or data partially changed. Do not issue
raw commands or blindly retry. Recover the bus if needed, wait for readiness
and inspect the affected data. A later operation polls WIP again.

## Cooperative partition access

Include `<w25q16/async.hpp>` and keep one `w25q16::Async` per initialized
`Partition`. Use the same monotonic clock for both. The caller owns the
chip, the partition and the operation until completion. Call begin with
a direction, first logical sector, byte span (512 to 4096 bytes in whole
sectors) and one finite timeout. On Ok call poll until it no longer returns
WouldBlock. Service other work between polls. When waiting() is true the
next check can wait until a timer tick. There is no sleep in poll.

The worker copies writes to 4096 bytes of private storage and borrows
the destination of reads. On transport reset keep calling poll(true).
This drops read delivery and finishes accepted writes, including restoring
other pages after sector erase. The partition rejects synchronous access
while pending. Do not call Flash directly or release the worker during a
request. Errors fault the partition. Inspect media before reinitializing.

SPI bus transfers themselves use the synchronous ISpiDevice contract.
Each poll reads at most 512 data bytes or programs one 256-byte page.
The worker verifies the complete modified sector before reporting success.
This is neither a power-loss journal nor a volatile write-back cache.
