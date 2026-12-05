#pragma once

#include <cstdint>

#include "UI/buttons.hpp"
#include "UI/nexHmiConfig.hpp"
#include "nex.hpp"

namespace server {

class Application;

using namespace nex::comp;

struct SettingsPage : nex::Page<23> {
    HMI_PAGE_CFG(settings);

    HMI_COMP(ConsoleBtn, bAction);
    HMI_COMP(ConsoleBtn, bCancel);
    HMI_COMP(ToggleSwitch, swGr0);

    HMI_COMP_GLOBAL(Number<>, nThour);
    HMI_COMP_GLOBAL(Number<>, nTmin);
    HMI_COMP_GLOBAL(Number<>, nTsec);
    HMI_COMP_GLOBAL(Number<>, nDday);
    HMI_COMP_GLOBAL(Number<>, nDmon);
    HMI_COMP_GLOBAL(Number<>, nDyear);

    explicit SettingsPage(Application& app) noexcept;

    /** Вызвать до onLoad: возврат с keybdB после правки даты/времени. */
    void noteReturnFromKeybd() noexcept;

    void onLoad() override;
    void onTouch(const nex::msg::evTouch& e) override;
    void onResponse(const nex::msg::getNumeric& response, nex::Route route, uint8_t tag) override;
    void onMsgBox(const nex::msg::evMsgBox& e) override;

private:
    enum class Pending : uint8_t {
        None = 0,
        ValidateAfterKeybd,
        ApplyAll,
    };

    enum Msg : uint8_t {
        None = 0,
        AfterClampField,
        AfterClampApply,
    };

    Application& _ui;
    [[nodiscard]] Application& ui() const noexcept;

    void loadRtcToUi() noexcept;
    void requestAllFields() noexcept;
    void beginValidateAfterKeybd() noexcept;
    void commitValidateAfterKeybd() noexcept;
    void beginApply() noexcept;
    void commitApply() noexcept;
    void finishToWork() noexcept;

    /** Clamp полей на панели; true если было вне диапазона. */
    [[nodiscard]] bool clampAllFields() noexcept;

    bool _returnFromKeybd = false;
    Pending _pending = Pending::None;
    uint8_t _pendingGets = 0u;
};

} // namespace server
