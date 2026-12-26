#include <timing/calendar.hpp>
#if MODE == 2
#include "reference.hpp"
#elif MODE == 3
#include <timing/software_clock.hpp>
#endif

using namespace timing;

volatile Timestamp g_input = 1709164800;
volatile Timestamp g_output;
Calendar g_result;

[[gnu::noinline]] Calendar decodeTime(Timestamp t)
{
#if MODE == 1
    return toCalendar(t);
#elif MODE == 2
    return reference::decode(t);
#else
    return {std::uint16_t(t)};
#endif
}

[[gnu::noinline]] Timestamp encodeTime(const Calendar& c)
{
#if MODE == 1
    return toTimestamp(c);
#elif MODE == 2
    return reference::encode(c);
#else
    return c.year;
#endif
}

#if MODE == 3
[[gnu::noinline]] Timestamp readTime(const IClock& source)
{
    return source.now();
}
#endif

#ifdef ESP_TARGET
extern "C" void app_main()
#else
int main()
#endif
{
    g_result = decodeTime(g_input);
    g_output = encodeTime(g_result);
#if MODE == 3
    SoftwareClock clock;
    (void)clock.set(g_input, 0);
    clock.process(std::uint32_t(g_input));
    g_output = readTime(clock);
#endif
}
