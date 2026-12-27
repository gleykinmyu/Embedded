#pragma once

#include <timing/timestamp.hpp>
#include <limits>

namespace timing {

enum class Month : std::uint8_t {
    None = 0,
    January,
    February,
    March,
    April,
    May,
    June,
    July,
    August,
    September,
    October,
    November,
    December
};

enum class Weekday : std::uint8_t {
    None = 0,
    Monday,
    Tuesday,
    Wednesday,
    Thursday,
    Friday,
    Saturday,
    Sunday
};

struct Calendar {
    std::uint16_t year = 0;
    Month month = Month::None;
    std::uint8_t day = 0;
    std::uint8_t hour = 0;
    std::uint8_t minute = 0;
    std::uint8_t second = 0;
    Weekday weekday = Weekday::None;
};

[[nodiscard]] constexpr bool isLeapYear(std::uint16_t year) noexcept {
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

[[nodiscard]] constexpr std::uint8_t daysInMonth(std::uint16_t year, Month month) noexcept {
    if (month < Month::January || month > Month::December)
        return 0;
    if (month == Month::February)
        return 28 + isLeapYear(year);
    return month == Month::April || month == Month::June || month == Month::September ||
                   month == Month::November
               ? 30
               : 31;
}

[[nodiscard]] constexpr bool valid(const Calendar& c) noexcept {
    return c.year && c.day && c.day <= daysInMonth(c.year, c.month) && c.hour < 24 &&
           c.minute < 60 && c.second < 60;
}

namespace detail {

// Count days from March 1 of year zero, placing leap days at year end.
// In each five-month group starting in March or August there are 153 days.
constexpr std::uint32_t serialDay(unsigned year, unsigned month, unsigned day) noexcept {
    year -= month <= 2;
    const unsigned marchMonth = month > 2 ? month - 3 : month + 9;
    return year * 365 + year / 4 - year / 100 + year / 400 + (153 * marchMonth + 2) / 5 + day - 1;
}

inline constexpr auto kEpoch = serialDay(1970, 1, 1);
inline constexpr auto kLastDay = serialDay(65535, 12, 31) - kEpoch;
inline constexpr unsigned kDaySeconds = 86400;

} // namespace detail

[[nodiscard]] inline Timestamp toTimestamp(const Calendar& c) noexcept {
    if (c.year < 1970 || !valid(c))
        return kUnknownTime;
    const auto days = detail::serialDay(c.year, unsigned(c.month), c.day) - detail::kEpoch;
    const auto seconds = c.hour * 3600u + c.minute * 60u + c.second;
    constexpr auto kMax = (std::numeric_limits<Timestamp>::max)();
    if (days > (kMax - seconds) / detail::kDaySeconds)
        return kUnknownTime;
    return Timestamp(days) * detail::kDaySeconds + seconds;
}

[[nodiscard]] inline Calendar toCalendar(Timestamp t) noexcept {
    const auto days = t / detail::kDaySeconds;
    if (!t || days > detail::kLastDay)
        return {};

    // Split into 400-year eras, centuries, four-year groups and years.
    // The last leap day of a group belongs to its final year.
    unsigned d = unsigned(days) + detail::kEpoch;
    unsigned year = d / 146097 * 400;
    d %= 146097;
    const unsigned century = d == 146096 ? 3 : d / 36524;
    d -= century * 36524;
    year += century * 100 + d / 1461 * 4;
    d %= 1461;
    const unsigned single = d == 1460 ? 3 : d / 365;
    d -= single * 365;
    year += single;
    const unsigned m = (5 * d + 2) / 153;
    const unsigned s = unsigned(t % detail::kDaySeconds);
    return {std::uint16_t(year + (m >= 10)),
            Month(m < 10 ? m + 3 : m - 9),
            std::uint8_t(d - (153 * m + 2) / 5 + 1),
            std::uint8_t(s / 3600),
            std::uint8_t(s / 60 % 60),
            std::uint8_t(s % 60),
            Weekday((unsigned(days) + 3) % 7 + 1)};
}

} // namespace timing
