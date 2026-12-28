#pragma once
#include <cstdint>
#include "nexProtocol.hpp"
#include "nexMessages.hpp"
#include "nexCommands.hpp"
#include "nexTimeout.hpp"
#include "nexTransport.hpp"

/** UART TX/RX: `RxFramer` / `TxFramer`, `Gateway::pushCommand` / `receive`. */

namespace nex {

/**
 * Потоковый разбор UART: накопление байт до полного кадра (заголовок + payload + `0xFF×3`).
 */
class RxFramer {
public:
    enum class Error : uint8_t { None, Overflow, Malformed };

    RxFrame frame{};

    void reset() noexcept;
    [[nodiscard]] bool pending() const noexcept { return _state != State::WaitHeader; }
    bool appendByte(uint8_t byte, bool extendedTouch = false) noexcept;
    Error takeError() noexcept;

private:
    enum class State : uint8_t {
        WaitHeader, ZeroPrefix, ReadLength, CollectPayload, WaitTerminator,
        CollectTerminated, SkipPayload, Resync
    };

    void beginFrame(uint8_t header) noexcept;
    bool complete(bool extendedTouch) noexcept;

    State _state = State::WaitHeader;
    uint16_t _remaining = 0;
    uint8_t _terms = 0;
    Error _error = Error::None;
};

/** Неблокирующая отправка `TxFrame` в `wire::Port`. */
class TxFramer {
public:
    enum class Status : uint8_t {
        OK = 0,
        /** `write()==0`, TX-кольцо полно — ждать IRQ. */
        WaitTxSpace,
        /** Порт закрыт или произошла ошибка записи. */
        Closed,
    };

    TxFrame frame{};

    void reset() noexcept;
    bool isIdle() const noexcept;
    [[nodiscard]] std::size_t totalWritten() const noexcept { return _totalWritten; }
    bool beginRaw(const uint8_t* data, size_t len) noexcept;
    Status tick(wire::Port& stream) noexcept;

private:
    enum class State : uint8_t { Idle, FramePayload, RawPayload };

    size_t _pos = 0u;
    std::size_t _totalWritten = 0u;
    const uint8_t* _rawData = nullptr;
    size_t _rawLen = 0u;
    State _state = State::Idle;
};

/** Шлюз UART с протоколом Nextion (`pushCommand` / `transmit` / `receive`). */
class Gateway {
public:
    /**
     * Последняя ошибка шлюза (`_status`). Выставляет только `Gateway` (nexGateway.cpp);
     * сброс — `clearError()` (успех в `pushCommand` / `writeTransparentRaw` / `receive`,
     * либо снаружи: `Application::clearErrors()`).
     */
    enum class Status : uint8_t {
        /** Нет ошибки; начальное значение и после `clearError()`. */
        OK = 0,
        /** `transmit()`: hard fault потока, stall-timeout TX или `tick()` false. */
        StreamTxError,
        /** `receive()`: `DataError` / переполнение RX — framer reset, `purge()`; при OverFlowRX ещё `clearErrors()`. */
        StreamRxError,
        /** `pushCommand()`: TX занят — предыдущий кадр ещё не ушёл (`!_txFramer.isIdle()`). */
        TxBusy,
        /** `writeTransparentRaw()`: `TxFramer::beginRaw()` не стартовал — TX занят (raw или frame). */
        TxBusyRaw,
        /** Кадр превышает ёмкость RX. */
        RxOverflow,
        /** `pushCommand()`: `Command::serialize()` вернул false; деталь — `cmd.getStatus()`. */
        SerializeFailed,
        /** `pushCommand()` — длина кадра 0 после serialize; `writeTransparentRaw()` — `len == 0`. */
        EmptyPayload,
        /** `writeTransparentRaw()` — `data == nullptr`. */
        NullPointer,
        RxMalformed,
        RxTimeout,
    };

    explicit Gateway(wire::Port& s);

    [[nodiscard]] Status getStatus() const noexcept { return _status; }
    void clearError() noexcept { _status = Status::OK; }

    bool isTxIdle() const noexcept { return _txFramer.isIdle(); }
    [[nodiscard]] std::size_t totalWritten() const noexcept { return _txFramer.totalWritten(); }

    bool pushCommand(const Command& cmd);
    /** Продолжить TX; при полном TX-кольце (`write()==0`) — yield до следующего вызова. */
    bool transmit(std::uint32_t now_ms, std::uint32_t timeout_ms) noexcept;
    bool receive(Message& out, std::uint32_t now_ms, std::uint32_t timeout_ms,
        std::size_t& byteBudget);
    void cancelTransmit() noexcept;
    void resetReceive() noexcept;
    bool writeTransparentRaw(const uint8_t* data, size_t len) noexcept;

private:
    void recoverStreamRxOverFlow() noexcept;
    void onStreamReadFault(wire::Status streamSt) noexcept;

    wire::Port& _stream;
    RxFramer _rxFramer;
    TxFramer _txFramer;
    timing::Timeout _txStallTimer{};
    std::uint32_t _lastRxByteAt = 0;
    Status _status = Status::OK;
};

inline const char* cstr(TxFramer::Status s) noexcept {
    switch (s) {
    case TxFramer::Status::OK: return "OK";
    case TxFramer::Status::WaitTxSpace: return "WaitTxSpace";
    case TxFramer::Status::Closed: return "Closed";
    default: return "?";
    }
}

inline const char* cstr(Gateway::Status s) noexcept {
    switch (s) {
    case Gateway::Status::OK: return "OK";
    case Gateway::Status::TxBusy: return "TxBusy";
    case Gateway::Status::SerializeFailed: return "SerializeFailed";
    case Gateway::Status::EmptyPayload: return "EmptyPayload";
    case Gateway::Status::NullPointer: return "NullPointer";
    case Gateway::Status::RxOverflow: return "RxPayloadOverflow";
    case Gateway::Status::RxMalformed: return "RxMalformed";
    case Gateway::Status::RxTimeout: return "RxTimeout";
    case Gateway::Status::TxBusyRaw: return "TxBusyRaw";
    case Gateway::Status::StreamTxError: return "StreamTxError";
    case Gateway::Status::StreamRxError: return "StreamRxError";
    default: return "?";
    }
}

} // namespace nex
