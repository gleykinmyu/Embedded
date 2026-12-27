# task20 · queues and notifications

Use a queue for the data and an event bit to wake its consumer. Several
successful pushes may produce one wakeup. Drain the queue on each wakeup.

## One receiver, multiple producers

```cpp
#include <task/events.hpp>
#include <task/queue.hpp>

enum class Signal : std::uint32_t { Data = 1, Stop = 2 };
task::Events<Signal> events;
task::Queue<int, 4> inbox{events.notifier<Signal::Data>()};

bool post(int value) {
    return inbox.push(value);
}

void receive(void (*consume)(int)) {
    for (;;) {
        const auto flags = events.wait();
        if (flags.has(Signal::Data) || flags.has(Signal::Stop)) {
            int value;
            while (inbox.pop(value))
                consume(value);
        }
        if (flags.has(Signal::Stop))
            return;
    }
}
```

On FreeRTOS bind the receiver before starting producers. For shutdown, stop
and join producers first, then call `events.notify(Signal::Stop)`. Wait for
the receiver to exit before destroying the queue and then the events.
See the [UI example](examples/ui.cpp) and [job dispatch example](examples/jobs.cpp).

## Queue and notification contracts

- `Queue<T, N>` stores exactly N copies of a trivially copyable T in FIFO
  order. N must be positive. A pointer payload leaves ownership and lifetime
  of the pointed-to object with the application.
- `push` returns false when full, without notifying. The caller decides
  whether to retry, report or discard. `pop` returns false when empty and
  leaves the output unchanged. Neither call waits for space or data.
  Desktop operations may wait for the internal mutex.
- Every successful push invokes the optional `Notify` synchronously in the
  producer after insertion and release of the queue lock. A consumer may
  already have removed the item by then. Keep the callback short and safe
  for concurrent producers. A default `Notify` does nothing.
- `Notify::bind` borrows its target, including when created by
  `Events::notifier`. Keep the target at a stable address until the last
  possible invocation returns.
- `Mutex` is non-recursive. `Guard` locks on construction and unlocks on
  destruction. Avoid holding a lock across a wait or a push if the receiver
  or notification callback needs that lock.

## Events and time

Use a scoped enum with underlying type `std::uint32_t` and distinct nonzero
bits. Pending bits combine by OR. Zero has no effect. One designated receiver
calls `wait`. A successful wait consumes all returned bits together. Test
each relevant bit independently. `Flags::has(mask)` matches **any** bit in
the mask. A wakeup with an empty queue is safe. If a consumer processes a
bounded batch, arrange another wakeup before sleeping with work pending.

`wait(0)` polls, `wait(ms)` returns empty flags on timeout, and `wait()`
uses `task::kForever` (UINT32_MAX). FreeRTOS rounds a positive finite
millisecond count up to ticks and caps it at `portMAX_DELAY - 1`. Tick
phase and scheduling affect elapsed time. This API has its own wait range.
Device transactions reject indefinite waits.

## Backend setup

Link `task20` and select exactly one definition consistently across the
application. Use the ordinary APIs from thread or task context. For an ISR
use only Events::notifyFromISR, signalFromISR<Bit> or a callback built with
notifierFromISR<Bit>(). The callback type is still Notify, so the caller
must keep task and ISR callbacks separate. Bind the receiving task before
enabling IRQs. Use only FreeRTOS syscall-safe IRQ priorities. On Desktop
the ISR methods simulate delivery from an ordinary thread.

waitForNotification(ms) consumes all flags on the selected index. Reserve a
separate index for a synchronous driver using this helper. Never share that
index with application events.

| Backend | Integration |
| --- | --- |
| `TASK20_DESKTOP` | Supply C++ threading support. Events use a condition variable and need no binding. |
| `TASK20_FREERTOS` | Supply kernel headers, configuration and libraries. Queue and Mutex use static allocation. Enable mutexes for Mutex. |

For FreeRTOS Events, enable task notifications and `INCLUDE_vTaskSuspend`.
Enable either `INCLUDE_xTaskGetCurrentTaskHandle` or mutexes. Reserve one
notification index per receiver and event channel, including index zero if
used. Kernels without indexed notifications support only index zero. Do not
share that slot with other notification users.

Call `events.bind(receiverHandle)` once with a live handle. Publish the
binding through a startup barrier before any sender or waiter uses it.
Only that task may wait. Keep it alive until notifications cease.
The [kernel fixture](tests/kernel.cpp) binds before starting the scheduler.

Failed FreeRTOS contract checks call `std::abort()`. Examples include a
null or repeated binding, a wait from the wrong task, failed creation of
a queue or mutex, and a failed mutex release. Define the target's fatal
error policy when integrating the runtime.

See [job20](../job20/README.md) for the stricter capacity rule on completion queues.
