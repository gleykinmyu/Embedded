# Interrupt driven USART stream

Link stm32f4_usart and supply the device define and CMSIS include paths.
UsartStream<Rx, Tx> implements io::IByteStream. The default ring capacities
are 256 and 32 bytes. Use nonzero powers of two. Storage belongs to the
instance. No heap or RTOS is needed.

The board owns GPIO alternate functions, clock, reset, NVIC and vector.
Construct the stream with a reference to the reset peripheral, then call
start(peripheralClockHz, baud) for 8N1 with oversampling by 16. Pass the APB
peripheral clock, not the doubled timer frequency. Forward the USART IRQ to
irq() and wake the foreground if it sleeps. Only one foreground caller may
use a stream. Foreground queue operations mask interrupts during bounded
copies. Keep buffers small for latency-sensitive systems.

A partial read or write returns WouldBlock and the transferred byte count.
sync() checks both the software queue and hardware TC. On receive overflow
or a line error, the next read discards the damaged queue and reports
Overflow or DataError. Reset the protocol parser at that point.
Disable the IRQ before stop(), which discards queued data. Wait for sync()
first when the final bytes must reach the wire.

See the [F407 loader](../../console20/bench/single/loader.cpp) for setup,
handoff and shared update ownership.
