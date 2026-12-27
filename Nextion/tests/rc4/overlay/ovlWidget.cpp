#include "ovlWidget.hpp"
#include "ovlOverlay.hpp"

#include "../comp/nexCanvas.hpp"
#include "core/nexDebug.hpp"

namespace nex::ovl {

void Widget::addChildTop(Object& child) noexcept {
    if (child._parent == this) {
        if (_childTop == &child)
            return;
        removeChild(child);
    } else if (child._parent != nullptr) {
        child._parent->removeChild(child);
    }

    child._parent = this;
    child._above = nullptr;
    child._below = _childTop;
    if (_childTop != nullptr)
        _childTop->_above = &child;
    else
        _childBottom = &child;
    _childTop = &child;
}

void Widget::removeChild(Object& child) noexcept {
    if (child._parent != this)
        return;

    if (_pressedChild == &child)
        _pressedChild = nullptr;

    if (child._above != nullptr)
        child._above->_below = child._below;
    else
        _childTop = child._below;

    if (child._below != nullptr)
        child._below->_above = child._above;
    else
        _childBottom = child._above;

    child._above = nullptr;
    child._below = nullptr;
    child._parent = nullptr;
}

void Widget::layout() noexcept {
    for (Object* n = _childTop; n != nullptr; n = n->below())
        n->layout();
}

void Widget::drawChildren(const AppCanvas& cs) const noexcept {
    if (_childBottom == nullptr)
        return;

    for (const Object* n = _childBottom; n != nullptr; n = n->above()) {
        if (n->isVisible())
            n->draw(cs);
    }
}

void Widget::draw(const AppCanvas& cs) const {
    if (!isVisible()) {
        NEX_DBG_OVL("[ovl] draw SKIP (!vis) w=%p\n", static_cast<const void*>(this));
        return;
    }

    [[maybe_unused]] const Region r = screenRegion();
    NEX_DBG_OVL("[ovl] draw w=%p region=(%u,%u %ux%u)\n", static_cast<const void*>(this),
        static_cast<unsigned>(r.ul.x), static_cast<unsigned>(r.ul.y), static_cast<unsigned>(r.size.w),
        static_cast<unsigned>(r.size.h));
    drawBackground(cs);
    drawChildren(cs);
}

void Widget::drawBackgroundRegion(const AppCanvas& cs, const Region clip) const {
    (void)cs;
    (void)clip;
}

void Widget::redrawObject(const Object& obj, const AppCanvas& cs) const noexcept {
    if (!obj.isVisible()) {
        NEX_DBG_OVL("[ovl] redrawObject SKIP (!vis) obj=%p w=%p\n", static_cast<const void*>(&obj),
            static_cast<const void*>(this));
        return;
    }
    [[maybe_unused]] const Region r = obj.screenRegion();
    NEX_DBG_OVL("[ovl] redrawObject obj=%p clip=(%u,%u %ux%u) w=%p\n", static_cast<const void*>(&obj),
        static_cast<unsigned>(r.ul.x), static_cast<unsigned>(r.ul.y), static_cast<unsigned>(r.size.w),
        static_cast<unsigned>(r.size.h), static_cast<const void*>(this));
    drawBackgroundRegion(cs, obj.screenRegion());
    obj.draw(cs);
}

Object* Widget::takeRedrawTarget() noexcept {
    Object* const t = _redrawTarget;
    _redrawTarget = nullptr;
    return t;
}

Object* Widget::hitChildTarget(const WirePoint screenPt) noexcept {
    for (Object* n = _childTop; n != nullptr; n = n->below()) {
        if (Object* const hit = n->hitTarget(screenPt))
            return hit;
    }
    return nullptr;
}

Object* Widget::hitTarget(const WirePoint screenPt) noexcept {
    if (!Object::hitTarget(screenPt))
        return nullptr;
    if (Object* const child = hitChildTarget(screenPt))
        return child;
    return this;
}

bool Widget::onTouchXY(const msg::evTouchXY& e) noexcept {
    if (!isVisible())
        return false;

    if (e.state == TouchState::Press) {
        _pressedChild = nullptr;

        if (!Object::hitTarget(e.pos))
            return false;

        if (Object* const child = hitChildTarget(e.pos)) {
            if (child->onTouchXY(e)) {
                _pressedChild = child;
                _redrawTarget = child;
                return true;
            }
        }

        _pressedChild = this;
        onTouch(e);
        return true;
    }

    if (_pressedChild == this) {
        onTouch(e);
        if (e.state == TouchState::Release)
            _pressedChild = nullptr;
        return true;
    }

    if (_pressedChild != nullptr) {
        Object* const target = _pressedChild;
        const bool consumed = target->onTouchXY(e);
        _redrawTarget = target;
        if (e.state == TouchState::Release) {
            if (target->screenRegion().contains(e.pos))
                onClick(target);
            _pressedChild = nullptr;
            _redrawTarget = nullptr;
        }
        return consumed;
    }

    return false;
}

void Widget::show(Overlay& ovl, const bool modal) noexcept {
    ovl.showWidget(*this, modal);
}

void Widget::hide(Overlay& ovl) noexcept {
    ovl.hideWidget(*this);
}

} // namespace nex::ovl
