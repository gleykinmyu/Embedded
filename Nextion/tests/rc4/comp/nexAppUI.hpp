#pragma once

#include <cstdint>

#include "nexComponentBase.hpp"
#include "../app/nexOvlApp.hpp"

namespace nex {

static constexpr uint8_t kDefaultMaxPages = 16u;

/**
 * `Application` + реестр страниц/компонентов: маршрутизация touch, `get`, `onStatus`, `evMsgBox`.
 * Реестр — protected `storage()`; писатели — ctor `IPage` / `Component` и `detail::register*`.
 */
class IAppUI : public OvlApp {
    friend void detail::registerPage(IAppUI& app, IPage& page) noexcept;
    friend void detail::registerComponent(IPage& page, Component& c) noexcept;

public:
    IAppUI(wire::Port& stream, Rect screen, AppTiming timing) noexcept
        : OvlApp(stream, screen, timing) {}

    /** Страница из `storage()` по panel `id`; `nullptr` если не зарегистрирована. */
    [[nodiscard]] IPage* getPage(uint8_t id) noexcept;
    /** Число зарегистрированных страниц (ёмкость `AppUI<N>` может быть больше). */
    [[nodiscard]] uint8_t pageCount() const noexcept;

    /** Виджет на странице `route.page`; `nullptr` если страница или `comp` не найдены. */
    [[nodiscard]] Component* getComponent(WireRoute route) noexcept;

    /** Полная клавиатура (keybdA): цель ввода — `target` (page id + component id). */
    void showKeybdFull(const Component& target) noexcept;

    /** Цифровая клавиатура (keybdB). */
    void showKeybdNum(const Component& target) noexcept;

    /** Touch → `IPage::onTouch`; при modal — только блок (redraw — в `dispatchTouchXY`). */
    virtual void onTouch(const msg::evTouch& e) override;
    void onUserCompEvent(const msg::evUserComp& e) noexcept override;
    virtual void onUnknownUserRoute(WireRoute) noexcept {}
    /** `evMsgBox`: сначала компонент (`route.comp`), затем страница. */
    virtual void onMsgBox(const msg::evMsgBox& e) noexcept override;
    /** Modal overlay полностью ушёл + `refreshPage` уже поставлен → страница. */
    virtual void onAfterMsgBox(const msg::evMsgBox& e) noexcept override;
    /** `evPage`: `onExit`/`onLoad` страниц при смене `currentPage()`. */
    virtual void onPageChange(const msg::evPage& e) noexcept override;
    /** После `Application::onStatus` — `IPage::onStatus` (кроме `route.isGlobal()`). */
    virtual void onStatus(const msg::Status& status, WireRoute route = {}) noexcept override;

    /** Зеркала sysvar в base, затем `IPage::onResponse` → виджет. */
    virtual void onResponse(const msg::getNumeric& response, WireRoute route, uint8_t tag) noexcept override;
    virtual void onResponse(const msg::getString& response, WireRoute route, uint8_t tag) noexcept override;

protected:
    [[nodiscard]] virtual PageReg& storage() noexcept = 0;

    /** `onStatus(AppError::Register, …)` при сбое регистрации. */
    void reportRegisterError(mem::RegStatus st, WireRoute route) noexcept;
};

inline Component* IAppUI::getComponent(WireRoute route) noexcept {
    IPage* const p = getPage(route.page);
    if (p == nullptr)
        return nullptr;
    return p->getComponent(route.comp);
}

/** Фиксированная ёмкость реестра страниц (`MaxPages` слотов `IPage*`). */
template <uint8_t MaxPages>
class AppUI : public IAppUI {
    static_assert(MaxPages > 0u, "AppUI: MaxPages must be > 0");

public:
    using IAppUI::IAppUI;

protected:
    [[nodiscard]] PageReg& storage() noexcept override { return _pages; }

private:
        mem::StaticRegistry<IPage, MaxPages> _pages;
};

using DefaultAppUI = AppUI<kDefaultMaxPages>;

} // namespace nex
