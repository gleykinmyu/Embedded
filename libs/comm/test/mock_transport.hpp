/**
 * @file comm/test/mock_transport.hpp
 * @brief Тестовый транспорт: внутренние слоты, буфер кадра и ручное завершение TX.
 *
 * Слоты — деталь мока. Общий Transport видит только txSpace, transmit, pollTx и receive.
 * transmit не завершает передачу. Итог задаёт complete(), таймаут слота или close.
 * Успешный transmit пишет TxJob* в TxSlot. pollTx обнуляет его до onTxDone.
 * txSpace — число свободных слотов, пока порт открыт, иначе 0.
 * receive на закрытом порту не читает очередь и не вызывает callback.
 * После создания транспорт открыт. close — метод этого мока, не общего Transport.
 * Пока идёт обслуживание, закрытие отказывается и порт остаётся открытым.
 * Иначе приём прекращается, записанный итог сохраняется, кадру без итога
 * ставится Aborted (уже истёкший срок — Timeout), затем Transport::abort.
 * abort доставляет onTxDone. Деструктор закрывает порт, если он ещё открыт.
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "bitsery/custom/msb_bitpack.hpp"
#include "bitsery/custom/serializer.hpp"
#include "comm/transport.hpp"
#include "comm/tx_slot.hpp"
#include "ms_timer.hpp"

namespace comm {

template <uint8_t Slots = 1>
class MockTransport : public Transport<MockTransport<Slots>> {
    static_assert(Slots >= 1u && Slots < 255u, "MockTransport: slots");
    friend class Transport<MockTransport<Slots>>;

public:
    static constexpr uint8_t kCap = 16;
    static constexpr uint8_t kRxDepth = 8;
    static constexpr uint8_t kRxPerTick = 2;

    MockTransport() = default;

    /**
     * Закрыть порт и доставить итоги, пока владельцы ещё живы.
     * Уничтожение во время обслуживания запрещено.
     */
    ~MockTransport()
    {
        assert(!isServicing());
        (void)close();
    }

    [[nodiscard]] bool isOpen() const noexcept { return _open; }

    /** Свободные слоты открытого порта. Закрытый порт не принимает передачи. */
    [[nodiscard]] size_t txSpace() const noexcept
    {
        if (!_open) {
            return 0;
        }
        size_t free = 0;
        for (uint8_t i = 0; i < Slots; ++i) {
            if (!_slots[i].isBusy()) {
                ++free;
            }
        }
        return free;
    }

    using Transport<MockTransport<Slots>>::isServicing;

    /**
     * false — вызов из обслуживания, порт не меняется.
     * true — приём прекращён, abort уже доставил итоги.
     * Повторный close снаружи обслуживания безопасен.
     */
    [[nodiscard]] bool close() noexcept
    {
        if (this->isServicing()) {
            return false;
        }
        if (!_open) {
            return true;
        }
        _open = false;
        for (uint8_t i = 0; i < Slots; ++i) {
            Slot& s = _slots[i];
            if (!s.isBusy() || s.pending) {
                continue;
            }
            s.pending = true;
            s.result = s.timer.timedOut(_now) ? Job::Status::Timeout : Job::Status::Aborted;
        }
        this->abort();
        return true;
    }

    void setTimeout(MISC::time_t ms) noexcept { _timeoutMs = ms; }
    void refuseNext() noexcept { _refuse = true; }

    [[nodiscard]] bool complete(uint8_t slot, bool ok) noexcept
    {
        if (slot >= Slots) {
            return false;
        }
        Slot& s = _slots[slot];
        if (!s.isBusy() || s.pending) {
            return false;
        }
        s.pending = true;
        s.result = ok ? Job::Status::Ok : Job::Status::Failed;
        return true;
    }

    [[nodiscard]] bool inject(const uint8_t* data, size_t len) noexcept
    {
        if (data == nullptr || len > kCap || _rxCount == kRxDepth) {
            return false;
        }
        Rx& rx = _rx[_rxTail];
        rx.len = static_cast<uint8_t>(len);
        if (len != 0u) {
            std::memcpy(rx.data, data, len);
        }
        _rxTail = static_cast<uint8_t>((_rxTail + 1u) % kRxDepth);
        ++_rxCount;
        return true;
    }

    [[nodiscard]] uint8_t rxPending() const noexcept { return _rxCount; }
    [[nodiscard]] size_t size(uint8_t slot) const noexcept { return _slots[slot].buffer.len; }
    [[nodiscard]] size_t bits(uint8_t slot) const noexcept { return _slots[slot].buffer.bits; }
    [[nodiscard]] const uint8_t* data(uint8_t slot) const noexcept { return _slots[slot].buffer.data; }
    [[nodiscard]] TxJob* slotJob(uint8_t slot) const noexcept { return _slots[slot].job; }

    [[nodiscard]] bool holds(const TxJob& job) const noexcept
    {
        for (uint8_t i = 0; i < Slots; ++i) {
            if (_slots[i].job == &job) {
                return true;
            }
        }
        return false;
    }

private:
    struct Buffer {
        uint8_t data[kCap]{};
        size_t len = 0;
        size_t bits = 0;
    };

    struct Slot : TxSlot<Buffer> {
        bool pending = false;
        Job::Status result = Job::Status::Failed;
        MISC::MsTimer timer{};
    };

    struct Rx {
        uint8_t len = 0;
        uint8_t data[kCap]{};
    };

    void onTick(MISC::time_t now) noexcept { _now = now; }

    template <typename Frame>
    bool transmit(TxJob& job, const Frame& frame) noexcept
    {
        if (!_open) {
            return false;
        }
        uint8_t slot = Slots;
        for (uint8_t i = 0; i < Slots; ++i) {
            if (!_slots[i].isBusy()) {
                slot = i;
                break;
            }
        }
        if (slot == Slots) {
            return false;
        }
        if (_refuse) {
            _refuse = false;
            return false;
        }
        Slot& dst = _slots[slot];
        dst.pending = false;
        dst.result = Job::Status::Failed;
        dst.timer.stop();
        dst.buffer.len = 0;
        dst.buffer.bits = 0;
        bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{dst.buffer.data, kCap}};
        writer.object(frame);
        const auto& out = writer.adapter();
        if (out.error() != bitsery::custom::msb::WriteError::NoError) {
            return false;
        }
        dst.buffer.len = out.writtenBytesCount();
        dst.buffer.bits = out.bitPos();
        dst.job = &job;
        if (_timeoutMs != 0u) {
            dst.timer.start(_now, _timeoutMs);
        }
        return true;
    }

    bool pollTx(TxJob*& job, Job::Status& result) noexcept
    {
        for (uint8_t i = 0; i < Slots; ++i) {
            Slot& s = _slots[i];
            if (!s.isBusy()) {
                continue;
            }
            const bool timed = s.timer.timedOut(_now);
            if (!s.pending && !timed) {
                continue;
            }
            result = s.pending ? s.result : Job::Status::Timeout;
            s.pending = false;
            s.result = Job::Status::Failed;
            s.timer.stop();
            job = s.release();
            return true;
        }
        return false;
    }

    template <typename Fn>
    void receive(Fn&& fn)
    {
        if (!_open) {
            return;
        }
        uint8_t budget = kRxPerTick;
        while (budget != 0u && _rxCount != 0u) {
            Rx& rx = _rx[_rxHead];
            bitsery::custom::Reader reader{bitsery::custom::msb::InputAdapter<>{rx.data, rx.len}};
            fn(reader);
            _rxHead = static_cast<uint8_t>((_rxHead + 1u) % kRxDepth);
            --_rxCount;
            --budget;
        }
    }

    Slot _slots[Slots]{};
    Rx _rx[kRxDepth]{};
    uint8_t _rxHead = 0;
    uint8_t _rxTail = 0;
    uint8_t _rxCount = 0;
    MISC::time_t _now = 0;
    MISC::time_t _timeoutMs = 0;
    bool _open = true;
    bool _refuse = false;
};

} // namespace comm
