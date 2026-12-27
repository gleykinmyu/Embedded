#ifdef NDEBUG
#undef NDEBUG
#endif
#include "reference.hpp"
#include <timing/software_clock.hpp>
#include <cassert>
#include <random>
#include <thread>

using namespace timing;

static_assert(!isLeapYear(1900) && isLeapYear(2000) && isLeapYear(2024));
static_assert(isLeapYear(2028) && !isLeapYear(2100) && isLeapYear(2400));
static_assert(!daysInMonth(2024, Month(13)) && !daysInMonth(1, Month::None));
static_assert(valid({2400, Month::February, 29}) && !valid({2100, Month::February, 29}));

void check(Timestamp t, Calendar expected) {
    const auto c = toCalendar(t);
    assert(c.year == expected.year && c.month == expected.month && c.day == expected.day);
    assert(c.hour == expected.hour && c.minute == expected.minute && c.second == expected.second);
    assert(c.weekday == expected.weekday);
    assert(toTimestamp(c) == t);
    expected.weekday = Weekday(255);
    assert(toTimestamp(expected) == t);
}

void calendarTests() {
    for (auto c : {Calendar{}, Calendar{2024, Month::April, 31}, Calendar{2000, Month(13), 1},
                   Calendar{2024, Month::May, 0}, Calendar{2024, Month::May, 1, 24},
                   Calendar{2024, Month::May, 1, 0, 60}, Calendar{2024, Month::May, 1, 0, 0, 60}})
        assert(!valid(c) && !toTimestamp(c) && !reference::encode(c));
    assert(valid({1900, Month::January, 1}) && !toTimestamp({1969, Month::December, 31}));
    assert(!toTimestamp({1970, Month::January, 1}));
    check(0, {});
    check(1, {1970, Month::January, 1, 0, 0, 1, Weekday::Thursday});
    check(946684800, {2000, Month::January, 1, 0, 0, 0, Weekday::Saturday});
    check(1709164800, {2024, Month::February, 29, 0, 0, 0, Weekday::Thursday});
    check(2147483648u, {2038, Month::January, 19, 3, 14, 8, Weekday::Tuesday});
    check(UINT32_MAX, {2106, Month::February, 7, 6, 28, 15, Weekday::Sunday});
    const Calendar next{2106, Month::February, 7, 6, 28, 16, Weekday::Sunday};
    assert(valid(next) && !reference::encode(next));
#ifdef TIME20_TIMESTAMP64
    check(4294967296ull, next);
    check(13574563200ull, {2400, Month::February, 29, 0, 0, 0, Weekday::Tuesday});
    check(2005949145599ull, {65535, Month::December, 31, 23, 59, 59, Weekday::Tuesday});
    for (Timestamp t :
         {Timestamp{2005949145600ull}, Timestamp{UINT64_MAX}, (Timestamp{1} << 32) * 86400 + 1}) {
        const Calendar c = toCalendar(t);
        assert(!c.year && c.month == Month::None && !c.day && !c.hour && !c.minute && !c.second &&
               c.weekday == Weekday::None);
    }
    // Walk every civil day independently of the March-based conversion.
    constexpr unsigned kLengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    Timestamp noon = 43200;
    unsigned weekday = 4;
    for (unsigned y = 1970; y <= 65535; ++y) {
        const bool leap = y % 4 == 0 && (y % 100 != 0 || y % 400 == 0);
        for (unsigned m = 1; m <= 12; ++m) {
            const unsigned length = kLengths[m - 1] + (m == 2 && leap);
            for (unsigned day = 1; day <= length; ++day) {
                check(noon,
                      {std::uint16_t(y), Month(m), std::uint8_t(day), 12, 0, 0, Weekday(weekday)});
                noon += 86400;
                weekday = weekday % 7 + 1;
            }
        }
        const Calendar end{std::uint16_t(y), Month::December, 31, 23, 59, 59};
        const auto t = (365ull * y + y / 4 - y / 100 + y / 400 - 719162) * 86400 - 1;
        assert(toTimestamp(end) == t && toCalendar(t).year == y);
        if (y < 65535)
            assert(toCalendar(t + 1).year == y + 1);
    }
#else
    assert(!toTimestamp(next));
#endif
    auto compare = [](std::uint32_t t) {
        const auto c = reference::decode(t);
        assert(reference::encode(c) == t);
        check(t, c);
    };
    for (std::uint64_t t = 0; t <= UINT32_MAX; t += 86400) {
        compare(t ? t : 1);
        if (t + 86399 <= UINT32_MAX)
            compare(t + 86399);
    }
    std::mt19937 random(42);
    for (int i = 0; i < 100000; ++i)
        compare(random());
}

void clockTests() {
    SoftwareClock clock;
    IAdjustableClock& api = clock;
    assert(!NullClock{}.now() && !api.now());
    assert(api.set(8));
    clock.process(6000);
    clock.process(6999);
    assert(api.now() == 8 && api.set(20));
    clock.process(7000);
    assert(api.now() == 20);
    clock.process(7999);
    clock.process(7999);
    assert(api.now() == 21);
    assert(clock.set(10, UINT32_MAX - 499));
    clock.process(500);
    assert(api.now() == 11);
    clock.process(1499);
    clock.process(1498);
    assert(api.now() == 11 + (UINT32_MAX + 999ull) / 1000);
    clock.process(2204);
    assert(api.now() == 11 + (UINT32_MAX + 1705ull) / 1000);
    assert(api.set(0));
    clock.process(21000);
    assert(!api.now() && api.set(2));
    std::uint64_t total = 0;
    std::mt19937 random(123);
    for (int i = 0; i < 50000; ++i) {
        total += random() % 10000000;
        clock.process(std::uint32_t(21000 + total));
        assert(api.now() == 2 + total / 1000);
    }
    assert(clock.set(std::numeric_limits<Timestamp>::max(), 0));
    clock.process(999);
    assert(api.now() == std::numeric_limits<Timestamp>::max());
    clock.process(1000);
    clock.process(5000);
    assert(!api.now());
    constexpr auto kMax = std::numeric_limits<Timestamp>::max();
    assert(api.set(kMax - 2));
    clock.process(7000);
    assert(api.now() == kMax);
    assert(clock.set(kMax - 1, 0));
    clock.process(3000);
    assert(!api.now());
    assert(api.set(1));
    clock.process(4000);
    assert(api.now() == 2);
    SoftwareClock late;
    assert(late.set(4, 4000));
    late.process(5999);
    assert(late.now() == 5 && late.set(6, 10));
    late.process(11);
    assert(late.now() == 6);
    SoftwareClock uninitialized;
    uninitialized.process(123);
    assert(uninitialized.set(1));
    uninitialized.process(1123);
    assert(uninitialized.now() == 2 && uninitialized.set(0, 30) && !uninitialized.now());
}

void readers() {
    SoftwareClock clock;
    constexpr Timestamp kA = std::numeric_limits<Timestamp>::max() / 3;
    constexpr Timestamp kB = kA * 2;
    assert(clock.set(kA));
    std::atomic<int> ready{0};
    std::atomic<int> observed{0};
    std::atomic<bool> done{false};
    auto read = [&] {
        bool sawAdvance = false;
        ++ready;
        do {
            auto t = clock.now();
            assert(t == kA || t == kB || t == kB + 1);
            if (!sawAdvance && t == kB + 1) {
                sawAdvance = true;
                ++observed;
            }
        } while (!done.load());
    };
    std::thread a(read), b(read), c(read);
    while (ready.load() != 3)
        std::this_thread::yield();
    assert(clock.set(kB, 0));
    clock.process(1000);
    while (observed.load() != 3)
        std::this_thread::yield();
    for (int i = 0; i < 200000; ++i) {
        assert(clock.set(i % 2 ? kA : kB));
        if (i % 2 == 0)
            clock.process(std::uint32_t(i / 2 + 2) * 1000);
    }
    done = true;
    a.join();
    b.join();
    c.join();
}

int main() {
    calendarTests();
    clockTests();
    readers();
}
