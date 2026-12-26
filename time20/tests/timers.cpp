#include <timing/timeout.hpp>
#include <timing/stopwatch.hpp>
#include <timing/periodic_timer.hpp>

using namespace timing;

static_assert(sizeof(Timeout) == 4);
static_assert(sizeof(Stopwatch) <= 8);
static_assert(sizeof(PeriodicTimer) == 8);

constexpr int exercise(std::uint32_t now)
{
    Timeout timeout;
    if (timeout.isRunning() || timeout.timedOut(now)) return 1;
    timeout.startOnce(now, 25);
    timeout.startOnce(now + 5, 100);
    const bool adjusted = (now + 25u == 0);
    if (timeout.timedOut(now + 24) || timeout.timedOut(now + 25) == adjusted) return 2;
    if (!timeout.timedOut(now + 26) || !timeout.isRunning()) return 3;
    timeout.stop();
    if (timeout.timedOut(now + 30)) return 4;
    timeout.start(UINT32_MAX, 1);
    if (timeout.timedOut(0) || !timeout.timedOut(1)) return 5;
    timeout.start(42, 0);
    if (!timeout.timedOut(42) || timeout.timedOut(42 + 0x80000000u)) return 6;

    Stopwatch watch;
    if (watch.isRunning() || watch.elapsed(now) || watch.stop(now)) return 7;
    watch.start(now);
    if (!watch.isRunning() || watch.elapsed(now + 25) != 25) return 8;
    if (watch.stop(now + 30) != 30 || watch.stop(now + 50) != 30) return 9;
    if (watch.isRunning() || watch.elapsed(now + 100) != 30) return 10;
    watch.start(now + 110);
    if (watch.elapsed(now + 111) != 1) return 11;
    watch.reset();
    if (watch.isRunning() || watch.elapsed(now + 200)) return 12;

    PeriodicTimer timer;
    if (timer.isRunning() || timer.poll(now)) return 13;
    if (!timer.start(now, 10) || !timer.isRunning()) return 14;
    if (timer.poll(now + 9) || timer.poll(now + 10) != 1 || timer.poll(now + 10)) return 15;
    if (timer.poll(now + 47) != 3 || timer.poll(now + 49) || timer.poll(now + 50) != 1) return 16;
    if (timer.start(now, 0) || timer.poll(now + 50) || timer.isRunning()) return 17;
    timer.start(now, 1);
    if (timer.poll(now - 1) != UINT32_MAX || timer.poll(now) != 1) return 18;
    timer.stop();
    if (timer.poll(now + 1)) return 19;
    timer.start(UINT32_MAX - 1, 2);
    if (timer.poll(0) != 1 || timer.poll(1)) return 20;
    return 0;
}

static_assert(exercise(0) == 0);
static_assert(exercise(UINT32_MAX - 9) == 0);

int main()
{
    // Vary both the position of the wrap and the polling jitter at runtime.
    for (std::uint32_t i = 0; i < 1024; ++i) {
        const auto start = UINT32_MAX - i;
        if (const int error = exercise(start)) return error;
        PeriodicTimer timer;
        const auto period = i % 37 + 1;
        timer.start(start, period);
        std::uint32_t total = 0;
        for (std::uint32_t t = 0; t < 2000; t += 1 + (i + t) % 53) {
            total += timer.poll(start + t);
            if (total != t / period) return 21;
        }
    }
    return 0;
}
