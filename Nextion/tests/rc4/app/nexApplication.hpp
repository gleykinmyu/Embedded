#include "limits.hpp"
#pragma once

#include <cstdint>
#include <optional>
#include "core/nexQueue.hpp"
#include "core/nexTransport.hpp"
#include "core/nexTypes.hpp"
#include "core/nexGateway.hpp"
#include "core/nexSession.hpp"
#include "core/nexMessages.hpp"
#include "nexErrors.hpp"
#include "nexApplicationFacades.hpp"
#include "nexSysVars.hpp"
#include "core/nexRequestHooks.hpp"
#include "core/nexServiceHooks.hpp"

namespace nex {

class Application;
class Component;
class IPage;

namespace detail {

enum class ReadKind : uint8_t { Numeric, Text };

struct AttributeRead {
    AttrRef target;
    WireRoute route;
    uint8_t tag;
    ReadKind kind;
    const Application& owner;
    const Component* component = nullptr;
    const MirrorWrite* mirror = nullptr;
};

} // namespace detail

/** clock + session timeout. */
struct AppTiming {
    using ClockMsFn = std::uint32_t (*)() noexcept;
    using IdleFn = void (*)() noexcept;

    static constexpr std::uint32_t kDefaultTimeoutMs = 500u;

    ClockMsFn clockMs{};
    std::uint32_t timeoutMs = kDefaultTimeoutMs;
    IdleFn idle = nullptr;
};

/** Runtime + protocol hooks + screen shell. Без page/component registry — см. `IAppUI` / `AppUI<>`. */
class Application {
public:
    using ClockMsFn = AppTiming::ClockMsFn;
    using Timing = AppTiming;

    explicit Application(wire::Port& stream, Rect screen, AppTiming timing) noexcept;
    virtual ~Application() = default;

    /** Поставить `Transaction` в очередь `Session`; при `QueueFull` — обслуживает протокол до stall-timeout (`getTimeout()`). */
    bool enqueue(Transaction tx) noexcept;

    /** Неблокирующая постановка: одна попытка без `update()`. `false` при `QueueFull` — без `onStatus`; иная ошибка Session → `onStatus`. */
    bool tryEnqueue(Transaction tx) noexcept;

    /** Один цикл pump: TX/RX `Session`, разбор `Message`, `processTransportFault`. */
    virtual void update() noexcept;

    /** Обслуживает протокол до перехода session в idle (`!isActive() && !hasQueued()`).
     *  @return `true` — idle; `false` — stall-timeout без прогресса очереди (`getTimeout()`). */
    [[nodiscard]] bool pumpUntilIdle() noexcept;

    void setTimeout(std::uint32_t ms) noexcept { _timeoutMs = ms; }
    [[nodiscard]] std::uint32_t getTimeout() const noexcept { return _timeoutMs; }

    enum class Result : uint8_t { Sent, Success, PanelError, SerializeError, TxError, RxError,
        Timeout, Cancelled };

    struct Completion {
        WireRoute route;
        uint8_t tag;
        Transaction::Kind kind;
        Result result;
    };

    /** Вызывается один раз после освобождения слота операции. */
    virtual void onCompletion(const Completion&) noexcept {}

    /** Последняя ошибка, до явного clearErrors(). */
    [[nodiscard]] const msg::Status& lastError() const noexcept { return _lastError; }
    [[nodiscard]] WireRoute lastErrorRoute() const noexcept { return _lastErrorRoute; }
    [[nodiscard]] uint8_t lastErrorPage() const noexcept { return _lastErrorRoute.page; }
    [[nodiscard]] uint8_t lastErrorComp() const noexcept { return _lastErrorRoute.comp; }

    /** Текущее время (тот же источник, что у Session timeout). */
    [[nodiscard]] std::uint32_t nowMs() const noexcept { return _clockMsFn(); }

    /** Сброс `_lastError` и ошибок stream/gateway; очередь `Session` не трогается. */
    void clearErrors() noexcept;

    [[nodiscard]] const ScreenLayout& screenLayout() const noexcept { return _screen; }

    /** Команды shell экрана (`rest`, `page`, `sendme`, `ref_*`) — без реестра `IAppUI`. */
    void restartScreen() noexcept;
    void switchPage(uint8_t pageId) noexcept;
    void switchPage(const Literal& pageName) noexcept;
    void switchPage(IPage& page) noexcept;
    void requestCurrentPage() noexcept;
    void refreshPage() noexcept;

    /** Последний `page` из `msg::evPage` (`0xFF` до первого события). */
    [[nodiscard]] uint8_t currentPage() const noexcept { return _currentPage; }

    [[nodiscard]] BkCmd effectiveBkcmd() const noexcept { return _effectiveBkcmd; }
    /** Declare the known panel mode after externally synchronizing and draining the line. */
    bool assumeBkcmdAfterSync(BkCmd mode) noexcept;

    /** Системные переменные NIS §6: `baud`/`bauds`, `addr`, `dim`/`dims`. */
    void setBaudrate(Baudrate rate) noexcept;
    void setBaudrateDefault(Baudrate rate) noexcept;
    void setAddress(uint16_t address) noexcept;
    void setBrightness(uint8_t level) noexcept;
    void setBrightnessDefault(uint8_t level) noexcept;

    /** Числовое присваивание глобальной переменной NIS (`keybdA.loadpageid.val`, …). */
    void setGlobalVar(const Literal& path, int32_t value) noexcept;

    /** Фасады NIS и MCU-виджеты; дружественные поля, не наследуют `Application`. */
    AppCanvas cs;
    AppTouch touch;
    AppSleep sleep;

    /** Зеркала `get` для `sys*` / `pio*` / `bkcmd`; ответы — `onResponse(..., WireRoute::sysVar(), tag)`. */
    SysVar<BkCmd> bkcmd;
    SysVar<uint32_t> sys[3];
    SysVar<uint8_t> pio[8];

    /** Виртуальные хуки UART; база — no-op или делегирование (`IAppUI`, `msgBox`). */
    virtual void onTouch(const msg::evTouch& e);
    virtual void onTouchXY(const msg::evTouchXY& e);
    virtual void onMsgBox(const msg::evMsgBox& e) noexcept;
    /**
     * MsgBox закрыт и новый modal не открыт: `refreshPage` уже в очереди.
     * Сюда — setState / redraw поверх HMI (после ref в UART-очереди).
     */
    virtual void onAfterMsgBox(const msg::evMsgBox& e) noexcept;
    virtual void onPageChange(const msg::evPage& e) noexcept;
    /** Payload принадлежит сообщению и действителен до возврата из callback. */
    virtual void onUserEvent(const msg::evUser&) noexcept {}
    virtual void onUserCompEvent(const msg::evUserComp&) noexcept {}
    virtual void onSystemEvent(const msg::evSystem&) {}
    virtual void onTransparentEvent(const msg::evTransparent&) {}
    virtual void onResponse(const msg::getNumeric& response, WireRoute route, uint8_t tag) noexcept;
    virtual void onResponse(const msg::getString& response, WireRoute route, uint8_t tag) noexcept;
    /** По таймауту передаётся снимок метаданных завершённой tx без объекта Command. */
    virtual void onTimeout(const Transaction& active) noexcept;
    /** Panel **status** и MCU `AppError`; dedup + `_lastError*` в базовом override. */
    virtual void onStatus(const msg::Status& status, WireRoute route = {}) noexcept;

protected:
    /** `true` — кадр привязан к активной tx и обработан; иначе → `dispatchEvent`. */
    [[nodiscard]] virtual bool dispatchResponse(const Message& m, bool txIdle) noexcept;
    /** События вне активной транзакции: `0x65`, `0x66`, status вне активной транзакции, `evMsgBox`, … */
    virtual void dispatchEvent(const Message& m) noexcept;
    [[nodiscard]] virtual detail::RequestHooks* requestHooks() noexcept { return nullptr; }

    [[nodiscard]] bool requestAttribute(const detail::AttributeRead& request) noexcept;
    [[nodiscard]] bool resumeReadsAfterSync() noexcept;
    [[nodiscard]] virtual detail::ServiceHooks* serviceHooks() noexcept { return nullptr; }
    bool cancelService() noexcept;
    bool resumeServicesAfterSync() noexcept;

private:
    friend class SysVarBase;

    // Pending owns the Message while the receive frame and FIFO slots are reused.
    struct Notification {
        std::variant<Message, Transaction, std::monostate> data{Message{}};
        WireRoute route{};
        uint8_t tag = 0;
        bool routed = false;
        std::optional<Completion> completion{};
        const MirrorWrite* readMirror = nullptr;
        uint32_t readRevision = 0;
    };

    [[nodiscard]] bool submit(Transaction tx) noexcept;
    [[nodiscard]] bool waitForQueue(bool drain) noexcept;
    [[nodiscard]] bool pumpProtocol() noexcept;
    void dispatchPending() noexcept;
    void defer(const Notification& notice) noexcept;
    void deferStatus(msg::Status status, WireRoute route = {}) noexcept;
    void reportStatus(msg::Status status, WireRoute route) noexcept;
    bool checkOperationAllowed(const Transaction& tx) noexcept;
    void finish(Result result, const std::optional<Message>& message = std::nullopt) noexcept;
    void processTransportFault() noexcept;

    ScreenLayout _screen{};

    wire::Port& _stream;
    Gateway _gateway;
    Session _session;

    msg::Status _lastError{};
    WireRoute _lastErrorRoute{};
    BkCmd _effectiveBkcmd = BkCmd::OnFailure;
    bool _statusMayBePending = false;
    uint8_t _currentPage = 0xFFu;
    static_assert(NEX_PENDING_EVENT_CAPACITY >= 3u);
    detail::Queue<Notification, NEX_PENDING_EVENT_CAPACITY> _pending;
    bool _dispatching = false;
    bool _notificationBackpressure = false;

    ClockMsFn _clockMsFn;
    AppTiming::IdleFn _idle;
    std::uint32_t _timeoutMs = AppTiming::kDefaultTimeoutMs;
};

} // namespace nex
