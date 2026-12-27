#pragma once

/**
 * Пример 2: две страницы, на каждой 10 кнопок (objname b0…b9).
 *
 * HMI: page id 0 и page id 1; на обеих страницах кнопки `b0` … `b9` (panel id 1…10).
 * Touch Press/Release: **Send Component ID** (кадры 0x65 на MCU).
 * При загрузке каждой страницы HMI должен выполнить `sendme`.
 *
 * Сборка: pio run -e example2
 */

#include <cstdint>
#include <cstdio>

#include "nexFull.hpp"

namespace nex::examples {

using namespace nex::comp;

namespace detail {

inline const char* touch_state_cstr(TouchState s) noexcept
{
    return s == TouchState::Press ? "press" : "release";
}

class CountingButton : public Button<> {
public:
    CountingButton(uint32_t& counter, IPage& owner, const char* tag, const Literal& objname,
        uint8_t reg_id = 0u) noexcept
        : Button<>(owner, objname, reg_id)
        , hits(counter)
        , label(tag != nullptr ? tag : "?")
    {}

    void onTouch(const msg::evTouch& e) override
    {
        ++hits;
        NEX_DBG("[ex2] %s touch page=%u comp=%u state=%s hits=%lu id=%u\n", label,
            static_cast<unsigned>(e.route.page), static_cast<unsigned>(e.route.comp),
            touch_state_cstr(e.state), static_cast<unsigned long>(hits),
            static_cast<unsigned>(id()));
        Button<>::onTouch(e);
    }

private:
    uint32_t& hits;
    const char* label;
};

} // namespace detail

class TenButtonsApp : public AppUI<2> {
public:
    static constexpr uint16_t kScreenWidth = 600;
    static constexpr uint16_t kScreenHeight = 1024;
    static constexpr uint8_t kPage0Id = 0u;
    static constexpr uint8_t kPage1Id = 1u;
    static constexpr unsigned kPageCount = 2u;
    static constexpr unsigned kButtonsPerPage = 10u;

    explicit TenButtonsApp(nex::wire::Port& stream, Application::ClockMsFn clockMs) noexcept
        : AppUI(stream, {kScreenWidth, kScreenHeight}, AppTiming{clockMs})
        , page0(*this)
        , page1(*this)
    {}

    uint32_t button_hits[kPageCount][kButtonsPerPage]{};

    struct Page0 : Page<10> {
        detail::CountingButton btn0;
        detail::CountingButton btn1;
        detail::CountingButton btn2;
        detail::CountingButton btn3;
        detail::CountingButton btn4;
        detail::CountingButton btn5;
        detail::CountingButton btn6;
        detail::CountingButton btn7;
        detail::CountingButton btn8;
        detail::CountingButton btn9;

        Page0(TenButtonsApp& a) noexcept
            : Page<10>(a, "page0", TenButtonsApp::kPage0Id)
            , btn0(a.button_hits[0][0], *this, "p0/b0", "b0", 1u)
            , btn1(a.button_hits[0][1], *this, "p0/b1", "b1", 2u)
            , btn2(a.button_hits[0][2], *this, "p0/b2", "b2", 3u)
            , btn3(a.button_hits[0][3], *this, "p0/b3", "b3", 4u)
            , btn4(a.button_hits[0][4], *this, "p0/b4", "b4", 5u)
            , btn5(a.button_hits[0][5], *this, "p0/b5", "b5", 6u)
            , btn6(a.button_hits[0][6], *this, "p0/b6", "b6", 7u)
            , btn7(a.button_hits[0][7], *this, "p0/b7", "b7", 8u)
            , btn8(a.button_hits[0][8], *this, "p0/b8", "b8", 9u)
            , btn9(a.button_hits[0][9], *this, "p0/b9", "b9", 10u)
        {}
        void onLoad() override { NEX_DBG("[ex2] page0 onLoad\n"); }
        void onExit() override { NEX_DBG("[ex2] page0 onExit\n"); }
    };

    struct Page1 : Page<10> {
        detail::CountingButton btn0;
        detail::CountingButton btn1;
        detail::CountingButton btn2;
        detail::CountingButton btn3;
        detail::CountingButton btn4;
        detail::CountingButton btn5;
        detail::CountingButton btn6;
        detail::CountingButton btn7;
        detail::CountingButton btn8;
        detail::CountingButton btn9;

        Page1(TenButtonsApp& a) noexcept
            : Page<10>(a, "page1", TenButtonsApp::kPage1Id)
            , btn0(a.button_hits[1][0], *this, "p1/b0", "b0", 1u)
            , btn1(a.button_hits[1][1], *this, "p1/b1", "b1", 2u)
            , btn2(a.button_hits[1][2], *this, "p1/b2", "b2", 3u)
            , btn3(a.button_hits[1][3], *this, "p1/b3", "b3", 4u)
            , btn4(a.button_hits[1][4], *this, "p1/b4", "b4", 5u)
            , btn5(a.button_hits[1][5], *this, "p1/b5", "b5", 6u)
            , btn6(a.button_hits[1][6], *this, "p1/b6", "b6", 7u)
            , btn7(a.button_hits[1][7], *this, "p1/b7", "b7", 8u)
            , btn8(a.button_hits[1][8], *this, "p1/b8", "b8", 9u)
            , btn9(a.button_hits[1][9], *this, "p1/b9", "b9", 10u)
        {}
        void onLoad() override { NEX_DBG("[ex2] page1 onLoad\n"); }
        void onExit() override { NEX_DBG("[ex2] page1 onExit\n"); }
    };

    Page0 page0;
    Page1 page1;

    void onPageChange(const msg::evPage& e) noexcept override
    {
        AppUI::onPageChange(e);
        NEX_DBG("[ex2] onPageChange -> page=%u\n", static_cast<unsigned>(e.page));
    }

    void onTouch(const msg::evTouch& e) override
    {
        NEX_DBG("[ex2] app onTouch page=%u comp=%u %s\n", static_cast<unsigned>(e.route.page),
            static_cast<unsigned>(e.route.comp), detail::touch_state_cstr(e.state));
        AppUI::onTouch(e);
    }
};

} // namespace nex::examples
