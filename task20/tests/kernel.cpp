#include "check.hpp"
#include <task/events.hpp>
#include <task/guard.hpp>
#include <task/queue.hpp>
enum class Bit : std::uint32_t { A = 1, B = 1u << 31 };
constexpr unsigned kSlot = configTASK_NOTIFICATION_ARRAY_ENTRIES - 1;
task::Events<Bit, kSlot> events;
auto sendA = events.notifier<Bit::A>();
task::Queue<int, 2> messages(sendA);
StaticSemaphore_t gateStore;
SemaphoreHandle_t gate;
StaticTask_t tasks[2];
StackType_t stacks[2][1024];

void receive(void*) {
    task::Mutex mutex;
    {
        task::Guard g(mutex);
    }
    CHECK(!events.wait(0).has(Bit::A));
    CHECK(!events.wait(5).has(Bit::A));
#if configTASK_NOTIFICATION_ARRAY_ENTRIES > 1
    CHECK(xTaskNotify(xTaskGetCurrentTaskHandle(), 4, eSetBits) == pdPASS);
#endif
    sendA();
    sendA();
    events.notify(Bit::B);
    auto flags = events.wait(0);
    CHECK(flags.has(Bit::A) && flags.has(Bit::B));
    CHECK(!events.wait(0).has(Bit::B));
#if configTASK_NOTIFICATION_ARRAY_ENTRIES > 1
    uint32_t other = 0;
    CHECK(xTaskNotifyWait(0, UINT32_MAX, &other, 0) == pdTRUE && other == 4);
#endif
    CHECK(messages.push(1) && messages.push(2));
    CHECK(events.wait(0).has(Bit::A));
    CHECK(!messages.push(3) && !events.wait(0).has(Bit::A));
    int msg = 0;
    CHECK(messages.pop(msg) && msg == 1 && messages.pop(msg) && msg == 2);
    CHECK(!messages.pop(msg) && msg == 2);
    CHECK(xSemaphoreGive(gate) == pdTRUE);
    CHECK(events.wait().has(Bit::A));
    CHECK(messages.pop(msg) && msg == 7);
    CHECK(events.wait(500).has(Bit::B));
    std::_Exit(0);
}
void send(void*) {
    // Receiver has higher priority and blocks before the next send.
    CHECK(xSemaphoreTake(gate, portMAX_DELAY) == pdTRUE);
    CHECK(messages.push(7));
    events.notify(Bit::B);
    vTaskSuspend(nullptr);
}
int main(int argc, char**) {
    if (argc > 1)
        sendA();
    gate = xSemaphoreCreateBinaryStatic(&gateStore);
    auto receiver = xTaskCreateStatic(receive, "receive", 1024, nullptr, 2, stacks[0], &tasks[0]);
    events.bind(receiver);
    CHECK(xTaskCreateStatic(send, "send", 1024, nullptr, 1, stacks[1], &tasks[1]));
    vTaskStartScheduler();
    return 1;
}
