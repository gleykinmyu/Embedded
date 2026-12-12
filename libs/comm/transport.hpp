#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "comm/flag_guard.hpp"
#include "comm/tx_channel.hpp"
#include "comm/proto.hpp"
#include "ms_timer.hpp"

namespace comm {

enum class LinkEvent : uint8_t {
    Up,
    Down,
};

/** Транспорт метаданных не добавляет: адресация, если есть, — в кадре. */
struct LinkMeta {};

template <typename Derived>
class Transport : private TxScheduler {
public:
    using Meta = LinkMeta;
    using Upper = IProto<Derived>;
    using Event = LinkEvent;
    using ProtoId = std::nullptr_t;
    TxScheduler& scheduler() noexcept { return *this; }
    bool isUp() const noexcept { return self().isOpen(); }

    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    void tick(MISC::time_t now)
    {
        if (_servicing.locked()) {
            return;
        }
        std::lock_guard<FlagGuard> guard(_servicing);
        self().onTick(now);
        serviceTxDone();
        reportLink();
        self().receive([&](Reader& reader) {
            if (_upper != nullptr) {
                _upper->onReceive(LinkMeta{}, reader, now);
            }
        });
        serviceTxReady(now);
    }

    using TxScheduler::idle;

protected:
    Transport() = default;
    ~Transport() { assert(_upper == nullptr); }

    [[nodiscard]] Derived& self() noexcept { return static_cast<Derived&>(*this); }
    [[nodiscard]] const Derived& self() const noexcept { return static_cast<const Derived&>(*this); }

    /** Идёт tick, abort или callback изнутри них. */
    [[nodiscard]] bool isServicing() const noexcept { return _servicing.locked(); }

    /**
     * Забрать итоги, которые драйвер вернул при закрытии, и доставить их.
     * Предусловие: обслуживания нет, isOpen() == false, pollTx вернёт все занятые слоты.
     */
    void abort() noexcept
    {
        if (_servicing.locked()) return;
        assert(!self().isOpen());
        std::lock_guard<FlagGuard> guard(_servicing);
        serviceTxDone();
        assert(_inFlight == 0u);
    }

private:
    template<class Service, typename Service::ProtoId> friend class Proto;
    void attach(ProtoId, Upper& upper) noexcept
    {
        assert(_upper == nullptr);
        _upper = &upper;
    }

    void detach(ProtoId) noexcept { _upper = nullptr; }

    template <auto, typename Frame>
    bool transmitPdu(TxToken token, LinkMeta, const Frame& frame) noexcept
    {
        if (!consume(token) || !self().transmit(token, frame)) return false;
        acceptedTx(token);
        return true;
    }

    void serviceTxDone() noexcept
    {
        TxToken token{};
        TxResult result{};
        while (self().pollTx(token, result)) {
            completeTx(token, result);
        }
    }

    void serviceTxReady(MISC::time_t now) noexcept
    {
        std::size_t budget = self().txSpace();
        while (budget != 0u && self().txSpace() != 0u) {
            --budget;
            if (!serveNext(now)) {
                break;
            }
        }
    }

    void reportLink()
    {
        const bool up = self().isOpen();
        if (up == _reportedUp) {
            return;
        }
        _reportedUp = up;
        if (_upper != nullptr) {
            _upper->onEvent(up ? LinkEvent::Up : LinkEvent::Down);
        }
    }

    Upper* _upper = nullptr;
    FlagGuard _servicing;
    bool _reportedUp = false;
};

} // namespace comm
