#include <timing/software_clock.hpp>
#include <timing/calendar.hpp>

int main()
{
    timing::SoftwareClock clock;
    if (!clock.set(timing::toTimestamp({2024, timing::Month::January, 1})))
        return 1;
    const timing::IClock& source = clock;
    for (unsigned ms = 0; ms <= 2000; ms += 10) {
        clock.process(ms); // Replace ms with the application's monotonic tick.
        if (timing::toCalendar(source.now()).second != ms / 1000)
            return 1;
    }
    return 0;
}
