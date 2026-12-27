#include "check.hpp"
#include <atomic>
#include <barrier>
#include <task/events.hpp>
#include <task/queue.hpp>
#include <thread>

struct Item {
    int source, seq;
};
enum class Bit : std::uint32_t { Data = 1 };
struct Sink {
    int calls = 0;
    bool drain = false;
    task::Queue<int, 2> q{task::Notify::bind<Sink, &Sink::signal>(*this)};
    void signal() noexcept {
        ++calls;
        int value = 0;
        if (drain)
            CHECK(q.pop(value) && value == 42);
    }
};
static_assert(!std::is_move_constructible_v<task::Queue<int, 2>>);
int main() {
    task::Queue<int*, 1> single;
    int a = 1, b = 2;
    int* p = &b;
    CHECK(!single.pop(p) && p == &b);
    CHECK(single.push(&a) && !single.push(&b) && single.pop(p) && p == &a);
    task::Queue<Item, 3> fifo;
    for (int i = 0; i < 500; ++i) {
        for (int j = 0; j < 3; ++j)
            CHECK(fifo.push({i, j}));
        CHECK(!fifo.push({0, 0}));
        Item item{};
        for (int j = 0; j < 3; ++j)
            CHECK(fifo.pop(item) && item.source == i && item.seq == j);
        CHECK(!fifo.pop(item) && item.seq == 2);
    }
    Sink sink;
    CHECK(sink.q.push(1) && sink.q.push(2) && !sink.q.push(3) && sink.calls == 2);
    CHECK(sink.q.pop(a) && sink.q.pop(b) && sink.calls == 2);
    sink.drain = true;
    CHECK(sink.q.push(42) && sink.calls == 3);

    task::Events<Bit> events;
    task::Queue<Item, 31> q(events.notifier<Bit::Data>());
    constexpr int kCount = 10000, kThreads = 4;
    std::barrier start(kThreads + 1);
    std::thread threads[kThreads];
    int accepted[kThreads]{}, received[kThreads]{};
    for (int i = 0; i < kThreads; ++i)
        threads[i] = std::thread([&, i] {
            start.arrive_and_wait();
            for (int j = 0; j < kCount; ++j) {
                while (!q.push({i, j}))
                    std::this_thread::yield();
                ++accepted[i];
            }
        });
    start.arrive_and_wait();
    Item msg{};
    for (int total = 0; total < kCount * kThreads;) {
        CHECK(events.wait(5000).has(Bit::Data));
        while (q.pop(msg)) {
            CHECK(msg.source >= 0 && msg.source < kThreads);
            CHECK(received[msg.source]++ == msg.seq);
            ++total;
        }
    }
    for (auto& t : threads)
        t.join();
    for (int i = 0; i < kThreads; ++i)
        CHECK(accepted[i] == kCount && received[i] == accepted[i]);
    CHECK(!q.pop(msg));
}
