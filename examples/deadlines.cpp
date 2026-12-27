#include <mem/array.hpp>
#include <timing/timeout.hpp>
#include <cstdio>

int main() {
    constexpr auto delays =
        mem::makeArray<3>([](std::size_t i) { return static_cast<std::uint32_t>(10 * (i + 1)); });
    timing::Timeout timers[delays.size()];
    constexpr std::uint32_t start = UINT32_MAX - 15;
    for (std::size_t i = 0; i < delays.size(); ++i)
        timers[i].start(start, delays[i]);

    unsigned fired = 0;
    for (std::uint32_t ms = 0; ms <= 40; ++ms) {
        for (std::size_t i = 0; i < delays.size(); ++i) {
            if (!timers[i].timedOut(start + ms))
                continue;
            if (ms != delays[i])
                return 1;
            std::printf("Channel %zu fired at +%u ms\n", i, unsigned(ms));
            timers[i].stop();
            ++fired;
        }
    }
    return fired == delays.size() ? 0 : 2;
}
