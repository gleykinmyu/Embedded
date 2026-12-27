#include <cstdint>
#include <job/job.hpp>
#ifdef TASK20_FREERTOS
#include <FreeRTOS.h>

#include <task.h>
#endif
#ifdef REFERENCE
#include "platform.hpp"
namespace api = pums;
#else
#include <task/events.hpp>
#include <task/guard.hpp>
#include <task/queue.hpp>
namespace api = task;
#endif

enum class Bit : std::uint32_t { Work = 1, Done = 2 };
struct Message {
    std::uint32_t code, value;
};
using Jobs = api::Queue<job::IJob*, 4>;
using Adapter = job::Adapter<api::Queue, 4, 4>;
using Messages = api::Queue<Message, 8>;
#ifdef SIZES
char g_mutex[sizeof(api::Mutex)], g_guard[sizeof(api::Guard)], g_jobs[sizeof(Jobs)],
    g_adapter[sizeof(Adapter)], g_messages[sizeof(Messages)];
#ifndef REFERENCE
char g_events[sizeof(task::Events<Bit>)], g_notify[sizeof(task::Notify)];
#endif
#ifdef TASK20_DESKTOP
#include <cstdio>
int main() {
    std::printf("Mutex %zu Guard %zu Jobs %zu Adapter %zu Messages %zu\n", sizeof g_mutex,
                sizeof g_guard, sizeof g_jobs, sizeof g_adapter, sizeof g_messages);
#ifndef REFERENCE
    std::printf("Events %zu Notify %zu\n", sizeof g_events, sizeof g_notify);
#endif
}
#endif
#else
#ifdef STM32F407xx
extern "C" void abort() noexcept {
    for (;;) {
    }
}
#endif
struct Op {
    int execute() const { return 1; }
    void finish(const int& value) { result = value; }
    volatile int result = 0;
};

#ifdef ESP_PLATFORM
extern "C" void app_main() {
#else
void probeTask(void*) {
#endif
#ifdef BOUND
    static task::Events<Bit> events;
    events.bind(xTaskGetCurrentTaskHandle());
    static Jobs input(events.notifier<Bit::Work>()), done(events.notifier<Bit::Done>());
#else
    static Jobs input, done;
#endif
    static Messages messages;
    static api::Mutex mutex;
    Adapter worker(input), owner(done);
    Op op;
    using Job = job::Job<Op>;
    Job j(op, worker, owner, Job::Callback::create<Op, &Op::finish>(op));
    Message m{};
    {
        api::Guard guard(mutex);
        messages.push(m);
        messages.pop(m);
    }
    if (!j.submit())
        std::abort();
    job::IJob* p = nullptr;
#ifdef BOUND
    if (!events.wait(1).has(Bit::Work))
        std::abort();
#endif
    if (input.pop(p))
        p->run();
#ifdef BOUND
    if (!events.wait(1).has(Bit::Done))
        std::abort();
#endif
    if (done.pop(p))
        p->finish();
#ifdef STM32F407xx
    vTaskSuspend(nullptr);
}
int main() {
    static StaticTask_t tcb;
    static StackType_t stack[512];
    xTaskCreateStatic(probeTask, "probe", 512, nullptr, 1, stack, &tcb);
    vTaskStartScheduler();
#endif
}
#endif
