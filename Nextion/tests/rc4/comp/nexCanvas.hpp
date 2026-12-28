#pragma once

#include "core/nexCommands.hpp"
#include "core/nexTypes.hpp"

namespace nex {

class Application;

/** Фасад `cmd::gui::*` и связанные системные переменные — поле `Application::cs`. */
class AppCanvas {
    friend class Application;
    explicit AppCanvas(Application& a) noexcept;

    Application& _app;

public:
    /** Межсимвольный интервал текста (`spax`). */
    void setCharSpacing(uint16_t spacing) const noexcept;
    /** Межстрочный интервал текста (`spay`). */
    void setLineSpacing(uint16_t spacing) const noexcept;
    /** Цвет кисти touch-рисования (`thc`). */
    void setTouchDrawColor(WireColor color) const noexcept;
    /** Вкл./выкл. touch-рисование (`thdra`). */
    void drawOnTouch(bool enable) const noexcept;

    /** Заливка экрана (`cle` + цвет). */
    void clear_screen(WireColor color) const noexcept;
    /** Вывод картинки `pic` в точку (`x`, `y`). */
    void picture(WirePoint at, PicId pictureId) const noexcept;
    void picture_in_place(Region region, PicId pictureId) const noexcept;
    void picture_in_place(WirePoint upperLeft, Rect size, PicId pictureId) const noexcept;
    /** Фрагмент `pic` в `dst` из области `src`. */
    void picture_draw(WirePoint dst, Region src, PicId pictureId) const noexcept;
    void picture_draw(WirePoint dst, Rect size, WirePoint src, PicId pictureId) const noexcept;

    /** `xstr` в `region`: текст → шрифт/цвет/выравнивание → фон (по умолчанию прозрачный). */
    void text_in_region(Region region, const char* contentToken, FontId fontId = 1u,
        WireColor fg = WireColor::std::White, HAlign hAlign = HAlign::Center, VAlign vAlign = VAlign::Center,
        WireColor bg = WireColor::std::Black, BG fill = BG::Transparent) const noexcept;
    /** То же, с равномерным отступом `pad` со всех сторон. */
    void text_in_region(Region region, uint16_t pad, const char* contentToken, FontId fontId = 1u,
        WireColor fg = WireColor::std::White, HAlign hAlign = HAlign::Center, VAlign vAlign = VAlign::Center,
        WireColor bg = WireColor::std::Black, BG fill = BG::Transparent) const noexcept;
    /** `rect_bordered`/`rect_fill` + `text_in_region` в одном `region`. */
    void text_in_region_bordered(Region region, const char* contentToken, FontId fontId, WireColor fg, HAlign hAlign,
        VAlign vAlign, WireColor fill, WireColor border, uint16_t borderThickness,
        BG textFill = BG::WireColor) const noexcept;

    /** Прямоугольник: заливка `color`. */
    void rect_fill(WirePoint upperLeft, WirePoint lowerRightInclusive, WireColor color) const noexcept;
    void rect_fill(WirePoint upperLeft, Rect size, WireColor color) const noexcept;
    void rect_fill(Region rect, WireColor color) const noexcept;

    /** Прямоугольник: рамка `color`. */
    void rect_outline(WirePoint upperLeft, WirePoint lowerRightInclusive, WireColor color) const noexcept;
    void rect_outline(WirePoint upperLeft, Rect size, WireColor color) const noexcept;
    void rect_outline(Region rect, WireColor color) const noexcept;
    /** Прямоугольник: заливка `fill`, рамка `border` толщиной `borderThickness` пикс. (углы в любом порядке). */
    void rect_bordered(WirePoint upperLeft, WirePoint lowerRightInclusive, WireColor fill, WireColor border, uint16_t borderThickness) const noexcept;
    void rect_bordered(WirePoint upperLeft, Rect size, WireColor fill, WireColor border, uint16_t borderThickness) const noexcept;
    void rect_bordered(Region rect, WireColor fill, WireColor border, uint16_t borderThickness) const noexcept;
    /** Линия: `from` → `to` цветом `color`. */
    void line(WirePoint from, WirePoint to, WireColor color) const noexcept;
    /** Круг: контур `color`. */
    void circle_outline(WirePoint center, uint16_t radius, WireColor color) const noexcept;
    /** Круг: заливка `color`. */
    void circle_filled(WirePoint center, uint16_t radius, WireColor color) const noexcept;

};

namespace Canvas {

/** Два угла (порядок не важен) → верхний левый и нижний правый (включительно). */
void normalizeRect(Coord x0, Coord y0, Coord x1, Coord y1, WirePoint& upperLeft,
    WirePoint& lowerRightInclusive) noexcept;

/** Два угла → `Region` (`ul` + `size`). */
[[nodiscard]] Region region(Coord x0, Coord y0, Coord x1, Coord y1) noexcept;

/** Точка `p` внутри `region` (включительно по границе); при нулевом размере — false. */
[[nodiscard]] bool contains(Region region, WirePoint p) noexcept;

/** Верхний левый угол при центрировании `box` на `screen` (целочисленное `(screen - box) / 2`). */
[[nodiscard]] WirePoint center(const Rect& screen, const Rect& box) noexcept;

/** Внутренняя область `outer` после отступа `borderThickness` с каждой стороны. */
[[nodiscard]] Region innerRegion(const Region& outer, uint16_t borderThickness) noexcept;

/** `Region` в координатах экрана: origin родителя + local `child`. */
[[nodiscard]] Region toScreen(const Region& parentScreen, const Region& childLocal) noexcept;

/** Кнопка в координатах экрана: заливка + подпись (`xstr`). */
class Button {
public:
    Button() noexcept = default;
    /** `size` расширяется, если уже для `label` и `font`. `borderThickness` == 0 — без рамки. */
    Button(const char* label, Font font, Rect size, WireColor bgColor, WireColor pressedColor, WireColor borderColor,
        uint16_t borderThickness) noexcept;

    /** Размер до `show` (`w`/`h` == 0 → из текущего `_region.size`). */
    void setSize(Rect size) noexcept;
    void setStyle(WireColor bgColor, WireColor pressedColor, WireColor borderColor, uint16_t borderThickness) noexcept;

    void show(WirePoint upperLeft) noexcept;
    void show() noexcept;
    void hide() noexcept;
    void draw(const AppCanvas& cs, bool pressed) const noexcept;
    [[nodiscard]] bool contains(WirePoint p) const noexcept;
    [[nodiscard]] bool isVisible() const noexcept;

    [[nodiscard]] const Region& region() const noexcept { return _region; }
    [[nodiscard]] Rect size() const noexcept { return _region.size; }

    /** Разместить справа от `left` (размер из `_region.size`). */
    void placeRight(const Button& left, uint16_t gap) noexcept;

private:
    /** `w`/`h` == 0 → из `_region.size`; иначе не меньше минимума по подписи и шрифту. */
    [[nodiscard]] Rect resolveSize(Rect requested) const noexcept;

    Region _region;
    const char* _label = nullptr;
    Font _font;
    WireColor _bgColor{WireColor::std::Gray};
    WireColor _pressedColor{WireColor::std::Green};
    WireColor _borderColor{WireColor::std::White};
    uint16_t _borderThickness = 0u;
    bool _visible = false;
};

} // namespace Canvas

} // namespace nex
