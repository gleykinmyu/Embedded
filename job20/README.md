# job20 · ownership and completion

A job carries a borrowed operation from its owner to a worker and returns
the result to the owner. The application supplies both queues and runs
both dispatch loops. Link `job20` and set `EMBEDDED_ETL_INCLUDE` to the
directory containing `etl/delegate.h`. The [runnable example](../task20/examples/jobs.cpp)
uses [task20](../task20/README.md) queues and events.

## One round trip

| Context | Action | State after the action |
| --- | --- | --- |
| Owner | Prepare inputs while idle, then call `submit()` | Accepted jobs are busy before the input queue can expose them. |
| Worker | Pop one pointer from the input queue and call `run()` once | The worker stores the result of `execute() const` and posts the job pointer to its completion queue. |
| Owner | Pop the returned pointer and call `finish()` once | The callback has returned and the job is idle again. |

A fast worker may finish execution before `submit()` returns.
Use a single owner context per job for `submit()`, `busy()` and `finish()`.
The busy flag is an ordinary bool. A custom queue must synchronize producers
and consumers so that inputs and results are visible after each handoff.
On successful `tryPush`, enqueue the job pointer exactly once. On failure,
leave it with the caller.

- A second submission while busy returns false. The original job remains
  busy, including during its callback. Schedule a retry after `finish()`
  returns if the callback requests another run.
- A full input queue rejects an idle job. `submit()` returns false, the job
  returns to idle and no completion follows for that attempt.
- A failed completion push calls `std::abort()` inside `run()`. An invalid
  callback also aborts at job construction. Report ordinary operation
  failures through the result. An exception escaping execution or callback
  delivery interrupts the normal completion sequence.

## Size the return queue

Count all jobs that can be accepted concurrently and return through the
same queue. Include queued work, running work and completions waiting for
delivery. Do not count a job twice. A conservative bound is one slot for
each distinct job object routed there. Reserve additional space for any
other traffic or dedicate the queue to completions.

For example, two read jobs and one write job can all finish before their
owner next runs. Reserve three return slots, even with a one-slot input
queue. The worker can repeatedly free that input slot. If two independent
workers target the same return queue, include jobs from both.

```cpp
#include <job/job.hpp>
#include <task/queue.hpp>

constexpr std::size_t reads = 2;
constexpr std::size_t writes = 1;
constexpr std::size_t required = reads + writes;
constexpr std::size_t capacity = 3;
task::Queue<job::IJob*, capacity> completed;
job::Adapter<task::Queue, capacity, required> replies{completed};

void deliverCompletions() {
    job::IJob* job;
    while (completed.pop(job))
        job->finish();
}
```

The adapter checks `N >= Required > 0` at compile time. Its default
`Required` is one. Supply the calculated bound explicitly. The adapter
cannot infer how many jobs share a queue. This example polls. With events,
drain the queue on each wakeup because repeated notification bits coalesce.

## Lifetime and shutdown

`Job<Operation>` stores a reference to the operation, a result object and
a delegate. The operation must be an lvalue. Keep the job, operation,
callback target, referenced buffers, adapters and underlying queues alive
and at stable addresses throughout the round trip. Freeze shared inputs
until every job using them has completed. The callback receives a reference
to job-owned storage. Copy the result if it must survive reuse of the job.

Stop submissions, keep workers and completion dispatchers running until
all accepted jobs have passed through `finish()`, then stop and join the
workers before releasing resources. A wait timeout in the owner does not
cancel an accepted job. See the [ownership and queue tests](tests/jobs.cpp).
