#include <timing/timeout.hpp>
#include <timing/stopwatch.hpp>
#include <timing/periodic_timer.hpp>
#include <type_traits>

using namespace timing;

static_assert(sizeof(Timeout) == 4);
static_assert(sizeof(Stopwatch) <= 8);
static_assert(sizeof(PeriodicTimer) == 8);
static_assert(!std::is_same_v<Timeout, TimeoutUs>);
static_assert(!std::is_same_v<Stopwatch, StopwatchUs>);
static_assert(!std::is_same_v<PeriodicTimer, PeriodicTimerUs>);
static_assert(sizeof(TimeoutUs) == sizeof(Timeout));
static_assert(sizeof(StopwatchUs) == sizeof(Stopwatch));
static_assert(sizeof(PeriodicTimerUs) == sizeof(PeriodicTimer));
static_assert(Timeout::unit == Unit::Milliseconds && TimeoutUs::unit == Unit::Microseconds);
static_assert([] {
    PeriodicTimerUs period;
    StopwatchUs watch;
    const auto start = UINT32_MAX - 3;
    TimeoutUs deadline(start, 6);
    watch.start(start);
    period.start(start, 2);
    return period.poll(2) == 3 && watch.elapsed(2) == 6 && deadline.remaining(1) == 1 &&
           deadline.timedOut(2);
}());

constexpr bool checkBudget(std::uint32_t start, std::uint32_t duration) {
    Timeout timer;
    if (timer.remaining(start))
        return false;
    timer.startOnce(start, duration);
    const auto copy = timer;
    const auto end = start + duration;
    timer.startOnce(start, 42);
    if (timer.remaining(start) != duration || copy.remaining(start) != duration)
        return false;
    if (duration && timer.remaining(end - 1) != 1)
        return false;
    if (timer.remaining(end) || timer.remaining(end + 1) || !timer.isRunning())
        return false;
    timer.startOnce(end, 42);
    if (!timer.timedOut(end) || !timer.timedOut(end + Timeout::kMaxDuration))
        return false;
    timer.stop();
    return !timer.remaining(start) && copy.remaining(start) == duration;
}

static_assert(checkBudget(0, 0));
static_assert(checkBudget(1, 0));
static_assert(checkBudget(UINT32_MAX, 1));
static_assert(Timeout::kMaxDuration == 0x3fffffffu);
static_assert(checkBudget(0, Timeout::kMaxDuration));
static_assert(checkBudget(0x40000001u, Timeout::kMaxDuration));
static_assert(checkBudget(0xc0000001u, Timeout::kMaxDuration));
static_assert(checkBudget(0x7fffffffu, 1));
static_assert(Timeout{0, 0}.timedOut(0));
static_assert(Timeout{0, Timeout::kMaxDuration + 1}.remaining(0) == Timeout::kMaxDuration);
static_assert(Timeout{UINT32_MAX, UINT32_MAX}.remaining(UINT32_MAX) == Timeout::kMaxDuration);

constexpr int exercise(std::uint32_t now) {
    Timeout timeout;
    if (timeout.isRunning() || timeout.timedOut(now))
        return 1;
    timeout.startOnce(now, 25);
    timeout.startOnce(now + 5, 100);
    if (timeout.timedOut(now + 24) || !timeout.timedOut(now + 25))
        return 2;
    if (!timeout.timedOut(now + 26) || !timeout.isRunning())
        return 3;
    timeout.stop();
    if (timeout.timedOut(now + 30))
        return 4;
    timeout.start(UINT32_MAX, 1);
    if (!timeout.timedOut(0) || !timeout.timedOut(1))
        return 5;
    timeout.start(42, 0);
    if (!timeout.timedOut(42) || !timeout.timedOut(42 + Timeout::kMaxDuration))
        return 6;

    Stopwatch watch;
    if (watch.isRunning() || watch.elapsed(now) || watch.stop(now))
        return 7;
    watch.start(now);
    if (!watch.isRunning() || watch.elapsed(now + 25) != 25)
        return 8;
    if (watch.stop(now + 30) != 30 || watch.stop(now + 50) != 30)
        return 9;
    if (watch.isRunning() || watch.elapsed(now + 100) != 30)
        return 10;
    watch.start(now + 110);
    if (watch.elapsed(now + 111) != 1)
        return 11;
    watch.reset();
    if (watch.isRunning() || watch.elapsed(now + 200))
        return 12;

    PeriodicTimer timer;
    if (timer.isRunning() || timer.poll(now))
        return 13;
    if (!timer.start(now, 10) || !timer.isRunning())
        return 14;
    if (timer.poll(now + 9) || timer.poll(now + 10) != 1 || timer.poll(now + 10))
        return 15;
    if (timer.poll(now + 47) != 3 || timer.poll(now + 49) || timer.poll(now + 50) != 1)
        return 16;
    if (timer.start(now, 0) || timer.poll(now + 50) || timer.isRunning())
        return 17;
    timer.start(now, 1);
    if (timer.poll(now - 1) != UINT32_MAX || timer.poll(now) != 1)
        return 18;
    timer.stop();
    if (timer.poll(now + 1))
        return 19;
    timer.start(UINT32_MAX - 1, 2);
    if (timer.poll(0) != 1 || timer.poll(1))
        return 20;
    return 0;
}

static_assert(exercise(0) == 0);
static_assert(exercise(UINT32_MAX - 9) == 0);

int main() {
    // Vary both the position of the wrap and the polling jitter at runtime.
    for (std::uint32_t i = 0; i < 1024; ++i) {
        const auto start = UINT32_MAX - i;
        if (!checkBudget(start, i) || !checkBudget(start, i + 1) || !checkBudget(start, i + 2))
            return 22;
        if (const int error = exercise(start))
            return error;
        PeriodicTimer timer;
        const auto period = i % 37 + 1;
        timer.start(start, period);
        std::uint32_t total = 0;
        for (std::uint32_t t = 0; t < 2000; t += 1 + (i + t) % 53) {
            total += timer.poll(start + t);
            if (total != t / period)
                return 21;
        }
    }
    return 0;
}
