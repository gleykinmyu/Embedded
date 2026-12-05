#include "nexApplication.hpp"
#include "../core/nexTimeout.hpp"
#include "../comp/nexComponentBase.hpp"
#include "../core/nexStatusMask.hpp"
#include "../core/nexProtocol.hpp"

#include <cstdio>
#include <variant>

#include "../core/nexDebug.hpp"

namespace nex {

namespace {

#if defined(NEX_DEBUG)
constexpr std::size_t kQueueDumpSteps = 5u;

const char* cstr(Transaction::Kind kind) noexcept {
    switch (kind) {
    case Transaction::Kind::Command: return "Cmd";
    case Transaction::Kind::GetNumeric: return "GetN";
    case Transaction::Kind::GetString: return "GetS";
    case Transaction::Kind::TransparentTx: return "TxRaw";
    case Transaction::Kind::RawDataRx: return "RxRaw";
    case Transaction::Kind::TftUpload: return "TftUpload";
    default: return "?";
    }
}

void debugDumpSessionQueue(const Session& session, std::size_t maxSteps = kQueueDumpSteps) noexcept {
    const std::size_t n = session.queuedCount();
    detail::nexLogPrint("QueueFull dump count=%u active=%u cap=%u:\n",
        static_cast<unsigned>(n), session.isActive() ? 1u : 0u,
        static_cast<unsigned>(detail::TransactionQueue::kCapacity));

    const std::size_t steps = (n < maxSteps) ? n : maxSteps;
    for (std::size_t i = 0u; i < steps; ++i) {
        const Transaction* const tx = session.queuedAt(i);
        if (tx == nullptr)
            break;

        TxFrame frame{};
        const bool ok = tx->command().serialize(frame);
        detail::nexLogPrint("  [%u] %s p%u c%u tag=%u \"", static_cast<unsigned>(i), cstr(tx->kind),
            static_cast<unsigned>(tx->route.page), static_cast<unsigned>(tx->route.comp),
            static_cast<unsigned>(tx->tag));
        if (ok) {
            for (uint16_t j = 0u; j < frame.length; ++j) {
                const uint8_t b = frame.payload[j];
                if (b >= 0x20u && b < 0x7Fu)
                    std::printf("%c", static_cast<char>(b));
                else
                    std::printf("\\x%02X", static_cast<unsigned>(b));
            }
        } else {
            std::printf("<serialize fail %s>", cstr(tx->command().getStatus()));
        }
        std::printf("\"\n");
    }
    if (n > maxSteps)
        detail::nexLogPrint("  ... +%u more\n", static_cast<unsigned>(n - maxSteps));
}
#endif

} // namespace

Application::Application(BIF::IByteStream& stream, Rect screen, AppTiming timing) noexcept
    : cs(*this)
    , touch(*this)
    , sleep(*this)
    , bkcmd(*this, "bkcmd", SysVarTag::Bkcmd, BkCmd::OnFailure)
    , sys{SysVar<uint32_t>(*this, "sys0", SysVarTag::Sys0), SysVar<uint32_t>(*this, "sys1", SysVarTag::Sys1),
        SysVar<uint32_t>(*this, "sys2", SysVarTag::Sys2)}
    , pio{SysVar<uint8_t>(*this, "pio0", SysVarTag::Pio0), SysVar<uint8_t>(*this, "pio1", SysVarTag::Pio1),
        SysVar<uint8_t>(*this, "pio2", SysVarTag::Pio2), SysVar<uint8_t>(*this, "pio3", SysVarTag::Pio3),
        SysVar<uint8_t>(*this, "pio4", SysVarTag::Pio4), SysVar<uint8_t>(*this, "pio5", SysVarTag::Pio5),
        SysVar<uint8_t>(*this, "pio6", SysVarTag::Pio6), SysVar<uint8_t>(*this, "pio7", SysVarTag::Pio7)}
    , _screen(screen.w, screen.h)
    , _stream(stream)
    , _gateway(stream)
    , _clockMsFn(timing.clockMs)
    , _idle(timing.idle)
    , _timeoutMs(timing.timeoutMs)
{
    NEX_ASSERT(timing.clockMs != nullptr);
#if defined(NEX_LOG_TICKS)
    detail::setNexLogTickFn(timing.clockMs);
#endif
}

void Application::onTimeout(const Transaction& active) noexcept {
    onStatus(appErrorFrom(Session::Status::Timeout), active.route);
}

bool Application::assumeBkcmdAfterSync(BkCmd mode) noexcept {
    if (mode > BkCmd::Always || _session.isActive() || !_gateway.isTxIdle() || !_stream.isOpen())
        return false;
    _gateway.resetReceive();
    _effectiveBkcmd = mode;
    _statusMayBePending = false;
    bkcmd.applyResponse({static_cast<int32_t>(mode)});
    return true;
}

bool Application::resumeReadsAfterSync() noexcept {
    if (_session.hasQueued() || !_gateway.isTxIdle() || !_stream.isOpen())
        return false;
    auto* const requests = requestHooks();
    if (requests == nullptr)
        return false;
    _gateway.resetReceive();
    requests->resync();
    _statusMayBePending = false;
    return true;
}

bool Application::cancelService() noexcept {
    if (!_session.isActive() || !_session.current()->isTransfer())
        return false;
    _gateway.cancelTransmit();
    finish(Result::Cancelled, makeAppError(AppError::ServiceUnavailable, 0));
    return true;
}

bool Application::resumeServicesAfterSync() noexcept {
    auto* service = serviceHooks();
    if (service == nullptr || _session.isActive() || !_gateway.isTxIdle() || !_stream.isOpen())
        return false;
    _gateway.resetReceive();
    _gateway.clearError();
    _statusMayBePending = false;
    if (auto* requests = requestHooks())
        requests->resync();
    service->resync();
    return true;
}

bool Application::checkOperationAllowed(const Transaction& tx) noexcept {
    if (tx.isTransfer() || tx.command().transfer().mode != Command::TransferMode::None) {
        auto* service = serviceHooks();
        if (tx.isTransfer() && service && service->accepts(tx)
            && (tx.kind != Transaction::Kind::RawDataRx || bkcmd == BkCmd::Off))
            return true;
        reportStatus(makeAppError(AppError::ServiceUnavailable, 0), tx.route);
        return false;
    }
    if (!tx.isRead())
        return true;
    const auto* const requests = requestHooks();
    if (requests != nullptr && !requests->blocked())
        return true;
    reportStatus(makeAppError(AppError::RequestRecovery, 0), tx.route);
    return false;
}

void Application::finish(Result result, const std::optional<Message>& message) noexcept {
    const Transaction* const tx = _session.current();
    if (tx == nullptr)
        return;

    Notification notice;
    notice.completion = Completion{tx->route, tx->tag, tx->kind, result};
    if (result == Result::Timeout) {
        Transaction metadata;
        metadata.kind = tx->kind;
        metadata.route = tx->route;
        metadata.tag = tx->tag;
        metadata.awaiting_status = tx->awaiting_status;
        notice.data = metadata;
    } else if (message) {
        notice.data = *message;
        notice.route = tx->route;
        notice.tag = tx->tag;
        notice.routed = true;
        if (tx->isRead()) {
            notice.readMirror = tx->mirror();
            notice.readRevision = tx->revision;
        }
    } else {
        notice.data = std::monostate{};
    }

    if (tx->isRead()) {
        if (auto* const requests = requestHooks())
            requests->finish(result == Result::Timeout || result == Result::RxError
                || result == Result::TxError);
    }
    if (result == Result::Sent && _effectiveBkcmd != BkCmd::Off)
        _statusMayBePending = true;
    else if (result == Result::Success && tx->isRead())
        _statusMayBePending = false;
    if (tx->route.isSysVar() && tx->tag == static_cast<uint8_t>(SysVarTag::Bkcmd)) {
        if (tx->kind == Transaction::Kind::Command && result == Result::Sent) {
            _effectiveBkcmd = static_cast<BkCmd>(tx->revision);
            _statusMayBePending = true;
        } else if (tx->isRead() && result == Result::Success && message) {
            if (const auto* reply = std::get_if<msg::getNumeric>(&*message);
                reply && reply->value >= 0 && reply->value <= static_cast<int32_t>(BkCmd::Always))
                _effectiveBkcmd = static_cast<BkCmd>(reply->value);
        }
    }
    if (auto* mirror = tx->isTransfer() || tx->isRead() ? nullptr : tx->mirror();
        mirror && mirror->revision == tx->revision) {
        mirror->state = result == Result::Sent ? MirrorState::Sent
            : result == Result::Success ? MirrorState::Confirmed : MirrorState::Invalid;
    }
    if (tx->isTransfer()) {
        if (auto* service = serviceHooks())
            service->finish(*tx, result != Result::Success && result != Result::SerializeError);
    }
    if (tx->kind == Transaction::Kind::TftUpload && result == Result::Success) {
        _currentPage = 0xff;
        _effectiveBkcmd = BkCmd::OnFailure;
        _statusMayBePending = true;
        if (auto* requests = requestHooks())
            requests->resync();
    }
    _session.end(result == Result::Success || result == Result::Sent);
    defer(notice);
}

bool Application::tryEnqueue(Transaction tx) noexcept {
    if (!checkOperationAllowed(tx))
        return false;
    if (_session.tryEnqueue(tx))
        return true;

    /* Полнота — по очереди: при Active + Full getStatus() остаётся Active. */
    if (!_session.isQueueFull())
        reportStatus(appErrorFrom(_session.getStatus()), tx.route);
    return false;
}

bool Application::enqueue(Transaction tx) noexcept {
    return submit(tx);
}

bool Application::requestAttribute(const detail::AttributeRead& request) noexcept {
    if (&request.owner != this || (request.component && !request.component->canAccess()))
        return false;
    const bool numeric = request.kind == detail::ReadKind::Numeric;
    const cmd::Get command = numeric ? cmd::Get::numeric(request.target) : cmd::Get::string(request.target);
    const auto kind = numeric ? Transaction::Kind::GetNumeric : Transaction::Kind::GetString;
    Transaction tx{command, request.route, request.tag, kind};
    if (request.mirror) {
        tx.bindMirror(*request.mirror);
        tx.revision = request.mirror->revision;
    }
    return submit(tx);
}

bool Application::submit(Transaction tx) noexcept {
    if (!checkOperationAllowed(tx))
        return false;
    if (_session.tryEnqueue(tx))
        return true;
    if (_session.isQueueFull()) {
        if (waitForQueue(false)) {
            if (!checkOperationAllowed(tx))
                return false;
            if (_session.tryEnqueue(tx))
                return true;
        }
        if (_session.isQueueFull())
            _session.noteQueueFull();
    }
    reportStatus(appErrorFrom(_session.getStatus()), tx.route);
    return false;
}

bool Application::waitForQueue(bool drain) noexcept {
    const auto waiting = [this, drain] {
        return drain ? _session.hasQueued() : _session.isQueueFull();
    };
    MsTimer stall;
    stall.start(nowMs(), _timeoutMs);
    std::size_t idlePolls = 0;
    static_assert(NEX_MAX_IDLE_POLLS > 0u);

    while (waiting()) {
        const auto queued = _session.queuedCount();
        const auto written = _gateway.totalWritten();
        if (!pumpProtocol())
            return false;
        if (!waiting())
            break;
        if (_session.queuedCount() < queued || _gateway.totalWritten() != written) {
            stall.start(nowMs(), _timeoutMs);
            idlePolls = 0;
        } else {
            if (stall.timedOut(nowMs()) || ++idlePolls >= NEX_MAX_IDLE_POLLS)
                return false;
            if (_idle != nullptr)
                _idle();
        }
    }
    return true;
}

bool Application::pumpUntilIdle() noexcept {
    return waitForQueue(true);
}

void Application::defer(const Notification& notice) noexcept {
    if (!_pending.push(notice))
        _notificationBackpressure = true;
}

void Application::deferStatus(msg::Status status, Route route) noexcept {
    defer({Message{status}, route, 0, true});
}

void Application::reportStatus(msg::Status status, Route route) noexcept {
    deferStatus(status, route);
    dispatchPending();
}

void Application::dispatchPending() noexcept {
    if (_dispatching)
        return;
    _dispatching = true;
    // Do not make a single update unbounded if a callback generates more work.
    const std::size_t count = _pending.size();
    for (std::size_t i = 0; i < count; ++i) {
        Notification notice;
        if (!_pending.pop(notice))
            break;
        if (const auto* timeout = std::get_if<Transaction>(&notice.data)) {
            onTimeout(*timeout);
        } else if (const auto* message = std::get_if<Message>(&notice.data)) {
            if (!notice.routed)
                dispatchEvent(*message);
            else if (const auto* status = std::get_if<msg::Status>(message))
                onStatus(*status, notice.route);
            else if (!notice.readMirror || notice.readMirror->revision == notice.readRevision) {
                if (const auto* numeric = std::get_if<msg::getNumeric>(message))
                    onResponse(*numeric, notice.route, notice.tag);
                else if (const auto* string = std::get_if<msg::getString>(message))
                    onResponse(*string, notice.route, notice.tag);
            }
        }
        if (notice.completion)
            onCompletion(*notice.completion);
    }
    if (_notificationBackpressure && _pending.empty()) {
        _notificationBackpressure = false;
        onStatus(makeAppError(AppError::NotificationBackpressure, 0));
    }
    _dispatching = false;
}

void Application::update() noexcept {
    (void)pumpProtocol();
    dispatchPending();
}

bool Application::pumpProtocol() noexcept {
    // Reserve slots for operation completion and transport diagnostics.
    if (_pending.space() < 3u)
        return false;
    const auto now_ms = nowMs();
    auto* service = serviceHooks();
    if (service && service->blocked())
        return false;

    if (_session.hasQueued() && !_session.isActive() && _gateway.isTxIdle()) {
        auto* const requests = _session.current()->isRead() ? requestHooks() : nullptr;
        if (_session.current()->isRead() && (requests == nullptr || requests->blocked())) {
            finish(Result::Cancelled, makeAppError(AppError::RequestRecovery, 0));
        } else if (_session.current()->kind == Transaction::Kind::RawDataRx
                   && (_effectiveBkcmd != BkCmd::Off || _statusMayBePending)) {
            finish(Result::SerializeError, makeAppError(AppError::ServiceUnavailable, 0));
        } else if (!_session.begin(_gateway)) {
            finish(Result::SerializeError, appErrorFrom(_session.getStatus(), _gateway.getStatus()));
            _gateway.clearError();
        }
    }
    if (!_session.transmit(_gateway, now_ms, _timeoutMs)) {
        finish(Result::TxError, appErrorFrom(_session.getStatus(), _gateway.getStatus()));
        _gateway.clearError();
        if (service && service->blocked())
            return true;
    }

    if (_session.isActive() && _session.current()->isTransfer()) {
        using Outcome = detail::ServiceHooks::Outcome;
        std::optional<Message> event;
        const auto outcome = service->step(*_session.current(), _gateway, _stream,
            now_ms, _timeoutMs, event);
        if (event)
            defer({*event});
        switch (outcome) {
        case Outcome::Pending: break;
        case Outcome::Success: finish(Result::Success); break;
        case Outcome::Timeout: finish(Result::Timeout); break;
        case Outcome::Transport:
        case Outcome::Protocol:
            _gateway.cancelTransmit();
            finish(outcome == Outcome::Transport ? Result::RxError : Result::PanelError,
                makeAppError(AppError::ServiceUnavailable, static_cast<uint16_t>(outcome)));
            break;
        }
        return true;
    }

    if (_session.isActive() && !_stream.isOpen()) {
        _gateway.cancelTransmit();
        finish(Result::RxError, appErrorFrom(Session::Status::ReceiveFailed));
        return true;
    }

    Message message{};
    static_assert(NEX_RX_BYTE_BUDGET > 0u);
    std::size_t byteBudget = NEX_RX_BYTE_BUDGET;
    while (_pending.space() > 2u && _gateway.receive(message, now_ms, _timeoutMs, byteBudget)) {
        if (const auto* system = std::get_if<msg::evSystem>(&message)) {
            if (system->code == msg::evSystem::Code::StartupPreamble
                || system->code == msg::evSystem::Code::NextionReady) {
                if (_session.isActive() && _session.current()->isRead()) {
                    if (!_gateway.isTxIdle())
                        _gateway.cancelTransmit();
                    finish(Result::RxError, appErrorFrom(Session::Status::ReceiveFailed));
                }
            }
        }
        if (!dispatchResponse(message, _gateway.isTxIdle()))
            defer({message});
    }
    processTransportFault();
    // Give a buffered reply one bounded RX pass before checking the deadline.
    const BkCmd waitMode = _statusMayBePending ? BkCmd::Off : _effectiveBkcmd;
    if (_session.isActive() && _session.current()->isRead() && _gateway.isTxIdle()) {
        if (auto* const requests = requestHooks()) {
            if (requests->pollDeadline(now_ms, _timeoutMs))
                finish(Result::Timeout);
        }
    } else if (_session.pollTimeout(_gateway, now_ms, _timeoutMs, waitMode)) {
        if (_session.getStatus() == Session::Status::Timeout)
            finish(Result::Timeout);
        else if (_session.getStatus() == Session::Status::Complete)
            finish(Result::Sent);
    }
    return true;
}

void Application::processTransportFault() noexcept {
    const auto gatewayStatus = _gateway.getStatus();
    if (gatewayStatus == Gateway::Status::OK)
        return;

    if (gatewayStatus == Gateway::Status::StreamRxError && _session.isActive()) {
        if (!_gateway.isTxIdle())
            _gateway.cancelTransmit();
        finish(Result::RxError, appErrorFrom(Session::Status::ReceiveFailed, gatewayStatus));
    } else {
        deferStatus(appErrorFrom(gatewayStatus));
    }
    if (_stream.getStatus() != BIF::IByteStream::Status::OK)
        _stream.clearErrors();
    _gateway.clearError();
}

bool Application::dispatchResponse(const Message& m, bool txIdle) noexcept {
    if (!txIdle || !_session.isActive())
        return false;

    const Transaction* const active = _session.current();
    if (active == nullptr)
        return false;

    if (active->isRead()) {
        auto* const requests = requestHooks();
        if (requests == nullptr)
            return false;
        const auto statusMask = _statusMayBePending ? msg::kAwaitingNone
            : active->awaiting_status & msg::bkcmdAllowedStatus(_effectiveBkcmd);
        const auto reply = requests->classify(m, active->kind == Transaction::Kind::GetString, statusMask);
        if (reply == detail::RequestHooks::Reply::Unmatched)
            return false;
        finish(reply == detail::RequestHooks::Reply::Value ? Result::Success : Result::PanelError, m);
        return true;
    }

    const auto* status = std::get_if<msg::Status>(&m);
    if (status == nullptr || _statusMayBePending || active->kind != Transaction::Kind::Command
        || active->sessionWaitMask(_effectiveBkcmd) == msg::kAwaitingNone
        || !active->correlatesWith(*status, _effectiveBkcmd))
        return false;
    finish(status->isOK() ? Result::Success : Result::PanelError, m);
    return true;
}

void Application::dispatchEvent(const Message& m) noexcept {
    if (const auto* e = std::get_if<msg::evUser>(&m)) {
        onUserEvent(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evUserComp>(&m)) {
        onUserCompEvent(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evPage>(&m)) {
        onPageChange(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::Status>(&m)) {
        onStatus(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evTouch>(&m)) {
        onTouch(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evTouchXY>(&m)) {
        onTouchXY(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evSystem>(&m)) {
        onSystemEvent(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evTransparent>(&m)) {
        onTransparentEvent(*e);
        return;
    }
    if (const auto* e = std::get_if<msg::evMsgBox>(&m)) {
        onMsgBox(*e);
        return;
    }
}

void Application::onTouch(const msg::evTouch& e) {
    (void)e;
}

void Application::onTouchXY(const msg::evTouchXY& e) {
    (void)e;
}

void Application::onMsgBox(const msg::evMsgBox& e) noexcept {
    (void)e;
}

void Application::onAfterMsgBox(const msg::evMsgBox& e) noexcept {
    (void)e;
}

void Application::onPageChange(const msg::evPage& e) noexcept {
    _currentPage = e.page;
}

void Application::onStatus(const msg::Status& status, Route route) noexcept {
    if (status.isOK() || (status == _lastError && route == _lastErrorRoute))
        return;

    _lastError = status;
    _lastErrorRoute = route;
    printStatusError(status, route);

#if defined(NEX_DEBUG)
    if (status.isAppError() && appErrorReporter(status) == AppError::Session
        && static_cast<Session::Status>(appErrorDetail(status) & 0xFFu) == Session::Status::QueueFull) {
        debugDumpSessionQueue(_session);
    }
#endif
}

void Application::onResponse(const msg::getNumeric& response, Route route, uint8_t tag) noexcept
{
    if (route.isSysVar()) {
        switch (static_cast<SysVarTag>(tag)) {
        case SysVarTag::Bkcmd:
            if (response.value >= 0 && response.value <= static_cast<int32_t>(BkCmd::Always))
                bkcmd.applyResponse(response);
            else
                reportStatus(appErrorFrom(Command::Status::InvalidFields), route);
            break;
        case SysVarTag::Sys0:
        case SysVarTag::Sys1:
        case SysVarTag::Sys2:
            sys[static_cast<size_t>(tag) - static_cast<size_t>(SysVarTag::Sys0)].applyResponse(response);
            break;
        case SysVarTag::Pio0:
        case SysVarTag::Pio1:
        case SysVarTag::Pio2:
        case SysVarTag::Pio3:
        case SysVarTag::Pio4:
        case SysVarTag::Pio5:
        case SysVarTag::Pio6:
        case SysVarTag::Pio7:
            pio[static_cast<size_t>(tag) - static_cast<size_t>(SysVarTag::Pio0)].applyResponse(response);
            break;
        case SysVarTag::Tch0:
        case SysVarTag::Tch1:
        case SysVarTag::Tch2:
        case SysVarTag::Tch3:
            touch.tch[static_cast<size_t>(tag) - static_cast<size_t>(SysVarTag::Tch0)].applyResponse(response);
            break;
        default:
            break;
        }
    }
    (void)response;
    (void)route;
    (void)tag;
}

void Application::onResponse(const msg::getString& response, Route route, uint8_t tag) noexcept
{
    (void)response;
    (void)route;
    (void)tag;
}

void Application::clearErrors() noexcept {
    _lastError = msg::Status{};
    _lastErrorRoute = {};
    _stream.clearErrors();
    _gateway.clearError();
    _session.clearError();
}

} // namespace nex
