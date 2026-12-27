#pragma once

#include "core/nexTypes.hpp"

namespace nex::ovl {

/** Фон виджета: заливка, рамка, опционально `pic` / crop (0 — без картинки). */
/** Стили кнопки: шрифт, подпись, заливка / рамка. */
struct BorderStyle {
    WireColor color{WireColor::std::White};
    uint16_t thickness = 0u;
    constexpr BorderStyle() noexcept = default;
    constexpr BorderStyle(WireColor color, uint16_t thickness) noexcept : color(color), thickness(thickness) {}
};

struct BoxStyle {
    WireColor bg{WireColor::std::White};
    BorderStyle border;

    constexpr BoxStyle() noexcept = default;
    constexpr BoxStyle(WireColor bg, WireColor borderColor, uint16_t borderThickness) noexcept : bg(bg), border(borderColor, borderThickness) {}
};

struct ClrFont : public Font {
    WireColor color{WireColor::std::White};
    constexpr ClrFont() noexcept = default;
    constexpr ClrFont(FontId Id, uint16_t heightPx, WireColor color) noexcept : Font(Id, heightPx), color(color) {}
    constexpr ClrFont(Font font, WireColor color) noexcept : Font(font), color(color) {}
};

struct TextBoxStyle : public BoxStyle {
    ClrFont font{0u, 32u, WireColor::std::Black};

    constexpr TextBoxStyle() noexcept = default;
    constexpr TextBoxStyle(WireColor bg, WireColor bColor, uint16_t bThickness, FontId fontId, uint16_t fontHeightPx, WireColor fColor) noexcept : BoxStyle(bg, bColor, bThickness), font(fontId, fontHeightPx, fColor) {}
    constexpr TextBoxStyle(WireColor bg, WireColor bColor, uint16_t bThickness, Font font, WireColor fColor) noexcept : BoxStyle(bg, bColor, bThickness), font(font, fColor) {}
};

} // namespace nex::ovl
