/**
 * @file comm/test/mock_transport.hpp
 * @brief Тестовый драйвер: слоты, буфер кадра, ручное завершение TX, очередь приёма.
 *
 * Слоты — деталь мока. Общий Transport видит только isOpen, txSpace, transmit,
 * pollTx, receive и onTick. transmit не завершает передачу: итог задаёт complete(),
 * таймаут слота или close. Ok — Sent; Failed, таймаут и закрытие — NotSent.
 * txSpace — свободные слоты открытого порта, иначе 0.
 * receive на закрытом порту не читает очередь.
 * После создания порт открыт. close и open — методы мока, не общего Transport.
 * close во время обслуживания отказывается. Иначе всем занятым слотам без итога
 * ставится NotSent, затем Transport::abort доставляет итоги.
 * Деструктор закрывает порт.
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
    using Base = Transport<MockTransport<Slots>>;
    friend Base;

public:
    static constexpr uint8_t kCap = 16;
    static constexpr uint8_t kRxDepth = 8;
    static constexpr uint8_t kRxPerTick = 2;
    static constexpr std::size_t kPayloadBits = kCap * 8u;

    MockTransport() = default;

    ~MockTransport()
    {
        assert(!this->isServicing());
        (void)close();
    }

    [[nodiscard]] bool isOpen() const noexcept { return _open; }

    [[nodiscard]] std::size_t txSpace() const noexcept
    {
        if (!_open) {
            return 0;
        }
        std::size_t free = 0;
        for (uint8_t i = 0; i < Slots; ++i) {
            if (!_slots[i].isBusy()) {
                ++free;
            }
        }
        return free;
    }

    using Base::isServicing;

    /** false — вызов из обслуживания. true — порт закрыт, итоги доставлены. */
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
            if (s.isBusy() && !s.pending) {
                s.pending = true;
                s.result = TxResult::NotSent;
            }
        }
        this->abort();
        return true;
    }

    void open() noexcept { _open = true; }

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
        s.result = ok ? TxResult::Sent : TxResult::NotSent;
        return true;
    }

    /** Завершить все занятые слоты одним итогом. */
    void completeAll(bool ok) noexcept
    {
        for (uint8_t i = 0; i < Slots; ++i) {
            (void)complete(i, ok);
        }
    }

    [[nodiscard]] bool inject(const uint8_t* data, std::size_t len) noexcept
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
    [[nodiscard]] std::size_t size(uint8_t slot) const noexcept { return _slots[slot].buffer.len; }
    [[nodiscard]] std::size_t bits(uint8_t slot) const noexcept { return _slots[slot].buffer.bits; }
    [[nodiscard]] const uint8_t* data(uint8_t slot) const noexcept { return _slots[slot].buffer.data; }
    [[nodiscard]] TxChannel* slotChannel(uint8_t slot) const noexcept { return _slots[slot].token.channel; }

    /** Кадров, принятых transmit за всё время. */
    [[nodiscard]] std::size_t transmitted() const noexcept { return _transmitted; }

    [[nodiscard]] bool holds(const TxChannel& ch) const noexcept
    {
        for (uint8_t i = 0; i < Slots; ++i) {
            if (_slots[i].token.channel == &ch) {
                return true;
            }
        }
        return false;
    }

    /** Слот, в котором лежит канал; Slots — нет такого. */
    [[nodiscard]] uint8_t slotOf(const TxChannel& ch) const noexcept
    {
        for (uint8_t i = 0; i < Slots; ++i) {
            if (_slots[i].token.channel == &ch) {
                return i;
            }
        }
        return Slots;
    }

private:
    struct Buffer {
        uint8_t data[kCap]{};
        std::size_t len = 0;
        std::size_t bits = 0;
    };

    struct Slot : TxSlot<Buffer> {
        bool pending = false;
        TxResult result = TxResult::NotSent;
        MISC::MsTimer timer{};
    };

    struct Rx {
        uint8_t len = 0;
        uint8_t data[kCap]{};
    };

    void onTick(MISC::time_t now) noexcept { _now = now; }

    template <typename Frame>
    bool transmit(TxToken token, const Frame& frame) noexcept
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
        dst.result = TxResult::NotSent;
        dst.timer.stop();
        dst.buffer = Buffer{};
        bitsery::custom::Writer writer{bitsery::custom::msb::OutputAdapter<>{dst.buffer.data, kCap}};
        writer.object(frame);
        const auto& out = writer.adapter();
        if (out.error() != bitsery::custom::msb::WriteError::NoError) {
            return false;
        }
        dst.buffer.len = out.writtenBytesCount();
        dst.buffer.bits = out.bitPos();
        dst.token = token;
        if (_timeoutMs != 0u) {
            dst.timer.start(_now, _timeoutMs);
        }
        ++_transmitted;
        return true;
    }

    bool pollTx(TxToken& ch, TxResult& result) noexcept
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
            result = s.pending ? s.result : TxResult::NotSent;
            s.pending = false;
            s.timer.stop();
            ch = s.release();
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
    std::size_t _transmitted = 0;
    bool _open = true;
    bool _refuse = false;
};

} // namespace comm
