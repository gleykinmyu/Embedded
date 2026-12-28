// Standalone size probe. Compile separately for M=0,1,2 (function, Notify, ETL).
// Use -mcpu=cortex-m4 -mthumb -std=c++20 -Os -fno-rtti -fno-exceptions
// -fstack-usage -ffunction-sections -fdata-sections -nostdlib -Wl,--gc-sections,-e,entry
// Include task20/include and the same ETL headers as the application.
#ifndef M
#error "Select M=0,1,2"
#endif
#include <task/notify.hpp>
#include <etl/delegate.h>
struct Target {
    volatile unsigned value;
    void fire() noexcept { value = 1; }
};
#if M == 0
using Callback = void (*)() noexcept;
#elif M == 1
using Callback = task::Notify;
#else
using Callback = etl::delegate<void()>;
#endif
extern "C" {
Target target{};
Callback callback{};
__attribute__((noinline)) void invoke(Callback const& f) {
#if M != 1
    if (f)
#endif
        f();
}
void fire() noexcept {
    target.fire();
}
void entry() {
#if M == 0
    callback = fire;
#elif M == 1
    callback = Callback::bind<Target, &Target::fire>(target);
#else
    callback = Callback::create<Target, &Target::fire>(target);
#endif
    invoke(callback);
}
}
