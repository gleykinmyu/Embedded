#include "nexSession.hpp"
#include "nexGateway.hpp"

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
    const Status fail = queueToSession(_queue.getStatus());
    /* Full не пишем здесь — noteQueueFull() после stall в Application. */
    if (fail == Status::QueueFull)
        return false;
    if (!_txActive)
        _status = fail;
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

bool Session::transmit(Gateway& gateway, MISC::time_t now_ms, MISC::time_t timeout_ms) noexcept {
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

bool Session::canRetryActive(BkCmd bkcmd) const noexcept {
    if (!isActive())
        return false;

    const Transaction* const tx = current();
    if (tx == nullptr || tx->isEmpty())
        return false;

    switch (tx->kind) {
    case Transaction::Kind::GetNumeric:
    case Transaction::Kind::GetString:
        return true;
    case Transaction::Kind::Command:
        return tx->sessionWaitMask(bkcmd) != msg::kAwaitingNone;
    case Transaction::Kind::TransparentTx:
    case Transaction::Kind::RawDataRx:
        return false;//TODO доделать когда вернемся к TransparentTx и RawDataRx
    }
    return false;
}

bool Session::retryActive(Gateway& gateway, BkCmd bkcmd) noexcept {
    if (!canRetryActive(bkcmd))
        return false;

    if (!gateway.isTxIdle())
        return false;

    const Transaction* const tx = current();
    if (tx == nullptr || tx->isEmpty())
        return false;

    if (!gateway.pushCommand(tx->command())) {
        _status = Status::PushFailed;
        return false;
    }

    clearTimeout();
    _txActive = true;
    _status = Status::Active;
    return true;
}

bool Session::pollTimeout(Gateway& gateway, MISC::time_t now_ms, MISC::time_t timeout_ms, BkCmd bkcmd) noexcept {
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
        return false;

    case Transaction::Kind::Command:
        if (tx->sessionWaitMask(bkcmd) == msg::kAwaitingNone) {
            _status = Status::Complete;
            return true;
        }
        break;

    case Transaction::Kind::GetNumeric:
    case Transaction::Kind::GetString:
        break;
    }

    _responseTimer.startOnce(now_ms, timeout_ms);
    return false;
}

void Session::clearTimeout() noexcept {
    _responseTimer.stop();
}

void Session::resetActive() noexcept {
    clearTimeout();
    _txActive = false;
    if (_status == Status::Active)
        _status = Status::Idle;
}

} // namespace nex
