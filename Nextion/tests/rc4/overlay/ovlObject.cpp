#include "ovlObject.hpp"

#include "../comp/nexCanvas.hpp"
#include "ovlWidget.hpp"

namespace nex::ovl {

void Object::draw(const AppCanvas& cs) const {
    (void)cs;
}

void Object::remove() noexcept {
    if (_parent != nullptr)
        _parent->removeChild(*this);
}

Region Object::screenRegion() const noexcept {
    if (_parent == nullptr)
        return _region;
    return Canvas::toScreen(_parent->screenRegion(), _region);
}

Object* Object::hitTarget(const WirePoint screenPt) noexcept {
    if (!isVisible())
        return nullptr;
    if (_region.size.isEmpty())
        return nullptr;
    if (!screenRegion().contains(screenPt))
        return nullptr;
    return this;
}

bool Object::onTouchXY(const msg::evTouchXY& e) noexcept {
    (void)e;
    return false;
}

} // namespace nex::ovl
