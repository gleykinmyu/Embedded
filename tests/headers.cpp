// Compile public headers together using only transitive include directories.
#include <config/manager.hpp>
#include <io/block.hpp>
#include <io/fs/browser.hpp>
#include <io/fs/save.hpp>
#include <io/storage/file_storage.hpp>
#include <motion20/motion20.hpp>
#include <serial/port.hpp>
#include <timing/clock.hpp>
#include <timing/timeout.hpp>
#include <misc/time.hpp>
#include <app/nexApplication.hpp>
#include <core/nexTimeout.hpp>
#include <type_traits>
#include <utility>

// The same file object exposes filesystem operations and stream operations.
static_assert(!std::is_same_v<io::fs::Status, io::Status>);
static_assert(std::is_same_v<decltype(std::declval<io::fs::IFile&>().close()), io::fs::Status>);
static_assert(std::is_same_v<decltype(std::declval<io::fs::IFile&>().sync()), io::Status>);
static_assert(std::is_same_v<decltype(io::fs::SaveDetails::sync), io::Status>);
static_assert(std::is_same_v<decltype(io::fs::SaveDetails::cleanup), io::fs::Status>);

static_assert(std::is_same_v<nex::AppTiming::ClockMsFn, misc::MillisFn>);
static_assert(std::is_same_v<nex::MsTimer, timing::Timeout>);
static_assert(std::is_same_v<decltype(&timing::Timeout::remaining),
                             misc::Millis (timing::Timeout::*)(misc::Millis) const noexcept>);

int main() {
}
