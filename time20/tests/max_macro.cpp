// Simulate an SDK defining max after the standard headers.
#include <atomic>
#include <limits>
#define max(a, b) ((a) > (b) ? (a) : (b))
#include <timing/calendar.hpp>
#include <timing/software_clock.hpp>
static_assert(max(1, 2) == 2);
#include <timing/timeout.hpp>
#include <timing/stopwatch.hpp>
#include <timing/periodic_timer.hpp>
