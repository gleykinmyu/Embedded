#include "nexComponentBase.hpp"
#include "nexAppUI.hpp"
#include "../core/nexTypes.hpp"

namespace nex {

namespace detail {

void registerPage(IAppUI& app, IPage& page) noexcept {
    PageReg& reg = app.storage();
    // Страницы плотно 0…N-1 в порядке объявления.
    const mem::RegStatus st = (page.ID == reg.count()) ? reg.registerAt(page.ID, page)
                                                       : mem::RegStatus::OutOfRange;
    if (st != mem::RegStatus::Ok)
        app.reportRegisterError(st, Route{page.ID, 0u});
}

void registerComponent(IPage& page, Component& c) noexcept {
    CompReg& reg = page.storage();

    // `id == 0` в конструкторе — автослот; `registerAt(0, …)` дал бы OutOfRange (kFirstId == kFirstCompId).
    const mem::RegStatus st = (c.id() == 0u) ? reg.registerAuto(c) : reg.registerAt(c.id(), c);

    if (st != mem::RegStatus::Ok)
        static_cast<IAppUI&>(page.app).reportRegisterError(st, Route{page.ID, c.id()});
}

} // namespace detail

// --- IPage -----------------------------------------------------------------

IPage::IPage(IAppUI& application, const Literal& pageObjName, uint8_t id) noexcept
    : name(pageObjName), ID(id), app(application) {
    detail::registerPage(application, *this);
}

bool IPage::isCurrent() const noexcept
{
    return app.currentPage() == ID;
}

void IPage::onTouch(const msg::evTouch& e) {
    if (e.route.page != ID)
        return;
    if (e.route.comp == kPageCompId) {
        onTouchPage(e);
        return;
    }
    if (Component* const c = getComponent(e.route.comp)) {
        c->onTouch(e);
    }
}

bool IPage::dispatchUserEvent(const msg::evUserComp& e) noexcept {
    if (e.route.page != ID)
        return false;
    if (e.route.comp == kPageCompId) {
        onUserEvent(e);
        return true;
    }
    if (Component* const component = getComponent(e.route.comp)) {
        component->onUserEvent(e);
        return true;
    }
    return false;
}

void IPage::onStatus(const msg::Status& status, Route route) {
    if (Component* const c = getComponent(route.comp))
        c->onStatus(status);
}

void IPage::onResponse(const msg::getNumeric& response, Route route, uint8_t tag) {
    if (Component* const c = getComponent(route.comp))
        c->onResponse(response, tag);
}

void IPage::onResponse(const msg::getString& response, Route route, uint8_t tag) {
    if (Component* const c = getComponent(route.comp))
        c->onResponse(response, tag);
}

uint8_t IPage::compCount() const noexcept {
    return const_cast<IPage*>(this)->storage().count();
}

Component* IPage::getComponent(uint8_t comp) noexcept {
    if (comp == kPageCompId)
        return nullptr;
    return storage().get(comp);
}

// --- Component ------------------------------------------------------------

Component::Component(IPage& owner, const nex::Literal& compName, Component::Type compType, uint8_t id,
                     bool global) noexcept
    : page(owner),
      name(compName),
      type(compType),
      global(global),
      id_(id) {
    detail::registerComponent(owner, *this);
}

bool Component::canAccess() const noexcept
{
    if (global || page.isCurrent()) {
        return true;
    }
    page.app.onStatus(
        appErrorFrom(ComponentStatus::LocalOffPage),
        Route{page.ID, id()});
    return false;
}

void Component::onTouch(const msg::evTouch& e) {
    (void)e;
}

void Component::onResponse(const msg::getNumeric& response, uint8_t tag) {
    (void)response;
    (void)tag;
}

void Component::onResponse(const msg::getString& response, uint8_t tag) {
    (void)response;
    (void)tag;
}

void Component::onStatus(const msg::Status& response) {
    (void)response;
}

} // namespace nex
