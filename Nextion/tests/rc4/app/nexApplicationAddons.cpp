#include "core/nexNis.hpp"
// Команды shell и системные переменные `Application` — вынесены из `nexApplication.cpp`.

#include "nexApplication.hpp"
#include "nexSysVars.hpp"
#include "../comp/nexComponentBase.hpp"

namespace nex {

namespace {

constexpr Literal kSysBaud{nis::var::baud};
constexpr Literal kSysBauds{nis::var::bauds};
constexpr Literal kSysAddr{nis::var::addr};
constexpr Literal kSysDim{nis::var::dim};
constexpr Literal kSysDims{nis::var::dims};

} // namespace

void Application::switchPage(uint8_t pageId) noexcept {
    enqueue(Transaction{cmd::Page::switchTo(pageId), 0u, 0u, 0u, Transaction::Kind::Command, msg::kAwaitingPageCommand});
}

void Application::switchPage(const Literal& pageName) noexcept {
    enqueue(Transaction{cmd::Page::switchTo(pageName), 0u, 0u, 0u, Transaction::Kind::Command, msg::kAwaitingPageCommand});
}

void Application::switchPage(IPage& page) noexcept {
    enqueue(Transaction{cmd::Page::switchTo(page.ID), 0u, 0u, 0u, Transaction::Kind::Command, msg::kAwaitingPageCommand});
}

void Application::requestCurrentPage() noexcept {
    enqueue(Transaction{cmd::Page::sendMe(), 0u, 0u, 0u, Transaction::Kind::Command, msg::kAwaitingPageCommand});
}

void Application::refreshPage() noexcept {
    enqueue(Transaction{cmd::Page::refresh(), 0u, 0u, 0u, Transaction::Kind::Command, msg::kAwaitingPageCommand});
}

void Application::restartScreen() noexcept {
    enqueue(Transaction{cmd::System::restart(), 0u, 0u});
}

void Application::setBaudrate(Baudrate rate) noexcept {
    enqueueSysVarNumericAssign(*this, kSysBaud, static_cast<int32_t>(rate));
}

void Application::setBaudrateDefault(Baudrate rate) noexcept {
    enqueueSysVarNumericAssign(*this, kSysBauds, static_cast<int32_t>(rate));
}

void Application::setAddress(uint16_t address) noexcept {
    enqueueSysVarNumericAssign(*this, kSysAddr, static_cast<int32_t>(address));
}

void Application::setBrightness(uint8_t level) noexcept {
    enqueueSysVarNumericAssign(*this, kSysDim, static_cast<int32_t>(level));
}

void Application::setBrightnessDefault(uint8_t level) noexcept {
    enqueueSysVarNumericAssign(*this, kSysDims, static_cast<int32_t>(level));
}

void Application::setGlobalVar(const Literal& path, int32_t value) noexcept {
    const AttrRef target{kEmptyLiteral, path};
    enqueue(Transaction{cmd::assign::Numeric(target, value), WireRoute{}, 0u, Transaction::Kind::Command,
        msg::kAwaitingNone});
}

} // namespace nex
