#include <timing/timeout.hpp>
#include <timing/stopwatch.hpp>
#include <timing/periodic_timer.hpp>
#include <timing/software_clock.hpp>
#include <timing/calendar.hpp>

using namespace timing;

char g_timestamp[sizeof(Timestamp)];
char g_calendar[sizeof(Calendar)];
char g_null[sizeof(NullClock)];
char g_software[sizeof(SoftwareClock)];
char g_interface[sizeof(IClock)];

char g_timeout[sizeof(Timeout)];
char g_stopwatch[sizeof(Stopwatch)];
char g_periodic[sizeof(PeriodicTimer)];
