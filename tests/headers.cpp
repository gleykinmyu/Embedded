// Compile public headers together using only transitive include directories.
#include <config/manager.hpp>
#include <io/browser.hpp>
#include <motion20/motion20.hpp>
#include <serial/port.hpp>
#include <timing/clock.hpp>
#include <timing/timeout.hpp>
#include <misc/time.hpp>
#include <app/nexApplication.hpp>
#include <core/nexTimeout.hpp>
#include <type_traits>

static_assert(std::is_same_v<nex::AppTiming::ClockMsFn, misc::MillisFn>);
static_assert(std::is_same_v<nex::MsTimer, timing::Timeout>);
static_assert(std::is_same_v<decltype(&timing::Timeout::remaining),
                             misc::Millis (timing::Timeout::*)(misc::Millis) const noexcept>);

int main() {}
