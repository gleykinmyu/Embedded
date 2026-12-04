#pragma once

#include "nexTimeout.hpp"
#include "nexTransaction.hpp"

namespace nex {

class Gateway;

/**
 * Очередь `Transaction` и жизненный цикл активной tx: `begin` → `transmit` → `pollTimeout` → `end`.
 * Вызывается из `Application::update()`; сбои → `AppError::Session` через `onStatus`.
 */
class Session {
public:
    using Kind = Transaction::Kind;

    enum class Status : uint8_t {
        Idle = 0,
        Active,               /**< begin: транзакция активирована, ожидание TX/ответа. */
        QueueFull,
        QueueEmptyTransaction,
        QueueEmplaceFailed,
        PushFailed,           /**< begin: `Gateway::pushCommand` провалился. */
        TransmitFailed,       /**< transmit: UART/шлюз не принял байты. */
        ReceiveFailed,        /**< RX: ошибка Gateway / IByteStream после приёма. */
        Timeout,              /**< нет ответа в срок. */
        Complete,     /**< TX готов, status с панели не ожидается — `end(true)` снаружи. */
    };

    Session() noexcept = default;

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /** Одна попытка поставить tx в очередь; без `update()` / spin. */
    [[nodiscard]] bool tryEnqueue(Transaction tx) noexcept;

    /**
     * Активировать голову очереди: `pushCommand` в Gateway.
     * @return false — `PushFailed` или предусловия не выполнены (`Idle`, очередь пуста, TX занят).
     */
    [[nodiscard]] bool begin(Gateway& gateway) noexcept;

    /**
     * Продолжить TX активной транзакции (`Gateway::transmit`).
     * @return false — `TransmitFailed`; при `!isActive()` — true (нечего слать).
     */
    [[nodiscard]] bool transmit(Gateway& gateway, MISC::time_t now_ms, MISC::time_t timeout_ms) noexcept;

    /** Завершить активную транзакцию: снять таймер, pop головы очереди. @a success — сбросить статусы ошибок. */
    void end(bool success) noexcept;

    /** Get / Command с ожиданием panel-status; не assign (`kAwaitingNone`), не transparent. */
    [[nodiscard]] bool canRetryActive(BkCmd bkcmd) const noexcept;

    /** Повторная отправка active tx без `pop()`; вызывать при `canRetryActive` и `gateway.isTxIdle()`. */
    bool retryActive(Gateway& gateway, BkCmd bkcmd) noexcept;

    void resetActive() noexcept;
    void clearTimeout() noexcept;
    void noteReceiveFailed() noexcept { _status = Status::ReceiveFailed; }

    /**
     * Таймаут ответа: проверка дедлайна; после полного TX — постановка таймера или `ResponseComplete`.
     * @return true — смотреть `getStatus()` (`ResponseTimedOut` / `ResponseComplete`), завершить сессию снаружи.
     */
    [[nodiscard]] bool pollTimeout(Gateway& gateway, MISC::time_t now_ms, MISC::time_t timeout_ms, BkCmd bkcmd) noexcept;
    
    [[nodiscard]] Status getStatus() const noexcept { return _status; }
    void clearError() noexcept {
        _status = Status::Idle;
        _queue.clearError();
    }

    /** Отказ постановки после stall / без spin — не гасит TX (`isActive` на `_txActive`). */
    void noteQueueFull() noexcept { _status = Status::QueueFull; }

    /** TX в полёте (`begin`…`end`); не зависит от `_status` (может быть `QueueFull` параллельно). */
    [[nodiscard]] inline bool isActive() const noexcept { return _txActive; }
    [[nodiscard]] inline bool hasQueued() const noexcept { return !_queue.isEmpty(); }
    [[nodiscard]] inline bool isQueueFull() const noexcept { return _queue.isFull(); }
    [[nodiscard]] inline std::size_t queuedCount() const noexcept { return _queue.count(); }
    [[nodiscard]] inline const Transaction* current() const noexcept { return _queue.peek(); }
    /** `index` от головы очереди (0 = current); `nullptr` если вне диапазона. */
    [[nodiscard]] inline const Transaction* queuedAt(std::size_t index) const noexcept {
        return _queue.at(index);
    }

private:
    detail::TransactionQueue _queue;
    Status _status = Status::Idle;
    bool _txActive = false;

    MsTimer _responseTimer{};
};

inline const char* cstr(Session::Status s) noexcept {
    switch (s) {
    case Session::Status::Idle: return "Idle";
    case Session::Status::Active: return "Active";
    case Session::Status::QueueFull: return "QueueFull";
    case Session::Status::QueueEmptyTransaction: return "QueueEmptyTransaction";
    case Session::Status::QueueEmplaceFailed: return "QueueEmplaceFailed";
    case Session::Status::PushFailed: return "PushFailed";
    case Session::Status::TransmitFailed: return "TransmitFailed";
    case Session::Status::ReceiveFailed: return "ReceiveFailed";
    case Session::Status::Timeout: return "TimedOut";
    case Session::Status::Complete: return "Complete";
    default: return "?";
    }
}

} // namespace nex
