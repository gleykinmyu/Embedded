#pragma once

#include "core/nexTypes.hpp"
#include "../nexAttributes.hpp"
#include "../nexComponentBase.hpp"

/** ProgressBar: фон (`PbBackground`) и полоса (`PbBar`) для `sta=WireColor|Image`. */

namespace nex::resources {

/** Фон ProgressBar: `bco` (WireColor) / `bpic` (Image). */
template<BG S>
struct PbBackground;

template<>
struct PbBackground<BG::WireColor> {
    static constexpr BG kStyle = BG::WireColor;
    Component& owner;

    explicit PbBackground(Component& ownerIn) noexcept
        : owner{ownerIn}
    {}

    void setColor(nex::WireColor v) noexcept
    {
        attr_detail::assignNumeric(owner, attr::Id::Bco, v);
    }
};

template<>
struct PbBackground<BG::Image> {
    static constexpr BG kStyle = BG::Image;
    Component& owner;

    explicit PbBackground(Component& ownerIn) noexcept
        : owner{ownerIn}
    {}

    void setImage(PicId v) noexcept
    {
        attr_detail::assignNumeric(owner, attr::Id::Bpic, v);
    }
};

/** Заливка ProgressBar: `pco`/`dis` (WireColor) / `ppic` (Image). */
template<BG S>
struct PbBar;

template<>
struct PbBar<BG::WireColor> {
    static constexpr BG kStyle = BG::WireColor;
    Component& owner;

    explicit PbBar(Component& ownerIn) noexcept
        : owner{ownerIn}
    {}

    void setColor(nex::WireColor v) noexcept
    {
        attr_detail::assignNumeric(owner, attr::Id::Pco, v);
    }

    void setCornerRadius(uint8_t v) noexcept
    {
        attr_detail::assignNumeric(owner, attr::Id::Dis, v);
    }
};

template<>
struct PbBar<BG::Image> {
    static constexpr BG kStyle = BG::Image;
    Component& owner;

    explicit PbBar(Component& ownerIn) noexcept
        : owner{ownerIn}
    {}

    void setImage(PicId v) noexcept
    {
        attr_detail::assignNumeric(owner, attr::Id::Ppic, v);
    }
};

} // namespace nex::resources
