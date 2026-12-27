#pragma once

#include <chrono>
#include <timing/calendar.hpp>

namespace reference {
using namespace timing;
using namespace std::chrono;

// Measurement and test oracle for the 32-bit interval only.
inline Calendar decode(std::uint32_t t) {
    if (!t)
        return {};
    const sys_seconds point{seconds{t}};
    const auto date = floor<days>(point);
    const year_month_day ymd{date};
    const hh_mm_ss hms{point - date};
    return {std::uint16_t(int(ymd.year())),       Month(unsigned(ymd.month())),
            std::uint8_t(unsigned(ymd.day())),    std::uint8_t(hms.hours().count()),
            std::uint8_t(hms.minutes().count()),  std::uint8_t(hms.seconds().count()),
            Weekday(weekday{date}.iso_encoding())};
}

inline std::uint32_t encode(const Calendar& c) {
    if (c.year < 1970 || c.year > 2106 || c.hour >= 24 || c.minute >= 60 || c.second >= 60)
        return 0;
    const year_month_day date{year{c.year}, month{unsigned(c.month)}, day{c.day}};
    if (!date.ok())
        return 0;
    const auto point = sys_days{date} + hours{c.hour} + minutes{c.minute} + seconds{c.second};
    const auto t = point.time_since_epoch().count();
    return t > UINT32_MAX ? 0 : std::uint32_t(t);
}
} // namespace reference
