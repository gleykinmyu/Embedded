#include "../core/nexNis.hpp"
#include "nexApplicationFacades.hpp"
#include "nexApplication.hpp"
#include "nexSysVars.hpp"

namespace nex {

namespace {

constexpr Literal kSysSleep{nis::var::sleep};
constexpr Literal kSysUssp{nis::var::ussp};
constexpr Literal kSysThsp{nis::var::thsp};
constexpr Literal kSysThup{nis::var::thup};
constexpr Literal kSysWup{nis::var::wup};
constexpr Literal kSysUsup{nis::var::usup};
constexpr Literal kSysSendxy{nis::var::sendxy};

} // namespace

AppSleep::AppSleep(Application& a) noexcept : _app(a) {}

void AppSleep::enter() const noexcept {
    enqueueSysVarNumericAssign(_app, kSysSleep, 1);
}

void AppSleep::exit() const noexcept {
    enqueueSysVarNumericAssign(_app, kSysSleep, 0);
}

void AppSleep::noSerialTimer(uint16_t seconds) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysUssp, static_cast<int32_t>(seconds));
}

void AppSleep::noTouchTimer(uint16_t seconds) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysThsp, static_cast<int32_t>(seconds));
}

void AppSleep::wakeOnTouch(bool wake) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysThup, wake ? 1 : 0);
}

void AppSleep::wakeUpPage(uint8_t pageId) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysWup, static_cast<int32_t>(pageId));
}

void AppSleep::wakeOnSerial(bool wake) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysUsup, wake ? 1 : 0);
}

AppTouch::AppTouch(Application& a) noexcept
    : _app(a)
    , tch{SysVar<int16_t>(a, nis::var::tch0, SysVarTag::Tch0), SysVar<int16_t>(a, nis::var::tch1, SysVarTag::Tch1),
        SysVar<int16_t>(a, nis::var::tch2, SysVarTag::Tch2), SysVar<int16_t>(a, nis::var::tch3, SysVarTag::Tch3)}
{}

void AppTouch::sendXY(bool enable) const noexcept {
    enqueueSysVarNumericAssign(_app, kSysSendxy, enable ? 1 : 0);
}

void AppTouch::setAllTouchable(bool on) const noexcept {
    _app.enqueue(Transaction{cmd::Component::tsw(cmd::TopLayer, on), 0u, 0u});
}

void AppTouch::calibrate() const noexcept {
    _app.enqueue(Transaction{cmd::System::touchJ(), 0u, 0u});
}

} // namespace nex
