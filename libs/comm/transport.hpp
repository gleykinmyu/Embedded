/**
 * @file comm/transport.hpp
 * @brief comm::Transport — корень стека: очередь каналов над драйвером среды.
 *
 * CRTP: Derived — драйвер. Он владеет оборудованием, открывает и закрывает его
 * и объявляет kPayloadBits — бюджет кадра среды (R14). Derived даёт:
 *   bool isOpen() const;
 *   size_t txSpace() const;                     свободные слоты; 0 — передач нет
 *   bool transmit(TxChannel&, const Frame&);    сериализовать кадр в слот
 *   bool pollTx(TxChannel*&, TxResult&);        один итог слота или false
 *   void receive(fn);                           fn(Reader&) на каждый принятый кадр
 *   void onTick(MISC::time_t now);
 *
 * Транспорт — сервис датаграмм (R12): Meta = LinkMeta, Upper = ILinkUpper.
 * Верхний один, ключа нет; подключается портом Transport::Port (R24).
 *
 * Порядок tick:
 *   1. onTick(now), итоги драйвера → finish.
 *   2. Done этих итогов.
 *   3. Событие линка, если isOpen() изменилось с прошлого сообщения (R15).
 *   4. Приём: ILinkUpper::onReceive на каждый кадр.
 *   5. Выдача слотов по приоритету, пока есть txSpace (R11).
 *   6. Done кадров, не принятых драйвером на шаге 5.
 * Повторный вход в tick ничего не делает. Ответы, поставленные из приёма, уходят
 * в том же tick. Каналы закрытого порта ждут в очереди: запрос не может не удаться (R21).
 *
 * Выдача слотов: каждый взятый канал расходует единицу бюджета txSpace() начала шага,
 * даже если владелец ничего не отправил. Отказавшийся получит слот на следующем tick.
 *
 * abort доставляет итоги кадров, которые драйвер вернул при закрытии, вне tick.
 * Событие Down приходит на следующем tick.
 */

#pragma once

#include <cassert>
#include <cstddef>
#include <cstdint>
#include <mutex>

#include "comm/flag_guard.hpp"
#include "comm/tx_channel.hpp"
#include "comm/upper.hpp"
#include "ms_timer.hpp"

namespace comm {

enum class LinkEvent : uint8_t {
    Up,
    Down,
};

/** Транспорт метаданных не добавляет: адресация, если есть, — в кадре. */
struct LinkMeta {};

/** Интерфейс вверх транспорта: приём и состояние линка. */
class ILinkUpper : public IUpper<LinkMeta> {
public:
    virtual void onLink(LinkEvent event) = 0;

protected:
    ~ILinkUpper() = default;
};

template <typename Derived>
class Transport : private TxQueue {
public:
    using Meta = LinkMeta;
    using Upper = ILinkUpper;

    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    /** Точка подключения единственного верхнего. Член верхнего; живёт меньше транспорта. */
    class Port {
    public:
        Port(Transport& transport, ILinkUpper& upper) noexcept
            : _transport(transport)
        {
            _transport.attach(upper);
        }

        ~Port() { _transport.detach(); }

        Port(const Port&) = delete;
        Port& operator=(const Port&) = delete;

        void request(TxChannel& ch) noexcept { _transport.TxQueue::request(ch); }
        void cancel(TxChannel& ch) noexcept { _transport.TxQueue::cancel(ch); }

        /** Только внутри Write канала по выданному им разрешению (R27). */
        template <typename Frame>
        void send(TxGrant& grant, const Frame& frame) noexcept
        {
            _transport.sendFrame(grant, frame);
        }

        [[nodiscard]] bool isUp() const noexcept { return _transport.self().isOpen(); }

    private:
        Transport& _transport;
    };

    void tick(MISC::time_t now)
    {
        if (_servicing.locked()) {
            return;
        }
        std::lock_guard<FlagGuard> guard(_servicing);
        self().onTick(now);
        serviceTxDone();
        this->deliver();
        reportLink();
        self().receive([&](Reader& reader) {
            if (_upper != nullptr) {
                _upper->onReceive(LinkMeta{}, reader, now);
            }
        });
        serviceTxReady(now);
        this->deliver();
    }

    using TxQueue::idle;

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
        assert(!_servicing.locked());
        assert(!self().isOpen());
        std::lock_guard<FlagGuard> guard(_servicing);
        serviceTxDone();
        assert(this->inFlight() == 0u);
        this->deliver();
    }

private:
    void attach(ILinkUpper& upper) noexcept
    {
        assert(_upper == nullptr);
        _upper = &upper;
    }

    void detach() noexcept { _upper = nullptr; }

    template <typename Frame>
    void sendFrame(TxGrant& grant, const Frame& frame) noexcept
    {
        if (!this->consume(grant)) {
            return;
        }
        if (!self().transmit(channelOf(grant), frame)) {
            reject(grant);
        }
    }

    void serviceTxDone() noexcept
    {
        TxChannel* ch = nullptr;
        TxResult result{};
        while (self().pollTx(ch, result)) {
            assert(ch != nullptr);
            this->finish(*ch, result);
        }
    }

    void serviceTxReady(MISC::time_t now) noexcept
    {
        std::size_t budget = self().txSpace();
        while (budget != 0u && self().txSpace() != 0u) {
            --budget;
            if (this->serveNext(now) == Served::Empty) {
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
            _upper->onLink(up ? LinkEvent::Up : LinkEvent::Down);
        }
    }

    ILinkUpper* _upper = nullptr;
    FlagGuard _servicing;
    bool _reportedUp = false;
};

} // namespace comm
