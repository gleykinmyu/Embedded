#include <misc/result.hpp>
#include <misc/time.hpp>

namespace {
enum class Status : std::uint8_t { Failed, Ok, WouldBlock };
using Count = misc::Result<std::uint32_t, Status>;
static_assert(!std::is_default_constructible_v<Count>);
static_assert(!std::is_convertible_v<Count, bool>);
static_assert(std::is_trivially_copyable_v<Count>);
static_assert(noexcept(Count{Status::Ok, 0}));
static_assert(Count{Status::Ok, 0});
constexpr Count partial{Status::WouldBlock, 17};
static_assert(!partial && partial.value == 17 && partial.status == Status::WouldBlock);

struct Payload {
    constexpr Payload() = default;
    constexpr Payload(Payload&&) noexcept(false) {}
};
using Object = misc::Result<Payload, Status>;
static_assert(!noexcept(Object{Status::Ok, Payload{}}));
static_assert(Object{Status::Ok, Payload{}});

static_assert(sizeof(misc::Millis) == 4 && sizeof(misc::Micros) == 4);
static_assert(std::is_same_v<misc::MicrosFn, misc::Micros (*)() noexcept>);
static_assert(std::is_same_v<misc::DelayUsFn, void (*)(misc::Micros) noexcept>);
misc::Millis tick = UINT32_MAX;
constexpr misc::TimeFunctions clockFns{[]() noexcept { return tick; },
                                       [](misc::Millis ms) noexcept { tick += ms; }};
} // namespace

int main() {
    clockFns.delayMs(0);
    if (clockFns.millis() != UINT32_MAX)
        return 1;
    clockFns.delayMs(2);
    return clockFns.millis() == 1 ? 0 : 2;
}
