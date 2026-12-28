#include "check.hpp"
#include <barrier>
#include <task/events.hpp>
#include <task/guard.hpp>
#include <thread>

enum class Bit : std::uint32_t { Zero, A, B, High = 1u << 31 };
using namespace task;
static_assert(!std::is_move_constructible_v<Guard> && !std::is_copy_constructible_v<Guard>);
static_assert(!std::is_copy_constructible_v<Mutex> && !std::is_move_constructible_v<Events<Bit>>);
static_assert(detail::ticks(0, 100, 65535) == 0 && detail::ticks(1, 100, 65535) == 1);
static_assert(detail::ticks(11, 100, 65535) == 2 && detail::ticks(65535, 1000, 65535) == 65534);
static_assert(detail::ticks(kForever - 1, UINT32_MAX, UINT32_MAX) == UINT32_MAX - 1);
static_assert(detail::ticks(kForever, 100, 65535) == 65535);
static_assert(detail::ticks(10, 100, 65535) == 1);
static_assert(detail::ticks(1, 1000, UINT32_MAX) == 1);
static_assert(detail::ticks(0x80000000u, 1000, UINT32_MAX) == 0x80000000u);
static_assert(detail::ticks(kForever - 1, 1000, UINT32_MAX) == UINT32_MAX - 1);
static_assert(detail::ticks(kForever, 1000, UINT32_MAX) == UINT32_MAX);

int main() {
    Mutex m;
    int n = 0;
    std::barrier start(2);
    auto increment = [&] {
        Guard g(m);
        if (++n % 2)
            return;
        CHECK(n % 2 == 0);
    };
    auto run = [&] {
        start.arrive_and_wait();
        for (int i = 0; i < 30000; ++i)
            increment();
    };
    std::thread other(run);
    run();
    other.join();
    CHECK(n == 60000);
    Events<Bit> e;
    auto irq = e.notifierFromISR<Bit::High>();
    irq();
    CHECK(e.wait(0).has(Bit::High));
    e.notifyFromISR(Bit::A);
    e.waitForNotification(0);
    CHECK(!e.wait(0).has(Bit::A));
    auto a = e.notifier<Bit::A>();
    a();
    a();
    e.notify(Bit::High);
    auto f = e.wait(0);
    CHECK(f.has(Bit::A) && f.has(Bit::High) && !f.has(Bit::B) && !f.has(Bit::Zero));
    e.notify(Bit::Zero);
    auto t = std::chrono::steady_clock::now();
    f = e.wait(25);
    CHECK(!f.has(Bit::A) && !f.has(Bit::High));
    CHECK(std::chrono::steady_clock::now() - t >= std::chrono::milliseconds(20));
    std::thread sender([&] {
        start.arrive_and_wait();
        e.notify(Bit::B);
        start.arrive_and_wait();
        a();
        start.arrive_and_wait();
    });
    start.arrive_and_wait();
    CHECK(e.wait().has(Bit::B));
    start.arrive_and_wait();
    start.arrive_and_wait();
    CHECK(e.wait(1).has(Bit::A));
    CHECK(!e.wait(0).has(Bit::A));
    sender.join();
}
