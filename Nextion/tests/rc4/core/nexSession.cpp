#include "nexSession.hpp"
#include "core/nexGateway.hpp"

namespace nex {
namespace {

Session::Status queueToSession(detail::TransactionQueue::Status st) noexcept {
    switch (st) {
    case detail::TransactionQueue::Status::Full:
        return Session::Status::QueueFull;
    case detail::TransactionQueue::Status::EmptyTransaction:
        return Session::Status::QueueEmptyTransaction;
    case detail::TransactionQueue::Status::EmplaceFailed:
        return Session::Status::QueueEmplaceFailed;
    default:
        return Session::Status::Idle;
    }
}

} // namespace

bool Session::tryEnqueue(Transaction tx) noexcept {
    if (_queue.push(tx)) {
        if (!_txActive)
            _status = Status::Idle;
        return true;
    }
    _status = queueToSession(_queue.getStatus());
    return false;
}

bool Session::begin(Gateway& gateway) noexcept {
    if (!hasQueued() || isActive() || !gateway.isTxIdle())
        return false;

    const Transaction* const queued = _queue.peek();
    clearError();

    if (!gateway.pushCommand(queued->command())) {
        _status = Status::PushFailed;
        return false;
    }

    clearTimeout();
    _txActive = true;
    _status = Status::Active;
    return true;
}

bool Session::transmit(Gateway& gateway, std::uint32_t now_ms, std::uint32_t timeout_ms) noexcept {
    if (!isActive())
        return true;

    if (!gateway.transmit(now_ms, timeout_ms)) {
        _status = Status::TransmitFailed;
        return false;
    }
    return true;
}

void Session::end(bool success) noexcept {
    clearTimeout();
    _txActive = false;
    _queue.pop();
    if (success)
        clearError();
}

bool Session::pollTimeout(Gateway& gateway, std::uint32_t now_ms, std::uint32_t timeout_ms, BkCmd bkcmd) noexcept {
    if (_responseTimer.isRunning() && isActive()) {
        if (_responseTimer.timedOut(now_ms)) {
            _status = Status::Timeout;
            return true;
        }
    }

    if (!gateway.isTxIdle() || !isActive())
        return false;

    const Transaction* const tx = current();
    if (tx == nullptr)
        return false;

    switch (tx->kind) {
    case Transaction::Kind::TransparentTx:
    case Transaction::Kind::RawDataRx:
    case Transaction::Kind::TftUpload:
        return false;

    case Transaction::Kind::Command:
        if (tx->sessionWaitMask(bkcmd) == msg::kAwaitingNone) {
            _status = Status::Complete;
            return true;
        }
        break;

    case Transaction::Kind::GetNumeric:
    case Transaction::Kind::GetString:
        return false;
    }

    _responseTimer.startOnce(now_ms, timeout_ms);
    return false;
}

void Session::clearTimeout() noexcept {
    _responseTimer.stop();
}

} // namespace nex
